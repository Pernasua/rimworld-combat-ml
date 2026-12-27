#include "rwsim/ai/mental_state.hpp"

#include <stdexcept>
#include <string>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/needs.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// MentalState.MentalStateTickInterval's interval.
constexpr int kMentalStateTickInterval = 30;

// The modelled MentalState classes. MentalState_PanicFlee and
// MentalState_WanderConfused override only SocialModeMax (social fights are
// out of scope) and MentalState_Berserk SocialModeMax and ForceHostileTo
// (world's GenHostility reads the class), so all three keep the base class's
// PreStart, PostStart, PostEnd, CanEndBeforeMaxDurationNow (true) and
// Notify_AttackedTarget (nothing). WanderConfused comes from the
// mentalStateGivers of the Dementia, Alzheimers and Anesthetic hediff stages
// (Hediff.TickInterval); its behaviour is the MentalStateNonCritical tree's
// JobGiver_WanderAnywhere. Combat Extended's suppression breaks
// (CompSuppressable's long hunker), MentalState_ShellShock and
// MentalState_CombatFrenzy, override only SocialModeMax too; their behaviour
// is CE's MentalStateCritical branches (JobGiver_KeepLyingDown;
// JobGiver_AIFightEnemies, then JobGiver_WanderAnywhere).
bool modelled_state_class(std::string_view name) {
  return name == "MentalState_PanicFlee" || name == "MentalState_Berserk" || name == "MentalState_WanderConfused" ||
         name == "MentalState_ShellShock" || name == "MentalState_CombatFrenzy" || name == "MentalState_Manhunter" ||
         name == "MentalState_Terror";
}

// MentalStateWorker_WanderOwnRoom.StateCanOccur wants, past the base checks,
// a bed the pawn owns in a room that is not outdoors. The sim keeps no bed
// ownership (beds are outside a fight), so it refuses every pawn and its
// state, MentalState_WanderOwnRoom (which CE's suppression offers a
// colonist), is never made unless forced.
bool refuses_every_pawn(const MentalStateDef& def) { return def.worker_class == "MentalStateWorker_WanderOwnRoom"; }

void require_modelled(const MentalStateDef& def, bool forced) {
  if (def.worker_class != "MentalStateWorker" && !refuses_every_pawn(def)) {
    throw std::invalid_argument("mental state " + def.def_name + " has worker " + def.worker_class +
                                ", which the sim does not model");
  }
  if (!modelled_state_class(def.state_class) && (forced || !refuses_every_pawn(def))) {
    throw std::invalid_argument("mental state " + def.def_name + " has class " + def.state_class +
                                ", which the sim does not model");
  }
}

// MentalStateHandler.MentalBreaksBlocked: a hediff stage that blocks breaks.
bool mental_breaks_blocked(const Pawn& pawn) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    const HediffStage* stage = health::hediff_stage(hediff);
    if (stage != nullptr && stage->blocks_mental_breaks) return true;
  }
  return false;
}

void update_attack_target(World& world, Pawn& pawn) {
  if (pawn.spawned) pawn.map->attack_targets_cache().update_target(pawn);
}

}  // namespace

bool mental_state_class_registered(std::string_view state_class) { return modelled_state_class(state_class); }

bool mental_state_can_occur(const World& world, const Pawn& pawn, const MentalStateDef& def) {
  // Caravans and world pawns are outside a fight.
  if (!def.unspawned_not_in_caravan_can_do && !pawn.spawned) return false;
  if (!def.prisoners_can_do && pawn.is_prisoner()) return false;
  if (!def.slaves_can_do && pawn.is_slave()) return false;
  const Faction* player = world.player_faction();
  if (def.colonists_only && (player == nullptr || pawn.faction != player->id)) return false;
  if (def.slaves_only && !pawn.is_slave()) return false;
  if (!def.downed_can_do && pawn.downed()) return false;
  for (const PawnCapacityDef* capacity : def.required_capacities) {
    if (!health::capable_of(world, pawn, *capacity)) return false;
  }
  return !refuses_every_pawn(def);
}

