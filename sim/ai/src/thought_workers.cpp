// The ThoughtWorkers a fight reaches (needs_internal.hpp): each one's
// CurrentStateInternal and MoodMultiplier, with ThoughtWorker.CurrentState's
// FailState and invert. The workers whose state lies outside a fight answer
// Inactive (needs.cpp names them).

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>

#include "needs_internal.hpp"
#include "rwsim/ai/job_driver.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/comp_properties.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/need_defs.hpp"
#include "rwsim/data/royalty_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/ce_weather.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/glower.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/roof_grid.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::needs {

namespace {

// ThoughtWorker_Dark: dark for more than this many ticks.
constexpr int kDarkTicks = 240;
// ThoughtWorker_ApparelDamaged.MinForFrayed and MinForTattered.
constexpr float kMinForFrayed = 0.5f;
constexpr float kMinForTattered = 0.2f;
// ThoughtWorker_PyromaniacNearFlames.MaxDist and ThoughtWorker_Pyrophobia.FireRadius.
constexpr float kPyromaniacFireRadius = 8.0f;
constexpr float kPyrophobiaFireRadius = 19.9f;
// ThoughtWorker_ChildlikePositivity.MinAge and AgeThresholds.
constexpr float kChildlikeMinAge = 3.0f;
constexpr int kChildlikeAgeThresholds[] = {6, 8, 10, 13};
// SanguophageUtility.InSunlight's sky glow.
constexpr float kSunlightSkyGlow = 0.1f;

bool of_player(const World& world, const Pawn& pawn) {
  const Faction* player = world.player_faction();
  return player != nullptr && pawn.faction != kNoFaction && pawn.faction == player->id;
}

// ThoughtWorker_ApparelThought.CurrentStateInternal over the apparel that
// counts: one stage per piece up to five.
int apparel_count_state(int count) {
  if (count == 0) return kInactive;
  if (count >= 5) return 4;
  return count - 1;
}

int count_worn(const Pawn& pawn, const ThingDef* stuff) {
  int count = 0;
  for (const Thing* apparel : pawn.apparel) {
    if (apparel->stuff == stuff) ++count;
  }
  return count;
}

// Thing.MaxHitPoints: RoundToInt(MaxHitPoints stat).
int max_hit_points(const World& world, const Thing& thing) {
  if (world.stats == nullptr || world.defs().max_hit_points == nullptr) {
    throw std::logic_error("ThoughtWorker_ApparelDamaged needs the stat source and MaxHitPoints");
  }
  return mathf::round_to_int(world.stats->stat_value(thing, *world.defs().max_hit_points, true));
}

int apparel_damaged(const World& world, const Pawn& pawn) {
  float num = 999.0f;
  for (const Thing* apparel : pawn.apparel) {
    // Pawn_ApparelTracker.IsLocked: no apparel of a fight is locked.
    if (!apparel->def->use_hit_points || !apparel->def->apparel->care_if_damaged) continue;
    const float ratio = static_cast<float>(apparel->hit_points) / static_cast<float>(max_hit_points(world, *apparel));
    if (ratio < num) num = ratio;
    if (num < kMinForTattered) return 1;
  }
  return num < kMinForFrayed ? 0 : kInactive;
}

int wrong_apparel_gender(const Pawn& pawn) {
  for (const Thing* apparel : pawn.apparel) {
    // ApparelProperties.CorrectGenderForWearing.
    const Gender gender = apparel->def->apparel->gender;
    if (gender != Gender::None && pawn.gender != Gender::None && gender != pawn.gender) return 0;
  }
  return kInactive;
}

int nudist_nude(const World& world, const Pawn& pawn) {
  const MoodDefs& defs = MoodDefs::of(world.pack());
  for (const Thing* apparel : pawn.apparel) {
    const ApparelProperties& props = *apparel->def->apparel;
    if (!props.counts_as_clothing_for_nudity) continue;
    for (const BodyPartGroupDef* group : props.body_part_groups) {
      if (group == &defs.torso || group == &defs.legs) return kInactive;
    }
  }
  return 0;
}

int wearing_def(const Pawn& pawn, const ThingDef& def) {
  for (const Thing* apparel : pawn.apparel) {
    if (apparel->def == &def) return 0;
  }
  return kInactive;
}

int hediff_state(const Pawn& pawn, const ThoughtDef& def) {
  if (def.hediff == nullptr) return kInactive;
  const HediffRecord* hediff = health::first_hediff_of_def(pawn, *def.hediff);
  if (hediff == nullptr || hediff->def->stages.empty()) return kInactive;
  return std::min({health::hediff_stage_index(*hediff), static_cast<int>(hediff->def->stages.size()) - 1,
                   static_cast<int>(def.stages.size()) - 1});
}

// ThoughtWorker_Pain.CurrentThoughtState.
int pain_state(const Pawn& pawn) {
  const float pain = health::pain_total(pawn);
  if (pain < 0.0001f) return kInactive;
  if (pain < 0.15f) return 0;
  if (pain < 0.4f) return 1;
  if (pain < 0.8f) return 2;
  return 3;
}

int expectations_state(const World& world, const Pawn& pawn) {
  if (pawn.is_slave()) return kInactive;
  // ExpectationsUtility.CurrentExpectationFor: a pawn not of the player's
  // faction (and not the colony's prisoner) expects ExtremelyLow. A player
  // pawn's expectation reads the colony's wealth (WealthWatcher), its titles'
  // and its ideoligion role's: life outside the fight, which the scenario's
  // outside mood offset stands for.
  if (!of_player(world, pawn) && !is_prisoner_of_colony(world, pawn)) {
    return MoodDefs::of(world.pack()).extremely_low.thought_stage;
  }
  return kInactive;
}

int dark_state(const World& world, const Pawn& pawn) {
  const MoodNeed& mood = *pawn.ai.needs.mood;
  // RestUtility.Awake, PawnRecentMemory.TicksSinceLastLight; the pawn has no
  // ideoligion to prefer darkness.
  const bool dark = combat::awake(world, pawn) && world.tick() - mood.last_light_tick > kDarkTicks &&
                    !biologically_or_artificially_blind(world, pawn);
  return dark ? 0 : kInactive;
}

int sick_state(const Pawn& pawn) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def->makes_sick_thought && health::visible(pawn, hediff)) return 0;
  }
  return kInactive;
}

