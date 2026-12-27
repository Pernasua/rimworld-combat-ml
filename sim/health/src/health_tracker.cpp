// Verse.Pawn_HealthTracker: adding and removing hediffs, the downed and dead
// state machine with the death on downed chance, damage, Pawn.Kill's health
// steps and the per tick update with healing, regeneration and bleeding.

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "health_internal.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/replay_lock.hpp"

namespace rwsim::health {

namespace {

// PawnPostureUtility.Laying: the Laying bit of the posture.
bool laying(PawnPosture posture) { return (static_cast<int>(posture) & 1) != 0; }

bool is_player_faction(const World& world, FactionId faction) {
  const Faction* player = world.player_faction();
  return player != nullptr && faction == player->id;
}

// "pawn.ParentHolder is Pawn_CarryTracker".
bool carried_by_pawn(const Pawn& pawn) {
  const Pawn* carrier = pawn.holder != nullptr ? as_pawn(*pawn.holder) : nullptr;
  return carrier != nullptr && carrier->carried == &pawn;
}

// RandomElement over a Where: Rand.Range(0, count), which draws even for one
// candidate. The callers check that one exists.
template <class Pred>
int random_load_id(const Pawn& pawn, Rand& rand, Pred pred) {
  std::vector<int> ids;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (pred(hediff)) ids.push_back(hediff.load_id);
  }
  return ids[static_cast<std::size_t>(rand.range(0, static_cast<int>(ids.size())))];
}

// The death on downed chance of Pawn_HealthTracker.CheckForStateChange, first
// match wins. The entity
// curve over StorytellerUtility.DefaultThreatPointsNow is skipped because the
// model has no threat points, so entities take the humanlike curve.
float death_on_downed_chance(const World& world, const Pawn& pawn, bool cannot_die) {
  const HealthState& health = pawn.health;
  if (health.override_death_on_downed_chance >= 0.0f) return health.override_death_on_downed_chance;
  if (pawn.mutant != nullptr && pawn.mutant->death_on_downed_chance >= 0.0f) return pawn.mutant->death_on_downed_chance;
  if (cannot_die && is_player_faction(world, pawn.faction)) return 0.0f;
  const PawnKindDef& kind = kind_def_of(pawn);
  if (kind.override_death_on_downed_chance) return *kind.override_death_on_downed_chance;
  const RaceProperties& props = detail::race(pawn);
  // HealthTuning.DeathOnDownedChance_NonColonyAnimal and _NonColonyMechanoid.
  if (props.animal()) return 0.5f;
  if (props.is_mechanoid()) return 1.0f;
  if (world.difficulty == nullptr) throw std::logic_error("the death on downed chance needs world.difficulty");
  // HealthTuning.DeathOnDownedChance_NonColonyHumanlikeFromPopulationIntentCurve
  // and its _WaveringPrisoners variant.
  static const SimpleCurve kUnwavering({{-1.0f, 0.8667f}, {0.0f, 0.8f}, {1.0f, 0.5657f}, {2.0f, 0.5f}, {8.0f, 0.2632f}});
  static const SimpleCurve kWavering({{-1.0f, 0.92f}, {0.0f, 0.85f}, {1.0f, 0.62f}, {2.0f, 0.55f}, {8.0f, 0.3f}});
  const SimpleCurve& curve = world.difficulty->unwavering_prisoners ? kUnwavering : kWavering;
  return curve.evaluate(world.population_intent) * world.difficulty->enemy_death_on_downed_chance_factor;
}

// Combat Extended's transpiler on Pawn_HealthTracker.CheckForStateChange
// (Harmony_Pawn_HealthTracker_CheckForStateChange): the roll becomes
// NoChance, which draws nothing and fails, and the branch that gives a
// mechanoid its chance of 1 jumps into the death instead. So a pawn dies on
// going down exactly when the chance chain of death_on_downed_chance reaches
// the mechanoid; the value of every other link is never used.
bool ce_death_on_downed(const World& world, const Pawn& pawn, bool cannot_die) {
  if (pawn.health.override_death_on_downed_chance >= 0.0f) return false;
  if (cannot_die && is_player_faction(world, pawn.faction)) return false;
  if (kind_def_of(pawn).override_death_on_downed_chance) return false;
  const RaceProperties& props = detail::race(pawn);
  return !props.animal() && props.is_mechanoid();
}

}  // namespace

