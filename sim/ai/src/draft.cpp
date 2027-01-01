#include "rwsim/ai/draft.hpp"

#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_drivers.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/sidearms.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// AutoUndrafter.UndraftDelay.
constexpr int kUndraftDelay = 10000;

// AutoUndrafter.AnyHostilePreventingAutoUndraft.
bool any_hostile_preventing_auto_undraft(const World& world, const Pawn& pawn) {
  for (const Thing* target : pawn.map->attack_targets_cache().get_potential_targets_for(pawn)) {
    if (is_active_threat_to_player(world, *target)) return true;
  }
  return false;
}

}  // namespace

bool has_draft_controller(const World& world, const Pawn& pawn) {
  const Faction* player = world.player_faction();
  return player != nullptr && pawn.faction == player->id && race_props(pawn).humanlike();
}

void set_drafted(World& world, AiContext& ctx, Pawn& pawn, bool drafted) {
  if (drafted == pawn.drafted) return;
  // Pawn_MindState.priorityWork is colony work, out of scope.
  pawn.fire_at_will = true;
  pawn.drafted = drafted;
  if (!drafted) combat::clear_sidearm_selection(pawn);
  if (!drafted && pawn.spawned) pawn.map->pawn_destination_reservation_manager().release_all(pawn);
  clear_queued_jobs(world, ctx, pawn);
  if (pawn.ai.cur_job.has_value() && is_current_job_player_interruptible(world, pawn)) {
    // A drug taken out of the inventory goes back into it
    // (JobDriver_Ingest.EatingFromInventory). Babies are outside a fight.
    if (ingesting_from_inventory(pawn)) return_carried_to_inventory(world, pawn);
    if (!drafted && pawn.carried != nullptr) try_drop_carried_thing(world, pawn, pawn.position);
    end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
  }
  if (pawn.drafted) {
    // A LordJob_VoluntarilyJoinable lord would lose the pawn here; no lord
    // job the sim has is one. AutoUndrafter.Notify_Drafted.
    pawn.ai.last_non_waiting_tick = world.tick();
  }
}

void set_fire_at_will(World& world, Pawn& pawn, bool fire_at_will) {
  pawn.fire_at_will = fire_at_will;
  if (!fire_at_will && pawn.combat.stance.kind == StanceKind::Warmup) {
    combat::cancel_busy_stance(world, pawn, combat::BusyCancelMode::Soft);
  }
  if (!fire_at_will && world.ruleset() == Ruleset::CombatExtended && world.listener != nullptr) {
    world.listener->ce_hold_fire(world, pawn);
  }
}

void ai_on_ce_hold_fire(World& world, AiContext& ctx, Pawn& pawn) {
  const JobDef& attack_static = job_def(world, "AttackStatic");
  // The postfix walks a copy of the queue; a queued null job (CE's
  // TryPickupAmmo for a gun without a magazine) raises a
  // NullReferenceException that ends it there, before the current job, and
  // reaches whoever set FireAtWill (the player's command), which goes on.
  std::vector<QueuedJob> entries = pawn.ai.job_queue;
  for (const QueuedJob& entry : entries) {
    if (entry.null_job()) return;
    if (entry.job.def == &attack_static) {
      end_current_or_queued_job(world, ctx, pawn, entry.job.load_id, JobCondition::Incompletable);
    }
  }
  if (cur_job_def(pawn) == &attack_static) end_current_job(world, ctx, pawn, JobCondition::Incompletable, true);
}

void draft_controller_tick_interval(World& world, AiContext& ctx, Pawn& pawn, int delta) {
  // Simple Sidearms' AutoUndraftTickInterval postfix also runs on ticks
  // skipped by the base method. Never break a warmup or a cooldown.
  if (world.simple_sidearms && pawn.drafted && world.tick() % 100 == 0 &&
      pawn.combat.stance.kind == StanceKind::Mobile && cur_job_def(pawn) == &job_def(world, "Wait_Combat")) {
    combat::draw_preferred_sidearm(world, pawn);
  }
  // AutoUndrafter.AutoUndraftTickInterval runs when the tick is NOT an
  // interval of 100 (GenTicks.IsTickIntervalDelta(100, delta) negated).
  if (world.tick() % 100 < delta || !pawn.drafted) return;
  if ((pawn.ai.cur_job.has_value() && (cur_job_cleared(pawn) || pawn.ai.cur_job->def->def_name != "Wait_Combat")) ||
      any_hostile_preventing_auto_undraft(world, pawn)) {
    pawn.ai.last_non_waiting_tick = world.tick();
  }
  // AutoUndrafter.ShouldAutoUndraft; colony mechs are deferred with mechanitors.
  if (world.tick() - pawn.ai.last_non_waiting_tick >= kUndraftDelay && !any_hostile_preventing_auto_undraft(world, pawn)) {
    set_drafted(world, ctx, pawn, false);
  }
}

}  // namespace rwsim