int missing_tongue_state(const World& world, const Pawn& pawn) {
  const std::vector<const BodyPartRecord*> tongues =
      health::body(pawn).parts_with_tag(&MoodDefs::of(world.pack()).tongue);
  for (const BodyPartRecord* part : tongues) {
    if (!health::part_or_any_ancestor_has_directly_added_parts(pawn, *part) && health::part_is_missing(pawn, *part)) {
      return 0;
    }
  }
  return kInactive;
}

// GeneUtility.AddedAndImplantedPartsWithXenogenesCount:
// HediffUtility.CountAddedAndImplantedParts, plus one for any xenogene.
int has_added_body_part_state(const Pawn& pawn) {
  int num = 0;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def->counts_as_added_part_or_implant) ++num;
  }
  if (std::ranges::any_of(pawn.genes, [](const GeneRecord& gene) { return gene.xenogene; })) ++num;
  return num > 0 ? num - 1 : kInactive;
}

// FireUtility.NumFiresAt: each burning thing on the cell, and each glowing
// fire overlay (a CompFireOverlayBase: a torch, campfire or the like).
int num_fires_at(const Map& map, Cell cell) {
  int num = 0;
  for (const Thing* thing : map.thing_grid().things_at(cell)) {
    if (combat::is_burning(*thing)) ++num;
    bool overlay = false;
    for (const Poly<CompProperties>& comp : thing->def->comps) {
      const std::string& cls = comp->comp_class;
      if (cls == "CompFireOverlay" || cls == "CompDarklightOverlay" || cls == "CompRitualFireOverlay" ||
          cls == "CompSanguophageMeetingFire") {
        overlay = true;
        break;
      }
    }
    if (overlay && has_glower(*thing) && glows(*thing)) ++num;
  }
  return num;
}