namespace detail {

namespace {

// Pawn_HealthTracker.RestorePartRecursiveInt.
void restore_part_recursive(World& world, Pawn& pawn, const BodyPartRecord& part, int exception_load_id) {
  std::vector<HediffRecord>& hediffs = pawn.health.hediffs;
  for (std::size_t i = hediffs.size(); i-- > 0;) {
    const HediffRecord& hediff = hediffs[i];
    if (hediff.part_index != part.index || hediff.load_id == exception_load_id ||
        hediff.def->keep_on_body_part_restoration) {
      continue;
    }
    const HediffRecord removed = std::move(hediffs[i]);
    hediffs.erase(hediffs.begin() + static_cast<std::ptrdiff_t>(i));
    post_removed(world, pawn, removed);
  }
  for (const BodyPartRecord& child : part.parts) restore_part_recursive(world, pawn, child, exception_load_id);
}

// Pawn_HealthTracker.MakeDowned up to the hooks: the guilt of
// LordJob.GuiltyOnDowned and the downed thoughts are not modelled.
void make_downed(World& world, Pawn& pawn, const DamageInfo* dinfo) {
  if (pawn.downed()) return;
  pawn.health.state = PawnHealthState::Down;
  pawn.flight.force_land();
  listener(world).pawn_downed(world, pawn, dinfo);
}

// Pawn_HealthTracker.MakeUndowned.
void make_undowned(World& world, Pawn& pawn) {
  if (!pawn.downed()) return;
  listener(world).pawn_undowned(world, pawn);
  pawn.health.state = PawnHealthState::Mobile;
  listener(world).lord_pawn_undowned(world, pawn);
}

// Pawn_HealthTracker.ForceDeathrestOrComa without the deathrest and the
// regeneration coma it starts, which the model defers: the pawn only goes down.
void force_deathrest_or_coma(World& world, Pawn& pawn, const DamageInfo* dinfo) {
  if (pawn.downed()) return;
  pawn.health.force_downed = true;
  make_downed(world, pawn, dinfo);
}

// Pawn_HealthTracker.HealthTickInterval's healing: a random injury that heals
// naturally, then a random tended one, each Heal reading
// StatDefOf.InjuryHealingFactor. The bed's healing bonus does not apply (no
// beds).
void heal_injuries(World& world, Pawn& pawn, Rand& rand) {
  const auto heals_naturally = [](const HediffRecord& hediff) { return is_injury(hediff) && !is_permanent(hediff); };
  const auto heals_from_tending = [](const HediffRecord& hediff) {
    return is_injury(hediff) && is_tended(hediff) && !is_permanent(hediff);
  };
  if (std::ranges::any_of(pawn.health.hediffs, heals_naturally)) {
    float amount = 8.0f;
    if (posture(pawn) != PawnPosture::Standing) amount += 4.0f;
    for (const HediffRecord& hediff : pawn.health.hediffs) {
      const HediffStage* stage = hediff_stage(hediff);
      if (stage != nullptr && stage->natural_healing_factor != -1.0f) amount *= stage->natural_healing_factor;
    }
    std::optional<int> locked =
        world.replay_lock != nullptr ? world.replay_lock->on_natural_heal(world.tick(), pawn) : std::nullopt;
    const int load_id = locked ? *locked : random_load_id(pawn, rand, heals_naturally);
    heal(world, pawn, rand, load_id,
         amount * health_scale(pawn) * 0.01f * pawn_stat(world, pawn, "InjuryHealingFactor"));
  }
  if (std::ranges::any_of(pawn.health.hediffs, [&](const HediffRecord& hediff) {
        return heals_from_tending(hediff) && hediff.severity > 0.0f;
      })) {
    std::optional<int> locked =
        world.replay_lock != nullptr ? world.replay_lock->on_natural_heal(world.tick(), pawn) : std::nullopt;
    const int load_id = locked ? *locked : random_load_id(pawn, rand, heals_from_tending);
    const float quality = genmath::lerp_double(0.0f, 1.0f, 0.5f, 1.5f, mathf::clamp01(find_hediff(pawn, load_id)->tend_quality));
    heal(world, pawn, rand, load_id,
         8.0f * quality * health_scale(pawn) * 0.01f * pawn_stat(world, pawn, "InjuryHealingFactor"));
  }
}

// Pawn_HealthTracker.HealthTickInterval's regeneration every 15 ticks: the
// stages' regeneration per day (the -1 default of a stage without it counts)
// heals the injuries in list order, and what is left regrows the first
// missing part whose parent carries no injury, missing part or added part.
void regenerate(World& world, Pawn& pawn, Rand& rand) {
  float amount = 0.0f;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (const HediffStage* stage = hediff_stage(hediff)) amount += stage->regeneration;
  }
  amount *= 0.00025f;
  if (amount > 0.0f) {
    for (const int load_id : load_ids(pawn)) {
      const HediffRecord* injury = find_hediff(pawn, load_id);
      if (injury == nullptr || !is_injury(*injury)) continue;
      const float healed = mathf::min(amount, injury->severity);
      amount -= healed;
      heal(world, pawn, rand, load_id, healed);
      // Hediff_RapidRegeneration.Notify_Regenerated consumes the health actually restored.
      for (HediffRecord& hediff : pawn.health.hediffs) {
        if (hediff.def->hediff_class == "Hediff_RapidRegeneration") {
          hediff.regeneration_hp = mathf::max(0.0f, hediff.regeneration_hp - healed);
        }
      }
      if (amount <= 0.0f) break;
    }
  }
  if (amount <= 0.0f) return;
  const auto regrows = [&](const HediffRecord& hediff) {
    if (!is_missing_part(hediff)) return false;
    const BodyPartRecord* parent = part_of(pawn, hediff)->parent;
    if (parent == nullptr) return false;
    return std::ranges::none_of(pawn.health.hediffs, [&](const HediffRecord& other) {
      return other.part_index == parent->index && (is_injury(other) || is_missing_part(other) || is_added_part(other));
    });
  };
  const auto missing = std::ranges::find_if(pawn.health.hediffs, regrows);
  if (missing == pawn.health.hediffs.end()) return;
  const BodyPartRecord& part = *part_of(pawn, *missing);
  remove_hediff(world, pawn, rand, missing->load_id);
  if (HediffRecord* scar = add_hediff(world, pawn, rand, hediff_def(world, "Misc"), &part, nullptr, nullptr)) {
    const float part_health = get_part_health(pawn, &part);
    severity_set(world, pawn, rand, *scar, mathf::max(part_health - 1.0f, part_health * 0.9f));
  }
}

}  // namespace

