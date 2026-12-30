#include "rwsim/scenario/loadout_legality.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/ai/abilities.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/world/apparel_utility.hpp"

#include "pawn_gear.hpp"

namespace rwsim::scenario {

LoadoutRefusal::LoadoutRefusal(std::string path, std::string reason)
    : std::invalid_argument(path.empty() ? reason : path + ": " + reason),
      path_(std::move(path)),
      reason_(std::move(reason)) {}

namespace {

[[noreturn]] void refuse(std::string path, std::string reason) {
  throw LoadoutRefusal(std::move(path), std::move(reason));
}

std::string item(std::string_view list, std::size_t index) {
  return std::string(list) + "[" + std::to_string(index) + "]";
}

template <class T>
const T& known(const DataPack& pack, const std::string& name, const std::string& path) {
  const T* def = pack.find<T>(name);
  if (def == nullptr) refuse(path, "unknown " + std::string(T::kTypeName) + " \"" + name + "\"");
  return *def;
}

// ---- Kind and weapons ------------------------------------------------------------

const ThingDef* check_weapon(const DataPack& pack, const PawnSpec& spec) {
  if (spec.weapon.empty()) {
    if (!spec.weapon_stuff.empty()) refuse("weapon_stuff", "weapon_stuff needs a weapon");
    return nullptr;
  }
  const ThingDef& weapon = known<ThingDef>(pack, spec.weapon, "weapon");
  if (!weapon.is_weapon()) refuse("weapon", weapon.def_name + " is not a weapon");
  if (weapon.made_from_stuff()) {
    if (spec.weapon_stuff.empty()) refuse("weapon_stuff", weapon.def_name + " is made from stuff: give its stuff");
    const ThingDef& stuff = known<ThingDef>(pack, spec.weapon_stuff, "weapon_stuff");
    if (!stuff.is_stuff() || !stuff.stuff_props->can_make(weapon)) {
      refuse("weapon_stuff", stuff.def_name + " cannot make " + weapon.def_name);
    }
  } else if (!spec.weapon_stuff.empty()) {
    refuse("weapon_stuff", weapon.def_name + " is not made from stuff");
  }
  return &weapon;
}

// The carried weapons: each a weapon made as the game makes it (ThingMaker,
// StuffProperties.CanMake). A pawn carries a weapon in its inventory where
// the game puts one there: a caravan's goods (formed away and brought home,
// where the drafted pawn keeps them: JobGiver_UnloadYourInventory is
// undrafted work), a drafted pick-up away from the home map, and under
// Combat Extended its pick-up order, put-away and loadouts.
void check_sidearms(const DataPack& pack, const std::vector<SidearmSpec>& sidearms) {
  for (std::size_t i = 0; i < sidearms.size(); ++i) {
    const std::string path = item("sidearms", i);
    const SidearmSpec& entry = sidearms[i];
    const ThingDef& weapon = known<ThingDef>(pack, entry.def, path);
    if (!weapon.is_weapon()) refuse(path, weapon.def_name + " is not a weapon");
    if (weapon.made_from_stuff()) {
      if (entry.stuff.empty()) refuse(path, weapon.def_name + " is made from stuff: give {\"def\", \"stuff\"}");
      const ThingDef& stuff = known<ThingDef>(pack, entry.stuff, path + ".stuff");
      if (!stuff.is_stuff() || !stuff.stuff_props->can_make(weapon)) {
        refuse(path + ".stuff", stuff.def_name + " cannot make " + weapon.def_name);
      }
    } else if (!entry.stuff.empty()) {
      refuse(path + ".stuff", weapon.def_name + " is not made from stuff");
    }
  }
}

// ---- Genes and psycasts ----------------------------------------------------------

// A gene's ability the vanilla AI casts (aiCanUse) must run in the sim:
// JobGiver_AIFightEnemy would cast one whose effect is not ported, and the
// fight would throw.
void check_gene_abilities(const std::string& path, const GeneDef& gene) {
  for (const AbilityDef* ability : gene.abilities) {
    if (ability->ai_can_use && !ability_cast_ported(*ability)) {
      refuse(path, gene.def_name + " gives " + ability->def_name +
                       ", which the vanilla AI casts and whose effect the sim does not run");
    }
  }
}

void check_genes(const DataPack& pack, const PawnSpec& spec) {
  std::vector<const GeneDef*> forced;
  if (!spec.xenotype.empty()) {
    const XenotypeDef& xenotype = known<XenotypeDef>(pack, spec.xenotype, "xenotype");
    for (const GeneDef* gene : xenotype.genes) check_gene_abilities("xenotype", *gene);
    forced = xenotype.genes;
  }
  std::vector<const GeneDef*> listed;
  for (std::size_t i = 0; i < spec.genes.size(); ++i) {
    const GeneDef& gene = known<GeneDef>(pack, spec.genes[i], item("genes", i));
    if (std::ranges::find(listed, &gene) != listed.end()) refuse(item("genes", i), gene.def_name + " is listed twice");
    check_gene_abilities(item("genes", i), gene);
    listed.push_back(&gene);
  }
  // GeneDef.prerequisite: the game's xenogerm and xenotype editors refuse a
  // gene without its prerequisite even with their restrictions off
  // (GeneCreationDialogBase.CanAccept), as the Hemogenic gene whose hemogen
  // PiercingSpine and Longjump spend. The prerequisite may come with the
  // forced xenotype: the pawn is then the xenotype editor's custom xenotype.
  forced.insert(forced.end(), listed.begin(), listed.end());
  for (std::size_t i = 0; i < listed.size(); ++i) {
    const GeneDef& gene = *listed[i];
    if (gene.prerequisite != nullptr && std::ranges::find(forced, gene.prerequisite) == forced.end()) {
      refuse(item("genes", i), gene.def_name + " needs its prerequisite gene " + gene.prerequisite->def_name);
    }
  }
}

void check_psycasts(const DataPack& pack, const PsycastsSpec& psycasts) {
  // Hediff_Level's levels run to the psylink's maxSeverity.
  const int max_level = static_cast<int>(pack.get<HediffDef>("PsychicAmplifier").max_severity);
  if (psycasts.psylink_level < 1 || psycasts.psylink_level > max_level) {
    refuse("psycasts.psylink_level", "psylink_level is 1 to " + std::to_string(max_level));
  }
  if (psycasts.psyfocus.has_value() && !(*psycasts.psyfocus >= 0.0f && *psycasts.psyfocus <= 1.0f)) {
    refuse("psycasts.psyfocus", "psyfocus is 0 to 1");
  }
  if (!psycasts.abilities.has_value()) return;
  const std::vector<std::string>& names = *psycasts.abilities;
  for (std::size_t i = 0; i < names.size(); ++i) {
    const std::string path = item("psycasts.abilities", i);
    const AbilityDef& ability = known<AbilityDef>(pack, names[i], path);
    if (!ability.is_psycast()) refuse(path, ability.def_name + " is not a psycast");
    // A psycast above the psylink level is held but not cast: the psytrainer
    // only warns (CompUseEffect_GainAbility.ConfirmMessage), and the cast asks
    // for the level (Psycast.GizmoDisabled and CanCast, combat's cast_refusal).
    if (!ability_cast_ported(ability)) refuse(path, ability.def_name + "'s effect is not ported");
    if (std::find(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(i), names[i]) !=
        names.begin() + static_cast<std::ptrdiff_t>(i)) {
      refuse(path, ability.def_name + " is listed twice");
    }
  }
}

// ---- Apparel and the shield --------------------------------------------------------

// An apparel override: worn by an adult of the kind's body
// (ApparelProperties.PawnCanWear and HasPartsToWear), giving no ability, its
// verbs, if any, a utility pack's, which the fight casts.
const ThingDef& check_apparel_entry(const DataPack& pack, const ApparelSpec& entry, const std::string& path,
                                    const BodyDef& body) {
  const ThingDef& apparel = known<ThingDef>(pack, entry.def, path);
  if (!apparel.is_apparel()) refuse(path, apparel.def_name + " is not apparel");
  if (apparel.made_from_stuff()) {
    if (entry.stuff.empty()) refuse(path, apparel.def_name + " is made from stuff: give {\"def\", \"stuff\"}");
    const ThingDef& stuff = known<ThingDef>(pack, entry.stuff, path + ".stuff");
    if (!stuff.is_stuff() || !stuff.stuff_props->can_make(apparel)) {
      refuse(path + ".stuff", stuff.def_name + " cannot make " + apparel.def_name);
    }
  } else if (!entry.stuff.empty()) {
    refuse(path + ".stuff", apparel.def_name + " is not made from stuff");
  }
  if ((apparel.apparel->developmental_stage_filter & DevelopmentalStage::Adult) == DevelopmentalStage::None) {
    refuse(path, apparel.def_name + " is not worn by adults");
  }
  if (!detail::body_has_parts_to_wear(body, apparel)) refuse(path, apparel.def_name + " covers no part of the body");
  // Pawn_AbilityTracker's apparel abilities are deferred, and
  // all_abilities_for_reading throws for a pawn wearing such apparel.
  if (!apparel.apparel->abilities.empty()) {
    refuse(path, apparel.def_name + " gives abilities, whose apparel source the sim does not run");
  }
  for (const VerbProperties& verb : apparel.verbs) {
    if (!combat::pack_effect(verb)) {
      const std::string reason = combat::pack_refusal_reason(verb);
      refuse(path, apparel.def_name + "'s " + verb.verb_class + " is not a utility pack's verb, whose cast is ported" +
                       (reason.empty() ? "" : ": " + reason));
    }
  }
  return apparel;
}

// The listed apparel, each checked, and no two that cannot be worn together
// (ApparelUtility.CanWearTogether: a shared layer over interfering body part
// groups; the utility packs and the shield belt share the Belt layer over the
// waist, so a pawn wears one of them).
std::vector<const ThingDef*> check_apparel(const DataPack& pack, const PawnSpec& spec, const BodyDef& body) {
  std::vector<const ThingDef*> worn;
  for (std::size_t i = 0; i < spec.apparel.size(); ++i) {
    const ThingDef& apparel = check_apparel_entry(pack, spec.apparel[i], item("apparel", i), body);
    for (const ThingDef* earlier : worn) {
      if (!can_wear_together(pack, *earlier, apparel, body)) {
        refuse(item("apparel", i), earlier->def_name + " and " + apparel.def_name + " cannot be worn together");
      }
    }
    worn.push_back(&apparel);
  }
  return worn;
}

bool shares_tag(const std::vector<std::string>& wanted, const std::vector<std::string>& tags) {
  return std::ranges::any_of(wanted, [&](const std::string& tag) { return std::ranges::find(tags, tag) != tags.end(); });
}

// The shield blocking its wearer's ranged verbs the kind's generation can
// give (PawnApparelGenerator: its apparelRequired, its specific apparel
// requirements, or an apparel whose tags its apparelTags name and its
// apparelDisallowTags do not), or null.
const ThingDef* shield_kind_may_wear(const DataPack& pack, const PawnKindDef& kind) {
  for (const ThingDef* required : kind.apparel_required) {
    if (required->is_shield_that_blocks_ranged()) return required;
  }
  for (const ThingDef& thing : pack.defs<ThingDef>()) {
    if (!thing.is_apparel() || !thing.is_shield_that_blocks_ranged()) continue;
    const std::vector<std::string>& tags = thing.apparel->tags;
    for (const SpecificApparelRequirement& requirement : kind.specific_apparel_requirements) {
      if (requirement.apparel_def == &thing) return &thing;
      if (!requirement.required_tag.empty() && std::ranges::find(tags, requirement.required_tag) != tags.end()) {
        return &thing;
      }
      for (const SpecificApparelRequirement::TagChance& choice : requirement.alternate_tag_choices) {
        if (std::ranges::find(tags, choice.tag) != tags.end()) return &thing;
      }
    }
    if (shares_tag(kind.apparel_tags, tags) && !shares_tag(kind.apparel_disallow_tags, tags)) return &thing;
  }
  return nullptr;
}

// A ranged weapon the kind's generation can give it: one PawnWeaponGenerator
// picks by the kind's weaponTags, or one of its fixed inventory's equipment.
const ThingDef* ranged_weapon_kind_may_hold(const DataPack& pack, const PawnKindDef& kind) {
  for (const ThingDefCountClass& fixed : kind.fixed_inventory) {
    if (fixed.thing_def != nullptr && fixed.thing_def->is_ranged_weapon()) return fixed.thing_def;
  }
  if (kind.weapon_tags.empty()) return nullptr;
  for (const ThingDef& thing : pack.defs<ThingDef>()) {
    if (thing.is_ranged_weapon() && shares_tag(kind.weapon_tags, thing.weapon_tags)) return &thing;
  }
  return nullptr;
}

// CompShield.blocksRangedWeapons: a shield belt's wearer cannot use its
// ranged verbs. The game never generates the pair (only melee kinds require
// the belt; no kind's apparelTags name its BeltDefense tag), a colonist's own
// apparel choice scores the belt -1000 beside a gun (JobGiver_OptimizeApparel)
// and a raider that picks up a ranged weapon takes the belt off
// (JobGiver_PickUpOpportunisticWeapon), so a spec that makes the pair, with a
// listed belt or a listed ranged weapon beside the belt the kind generates,
// is refused unless the pawn opts in to test blocked shots.
void check_shield(const DataPack& pack, const PawnSpec& spec, const PawnKindDef& kind, const ThingDef* weapon,
                  const std::vector<const ThingDef*>& worn, const BodyDef& body) {
  std::string path;
  std::string reason;
  for (std::size_t i = 0; i < worn.size() && reason.empty(); ++i) {
    if (!worn[i]->is_shield_that_blocks_ranged()) continue;
    const ThingDef* ranged = weapon != nullptr ? (weapon->is_ranged_weapon() ? weapon : nullptr)
                                               : ranged_weapon_kind_may_hold(pack, kind);
    if (ranged == nullptr) continue;
    path = item("apparel", i);
    reason = worn[i]->def_name + " blocks its wearer's ranged verbs (CompShield blocksRangedWeapons), and " +
             (weapon != nullptr ? ranged->def_name + " is a ranged primary"
                                : kind.def_name + "'s generated primary may be ranged (" + ranged->def_name + ")");
  }
  if (reason.empty() && weapon != nullptr && weapon->is_ranged_weapon()) {
    if (const ThingDef* shield = shield_kind_may_wear(pack, kind)) {
      // Pawn_ApparelTracker.Wear takes the shield off for a listed apparel it
      // cannot be worn with (a utility pack on the Belt layer).
      const bool kept = std::ranges::all_of(worn, [&](const ThingDef* listed) {
        return can_wear_together(pack, *listed, *shield, body);
      });
      if (kept) {
        path = "weapon";
        reason = weapon->def_name + " is ranged, and " + kind.def_name + "'s generation gives it " +
                 shield->def_name + ", which blocks its wearer's ranged verbs (CompShield blocksRangedWeapons)";
      }
    }
  }
  if (reason.empty()) {
    if (spec.allow_blocked_shots) refuse("allow_blocked_shots", "the pawn wears no shield with a ranged primary");
    return;
  }
  if (!spec.allow_blocked_shots) refuse(path, reason + "; set allow_blocked_shots to test blocked shots");
}

// ---- Medicine, drugs and rounds ------------------------------------------------------

// The combat drugs (CompProperties_Drug isCombatEnhancingDrug: the drugs a
// fight ingests), each listed once with a count of at least 1.
void check_drugs(const DataPack& pack, const std::vector<DrugSpec>& drugs) {
  for (std::size_t i = 0; i < drugs.size(); ++i) {
    const std::string path = item("drugs", i);
    const ThingDef& drug = known<ThingDef>(pack, drugs[i].def, path + ".def");
    const CompProperties_Drug* props = drug.comp_properties<CompProperties_Drug>();
    if (props == nullptr || !props->is_combat_enhancing_drug) {
      refuse(path + ".def", drug.def_name + " is not a combat enhancing drug");
    }
    if (drugs[i].count < 1) refuse(path + ".count", "count is at least 1");
    for (std::size_t j = 0; j < i; ++j) {
      if (drugs[j].def == drug.def_name) refuse(path + ".def", drug.def_name + " is listed twice");
    }
  }
}

// Carried medicine (ThingDef.IsMedicine: herbal, industrial and ultratech
// medicine), each listed once with a count of at least 1.
void check_medicine(const DataPack& pack, const std::vector<MedicineSpec>& medicine) {
  for (std::size_t i = 0; i < medicine.size(); ++i) {
    const std::string path = item("medicine", i);
    const ThingDef& def = known<ThingDef>(pack, medicine[i].def, path + ".def");
    if (!def.is_medicine()) refuse(path + ".def", def.def_name + " is not medicine");
    if (medicine[i].count < 1) refuse(path + ".count", "count is at least 1");
    for (std::size_t j = 0; j < i; ++j) {
      if (medicine[j].def == def.def_name) refuse(path + ".def", def.def_name + " is listed twice");
    }
  }
}

// The rounds a Combat Extended pawn carries: AmmoDefs, each listed once with
// a count of at least 1; and the round its weapon starts loaded with, of that
// weapon's ammo set.
void check_rounds(const DataPack& pack, const PawnSpec& spec, const PawnKindDef& kind, const ThingDef* weapon) {
  if (!spec.ammo && spec.loaded_ammo.empty() && !spec.loaded_rounds) return;
  if (pack.ruleset() != Ruleset::CombatExtended) {
    const char* field = spec.loaded_rounds ? "loaded_rounds" : (spec.ammo ? "ammo" : "loaded_ammo");
    refuse(field, "rounds need the combat_extended ruleset");
  }
  if (spec.ammo.has_value()) {
    // CompInventory carries spare rounds on both humans and mechs. The
    // magazine belongs to the gun, independently of its holder's inventory.
    if (kind.race->comp_properties<CompProperties_Inventory>() == nullptr) {
      refuse("ammo", kind.def_name + " has no CompInventory");
    }
    const std::vector<AmmoSpec>& ammo = *spec.ammo;
    for (std::size_t i = 0; i < ammo.size(); ++i) {
      const std::string path = item("ammo", i);
      const ThingDef& round = known<ThingDef>(pack, ammo[i].def, path + ".def");
      if (round.ammo == nullptr) refuse(path + ".def", round.def_name + " is not an AmmoDef");
      if (ammo[i].count < 1) refuse(path + ".count", "count is at least 1");
      for (std::size_t j = 0; j < i; ++j) {
        if (ammo[j].def == round.def_name) refuse(path + ".def", round.def_name + " is listed twice");
      }
    }
  }
  const auto* props = weapon == nullptr ? nullptr : weapon->comp_properties<CompProperties_AmmoUser>();
  if (spec.loaded_rounds) {
    if (*spec.loaded_rounds < 0) refuse("loaded_rounds", "a magazine count cannot be negative");
    if (props == nullptr || props->magazine_size <= 0) refuse("loaded_rounds", "name a weapon with a magazine");
    if (props != nullptr && props->magazine_size > 0 && *spec.loaded_rounds > props->magazine_size) {
      refuse("loaded_rounds", "count does not fit " + spec.weapon + "'s magazine");
    }
  }
  if (!spec.loaded_ammo.empty()) {
    if (weapon == nullptr) refuse("loaded_ammo", "loaded_ammo needs a weapon");
    const ThingDef& round = known<ThingDef>(pack, spec.loaded_ammo, "loaded_ammo");
    const bool in_set = props != nullptr && props->ammo_set != nullptr &&
                        std::ranges::any_of(props->ammo_set->ammo_types,
                                            [&](const AmmoLink& link) { return link.ammo == &round; });
    if (!in_set) refuse("loaded_ammo", round.def_name + " is not a round of " + spec.weapon + "'s ammo set");
  }
}

// ---- Starting conditions --------------------------------------------------------

// BodyPartDef.GetMaxHealth of a grown adult of the race: hitPoints times its
// HealthScale (baseHealthScale times its last life stage's
// healthScaleFactor), rounded up; no pawn of the race has more.
float adult_part_max_health(const RaceProperties& race, const BodyPartRecord& part) {
  const float factor = race.life_stage_ages.empty() ? 1.0f : race.life_stage_ages.back().def->health_scale_factor;
  return static_cast<float>(
      mathf::ceil_to_int(static_cast<float>(part.def->hit_points) * factor * race.base_health_scale));
}

// Bionic/archotech added parts and implants installed on the pawn.
void check_implants(const DataPack& pack, const PawnSpec& spec, const BodyDef& body) {
  for (std::size_t i = 0; i < spec.implants.size(); ++i) {
    const ImplantSpec& imp = spec.implants[i];
    const std::string path = item("implants", i);
    const HediffDef& def = known<HediffDef>(pack, imp.def, path + ".def");
    const HediffClass hc = health::hediff_class(def);
    if (hc != HediffClass::Implant && hc != HediffClass::AddedPart) {
      refuse(path + ".def", def.def_name + " is not an implant or added body part");
    }
    if (!imp.part.empty()) {
      if (find_body_part(body, imp.part) == nullptr) {
        refuse(path + ".part", body.def_name + " has no part " + imp.part);
      }
    }
  }
}

// The injuries a pawn starts with: injury hediffs (Hediff_Injury with
// injuryProps) on parts of the race's body, at severities above 0 whose sum
// on a part stays below the part's health: a part whose injuries reach it is
// destroyed (Pawn_HealthTracker makes it a missing part), so no pawn keeps
// such a part whole. The build checks each pawn's own health, which a pawn
// younger than a grown adult has less of.
void check_injuries(const DataPack& pack, const PawnSpec& spec, const RaceProperties& race) {
  std::vector<std::pair<const BodyPartRecord*, float>> on_part;
  for (std::size_t i = 0; i < spec.injuries.size(); ++i) {
    const InjurySpec& injury = spec.injuries[i];
    const std::string path = item("injuries", i);
    const HediffDef& def = known<HediffDef>(pack, injury.def, path + ".def");
    if (def.hediff_class != "Hediff_Injury" || !def.injury_props.has_value()) {
      refuse(path + ".def", def.def_name + " is not an injury");
    }
    const BodyPartRecord* part = find_body_part(*race.body, injury.part);
    if (part == nullptr) refuse(path + ".part", race.body->def_name + " has no part " + injury.part);
    if (!(injury.severity > 0.0f)) refuse(path + ".severity", "severity is above 0");
    auto at = std::ranges::find_if(on_part, [&](const auto& entry) { return entry.first == part; });
    if (at == on_part.end()) at = on_part.insert(on_part.end(), {part, 0.0f});
    at->second += injury.severity;
    const float health = adult_part_max_health(race, *part);
    if (!(at->second < health)) {
      refuse(path + ".severity", "a grown pawn's " + injury.part + " has " + std::to_string(static_cast<int>(health)) +
                                     " health, which injuries of severity " + std::to_string(at->second) +
                                     " destroy");
    }
  }
  // Fire.fireSize runs from Fire.MinFireSize to the cap of its growth.
  if (spec.fire_size != 0.0f && !(spec.fire_size >= combat::kMinFireSize && spec.fire_size <= combat::kMaxFireSize)) {
    refuse("fire_size", "a fire's size is 0.1 to 1.75 (Fire.MinFireSize to its growth's cap)");
  }
}

// The pawn's life outside the fight: its mood is the mood need's level, 0 to
// 1 (Need.CurLevel's clamp), every level a player reaches; the offset is any
// number of mood points (the instant mood clamps the total).
void check_mood(const PawnSpec& spec) {
  if (spec.mood.has_value() && !(*spec.mood >= 0.0f && *spec.mood <= 1.0f)) {
    refuse("mood", "a mood is 0 to 1 (Need.CurLevel)");
  }
  if (!std::isfinite(spec.mood_offset)) refuse("mood_offset", "a mood offset is a finite number of mood points");
}

}  // namespace

void validate_ingame_loadout(const DataPack& pack, const PawnSpec& spec) {
  const PawnKindDef& kind = known<PawnKindDef>(pack, spec.kind, "kind");
  const ThingDef* weapon = check_weapon(pack, spec);
  // Genes, the psylink, apparel, an inventory and a mood are a humanlike's
  // (Pawn_GeneTracker, the psychic entropy tracker of a flesh pawn, the mood
  // need's minIntelligence).
  const std::pair<const char*, bool> fields[] = {
      {"xenotype", !spec.xenotype.empty()},       {"genes", !spec.genes.empty()},
      {"psycasts", spec.psycasts.has_value()},    {"apparel", !spec.apparel.empty()},
      {"drugs", spec.drugs.has_value()},          {"medicine", spec.medicine.has_value()},
      {"sidearms", spec.sidearms.has_value()},    {"mood", spec.mood.has_value()},
      {"mood_offset", spec.mood_offset != 0.0f},
  };
  for (const auto& [field, given] : fields) {
    if (given && !kind.race_props()->humanlike()) refuse(field, kind.def_name + " is not humanlike");
  }
  check_genes(pack, spec);
  if (spec.psycasts.has_value()) check_psycasts(pack, *spec.psycasts);
  const BodyDef& body = *kind.race_props()->body;
  const std::vector<const ThingDef*> worn = check_apparel(pack, spec, body);
  check_shield(pack, spec, kind, weapon, worn, body);
  if (spec.drugs.has_value()) check_drugs(pack, *spec.drugs);
  if (spec.medicine.has_value()) check_medicine(pack, *spec.medicine);
  if (spec.sidearms.has_value()) check_sidearms(pack, *spec.sidearms);
  check_rounds(pack, spec, kind, weapon);
  check_implants(pack, spec, body);
  check_injuries(pack, spec, *kind.race_props());
  check_mood(spec);
}

}  // namespace rwsim::scenario