// ThoughtWorker_PyromaniacNearFlames.NumFiresNear: the fires within 8 cells
// in the pawn's room (fog: none), up to the def's stack limit.
int num_fires_near(const World& world, const Pawn& pawn, const ThoughtDef& def) {
  const Map& map = world.map();
  const Room* room = room_at(pawn.position, map);
  int num = 0;
  for (const Cell cell : gen_radial::radial_cells_around(pawn.position, kPyromaniacFireRadius, true)) {
    if (!cell.in_bounds(map.size()) || gen_grid::fogged(cell, map)) continue;
    const Room* other = room_at(cell, map);
    if (other != nullptr && room == other) num += num_fires_at(map, cell);
    if (num >= def.stack_limit) break;
  }
  return std::min(num, def.stack_limit);
}

// ThoughtWorker_Pyrophobia.NearFire: a static fire within 19.9 cells of the
// pawn's position, seen from where it is held.
bool near_fire(const World& world, const Pawn& pawn) {
  if (!pawn.spawned_or_any_parent_spawned()) return false;
  const Map& map = world.map();
  const Cell held = pawn.position_held();
  const int count = gen_radial::num_cells_in_radius(kPyrophobiaFireRadius);
  const auto& pattern = gen_radial::radial_pattern();
  for (int i = 0; i < count; ++i) {
    const Cell cell = pawn.position + pattern[static_cast<std::size_t>(i)];
    if (cell.in_bounds(map.size()) && !gen_grid::fogged(cell, map) &&
        gen_sight::line_of_sight(held, cell, map, true) && combat::contains_static_fire(map, cell)) {
      return true;
    }
  }
  return false;
}

int pyrophobia_state(const World& world, const Pawn& pawn) {
  const GeneDef& fire_terror = MoodDefs::of(world.pack()).fire_terror;
  // Pawn_GeneTracker.HasActiveGene.
  const bool gene = std::ranges::any_of(
      pawn.genes, [&](const GeneRecord& record) { return record.def == &fire_terror && gene_active(pawn, record); });
  return gene && near_fire(world, pawn) ? 0 : kInactive;
}

int in_sunlight_state(const World& world, const Pawn& pawn) {
  if (!pawn.spawned) return kInactive;
  const Map& map = world.map();
  const Cell cell = pawn.position;
  const bool sunlight =
      cell.in_bounds(map.size()) && !map.roof_grid().roofed(cell) && map.conditions.sky_glow > kSunlightSkyGlow;
  return sunlight ? 0 : kInactive;
}

// ThoughtWorker_IsIndoorsForUndergrounder.IsAwakeAndIndoors: awake on a
// roofed cell that does not use the outdoor temperature
// (GridsUtility.UsesOutdoorTemperature); whether its roof is natural, or
// nothing when the pawn is not awake indoors. The defs are not valid while
// despawned, so the pawn stands on the map.
std::optional<bool> awake_and_indoors_under_natural_roof(const World& world, const Pawn& pawn) {
  if (!combat::awake(world, pawn)) return std::nullopt;
  const Map& map = world.map();
  if (uses_outdoor_temperature(map, pawn.position)) return std::nullopt;
  const RoofDef* roof = map.roof_grid().roof_at(pawn.position);
  if (roof == nullptr) return std::nullopt;
  return roof->is_natural;
}

// ThoughtWorker_IsOutdoorsForUndergrounder: awake on a cell that uses the
// outdoor temperature or is open to the sky.
int outdoors_for_undergrounder_state(const World& world, const Pawn& pawn) {
  const Map& map = world.map();
  const bool outdoors = combat::awake(world, pawn) &&
                        (uses_outdoor_temperature(map, pawn.position) || !map.roof_grid().roofed(pawn.position));
  return outdoors ? 0 : kInactive;
}