// ---- Adding and removing ------------------------------------------------------

HediffRecord* add_hediff(World& world, Pawn& pawn, Rand& rand, HediffRecord hediff, const BodyPartRecord* part,
                         const DamageInfo* dinfo, DamageResult* result) {
  // Pawn_HealthTracker.AddHediff(Hediff, ...): with no part given, a def with
  // a defaultInstallPart goes on a random record of that part.
  if (part == nullptr && hediff.def != nullptr && hediff.def->default_install_part != nullptr) {
    std::vector<const BodyPartRecord*> candidates;
    for (const BodyPartRecord* record : body(pawn).all_parts) {
      if (record->def == hediff.def->default_install_part) candidates.push_back(record);
    }
    if (!candidates.empty()) {
      part = candidates[static_cast<std::size_t>(rand.range(0, static_cast<int>(candidates.size())))];
    }
  }
  if (part != nullptr) hediff.part_index = part->index;
  const int load_id = hediff.load_id;
  // The givers see the C# object AddHediff passed on: the set's record while it
  // is there, else the hediff as it was before it merged or left the set.
  HediffRecord passed = hediff;
  add_direct(world, pawn, rand, std::move(hediff), dinfo, result);
  if (const HediffRecord* in_set = find_hediff(pawn, load_id)) passed = *in_set;
  check_for_state_change(world, pawn, rand, dinfo, passed.def);
  if (const HediffRecord* in_set = find_hediff(pawn, load_id)) passed = *in_set;
  givers_on_hediff_added(world, pawn, rand, std::move(passed));
  return find_hediff(pawn, load_id);
}

HediffRecord* add_hediff(World& world, Pawn& pawn, Rand& rand, const HediffDef& def, const BodyPartRecord* part,
                         const DamageInfo* dinfo, DamageResult* result) {
  return add_hediff(world, pawn, rand, make_hediff(pawn, rand, def, part), part, dinfo, result);
}

void add_direct(World& world, Pawn& pawn, Rand& rand, HediffRecord hediff, const DamageInfo* dinfo,
                DamageResult* result) {
  // HediffSet.AddDirect logs and returns for a null def or a missing part.
  if (hediff.def == nullptr) return;
  const BodyPartRecord* part = part_of(pawn, hediff);
  if (part != nullptr && part_is_missing(pawn, *part)) return;
  hediff.age_ticks = 0;
  bool merged = false;
  for (std::size_t i = 0; i < pawn.health.hediffs.size(); ++i) {
    if (try_merge_with(world, pawn, rand, pawn.health.hediffs[i].load_id, hediff)) merged = true;
  }
  if (!merged) {
    pawn.health.hediffs.push_back(hediff);
    post_add(world, pawn, rand, hediff.load_id, dinfo);
    listener(world).situational_thoughts_dirty(world, pawn);
  }
  bool lost_part = is_missing_part(hediff);
  // A hediff that leaves its part (other than the core part) with no health
  // destroys it, merged or not.
  if (!is_missing_part(hediff) && part != nullptr && !part->is_core_part() && get_part_health(pawn, part) == 0.0f) {
    const bool replaced = has_directly_added_part_for(pawn, *part);
    HediffRecord missing = make_hediff(pawn, rand, hediff_def(world, "MissingBodyPart"), nullptr);
    missing.is_fresh = !replaced;
    missing.last_injury = hediff.def;
    const int missing_id = missing.load_id;
    add_hediff(world, pawn, rand, std::move(missing), part, dinfo, nullptr);
    if (result != nullptr) result->add_hediff(missing_id);
    if (replaced) {
      if (HediffRecord* in_set = find_hediff(pawn, missing_id)) {
        in_set->last_injury = dinfo != nullptr ? hediff_def_from_damage(pawn, *dinfo->def, part) : nullptr;
      }
    }
    lost_part = true;
  }
  dirty_cache(pawn);
  if (lost_part && race(pawn).tool_user()) listener(world).lost_body_part(world, pawn);
}

