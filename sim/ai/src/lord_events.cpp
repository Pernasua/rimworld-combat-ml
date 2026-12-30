// The WorldListener hooks that reach the lords (ai.hpp).

#include "rwsim/ai/ai.hpp"
#include "rwsim/combat/devourer.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

void ai_on_pawn_damaged(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo) {
  lord_notify_pawn_damaged(world, ctx, pawn, dinfo);
}

void ai_on_pawn_undowned(World& world, AiContext& ctx, Pawn& pawn) {
  // Pawn_HealthTracker.MakeUndowned: Pawn_JobTracker.CheckForJobOverride.
  check_for_job_override(world, ctx, pawn);
}

void ai_on_lord_pawn_undowned(World& world, AiContext& ctx, Pawn& pawn) {
  // The modelled lord jobs lose an incapacitated pawn (Incapped), so an
  // undowned pawn has no lord and this finds none.
  lord_notify_pawn_undowned(world, ctx, pawn);
}

void ai_on_lord_building_damaged(World& world, AiContext& ctx, Building& building, const DamageInfo& dinfo) {
  lords_notify_building_damaged(world, ctx, building, dinfo);
}

void ai_on_pawn_died(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo* dinfo) {
  // Pawn.Kill after SetDead.
  lord_notify_pawn_lost(world, ctx, pawn, PawnLostCondition::Killed, dinfo);
}

void ai_on_thing_despawned(World& world, AiContext& ctx, Thing& thing) {
  Pawn* pawn = as_pawn(thing);
  if (pawn == nullptr) return;
  // A pawn taking off in a flyer (its jobs captured for the landing) or
  // swallowed into a devourer's digestion chamber spawns again and stays its
  // lord's. Pawn.DeSpawn's RemoveComponentsOnDespawned drops its draft
  // controller: the one the landing or drop brings starts undrafted, fires at
  // will and has a fresh AutoUndrafter before restoring was_drafted.
  if (pawn->ai.flight_jobs.has_value() || combat::is_being_digested(world, *pawn)) {
    pawn->drafted = false;
    pawn->fire_at_will = true;
    pawn->ai.last_non_waiting_tick = 0;
    return;
  }
  // Pawn.Destroy's Vanished loss for a pawn removed other than by death or
  // leaving the map (those lose it first, Killed or ExitedMap). A downed
  // pawn a carrier picks up despawns without Pawn.Destroy; it has no lord
  // here, since every modelled lord job dropped it when it went down
  // (LordJob.ShouldRemovePawn, Incapped).
  lord_notify_pawn_lost(world, ctx, *pawn, PawnLostCondition::Vanished);
}

void ai_on_devourer_dropped(World& world, AiContext& ctx, Pawn& victim, bool was_drafted) {
  if (has_draft_controller(world, victim)) {
    set_drafted(world, ctx, victim, was_drafted);
  }
}

bool ai_lord_can_open_any_door(const World&, const AiContext& ctx, const Pawn& pawn) {
  const Lord* lord = lord_of(ctx, pawn);
  return lord != nullptr && lord->job().can_open_any_door(pawn);
}

bool ai_lord_toil_uses_avoid_grid(const World&, const AiContext& ctx, const Pawn& pawn) {
  const Lord* lord = lord_of(ctx, pawn);
  return lord != nullptr && lord->cur_lord_toil() != nullptr && lord->cur_lord_toil()->use_avoid_grid;
}

}  // namespace rwsim
