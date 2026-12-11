// Beating out the fire on a burning pawn: FloatMenuOptionProvider_PutOutFireOnPawn's
// order (the legality query and the order) and RimWorld.JobDriver_BeatFire.

#include "rwsim/ai/beat_fire.hpp"

#include <memory>
#include <utility>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_drivers.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

std::string_view beat_fire_refusal_name(BeatFireRefusal refusal) {
  switch (refusal) {
    case BeatFireRefusal::None: return "none";
    case BeatFireRefusal::CasterUnable: return "caster_unable";
    case BeatFireRefusal::MentalState: return "mental_state";
    case BeatFireRefusal::SelfTarget: return "self_target";
    case BeatFireRefusal::InvalidTarget: return "invalid_target";
    case BeatFireRefusal::NotBurning: return "not_burning";
    case BeatFireRefusal::NotAlly: return "not_ally";
    case BeatFireRefusal::NoPath: return "no_path";
  }
  return "unknown";
}

BeatFireRefusal beat_fire_refusal(const World& world, const Pawn& pawn, const Pawn& target) {
  // FloatMenuMakerMap.ShouldGenerateFloatMenuForPawn (downed, deathresting;
  // no modelled lord job forbids the float menu), Pawn.CanTakeOrder's spawned
  // and mental state rules, and the provider's SelectedPawnValid (no
  // mechanoid; the order is offered drafted or not and needs no
  // Manipulation).
  if (pawn.dead() || pawn.downed() || !pawn.spawned || deathresting(world, pawn) ||
      race_props(pawn).is_mechanoid()) {
    return BeatFireRefusal::CasterUnable;
  }
  if (pawn.in_mental_state()) return BeatFireRefusal::MentalState;
  // FloatMenuOptionProvider.TargetPawnValid and TargetThingValid.
  if (&target == &pawn) return BeatFireRefusal::SelfTarget;
  if (!target.spawned || target.dead()) return BeatFireRefusal::InvalidTarget;
  // GetSingleOptionFor: a burning pawn of the pawn's faction, or hosted by
  // the pawn's faction or the pawn's own host.
  if (!combat::is_burning(target)) return BeatFireRefusal::NotBurning;
  const bool same_faction = target.faction != kNoFaction && target.faction == pawn.faction;
  const bool hosted = target.host_faction != kNoFaction &&
                      (target.host_faction == pawn.faction || target.host_faction == pawn.host_faction);
  if (!same_faction && !hosted) return BeatFireRefusal::NotAlly;
  // A reachability query reads the target only.
  if (!pawn_can_reach(pawn, LocalTarget(const_cast<Pawn*>(&target)), PathEndMode::Touch, Danger::Deadly)) {
    return BeatFireRefusal::NoPath;
  }
  // The fire GetAttachment(ThingDefOf.Fire) finds is there: the target burns.
  return BeatFireRefusal::None;
}

BeatFireRefusal order_beat_fire(World& world, AiContext& ctx, Pawn& pawn, Pawn& target) {
  const BeatFireRefusal refusal = beat_fire_refusal(world, pawn, target);
  if (refusal != BeatFireRefusal::None) return refusal;
  Fire* fire = combat::attached_fire(target);
  Job job = make_job(ctx, job_def(world, "BeatFire"), LocalTarget(fire));
  try_take_ordered_job(world, ctx, pawn, std::move(job), JobTag::Misc);
  return BeatFireRefusal::None;
}

// ---- JobDriver_BeatFire -----------------------------------------------------------

bool JobDriver_BeatFire::start_beating_fire_if_any_at(Cell cell, const Toil* next) {
  // A fire on the ground (no parent) in the cell becomes the target.
  for (Thing* thing : gen_grid::get_thing_list(cell, *pawn_.map)) {
    Fire* fire = as_fire(*thing);
    if (fire == nullptr || fire->fire.parent != nullptr) continue;
    job().target_a = LocalTarget(fire);
    stop_path(world_, pawn_);
    jump_to_toil(next);
    return true;
  }
  return false;
}

std::vector<std::unique_ptr<Toil>> JobDriver_BeatFire::make_new_toils() {
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  auto beat = std::make_unique<Toil>("MakeNewToils");
  auto approach = std::make_unique<Toil>("MakeNewToils");
  const Toil* beat_toil = beat.get();
  const Toil* approach_toil = approach.get();
  approach->init_action = [this] {
    // The fire's reservation (ReservationManager.Reserve when CanReserve) is
    // physical, left out with the others.
    pather_start_path(world_, pawn_, job().target_a, PathEndMode::Touch);
  };
  approach->tick_interval_action = [this, beat_toil](int) {
    const Thing* target = job().target_a.thing;
    if (pawn_.pather.moving && pawn_.pather.next_cell != target->position) {
      start_beating_fire_if_any_at(pawn_.pather.next_cell, beat_toil);
    }
    // The second test reads the target again, which the first may have
    // changed; a driver whose job the jump ended changes nothing (the game's
    // JumpToToil on it returns at once).
    if (current() && pawn_.position != job().target_a.thing->position) {
      start_beating_fire_if_any_at(pawn_.position, beat_toil);
    }
  };
  approach->add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  approach->default_complete_mode = ToilCompleteMode::PatherArrival;
  approach->atomic_with_previous = true;
  beat->tick_action = [this, approach_toil, beat_toil] {
    Fire& fire = *as_fire(*job().target_a.thing);
    if (!pawn_can_reach_immediate(pawn_, LocalTarget(&fire), PathEndMode::Touch)) {
      jump_to_toil(approach_toil);
      return;
    }
    if (pawn_.position == fire.position || !start_beating_fire_if_any_at(pawn_.position, beat_toil)) {
      combat::try_beat_fire(world_, pawn_, fire);
      // RecordDefOf.FiresExtinguished is a record, outside a fight.
      if (fire.destroyed) end_current_job(world_, ctx_, pawn_, JobCondition::Succeeded);
    }
  };
  beat->add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  beat->default_complete_mode = ToilCompleteMode::Never;
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(std::move(approach));
  toils.push_back(std::move(beat));
  return toils;
}

}  // namespace rwsim