void remove_hediff(World& world, Pawn& pawn, Rand& rand, int load_id) {
  const std::optional<std::size_t> index = index_of(pawn, load_id);
  if (!index) return;
  std::vector<HediffRecord>& hediffs = pawn.health.hediffs;
  const HediffRecord removed = std::move(hediffs[*index]);
  hediffs.erase(hediffs.begin() + static_cast<std::ptrdiff_t>(*index));
  dirty_cache(pawn);
  post_removed(world, pawn, removed);
  check_for_state_change(world, pawn, rand, nullptr, removed.def);
}

void notify_hediff_changed(World& world, Pawn& pawn, Rand& rand, const HediffDef* changed_def) {
  dirty_cache(pawn);
  check_for_state_change(world, pawn, rand, nullptr, changed_def);
}

void restore_part(World& world, Pawn& pawn, Rand& rand, const BodyPartRecord& part, int exception_load_id,
                  bool check_state_change) {
  restore_part_recursive(world, pawn, part, exception_load_id);
  dirty_cache(pawn);
  if (check_state_change) check_for_state_change(world, pawn, rand, nullptr, nullptr);
}

// ---- State changes ------------------------------------------------------------

void check_for_state_change(World& world, Pawn& pawn, Rand& rand, const DamageInfo* dinfo,
                            const HediffDef* changed_def) {
  HealthState& health = pawn.health;
  if (pawn.dead() || health.is_being_killed) return;
  // The mechanitor notification, the blocksSleeping wake and the disabled work
  // tags notification are not modelled. The game's first branch ends the job
  // of a crawling pawn that cannot crawl, but Pawn.Crawling requires CanCrawl,
  // so it never runs.
  WorldListener& hooks = listener(world);
  if (should_be_dead(world, pawn)) {
    if (should_be_deathresting_or_in_coma(world, pawn)) {
      force_deathrest_or_coma(world, pawn, dinfo);
    } else if (!pawn.destroyed) {
      kill(world, pawn, rand, dinfo);
    }
  } else if (!pawn.downed()) {
    if (should_be_downed(world, pawn)) {
      if (kind_def_of(pawn).force_death_on_downed) {
        kill(world, pawn, rand, dinfo);
        return;
      }
      const bool violent = dinfo != nullptr && external_violence_for(*dinfo->def, pawn);
      const bool capacity_change = changed_def != nullptr && changed_def->can_apply_dod_chance_for_capacity_changes;
      if (!health.force_downed && (violent || capacity_change) && !is_wild_man(pawn) &&
          !is_player_faction(world, pawn.faction) && !is_player_faction(world, pawn.host_faction)) {
        const bool cannot_die = deathless_active(pawn) || has_prevents_death(pawn);
        const bool dies = world.ruleset() == Ruleset::CombatExtended
                              ? ce_death_on_downed(world, pawn, cannot_die)
                              : rand.chance(death_on_downed_chance(world, pawn, cannot_die));
        if (dies) {
          if (cannot_die && !pawn.dead()) {
            add_hediff(world, pawn, rand, hediff_def(world, "MissingBodyPart"), brain(pawn), dinfo, nullptr);
          } else {
            kill(world, pawn, rand, dinfo);
          }
          return;
        }
      }
      health.force_downed = false;
      make_downed(world, pawn, dinfo);
      return;
    }
    if (!capable_of(world, pawn, capacity_def(world, "Manipulation"))) hooks.manipulation_lost(world, pawn);
  } else if (!should_be_downed(world, pawn)) {
    make_undowned(world, pawn);
  }
  if (pawn.downed() && health.could_crawl && !can_crawl(world, pawn) && !in_bed(pawn)) hooks.crawl_lost(world, pawn);
  health.could_crawl = can_crawl(world, pawn);
}

void kill(World& world, Pawn& pawn, Rand& rand, const DamageInfo* dinfo) {
  // Pawn.Kill logs and returns for a dead pawn.
  if (pawn.dead()) return;
  HealthState& health = pawn.health;
  WorldListener& hooks = listener(world);
  health.is_being_killed = true;
  if (dinfo != nullptr && dinfo->instigator != nullptr) {
    if (Pawn* killer = as_pawn(*dinfo->instigator)) hooks.pawn_killed_pawn(world, *killer, pawn, *dinfo);
  }
  for (std::size_t i = 0; i < health.hediffs.size(); ++i) notify_pawn_killed(world, pawn, rand, health.hediffs[i].load_id);
  hooks.pawn_pre_death(world, pawn, dinfo);
  // Read after DropBeforeDying, which spawns a carried pawn.
  const bool was_spawned = pawn.spawned;
  health.state = PawnHealthState::Dead;
  hooks.pawn_died(world, pawn, dinfo);
  dirty_cache(pawn);
  // HediffSet.Notify_PawnDied runs from the last hediff down. A hediff can
  // remove others, which C# would index past; the model skips those indices.
  for (std::size_t i = health.hediffs.size(); i-- > 0;) {
    if (i < health.hediffs.size()) notify_pawn_died(world, pawn, rand, health.hediffs[i].load_id);
  }
  hooks.pawn_post_death(world, pawn, dinfo, was_spawned);
  if (has_psychic_entropy_tracker(pawn)) notify_psychic_entropy_pawn_died(pawn);
  health.is_being_killed = false;
}

