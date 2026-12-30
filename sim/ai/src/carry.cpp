// Carrying a downed pawn: FloatMenuOptionProvider_CarryPawn's Carry order with
// RimWorld.JobDriver_CarryDownedPawn, FloatMenuOptionProvider_DraftedMove's
// move shift-queued behind it, Pawn_CarryTracker's Drop command, and the
// controller's carry to a cell that runs the three.

#include "rwsim/ai/carry.hpp"

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_drivers.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// The carrier's side of the Carry order: FloatMenuMakerMap.ShouldGenerateFloatMenuForPawn
// (downed, deathresting; no modelled lord job forbids the float menu),
// Pawn.CanTakeOrder's spawned and mental state rules, and the provider's
// SelectedPawnValid (no mechanoid; RequiresManipulation).
CarryRefusal carrier_refusal(const World& world, const Pawn& carrier) {
  if (carrier.dead() || carrier.downed() || !carrier.spawned || deathresting(world, carrier) ||
      race_props(carrier).is_mechanoid()) {
    return CarryRefusal::CasterUnable;
  }
  if (carrier.in_mental_state()) return CarryRefusal::MentalState;
  if (!health::capable_of(world, carrier, world.pack().get<PawnCapacityDef>("Manipulation"))) {
    return CarryRefusal::IncapableOfManipulation;
  }
  return CarryRefusal::None;
}

// JobDriver_CarryDownedPawn.CheckMakeTakeeGuest's condition: the job def does
// not make prisoners, and the takee has a guest tracker (a humanlike; no wild
// men in a fight), is neither of the player's faction nor hostile to it, and
// is not its guest already. Faction.OfPlayer always exists in the game; a
// fight without the player's faction has none, and the takee's null host
// faction then equals it, so the condition fails.
bool would_become_guest(const World& world, const Pawn& takee, const JobDef& job) {
  if (job.make_target_prisoner) return false;
  const Faction* player = world.player_faction();
  if (player == nullptr) return false;
  if (hostile_to(world, takee, player)) return false;
  if (takee.faction == player->id || takee.host_faction == player->id) return false;
  return humanlike(takee);
}

// FloatMenuOptionProvider_DraftedMove.GetSingleOption for the one carrier at
// the clicked cell, and the cell PawnGotoAction walks it to
// (RCellFinder.BestOrderedGotoDestNear); a cell out of the map gives no
// option (FloatMenuMakerMap.GetOptions).
CarryRefusal move_refusal(const World& world, const Pawn& carrier, Cell clicked, Cell& goto_cell) {
  if (!clicked.in_bounds(world.map().size())) return CarryRefusal::DestinationNotStandable;
  const Cell standable = standable_cell_near(world, clicked, 2.9f);
  if (!standable.is_valid()) return CarryRefusal::DestinationNotStandable;
  if (standable == carrier.position) return CarryRefusal::DestinationIsHere;
  if (!pawn_can_goto(carrier, standable)) return CarryRefusal::DestinationUnreachable;
  goto_cell = best_ordered_goto_dest_near(world, standable, carrier);
  // PawnGotoAction orders no move to the carrier's own cell.
  if (goto_cell == carrier.position) return CarryRefusal::DestinationIsHere;
  return CarryRefusal::None;
}

// One controller's carry after a tick; false once it has ended.
bool carry_order_step(World& world, AiContext& ctx, Pawn& carrier) {
  if (!carrier.ai.carry_order.has_value()) return false;
  const CarryOrder order = *carrier.ai.carry_order;
  if (carrier.destroyed || carrier.dead() || !carrier.spawned) {
    carrier.ai.carry_order.reset();
    return false;
  }
  const auto is_move = [&](const Job& job) { return job.load_id == order.goto_job; };
  if ((carrier.ai.cur_job.has_value() && is_move(*carrier.ai.cur_job)) ||
      std::ranges::any_of(carrier.ai.job_queue, [&](const QueuedJob& queued) { return is_move(queued.job); })) {
    return true;
  }
  carrier.ai.carry_order.reset();
  // The player presses Drop on arrival: the carrier stands on the move's cell
  // with the takee in its hands.
  if (carrier.position == order.destination && carrier.carried != nullptr && carrier.carried->id == order.takee &&
      drop_refusal(world, carrier) == DropRefusal::None) {
    drop_carried_pawn(world, ctx, carrier);
  }
  return false;
}

}  // namespace

