#include "rwsim/scenario/pawn_hediffs.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/world.hpp"

#include "pawn_generating_scope.hpp"

namespace rwsim::scenario {
namespace {

// AgeInjuryUtility.AmputationChanceFromAgeCurve.
const SimpleCurve& amputation_chance_from_age_curve() {
  static const SimpleCurve curve({{13.0f, 0.0f}, {25.0f, 1.0f}});
  return curve;
}

// The parts both GenerateRandomOldAgeInjuries and GenerateInitialHediffs'
// missingParts choose from: not missing, outside, able to scar or amputable
// by the generator, with no added part on the part or an ancestor. A def
// narrows them to the parts of that def.
std::vector<const BodyPartRecord*> parts_the_generator_may_injure(const Pawn& pawn, const BodyPartDef* only_def) {
  std::vector<const BodyPartRecord*> parts;
  for (const BodyPartRecord* part : health::not_missing_parts(pawn)) {
    if (health::is_outside(*part) &&
        (part->def->permanent_injury_chance_factor != 0.0f || part->def->pawn_generator_can_amputate) &&
        !health::part_or_any_ancestor_has_directly_added_parts(pawn, *part) &&
        (only_def == nullptr || part->def == only_def)) {
      parts.push_back(part);
    }
  }
  return parts;
}

// GenCollection.RandomElement over a non-empty list: one Range draw, even
// for a single element.
template <class T>
const T& random_element(Rand& rand, const std::vector<T>& items) {
  return items[static_cast<std::size_t>(rand.range(0, static_cast<int>(items.size())))];
}

// HealthUtility.RandomPermanentInjuryDamageType.
const DamageDef& random_permanent_injury_damage_type(Rand& rand, const DataPack& pack, bool allow_frostbite) {
  static constexpr std::string_view kDamages[] = {"Bullet", "Scratch", "Bite", "Stab", "Frostbite"};
  const int index = rand.range_inclusive(0, 3 + (allow_frostbite ? 1 : 0));
  return pack.get<DamageDef>(kDamages[index]);
}

// HediffDef.HasComp(typeof(HediffComp_GetsPermanent)): the comp class itself,
// not a subclass.
bool has_gets_permanent_comp(const HediffDef& def) {
  return std::ranges::any_of(def.comps, [](const Poly<HediffCompProperties>& comp) {
    return comp != nullptr && comp->comp_class == "HediffComp_GetsPermanent";
  });
}

bool equals_ignore_case(std::string_view a, std::string_view b) {
  auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
  return a.size() == b.size() &&
         std::ranges::equal(a, b, [&](char x, char y) { return lower(x) == lower(y); });
}

// RecipeDef.CompatibleWithHediff: no incompatibleWithHediffTags entry equals
// one of the hediff's tags, ignoring case. The tags are ASCII, so the
// invariant culture's case folding is the ASCII one.
bool compatible_with_hediff(const RecipeDef& recipe, const HediffDef& def) {
  for (const std::string& incompatible : recipe.incompatible_with_hediff_tags) {
    for (const std::string& tag : def.tags) {
      if (equals_ignore_case(incompatible, tag)) return false;
    }
  }
  return true;
}

// The recipe workers that install a tech hediff, as they run on a pawn being
// generated: no surgeon (billDoer null) and no map.
enum class InstallWorker { ArtificialBodyPart, Implant, NaturalBodyPart };

InstallWorker install_worker(const RecipeDef& recipe) {
  if (recipe.worker_class == "Recipe_InstallNaturalBodyPart") return InstallWorker::NaturalBodyPart;
  const bool artificial = recipe.worker_class == "Recipe_InstallArtificialBodyPart";
  if (!artificial && recipe.worker_class != "Recipe_InstallImplant") {
    throw std::logic_error("pawn generator: recipe " + recipe.def_name + " installs a tech hediff through " +
                           recipe.worker_class + ", which is outside the model");
  }
  if (recipe.adds_hediff == nullptr) {
    throw std::logic_error("pawn generator: install recipe " + recipe.def_name + " has no addsHediff");
  }
  return artificial ? InstallWorker::ArtificialBodyPart : InstallWorker::Implant;
}

// The validators of Recipe_InstallArtificialBodyPart, Recipe_InstallImplant
// and Recipe_InstallNaturalBodyPart.GetPartsToApplyOn.
bool can_apply_on(const Pawn& pawn, const RecipeDef& recipe, InstallWorker worker, const BodyPartRecord& part) {
  std::vector<const HediffRecord*> on_part;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.part_index == part.index) on_part.push_back(&hediff);
  }
  const bool parent_present = part.parent == nullptr || !health::part_is_missing(pawn, *part.parent);
  const auto added_parts_allow = [&] {
    return !health::part_or_any_ancestor_has_directly_added_parts(pawn, part) ||
           health::has_directly_added_part_for(pawn, part);
  };
  switch (worker) {
    case InstallWorker::ArtificialBodyPart:
      // An added part may replace anything but a lone copy of itself; any
      // other installed hediff only a part without it.
      if (health::hediff_class(*recipe.adds_hediff) == HediffClass::AddedPart) {
        if (on_part.size() == 1 && on_part.front()->def == recipe.adds_hediff) return false;
      } else if (std::ranges::any_of(on_part, [&](const HediffRecord* h) { return h->def == recipe.adds_hediff; })) {
        return false;
      }
      return parent_present && added_parts_allow();
    case InstallWorker::Implant:
      if (health::part_is_missing(pawn, part) || health::part_or_any_ancestor_has_directly_added_parts(pawn, part)) {
        return false;
      }
      return std::ranges::none_of(on_part, [&](const HediffRecord* h) {
        return h->def == recipe.adds_hediff || !compatible_with_hediff(recipe, *h->def);
      });
    case InstallWorker::NaturalBodyPart:
      return !on_part.empty() && parent_present && added_parts_allow();
  }
  return false;
}