// ---- Predicates ---------------------------------------------------------------

bool should_be_deathresting_or_in_coma(const World& world, const Pawn& pawn) {
  if (!should_be_dead(world, pawn)) return false;
  if (!deathless_active(pawn)) return false;
  const BodyPartRecord* brain_part = brain(pawn);
  return brain_part != nullptr && !part_is_missing(pawn, *brain_part) && get_part_health(pawn, brain_part) > 0.0f;
}

}  // namespace detail

using detail::listener;
using detail::race;

// ---- Health state -------------------------------------------------------------

bool in_pain_shock(const World& world, const Pawn& pawn) {
  return !kind_def_of(pawn).ignores_pain_shock && pain_total(pawn) >= detail::pawn_stat(world, pawn, "PainShockThreshold");
}

// RestUtility.Awake is can_be_awake: the model has no sleep.
bool can_crawl(const World& world, const Pawn& pawn) {
  return humanlike(pawn) && can_be_awake(world, pawn) &&
         capacity_level(world, pawn, detail::HealthDefOf::of(world).manipulation) >= 0.15f &&
         age_biological_years(pawn) >= 8 && !detail::any_hediff_prevents_crawling(pawn);
}

// Pawn.Crawling.
bool crawling(const World& world, const Pawn& pawn) {
  const JobDef* job = cur_job_def(pawn);
  return pawn.downed() && can_crawl(world, pawn) && job != nullptr && job->is_crawling_if_downed &&
         !detail::in_bed(pawn);
}

PawnPosture posture(const Pawn& pawn) {
  // Every pawn has a job tracker, so its posture stands in for the game's
  // null tracker cases.
  PawnPosture result = pawn.ai.posture;
  if (pawn.dead()) {
    result = PawnPosture::LayingOnGroundNormal;
  } else if (pawn.downed() && !laying(pawn.ai.posture)) {
    result = PawnPosture::LayingOnGroundNormal;
  }
  const std::optional<Duty>& duty = pawn.ai.mind.duty;
  if (duty && duty->def != nullptr && duty->def->force_face_up_posture && result != PawnPosture::Standing) {
    result = static_cast<PawnPosture>(static_cast<int>(result) | 2);
  }
  return result;
}

float lethal_damage_threshold(const Pawn& pawn) { return 150.0f * health_scale(pawn); }

bool external_violence_for(const DamageDef& damage, const Thing& thing) {
  if (damage.external_violence) return true;
  if (damage.external_violence_for_mechanoids) {
    const Pawn* pawn = as_pawn(thing);
    if (pawn != nullptr && race(*pawn).is_mechanoid()) return true;
    if (detail::is_turret(thing)) return true;
  }
  return false;
}

bool should_be_dead(const World& world, const Pawn& pawn) {
  if (pawn.dead()) return true;
  if (detail::has_prevents_death(pawn)) return false;
  if (std::ranges::any_of(pawn.health.hediffs, [](const HediffRecord& hediff) { return cause_death_now(hediff); })) {
    return true;
  }
  // ShouldBeDeadFromRequiredCapacity in DefDatabase order.
  const bool flesh = is_flesh(pawn);
  for (const PawnCapacityDef& capacity : world.pack().defs<PawnCapacityDef>()) {
    if ((flesh ? capacity.lethal_flesh : capacity.lethal_mechanoids) && !capable_of(world, pawn, capacity)) return true;
  }
  if (part_efficiency(pawn, *body(pawn).core_part) <= 0.0001f) return true;
  // ShouldBeDeadFromLethalDamageThreshold.
  float injury_total = 0.0f;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (is_injury(hediff)) injury_total += hediff.severity;
  }
  return injury_total >= lethal_damage_threshold(pawn);
}

bool should_be_downed(const World& world, const Pawn& pawn) {
  if (!in_pain_shock(world, pawn) && can_be_awake(world, pawn) &&
      (capable_of(world, pawn, detail::capacity_def(world, "Moving")) || race(pawn).doesnt_move)) {
    return cur_life_stage(pawn)->always_downed;
  }
  return true;
}