// ThoughtWorker_RoyalTitleApparelMinQualityNotMet: a worn piece with a
// quality below the required minimum of a title in effect
// (Pawn_RoyaltyTracker.AllTitlesInEffectForReading: every title, as no wild
// man or mutant fights).
int title_apparel_min_quality_state(const Pawn& pawn) {
  for (const RoyalTitleRecord& title : pawn.royal_titles) {
    for (const Thing* apparel : pawn.apparel) {
      if (apparel->quality.has_value() && *apparel->quality < title.def->required_minimum_apparel_quality) return 0;
    }
  }
  return kInactive;
}

int recluse_state(const World& world, const Pawn& pawn, const ThoughtDef& def) {
  if (!pawn.spawned) return kInactive;
  if (thought_nullified(world, pawn, def)) return kInactive;
  const int count = free_colonists_and_prisoners_spawned_count(world);
  if (count <= 1) return 0;
  if (count <= 4) return 1;
  if (count <= 10) return kInactive;
  if (count <= 15) return 2;
  return 3;
}

int childlike_positivity_state(const World& world, const Pawn& pawn) {
  // Pawn.Suspended: never in the sim.
  if (!is_free_colonist(world, pawn) || developmental_stage(pawn) == DevelopmentalStage::Adult) return kInactive;
  const float age = age_biological_years_float(pawn);
  if (age < kChildlikeMinAge) return kInactive;
  for (int i = 0; i < 4; ++i) {
    if (age <= static_cast<float>(kChildlikeAgeThresholds[i])) return i;
  }
  return kInactive;
}

// JobDriver.ActiveSkill of the current driver, and the pawn's passion for it.
int passionate_work_state(const Pawn& pawn) {
  const JobDriver* driver = pawn.ai.cur_driver.get();
  if (driver == nullptr || pawn.skills.empty()) return kInactive;
  const SkillDef* skill = driver->active_skill();
  if (skill == nullptr) return kInactive;
  for (const SkillRecord& record : pawn.skills) {
    if (record.def != skill) continue;
    if (record.passion == Passion::Minor) return 0;
    if (record.passion == Passion::Major) return 1;
    return kInactive;
  }
  return kInactive;
}

// CombatExtended.ThoughtWorker_Suppressed: hunkering (CompSuppressable.IsHunkering,
// which repairs a pawn found hunkering without suppression), suppressed, or
// under any suppression.
int ce_suppressed_state(World& world, Pawn& pawn) {
  if (!combat::ce::suppressable(pawn)) return kInactive;
  if (combat::ce::is_hunkering(world, pawn)) return 2;
  const CompSuppressableState& comp = combat::ce::suppressable_state(pawn);
  if (comp.is_suppressed) return 1;
  if (comp.current_suppression > 0.0f) return 0;
  return kInactive;
}