bool try_start_mental_state(World& world, AiContext& ctx, Pawn& pawn, const MentalStateDef& def,
                            const MentalStateStart& start) {
  require_modelled(def, start.forced);
  if (!start.forced && mental_breaks_blocked(pawn)) return false;
  if (pawn.mutant != nullptr && pawn.mutant->prevents_mental_breaks) return false;
  if (pawn.mental_state_def() == &def || (!start.force_wake && !combat::awake(world, pawn))) return false;
  if (!start.forced && !mental_state_can_occur(world, pawn, def)) return false;
  if (pawn.in_mental_state() && !start.transition_silently) recover_from_mental_state(world, ctx, pawn);
  MentalStateRecord state;
  state.def = &def;
  state.caused_by_mood = start.caused_by_mood;
  state.caused_by_damage = start.caused_by_damage;
  state.caused_by_psycast = start.caused_by_psycast;
  state.caused_by_pawn = start.other_pawn;
  // PreStart: nothing for the modelled classes. The tale, caravan message and
  // record count are outside a fight.
  if (pawn.drafted) set_drafted(world, ctx, pawn, false);
  pawn.ai.mind.mental_state = state;
  notify_situational_thoughts_dirty(pawn);
  lord_notify_in_mental_state(world, ctx, pawn, def);
  // PostStart: nothing for the modelled classes.
  if (def.stops_jobs && pawn.ai.cur_job.has_value()) {
    stop_all(world, ctx, pawn);
    if (pawn.carried != nullptr) try_drop_carried_thing(world, pawn, pawn.position_held());
  }
  update_attack_target(world, pawn);
  if (pawn.spawned && start.force_wake) {
    lord_notify_dormancy_wakeup(world, ctx, pawn);
    if (!combat::awake(world, pawn)) end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
  }
  return true;
}

void clear_mental_state_direct(World& world, Pawn& pawn) {
  if (!pawn.ai.mind.mental_state.has_value()) return;
  pawn.ai.mind.mental_state.reset();
  update_attack_target(world, pawn);
}

void recover_from_mental_state(World& world, AiContext& ctx, Pawn& pawn) {
  if (!pawn.ai.mind.mental_state.has_value()) {
    throw std::logic_error("RecoverFromState for " + describe(pawn) + ", which is in no mental state");
  }
  const MentalStateDef& def = *pawn.ai.mind.mental_state->def;
  if (!pawn.dead()) {
    clear_mental_state_direct(world, pawn);
    // The mood recovery thought, MentalBreaker and MentalFitGenerator
    // notifications and Trait.Notify_MentalStateEndedOn are deferred.
    if (def.is_aggro()) pawn.ai.mind.enemy_target = nullptr;
  }
  if (def.stops_jobs && pawn.spawned) stop_all(world, ctx, pawn, true);
  // PostEnd: the recovery message only.
}

void mental_state_handler_tick_interval(World& world, AiContext& ctx, Pawn& pawn, int delta) {
  if (!pawn.ai.mind.mental_state.has_value()) return;
  MentalStateRecord& state = *pawn.ai.mind.mental_state;
  if (pawn.downed() && state.def->recover_from_downed) {
    // The game logs an error and recovers; MakeDowned recovers first, so this
    // is a defect.
    throw std::logic_error(describe(pawn) + " is in a mental state while downed");
  }
  // MentalState.MentalStateTick.
  if (!gen::is_hash_interval_tick(world.tick(), pawn.id, kMentalStateTickInterval, delta)) return;
  state.age += kMentalStateTickInterval;
  const MentalStateDef& def = *state.def;
  if (state.age >= def.max_ticks_before_recovery ||
      (state.age >= def.min_ticks_before_recovery &&
       pawn_rand(world, pawn).mtb_event_occurs(def.recovery_mtb_days, 60000.0f, 30.0f)) ||
      (state.force_recover_after_ticks != -1 && state.age >= state.force_recover_after_ticks)) {
    recover_from_mental_state(world, ctx, pawn);
  } else if (def.recover_from_sleep && !combat::awake(world, pawn)) {
    recover_from_mental_state(world, ctx, pawn);
  }
}

void mental_state_notify_damage_taken(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo) {
  MindState& mind = pawn.ai.mind;
  if (mind.never_flee_individual || !pawn.spawned || pawn.mental_state_def() != nullptr || pawn.downed() ||
      dinfo.def == nullptr || !health::external_violence_for(*dinfo.def, pawn) || !humanlike(pawn) ||
      !mind.can_flee_individual) {
    return;
  }
  // HashOffset() % 100 keeps C#'s sign, so a negative hash lerps below the range.
  const float lerp = static_cast<float>(gen::hash_offset(pawn.id) % 100) / 100.0f;
  const float threshold = kind_def_of(pawn).flee_health_threshold_range.lerp_through_range(lerp);
  const Faction* player = world.player_faction();
  if (health::summary_health_percent(pawn) < threshold && (player == nullptr || pawn.faction != player->id) &&
      pawn.host_faction == kNoFaction) {
    MentalStateStart start;
    start.caused_by_damage = true;
    try_start_mental_state(world, ctx, pawn, mental_state_def(world, "PanicFlee"), start);
  }
}

void mental_state_notify_attacked_target(World&, AiContext&, Pawn& pawn, LocalTarget) {
  if (!pawn.ai.mind.mental_state.has_value()) return;
  // The modelled classes keep MentalState.Notify_AttackedTarget, which does
  // nothing.
  require_modelled(*pawn.ai.mind.mental_state->def, true);
}

}  // namespace rwsim