std::string_view carry_refusal_name(CarryRefusal refusal) {
  switch (refusal) {
    case CarryRefusal::None: return "none";
    case CarryRefusal::CasterUnable: return "caster_unable";
    case CarryRefusal::MentalState: return "mental_state";
    case CarryRefusal::IncapableOfManipulation: return "incapable_of_manipulation";
    case CarryRefusal::SelfTarget: return "self_target";
    case CarryRefusal::InvalidTarget: return "invalid_target";
    case CarryRefusal::NotDowned: return "not_downed";
    case CarryRefusal::NoPath: return "no_path";
    case CarryRefusal::NoCarryCapacity: return "no_carry_capacity";
    case CarryRefusal::TakeeWouldBecomeGuest: return "takee_would_become_guest";
    case CarryRefusal::DestinationNotStandable: return "destination_not_standable";
    case CarryRefusal::DestinationIsHere: return "destination_is_here";
    case CarryRefusal::DestinationUnreachable: return "destination_unreachable";
  }
  return "unknown";
}

CarryRefusal carry_refusal(const World& world, const Pawn& carrier, const Pawn& takee) {
  const CarryRefusal caster = carrier_refusal(world, carrier);
  if (caster != CarryRefusal::None) return caster;
  // FloatMenuOptionProvider.TargetPawnValid and TargetThingValid.
  if (&takee == &carrier) return CarryRefusal::SelfTarget;
  if (!takee.spawned || takee.dead()) return CarryRefusal::InvalidTarget;
  // GetSingleOptionFor: a downed pawn, reachable; CapableOf(Manipulation) is
  // the provider's rule again.
  if (!takee.downed()) return CarryRefusal::NotDowned;
  // A reachability query reads the takee only.
  if (!pawn_can_reach(carrier, LocalTarget(const_cast<Pawn*>(&takee)), PathEndMode::ClosestTouch, Danger::Deadly)) {
    return CarryRefusal::NoPath;
  }
  // The job drops what the carrier holds before it starts
  // (JobDef.dropThingBeforeJob), so the pickup has MaxStackSpaceEver.
  if (max_stack_space_ever(world, carrier, *takee.def) <= 0) return CarryRefusal::NoCarryCapacity;
  if (would_become_guest(world, takee, job_def(world, "CarryDownedPawnDrafted"))) {
    return CarryRefusal::TakeeWouldBecomeGuest;
  }
  return CarryRefusal::None;
}

CarryRefusal order_carry(World& world, AiContext& ctx, Pawn& carrier, Pawn& takee) {
  const CarryRefusal refusal = carry_refusal(world, carrier, takee);
  if (refusal != CarryRefusal::None) return refusal;
  // clickedPawn.SetForbidden(false): a pawn has no CompForbiddable.
  Job job = make_job(ctx, job_def(world, "CarryDownedPawnDrafted"), LocalTarget(&takee));
  job.count = 1;
  try_take_ordered_job(world, ctx, carrier, std::move(job), JobTag::Misc);
  return CarryRefusal::None;
}

CarryRefusal carry_to_cell_refusal(const World& world, const Pawn& carrier, const Pawn& takee, Cell destination) {
  const CarryRefusal carry = carry_refusal(world, carrier, takee);
  if (carry != CarryRefusal::None) return carry;
  Cell goto_cell;
  return move_refusal(world, carrier, destination, goto_cell);
}

CarryRefusal carry_to_cell(World& world, AiContext& ctx, Pawn& carrier, Pawn& takee, Cell destination) {
  const CarryRefusal carry = carry_refusal(world, carrier, takee);
  if (carry != CarryRefusal::None) return carry;
  Cell goto_cell;
  const CarryRefusal move = move_refusal(world, carrier, destination, goto_cell);
  if (move != CarryRefusal::None) return move;
  if (carrier.ai.intent.kind != IntentKind::Native && carrier.ai.intent.kind != IntentKind::Idle) {
    carrier.ai.intent = {IntentKind::Idle, {}, {}};
  }
  order_carry(world, ctx, carrier, takee);
  // Go here, shift-clicked: FloatMenuOptionProvider_DraftedMove.PawnGotoAction's
  // Goto taken with the queue key down, so it waits behind the carry
  // (Pawn_JobTracker.TryTakeOrderedJob).
  Job go = make_job(ctx, job_def(world, "Goto"), LocalTarget(goto_cell));
  if (is_exit_cell(world, destination)) go.exit_map_on_arrival = true;
  const int goto_job = go.load_id;
  try_take_ordered_job(world, ctx, carrier, std::move(go), JobTag::Misc, true);
  carrier.ai.carry_order = CarryOrder{takee.id, goto_job, goto_cell};
  if (std::ranges::find(ctx.carry_orders, carrier.id) == ctx.carry_orders.end()) {
    ctx.carry_orders.push_back(carrier.id);
  }
  return CarryRefusal::None;
}