int current_state_internal(World& world, Pawn& pawn, const ThoughtDef& def) {
  const MoodDefs& defs = MoodDefs::of(world.pack());
  switch (defs.info(def).worker) {
    case WorkerKind::None:
      throw std::logic_error("ThoughtDef " + def.def_name + " has no worker");
    case WorkerKind::Inactive:
      return kInactive;
    case WorkerKind::Hediff:
      return hediff_state(pawn, def);
    case WorkerKind::Pain:
      return thought_nullified(world, pawn, def) ? kInactive : pain_state(pawn);
    case WorkerKind::AlwaysActive:
      return 0;
    case WorkerKind::Expectations:
      return expectations_state(world, pawn);
    case WorkerKind::Dark:
      return dark_state(world, pawn);
    case WorkerKind::ApparelDamaged:
      return apparel_damaged(world, pawn);
    case WorkerKind::WrongApparelGender:
      return wrong_apparel_gender(pawn);
    case WorkerKind::HumanLeatherApparel:
      return apparel_count_state(count_worn(pawn, defs.human.race->leather_def));
    case WorkerKind::DreadLeatherApparel:
      return apparel_count_state(count_worn(pawn, &defs.leather_dread));
    case WorkerKind::NudistNude:
      return nudist_nude(world, pawn);
    case WorkerKind::Sick:
      return sick_state(pawn);
    case WorkerKind::MissingTongue:
      return missing_tongue_state(world, pawn);
    case WorkerKind::HasAddedBodyPart:
      return has_added_body_part_state(pawn);
    case WorkerKind::IsCarryingRangedWeapon: {
      const Thing* weapon = primary(pawn);
      return weapon != nullptr && weapon->def->is_ranged_weapon() ? 0 : kInactive;
    }
    case WorkerKind::IsCarryingIncendiaryWeapon: {
      Thing* weapon = primary(pawn);
      return weapon != nullptr && combat::equipment_is_incendiary(world, *weapon) ? 0 : kInactive;
    }
    case WorkerKind::PyromaniacNearFlames:
      return num_fires_near(world, pawn, def) > 0 ? 0 : kInactive;
    case WorkerKind::Pyrophobia:
      return pyrophobia_state(world, pawn);
    case WorkerKind::MasochistWearingCollar:
      return wearing_def(pawn, defs.apparel_collar);
    case WorkerKind::MasochistWearingBodyStrap:
      return wearing_def(pawn, defs.apparel_body_strap);
    case WorkerKind::InSunlight:
      return in_sunlight_state(world, pawn);
    case WorkerKind::IsIndoorsForUndergrounder: {
      const std::optional<bool> natural = awake_and_indoors_under_natural_roof(world, pawn);
      return natural.has_value() && !*natural ? 0 : kInactive;
    }
    case WorkerKind::IsUndergroundForUndergrounder: {
      const std::optional<bool> natural = awake_and_indoors_under_natural_roof(world, pawn);
      return natural.has_value() && *natural ? 0 : kInactive;
    }
    case WorkerKind::IsOutdoorsForUndergrounder:
      return outdoors_for_undergrounder_state(world, pawn);
    case WorkerKind::RoyalTitleApparelMinQualityNotMet:
      return title_apparel_min_quality_state(pawn);
    case WorkerKind::Recluse:
      return recluse_state(world, pawn, def);
    case WorkerKind::ChildlikePositivity:
      return childlike_positivity_state(world, pawn);
    case WorkerKind::PassionateWork:
      return passionate_work_state(pawn);
    case WorkerKind::CeSuppressed:
      return ce_suppressed_state(world, pawn);
  }
  throw std::logic_error("unhandled thought worker");
}

}  // namespace

int worker_current_state(World& world, Pawn& pawn, const ThoughtDef& def) {
  // A worker whose state lies outside a fight is inactive whatever
  // CanGetThought says (no such def inverts).
  if (MoodDefs::of(world.pack()).info(def).worker == WorkerKind::Inactive) return kInactive;
  // ThoughtWorker.FailState, then PostProcessedState's invert.
  int state = can_get_thought(world, pawn, def) ? current_state_internal(world, pawn, def) : kInactive;
  if (def.invert) state = state == kInactive ? 0 : kInactive;
  return state;
}

float worker_mood_multiplier(World& world, const Pawn& pawn, const ThoughtDef& def) {
  if (MoodDefs::of(world.pack()).info(def).worker == WorkerKind::PyromaniacNearFlames) {
    return static_cast<float>(num_fires_near(world, pawn, def));
  }
  return 1.0f;
}

float recluse_mood_offset(const World& world, const Pawn& pawn) {
  // Thought_Situational_Recluse.MoodOffsetCurveFromPopulation.
  static const SimpleCurve curve({{1.0f, 12.0f},
                                  {2.0f, 8.0f},
                                  {3.0f, 6.0f},
                                  {4.0f, 4.0f},
                                  {5.0f, 0.0f},
                                  {10.0f, 0.0f},
                                  {11.0f, -2.0f},
                                  {12.0f, -3.0f},
                                  {13.0f, -4.0f},
                                  {14.0f, -5.0f},
                                  {15.0f, -6.0f},
                                  {16.0f, -8.0f}});
  static_cast<void>(pawn);
  return curve.evaluate(static_cast<float>(free_colonists_and_prisoners_spawned_count(world)));
}

}  // namespace rwsim::needs