namespace {

// CalculateMissingPartHediffsFromInjury's AddAllParts: the part and its
// descendants in pre-order.
void add_missing_parts(Pawn& pawn, Rand& rand, const HediffDef& missing_def, const HediffRecord& injury,
                       const BodyPartRecord& part, std::vector<HediffRecord>& missing) {
  HediffRecord hediff = detail::make_hediff(pawn, rand, missing_def, nullptr);
  hediff.last_injury = injury.def;
  hediff.part_index = part.index;
  missing.push_back(std::move(hediff));
  for (const BodyPartRecord& child : part.parts) add_missing_parts(pawn, rand, missing_def, injury, child, missing);
}

// Pawn_HealthTracker.CheckPredicateAfterAddingHediff: the hediff and the
// missing parts its severity would cause join the set while pred runs.
template <class Pred>
bool check_predicate_after_adding(World& world, Pawn& pawn, const HediffRecord& hediff, Pred pred) {
  Rand rand = detail::open_rand(world, pawn, rng::kPredicate);
  std::vector<HediffRecord> missing;
  const BodyPartRecord* part = part_of(pawn, hediff);
  if (part != nullptr && !part->is_core_part() && hediff.severity >= get_part_health(pawn, part)) {
    add_missing_parts(pawn, rand, detail::hediff_def(world, "MissingBodyPart"), hediff, *part, missing);
  }
  // pred only reads, so taking the appended records off the end undoes the
  // game's RemoveAll and Remove.
  std::vector<HediffRecord>& hediffs = pawn.health.hediffs;
  const std::size_t original_size = hediffs.size();
  hediffs.push_back(hediff);
  hediffs.insert(hediffs.end(), missing.begin(), missing.end());
  detail::dirty_cache(pawn);
  const bool result = pred();
  hediffs.erase(hediffs.begin() + static_cast<std::ptrdiff_t>(original_size), hediffs.end());
  detail::dirty_cache(pawn);
  return result;
}

}  // namespace

bool would_die_after_adding_hediff(World& world, Pawn& pawn, const HediffRecord& hediff) {
  if (pawn.dead()) return true;
  return check_predicate_after_adding(world, pawn, hediff, [&] { return should_be_dead(world, pawn); });
}

bool would_be_downed_after_adding_hediff(World& world, Pawn& pawn, const HediffRecord& hediff) {
  if (pawn.dead()) return false;
  return check_predicate_after_adding(world, pawn, hediff, [&] { return should_be_downed(world, pawn); });
}

// ---- Entry points -------------------------------------------------------------

HediffRecord* add_hediff(World& world, Pawn& pawn, HediffRecord hediff, const BodyPartRecord* part,
                         const DamageInfo* dinfo, DamageResult* result) {
  Rand rand = detail::open_rand(world, pawn, rng::kAddHediff);
  return detail::add_hediff(world, pawn, rand, std::move(hediff), part, dinfo, result);
}

HediffRecord* add_hediff(World& world, Pawn& pawn, const HediffDef& def, const BodyPartRecord* part,
                         const DamageInfo* dinfo, DamageResult* result) {
  Rand rand = detail::open_rand(world, pawn, rng::kAddHediff);
  return detail::add_hediff(world, pawn, rand, def, part, dinfo, result);
}

void remove_hediff(World& world, Pawn& pawn, int load_id) {
  Rand rand = detail::open_rand(world, pawn, rng::kStateChange);
  detail::remove_hediff(world, pawn, rand, load_id);
}

void notify_hediff_changed(World& world, Pawn& pawn, int load_id) {
  Rand rand = detail::open_rand(world, pawn, rng::kStateChange);
  const HediffRecord* hediff = find_hediff(pawn, load_id);
  detail::notify_hediff_changed(world, pawn, rand, hediff != nullptr ? hediff->def : nullptr);
}

void restore_part(World& world, Pawn& pawn, const BodyPartRecord& part, int exception_load_id,
                  bool check_state_change) {
  Rand rand = detail::open_rand(world, pawn, rng::kStateChange);
  detail::restore_part(world, pawn, rand, part, exception_load_id, check_state_change);
}

void check_for_state_change(World& world, Pawn& pawn, const DamageInfo* dinfo) {
  Rand rand = detail::open_rand(world, pawn, rng::kStateChange);
  detail::check_for_state_change(world, pawn, rand, dinfo, nullptr);
}

// Pawn_HealthTracker.Reset. The load id counter and the RNG sequence stay, as
// the game's load ids are global. Surgery bills and immunity are outside the
// model.
void reset(Pawn& pawn) {
  HealthState& health = pawn.health;
  health.state = PawnHealthState::Mobile;
  health.hediffs.clear();
  detail::dirty_cache(pawn);
  health.capacity_cache.clear();
}

namespace {

void scar_injuries(World& world, Pawn& pawn) {
  Rand rand = detail::open_rand(world, pawn, rng::kStateChange);
  for (auto& h : pawn.health.hediffs) {
    if (!is_injury(h) || is_permanent(h) || !h.def->comp_props<HediffCompProperties_GetsPermanent>()) continue;
    const auto* part = part_of(pawn, h);
    if (!part || part_or_any_ancestor_has_directly_added_parts(pawn, *part) || !rand.chance(0.1f)) continue;
    set_is_permanent(world, pawn, h, true);
    h.severity = std::min(h.severity, static_cast<float>(rand.range_inclusive(2, 6)));
  }
}

// A mech spreads half the total repair evenly across its non-permanent injuries.
void repair_mech_injuries(HealthState& health) {
  const auto repairable = [](const HediffRecord& h) {
    return is_injury(h) && h.def->ever_curable_by_item && !is_permanent(h);
  };
  float total = 0.0f;
  int count = 0;
  for (const auto& h : health.hediffs) {
    if (!repairable(h)) continue;
    total += h.severity;
    ++count;
  }
  if (count == 0) return;
  const float repair = total * 0.5f / static_cast<float>(count);
  for (auto& h : health.hediffs) {
    if (repairable(h)) h.severity = std::max(0.0f, h.severity - repair);
  }
}

}  // namespace