std::string_view drop_refusal_name(DropRefusal refusal) {
  switch (refusal) {
    case DropRefusal::None: return "none";
    case DropRefusal::CasterUnable: return "caster_unable";
    case DropRefusal::MentalState: return "mental_state";
    case DropRefusal::NotCarryingPawn: return "not_carrying_pawn";
  }
  return "unknown";
}

DropRefusal drop_refusal(const World& world, const Pawn& carrier) {
  static_cast<void>(world);
  if (carrier.dead() || carrier.downed() || !carrier.spawned) return DropRefusal::CasterUnable;
  if (carrier.in_mental_state()) return DropRefusal::MentalState;
  // Pawn_CarryTracker.GetGizmos: CarriedThing is Pawn.
  if (carrier.carried == nullptr || as_pawn(*carrier.carried) == nullptr) return DropRefusal::NotCarryingPawn;
  return DropRefusal::None;
}

DropRefusal drop_carried_pawn(World& world, AiContext& ctx, Pawn& carrier) {
  static_cast<void>(ctx);
  const DropRefusal refusal = drop_refusal(world, carrier);
  if (refusal != DropRefusal::None) return refusal;
  // The command's action: TryDropCarriedThing(pawn.Position, Near).
  try_drop_carried_thing(world, carrier, carrier.position);
  return DropRefusal::None;
}

void carry_orders_tick(World& world, AiContext& ctx) {
  // A step can drop a pawn, which spawns it; nothing a spawn reaches orders a
  // carry, so the list changes only below and in carry_to_cell.
  std::size_t kept = 0;
  for (std::size_t i = 0; i < ctx.carry_orders.size(); ++i) {
    const ThingId id = ctx.carry_orders[i];
    Pawn* carrier = as_pawn(*world.find(id));
    if (carrier != nullptr && carry_order_step(world, ctx, *carrier)) ctx.carry_orders[kept++] = id;
  }
  ctx.carry_orders.resize(kept);
}

// ---- JobDriver_CarryDownedPawn ----------------------------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_CarryDownedPawn::make_new_toils() {
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
  // FailOnAggroMentalStateAndHostile(A): a target pawn in an aggressive mental
  // state without Scaria that is hostile to the carrier.
  add_end_condition([this] {
    const Thing* thing = job().target_a.thing;
    const Pawn* takee = thing != nullptr ? as_pawn(*thing) : nullptr;
    if (takee == nullptr || takee->mental_state_def() == nullptr || !takee->mental_state_def()->is_aggro() ||
        health::has_hediff(*takee, world_.pack().get<HediffDef>("Scaria")) || !hostile_to(world_, *takee, pawn_)) {
      return JobCondition::Ongoing;
    }
    return JobCondition::Incompletable;
  });
  std::vector<std::unique_ptr<Toil>> toils;
  // Toils_Goto.GotoThing(A, ClosestTouch) with FailOnDespawnedNullOrForbidden;
  // FailOnSomeonePhysicallyInteracting reads the physical reservations, left
  // out.
  auto go = toils::goto_thing(*this, TargetIndex::A, PathEndMode::ClosestTouch);
  go->add_end_condition(fail_on_forbidden(*this, TargetIndex::A));
  go->add_fail_condition([this] {
    // Takee.IsSelfShutdown: a mechanoid's state, which the sim has not.
    return !as_pawn(*job().target_a.thing)->downed();
  });
  toils.push_back(std::move(go));
  auto pickup = toils::start_carry_thing(*this, TargetIndex::A);
  pickup->pre_init_actions.push_back([this] {
    // CheckMakeTakeeGuest: Pawn_GuestTracker.SetGuestStatus(Faction.OfPlayer)
    // is outside the sim (carry_refusal refuses the order).
    const Pawn& takee = *as_pawn(*job().target_a.thing);
    if (would_become_guest(world_, takee, *job().def)) {
      throw std::logic_error("JobDriver_CarryDownedPawn would make " + describe(takee) +
                             " a guest of the player (Pawn_GuestTracker.SetGuestStatus), which the sim does not model");
    }
  });
  toils.push_back(std::move(pickup));
  return toils;
}

}  // namespace rwsim