// MedicalRecipesUtility.GetFixedPartsToApplyOn with the worker's validator:
// the parts of each appliedOnFixedBodyParts def, then those in each
// appliedOnFixedBodyPartGroups group, in AllParts order. A part in two of
// them is listed twice, as the game lists it.
std::vector<const BodyPartRecord*> parts_to_apply_on(const Pawn& pawn, const RecipeDef& recipe,
                                                     InstallWorker worker) {
  const std::vector<const BodyPartRecord*>& all_parts = health::body(pawn).all_parts;
  std::vector<const BodyPartRecord*> parts;
  for (const BodyPartDef* def : recipe.applied_on_fixed_body_parts) {
    for (const BodyPartRecord* part : all_parts) {
      if (part->def == def && can_apply_on(pawn, recipe, worker, *part)) parts.push_back(part);
    }
  }
  for (const BodyPartGroupDef* group : recipe.applied_on_fixed_body_part_groups) {
    for (const BodyPartRecord* part : all_parts) {
      if (std::ranges::find(part->groups, group) != part->groups.end() && can_apply_on(pawn, recipe, worker, *part)) {
        parts.push_back(part);
      }
    }
  }
  return parts;
}

// The workers' ApplyOnPawn with no surgeon on an unspawned pawn. The
// artificial part's violation check is skipped while the pawn is generated,
// and without a surgeon a natural part does nothing.
void apply_on_pawn(World& world, Pawn& pawn, const RecipeDef& recipe, InstallWorker worker,
                   const BodyPartRecord* part) {
  switch (worker) {
    case InstallWorker::ArtificialBodyPart:
      if (part != nullptr) health::restore_part(world, pawn, *part);
      health::add_hediff(world, pawn, *recipe.adds_hediff, part);
      return;
    case InstallWorker::Implant:
      health::add_hediff(world, pawn, *recipe.adds_hediff, part);
      return;
    case InstallWorker::NaturalBodyPart:
      return;
  }
}