void resurrect(World& world, Pawn& pawn) {
  auto& health = pawn.health;
  const bool mech = race_props(pawn).is_mechanoid();
  if (!mech) scar_injuries(world, pawn);
  health.state = PawnHealthState::Mobile;
  std::erase_if(health.hediffs, [](const HediffRecord& h) {
    if (h.def->force_remove_on_resurrection) return true;
    if (!h.def->ever_curable_by_item) return false;
    return is_lethal(h) || h.def->comp_props<HediffCompProperties_Immunizable>() ||
           std::ranges::any_of(h.def->stages, &HediffStage::life_threatening);
  });
  if (mech) repair_mech_injuries(health);
  detail::dirty_cache(pawn);
  // Inspect part health before removing any hediffs. Moving the records
  // during the query would change the damage total for the next one.
  std::vector<int> healed;
  for (const auto& h : health.hediffs) {
    if (!is_injury(h) || !h.def->ever_curable_by_item) continue;
    const bool remove = is_permanent(h) ? get_part_health(pawn, part_of(pawn, h)) <= 0.0f
                                        : !mech || h.severity <= 0.0f;
    if (remove) healed.push_back(h.load_id);
  }
  std::erase_if(health.hediffs, [&](const HediffRecord& h) {
    return std::ranges::find(healed, h.load_id) != healed.end();
  });
  detail::dirty_cache(pawn);
  // Restoring a part invalidates the hediff records. Keep only the body's
  // immutable part records across the calls to restore_part.
  std::vector<const BodyPartRecord*> restore;
  for (const auto* missing : missing_parts_common_ancestors(pawn)) {
    const auto* part = part_of(pawn, *missing);
    if (part && !part_or_any_ancestor_has_directly_added_parts(pawn, *part)) restore.push_back(part);
  }
  for (const auto* part : restore) restore_part(world, pawn, *part, -1, false);
  if (should_be_dead(world, pawn)) {
    std::erase_if(health.hediffs, [](const HediffRecord& h) { return !h.def->keep_on_body_part_restoration; });
    detail::dirty_cache(pawn);
  }
  check_for_state_change(world, pawn, nullptr);
}

void kill(World& world, Pawn& pawn, const DamageInfo* dinfo) {
  Rand rand = detail::open_rand(world, pawn, rng::kKill);
  detail::kill(world, pawn, rand, dinfo);
}

// The guilt, faction and danger notifications and the thoughts that open
// PreApplyDamage are not modelled. Nothing here draws.
bool pre_apply_damage(World& world, Pawn& pawn, DamageInfo& dinfo) {
  WorldListener& hooks = listener(world);
  if (pawn.spawned) {
    hooks.lord_pawn_damaged(world, pawn, dinfo);
    if (external_violence_for(*dinfo.def, pawn)) hooks.harm_clamor(world, pawn);
  }
  // Pawn.apparel exists for tool users.
  if (race(pawn).tool_user() && !dinfo.ignore_armor && hooks.apparel_pre_absorb_damage(world, pawn, dinfo)) {
    if (pawn.spawned && dinfo.check_for_job_override) hooks.jobs_damage_taken(world, pawn, dinfo);
    return true;
  }
  if (pawn.spawned) hooks.stun_damage_applied(world, pawn, dinfo);
  return false;
}