// PawnTechHediffsGenerator.InstallPart.
void install_part(Rand& rand, World& world, Pawn& pawn, const ThingDef& part_def) {
  const std::vector<const RecipeDef*>& race_recipes = pawn.def->all_recipes;
  std::vector<const RecipeDef*> recipes;
  for (const RecipeDef& recipe : world.pack().defs<RecipeDef>()) {
    if (recipe.is_ingredient(part_def) && std::ranges::find(race_recipes, &recipe) != race_recipes.end()) {
      recipes.push_back(&recipe);
    }
  }
  if (!recipes.empty()) {
    const RecipeDef& recipe = *random_element(rand, recipes);
    const InstallWorker worker = install_worker(recipe);
    if (!recipe.targets_body_part) {
      apply_on_pawn(world, pawn, recipe, worker, nullptr);
      return;
    }
    // The game enumerates GetPartsToApplyOn once for Any and again for the
    // pick, with nothing changed in between.
    const std::vector<const BodyPartRecord*> parts = parts_to_apply_on(pawn, recipe, worker);
    if (!parts.empty()) apply_on_pawn(world, pawn, recipe, worker, random_element(rand, parts));
    return;
  }
  const auto* install = part_def.comp_properties<CompProperties_UseEffectInstallImplant>();
  if (install == nullptr) return;
  if (install->hediff_def == nullptr) {
    throw std::logic_error("pawn generator: " + part_def.def_name + " installs an implant with no hediffDef");
  }
  const std::vector<const BodyPartRecord*> parts = health::body(pawn).parts_with_def(install->body_part);
  health::add_hediff(world, pawn, *install->hediff_def, parts.empty() ? nullptr : random_element(rand, parts));
}

// HediffGiver_Birthday.AvoidLifeThreateningStages: below the first
// life-threatening stage, at its threshold when it is the first stage and
// otherwise halfway into the stage before it.
void avoid_life_threatening_stages(float& severity, const std::vector<HediffStage>& stages) {
  for (std::size_t i = 0; i < stages.size(); ++i) {
    if (!stages[i].life_threatening) continue;
    const float cap = i == 0 ? stages[0].min_severity : (stages[i].min_severity + stages[i - 1].min_severity) / 2.0f;
    severity = mathf::min(severity, cap);
    return;
  }
}

// HediffGiver_Birthday.TryApplyAndSimulateSeverityChange and
// SimulateSeverityChange: the severity a hediff gained at got_at_age would
// have reached by now, at the giver's average daily rate times Range(0.5, 1.4)
// over 60 days a year, plus the def's initial severity. The game keeps the
// hediff objects it added; health lists the hediffs still in the set, so a
// hediff that merged into another takes no draw here (docs/ARCHITECTURE.md
// "Scenario").
void try_apply_and_simulate_severity_change(Rand& rand, World& world, Pawn& pawn,
                                            const HediffGiver_Birthday& giver, float got_at_age,
                                            bool try_not_to_kill) {
  std::vector<int> added;
  if (!health::try_apply_giver(world, pawn, giver, &added)) return;
  if (giver.average_severity_per_day_before_generation == 0.0f) return;
  const float days_passed = (age_biological_years_float(pawn) - got_at_age) * 60.0f;
  if (days_passed < 0.0f) {
    // The game logs an error and stops; every caller passes an age below the pawn's.
    throw std::logic_error("pawn generator: a birthday hediff gained after the pawn's age");
  }
  for (const int load_id : added) {
    float severity = giver.average_severity_per_day_before_generation * days_passed;
    severity *= rand.range(0.5f, 1.4f);
    HediffRecord* hediff = health::find_hediff(pawn, load_id);
    // A hediff gone from the set since takes its draw; the game sets the
    // detached object's severity, which nothing reads.
    if (hediff == nullptr) continue;
    severity += hediff->def->initial_severity;
    if (try_not_to_kill) avoid_life_threatening_stages(severity, hediff->def->stages);
    health::hediff_severity_set(world, pawn, *hediff, severity);
    health::notify_hediff_changed(world, pawn, load_id);
  }
}

bool tribal_adulthood(const Pawn& pawn) {
  return pawn.adulthood != nullptr && std::ranges::find(pawn.adulthood->spawn_categories, "Tribal") !=
                                          pawn.adulthood->spawn_categories.end();
}

// GenerateInitialHediffs' Biotech fertility step with AllowPregnant off. A
// female's pregnancy is deferred, so she takes its else branch, which does
// not read Difficulty.ChildrenAllowed; a male's chances do. Both branches of
// the game read the difficulty first, so this needs world.difficulty.
void generate_fertility_hediffs(Rand& rand, World& world, Pawn& pawn) {
  if (world.difficulty == nullptr) {
    throw std::logic_error("pawn generator: the fertility hediffs need world.difficulty");
  }
  const bool children_allowed = !world.difficulty->no_babies_or_children;
  const DataPack& pack = world.pack();
  const RaceProperties& race = *pawn.def->race;
  if (!pawn.dead() && pawn.gender == Gender::Female) {
    if (race.humanlike() && age_biological_years(pawn) >= 20 && !tribal_adulthood(pawn)) {
      if (rand.chance(0.005f)) {
        health::add_hediff(world, pawn, pack.get<HediffDef>("Sterilized"));
      } else if (rand.chance(0.005f)) {
        health::add_hediff(world, pawn, pack.get<HediffDef>("ImplantedIUD"));
      }
    }
  }
  if (race.humanlike() && !pawn.dead() && pawn.gender == Gender::Male && children_allowed &&
      age_biological_years(pawn) >= 20 && !tribal_adulthood(pawn)) {
    if (rand.chance(0.005f)) {
      health::add_hediff(world, pawn, pack.get<HediffDef>("Sterilized"));
    } else if (rand.chance(0.005f)) {
      health::add_hediff(world, pawn, pack.get<HediffDef>("Vasectomy"));
    }
  }
}


bool allows(DevelopmentalStage stages, DevelopmentalStage stage) {
  return (stages & stage) != DevelopmentalStage::None;
}

// Hediff.AllAbilitiesForReading is deferred (combat/ability.cpp), so skip tech
// hediffs whose install recipe or implant comp adds a hediff with abilities
// (for example Anomaly's RevenantVertebrae).
bool installs_deferred_ability_hediff(const DataPack& pack, const Pawn& pawn, const ThingDef& part_def) {
  const std::vector<const RecipeDef*>& race_recipes = pawn.def->all_recipes;
  bool matched_recipe = false;
  for (const RecipeDef& recipe : pack.defs<RecipeDef>()) {
    if (!recipe.is_ingredient(part_def) || std::ranges::find(race_recipes, &recipe) == race_recipes.end()) continue;
    matched_recipe = true;
    if (recipe.adds_hediff != nullptr && !recipe.adds_hediff->abilities.empty()) return true;
  }
  if (matched_recipe) return false;
  const auto* install = part_def.comp_properties<CompProperties_UseEffectInstallImplant>();
  return install != nullptr && install->hediff_def != nullptr && !install->hediff_def->abilities.empty();
}

}  // namespace

void generate_tech_hediffs_for(Rand& rand, World& world, Pawn& pawn) {
  const PawnKindDef& kind = *pawn.kind_def;
  const StatDef& market_value = world.pack().get<StatDef>("MarketValue");
  const auto base_market_value = [&](const ThingDef& def) {
    return world.stats->stat_value_abstract(def, market_value, nullptr);
  };
  float parts_money = kind.tech_hediffs_money.random_in_range(rand);
  int slots = kind.tech_hediffs_max_amount;
  for (const ThingDef* required : kind.tech_hediffs_required) {
    parts_money -= base_market_value(*required);
    --slots;
    install_part(rand, world, pawn, *required);
  }
  // An empty techHediffsTags reads as the game's null list; no vanilla kind
  // with a positive techHediffsChance lists an empty one.
  if (kind.tech_hediffs_tags.empty() || kind.tech_hediffs_chance <= 0.0f) return;
  struct Candidate {
    const ThingDef* def;
    float market_value;
  };
  std::vector<const ThingDef*> given;
  for (int i = 0; i < slots; ++i) {
    if (rand.value() > kind.tech_hediffs_chance) continue;
    const bool violence_disabled = work_tag_is_disabled(pawn, WorkTags::Violent);
    std::vector<Candidate> candidates;
    for (const ThingDef& def : world.pack().defs<ThingDef>()) {
      if (!def.is_tech_hediff || std::ranges::find(given, &def) != given.end()) continue;
      const float value = base_market_value(def);
      if (value > parts_money) continue;
      const auto has_tag = [&](const std::string& tag) {
        return std::ranges::find(def.tech_hediffs_tags, tag) != def.tech_hediffs_tags.end();
      };
      if (std::ranges::none_of(kind.tech_hediffs_tags, has_tag)) continue;
      if (violence_disabled && def.violent_tech_hediff) continue;
      if (std::ranges::any_of(kind.tech_hediffs_disallow_tags, has_tag)) continue;
      if (installs_deferred_ability_hediff(world.pack(), pawn, def)) continue;
      candidates.push_back({&def, value});
    }
    if (candidates.empty()) continue;
    const Candidate* pick = rand.random_element_by_weight(candidates, [](const Candidate& c) { return c.market_value; });
    if (pick == nullptr) throw std::logic_error("pawn generator: no tech hediff picked by market value");
    parts_money -= pick->market_value;
    install_part(rand, world, pawn, *pick->def);
    given.push_back(pick->def);
  }
}