void post_apply_damage(World& world, Pawn& pawn, const DamageInfo& dinfo, float total_damage_dealt) {
  Rand rand = detail::open_rand(world, pawn, rng::kDamage);
  if (should_be_dead(world, pawn)) {
    if (!detail::should_be_deathresting_or_in_coma(world, pawn)) {
      if (!pawn.destroyed) detail::kill(world, pawn, rand, &dinfo);
      return;
    }
    detail::force_deathrest_or_coma(world, pawn, &dinfo);
  }
  const DamageDef& damage = *dinfo.def;
  const Pawn* hunter = dinfo.instigator != nullptr ? as_pawn(*dinfo.instigator) : nullptr;
  // pawn.CurJob.def != JobDefOf.PredatorHunt compares the def, a cleared
  // job's null.
  const JobDef* hunter_job = hunter != nullptr ? cur_job_def(*hunter) : nullptr;
  const bool hunting_for_food = hunter_job != nullptr && hunter_job->def_name == "PredatorHunt";
  if (damage.apply_additional_hediffs_if_hunting_for_food || !hunting_for_food) {
    for (const DamageDefAdditionalHediff& extra : damage.additional_hediffs) {
      if (extra.hediff == nullptr) continue;
      float severity = extra.severity_fixed <= 0.0f ? total_damage_dealt * extra.severity_per_damage_dealt
                                                    : extra.severity_fixed;
      if (extra.victim_severity_scaling_by_inv_body_size) severity *= 1.0f / body_size(pawn);
      if (extra.victim_severity_scaling != nullptr) {
        const float stat = detail::pawn_stat(world, pawn, *extra.victim_severity_scaling);
        severity *= extra.inverse_stat_scaling ? mathf::max(1.0f - stat, 0.0f) : stat;
      }
      if (severity < 0.0f) continue;
      HediffRecord hediff = detail::make_hediff(pawn, rand, *extra.hediff, nullptr);
      detail::severity_set(world, pawn, rand, hediff, severity);
      detail::add_hediff(world, pawn, rand, std::move(hediff), nullptr, &dinfo, nullptr);
      if (pawn.dead()) return;
    }
  }
  for (std::size_t i = 0; i < pawn.health.hediffs.size(); ++i) {
    detail::notify_pawn_post_apply_damage(world, pawn, rand, pawn.health.hediffs[i].load_id, dinfo);
  }
  if (pawn.spawned && dinfo.check_for_job_override) listener(world).jobs_damage_taken(world, pawn, dinfo);
}

// Hediff.Tick and PostTick draw nothing and cannot change the set, so the
// game's copy of the list and its death check change nothing here.
void health_tick(World& world, Pawn& pawn) {
  if (pawn.dead()) return;
  Rand rand = detail::open_rand(world, pawn, rng::kTick);
  // Hediff.Tick does nothing; PostTick for each hediff of the set at the
  // start that is still in it, stopping once the pawn is dead.
  const detail::LoadIds ids(pawn);
  for (std::size_t i = 0; i < ids.size(); ++i) {
    std::size_t index = i;
    if (detail::find_hediff_at(pawn, ids[i], index) == nullptr) continue;
    detail::post_tick(world, pawn, rand, ids[i], index);
    if (pawn.dead()) return;
  }
  std::vector<HediffRecord>& hediffs = pawn.health.hediffs;
  for (std::size_t i = hediffs.size(); i-- > 0;) {
    if (i < hediffs.size() && detail::should_remove(world, pawn, hediffs[i])) {
      detail::remove_hediff(world, pawn, rand, hediffs[i].load_id);
    }
  }
}

void health_tick_interval(World& world, Pawn& pawn, int delta) {
  if (pawn.dead()) return;
  Rand rand = detail::open_rand(world, pawn, rng::kTickInterval);
  const detail::LoadIds ids(pawn);
  for (std::size_t i = 0; i < ids.size(); ++i) {
    std::size_t index = i;
    if (detail::find_hediff_at(pawn, ids[i], index) == nullptr) continue;
    detail::tick_interval(world, pawn, rand, ids[i], index, delta);
    if (pawn.dead()) return;
  }
  std::vector<HediffRecord>& hediffs = pawn.health.hediffs;
  for (std::size_t i = hediffs.size(); i-- > 0;) {
    if (i < hediffs.size() && detail::should_remove(world, pawn, hediffs[i])) {
      detail::remove_hediff(world, pawn, rand, hediffs[i].load_id);
    }
  }
  if (pawn.dead()) return;
  // The immunity update is out of scope (rwsim covers combat only).
  if (pawn.spawned && crawling(world, pawn)) listener(world).crawling_pawn_interval(world, pawn);
  const bool heals = is_flesh(pawn) || race(pawn).is_anomaly_entity();
  if (heals && gen::is_hash_interval_tick(world.tick(), pawn.id, 600, delta)) detail::heal_injuries(world, pawn, rand);
  if (heals && gen::is_hash_interval_tick(world.tick(), pawn.id, 15, delta) && detail::has_regeneration(pawn)) {
    detail::regenerate(world, pawn, rand);
  }
  // Blood filth: the chance is drawn and the filth is not made. A spawned
  // crawling pawn smears blood instead, which the model leaves out.
  if (can_bleed(pawn) && bleed_rate_total(pawn) >= 0.1f && (pawn.spawned || carried_by_pawn(pawn)) &&
      detail::spawned_or_any_parent_spawned(pawn) && !(pawn.spawned && crawling(world, pawn))) {
    const float posture_factor = posture(pawn) != PawnPosture::Standing ? 0.0004f : 0.004f;
    rand.chance(bleed_rate_total(pawn) * body_size(pawn) * posture_factor * static_cast<float>(delta));
  }
  if (!gen::is_hash_interval_tick(world.tick(), pawn.id, 60, delta)) return;
  detail::race_givers_on_interval_passed(world, pawn, rand);
  // The trait randomDiseaseMtbDays roll is out of scope.
}

}  // namespace rwsim::health