void generate_random_old_age_injuries(Rand& rand, World& world, Pawn& pawn, bool try_not_to_kill) {
  const PawnKindDef& kind = *pawn.kind_def;
  if (!kind.allow_old_age_injuries) return;
  const DataPack& pack = world.pack();
  const RaceProperties& race = *pawn.def->race;
  const float life_expectancy = race.is_mechanoid() ? 2500.0f : race.life_expectancy;
  const float step = life_expectancy / 8.0f;
  const float limit = mathf::min(static_cast<float>(age_biological_years(pawn)), life_expectancy * 1.5f);
  const float chance = race.humanlike() ? 0.15f : 0.03f;
  int injuries = 0;
  for (float years = step; years < limit; years += step) {
    if (rand.chance(chance)) ++injuries;
  }
  const bool may_amputate =
      !race.humanlike() || rand.chance(amputation_chance_from_age_curve().evaluate(age_biological_years_float(pawn)));

  const HediffDef& missing_body_part = pack.get<HediffDef>("MissingBodyPart");
  const BodyPartDef& leg = pack.get<BodyPartDef>("Leg");
  for (int i = 0; i < injuries; ++i) {
    const std::vector<const BodyPartRecord*> parts = parts_the_generator_may_injure(pawn, nullptr);
    if (parts.empty()) continue;
    const BodyPartRecord* const* picked =
        rand.random_element_by_weight(parts, [](const BodyPartRecord* part) { return part->coverage_abs; });
    if (picked == nullptr) throw std::logic_error("pawn generator: no old age injury part picked by coverage");
    const BodyPartRecord& part = **picked;
    const DamageDef& damage =
        random_permanent_injury_damage_type(rand, pack, part.def->frostbite_vulnerability > 0.0f && race.tool_user());
    const HediffDef* injury_def = health::hediff_def_from_damage(pawn, damage, &part);
    if (injury_def == nullptr) throw std::logic_error("pawn generator: " + damage.def_name + " makes no hediff");

    if (part.def->pawn_generator_can_amputate && may_amputate && rand.chance(0.3f)) {
      HediffRecord missing = health::make_hediff(world, pawn, missing_body_part);
      missing.last_injury = injury_def;
      missing.part_index = part.index;
      missing.is_fresh = false;
      if (try_not_to_kill && health::would_die_after_adding_hediff(world, pawn, missing)) continue;
      health::add_hediff(world, pawn, std::move(missing), &part);
      if (race.humanlike() && part.def == &leg && rand.chance(0.5f)) {
        const RecipeDef& peg_leg = pack.get<RecipeDef>("InstallPegLeg");
        apply_on_pawn(world, pawn, peg_leg, install_worker(peg_leg), &part);
      }
    } else if (part.def->permanent_injury_chance_factor > 0.0f && has_gets_permanent_comp(*injury_def)) {
      HediffRecord injury = health::make_hediff(world, pawn, *injury_def);
      health::hediff_severity_set(world, pawn, injury, static_cast<float>(rand.range_inclusive(2, 6)));
      health::set_is_permanent(world, pawn, injury, true);
      injury.part_index = part.index;
      if (try_not_to_kill && health::would_die_after_adding_hediff(world, pawn, injury)) continue;
      health::add_hediff(world, pawn, std::move(injury), &part);
    }
  }

  // AgeInjuryUtility.RandomHediffsToGainOnBirthday reads CancerRate once per
  // birthday, then its iterator draws each giver's chance only as the loop
  // asks for the next giver, so a death stops the draws.
  const StatDef& cancer_rate = pack.get<StatDef>("CancerRate");
  const HediffDef& carcinoma = pack.get<HediffDef>("Carcinoma");
  const int age = age_biological_years(pawn);
  for (int birthday = 1; birthday < age; ++birthday) {
    const float cancer_factor = world.stats->stat_value(pawn, cancer_rate, true);
    bool died = false;
    for (const HediffGiverSetDef* set : race.hediff_giver_sets) {
      for (const Poly<HediffGiver>& giver : set->hediff_givers) {
        const auto* birthday_giver = giver->as<HediffGiver_Birthday>();
        if (birthday_giver == nullptr) continue;
        float age_fraction = static_cast<float>(birthday) / race.life_expectancy;
        if (birthday_giver->hediff == &carcinoma) age_fraction *= cancer_factor;
        if (!(rand.value() < birthday_giver->age_fraction_chance_curve.evaluate(age_fraction))) continue;
        try_apply_and_simulate_severity_change(rand, world, pawn, *birthday_giver, static_cast<float>(birthday),
                                               try_not_to_kill);
        if (pawn.dead()) {
          died = true;
          break;
        }
      }
      if (died) break;
    }
    if (pawn.dead()) break;
  }
}

void generate_initial_hediffs(Rand& rand, World& world, Pawn& pawn, const PawnGenerationRequest& request) {
  const detail::GeneratingScope generating(pawn);
  const PawnKindDef& kind = *pawn.kind_def;
  const HediffDef& missing_body_part = world.pack().get<HediffDef>("MissingBodyPart");
  const bool newborn = allows(request.allowed_developmental_stages, DevelopmentalStage::Newborn);
  const bool try_not_to_kill = !request.allow_dead && !request.force_dead;
  int attempts = 0;
  while (true) {
    if (!newborn) {
      generate_random_old_age_injuries(rand, world, pawn, try_not_to_kill);
      generate_tech_hediffs_for(rand, world, pawn);
    }
    for (const MissingPart& missing : kind.missing_parts) {
      if (missing.chance.has_value() && !rand.chance(*missing.chance)) continue;
      HediffRecord hediff = health::make_hediff(world, pawn, missing_body_part);
      if (missing.injury != nullptr) hediff.last_injury = missing.injury;
      const std::vector<const BodyPartRecord*> parts = parts_the_generator_may_injure(pawn, missing.body_part);
      if (parts.empty()) continue;
      hediff.part_index = random_element(rand, parts)->index;
      health::add_hediff(world, pawn, std::move(hediff));
    }
    // PawnAddictionHediffsGenerator, and the ideoligion's AddRequiredScars
    // and AddBlindness for a pawn past babyhood, are deferred; with no
    // ideoligion the game's two return before drawing.
    generate_fertility_hediffs(rand, world, pawn);
    if (!kind.starting_hediffs.empty() && !newborn) health::add_starting_hediffs(world, pawn, kind.starting_hediffs);
    if (((request.allow_dead || request.force_dead) && pawn.dead()) || request.allow_downed || request.force_dead ||
        !pawn.downed()) {
      break;
    }
    health::reset(pawn);
    // After 81 tries the game logs a warning and keeps the reset pawn.
    if (++attempts > 80) break;
  }
  if (!pawn.dead() && (request.faction == nullptr || !is_player(*request.faction))) {
    int tends = 0;
    while (health::has_hediffs_needing_tend(pawn)) {
      // The game logs "Too many iterations" and stops; that would be a defect.
      if (++tends > 10000) throw std::logic_error("pawn generator: a hediff still needs tending after 10000 tends");
      health::do_tend(world, pawn);
    }
  }
  health::check_for_state_change(world, pawn, nullptr);
}

void apply_misc_damage(Rand& rand, World& world, Pawn& pawn, const PawnKindDef& kind) {
  for (const MiscDamage& item : kind.existing_damage) {
    if (item.chance.has_value() && !rand.chance(*item.chance)) continue;
    for (const BodyPartGroupDef* group : item.groups) {
      for (const BodyPartRecord* part : health::not_missing_parts(pawn)) {
        if (!part->def->can_scarify || (group != nullptr && !part->is_in_group(group))) continue;
        const HediffDef* hediff_def = item.damage != nullptr ? item.damage->hediff : nullptr;
        if (hediff_def == nullptr || !has_gets_permanent_comp(*hediff_def)) {
          throw std::logic_error("ApplyMiscDamage for " + kind.def_name +
                                 " needs a damage whose hediff has HediffComp_GetsPermanent");
        }
        HediffRecord hediff = health::make_hediff(world, pawn, *hediff_def, part);
        health::set_is_permanent(world, pawn, hediff, true);
        health::set_pain_category(world, pawn, hediff, PainCategory::Painless);
        health::add_hediff(world, pawn, std::move(hediff));
        break;
      }
    }
  }
}

}  // namespace rwsim::scenario
