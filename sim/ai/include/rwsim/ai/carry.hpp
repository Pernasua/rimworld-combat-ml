#pragma once

// Carrying a downed pawn, as a drafted player does it, for a controller. The
// game's pieces are three player inputs:
// - FloatMenuOptionProvider_CarryPawn's Carry order: the CarryDownedPawnDrafted
//   job (JobDriver_CarryDownedPawn, job_drivers.hpp), a walk to the pawn
//   (ClosestTouch: onto its cell when the cell is walkable and cheap), then
//   Toils_Haul.StartCarryThing, which despawns it into the carrier's hands. The job def keeps the carried pawn after the job
//   (carryThingAfterJob), and so do Wait, Wait_Combat, Wait_MaintainPosture
//   and Goto, whose defs neither drop it before they start nor after.
// - The drafted move (FloatMenuOptionProvider_DraftedMove's Go here), which
//   walks the carrier with the pawn in its hands at 0.6 of its speed
//   (Pawn.TicksPerMove).
// - Pawn_CarryTracker's Drop command, shown for a drafted pawn carrying a
//   pawn: Pawn_CarryTracker.TryDropCarriedThing at the carrier's cell, Near
//   (GenPlace: a downed pawn lands on the first cell around it with no other
//   pawn).
// carry_to_cell puts them together as a player who orders the carry,
// shift-queues the move to a cell behind it and presses Drop in the frame
// after the move arrives: carry_orders_tick, which the Simulation runs after
// each tick, presses it. Each entry point has a legality query that changes
// nothing, exactly the checks the player's path runs, in its order, as the
// other controller uses do (ai/drugs.hpp, ai/packs.hpp).
//
// The float menu's player-control rules (Pawn.CanTakeOrder's colonist test,
// the provider's and the Drop command's drafted test) are the human player's
// UI: a controller's pawn counts as the player's drafted pawn.

#include <cstdint>
#include <string_view>

#include "rwsim/core/types.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;

// Why a carry is refused, in the order the player's path checks.
enum class CarryRefusal : std::uint8_t {
  None,
  // The carrier is dead, downed, not spawned, deathresting or a mechanoid
  // (FloatMenuMakerMap.ShouldGenerateFloatMenuForPawn, the provider's
  // MechanoidCanDo).
  CasterUnable,
  // Pawn.CanTakeOrder: a pawn in a mental state takes no order.
  MentalState,
  // The provider's RequiresManipulation (and the option's own
  // CapableOf(Manipulation) test): the carrier is not capable of
  // Manipulation.
  IncapableOfManipulation,
  // The takee is the carrier itself (FloatMenuOptionProvider.CanSelfTarget).
  SelfTarget,
  // The takee is not a spawned, living pawn.
  InvalidTarget,
  // The takee is not downed (Pawn.IsSelfShutdown, a mechanoid's state, does
  // not arise in the sim).
  NotDowned,
  // The carrier cannot reach the takee (CanReach, ClosestTouch, Deadly).
  NoPath,
  // Pawn_CarryTracker.AvailableStackSpace for the takee's def is 0 (the
  // carrier's CarryingCapacity over the def's VolumePerUnit rounds to 0):
  // the pickup would throw in Toils_Haul.StartCarryThing, which the float
  // menu does not foresee, so the query refuses it.
  NoCarryCapacity,
  // JobDriver_CarryDownedPawn.CheckMakeTakeeGuest would make the takee the
  // player's guest (a takee neither of the player's faction nor hostile to
  // it nor hosted by it): Pawn_GuestTracker.SetGuestStatus is outside the
  // sim, so the query refuses it and the pickup would throw.
  TakeeWouldBecomeGuest,
  // carry_to_cell's move (FloatMenuOptionProvider_DraftedMove): no
  // standable cell within 2.9 of the clicked cell (CellFinder.StandableCellNear),
  // the cell is the carrier's own (no option, and no move to queue), or the
  // carrier cannot reach it (PawnCanGoto).
  DestinationNotStandable,
  DestinationIsHere,
  DestinationUnreachable,
};
std::string_view carry_refusal_name(CarryRefusal refusal);

// The Carry order's legality query (FloatMenuOptionProvider_CarryPawn) for the
// carrier picking up the takee now; changes nothing.
CarryRefusal carry_refusal(const World& world, const Pawn& carrier, const Pawn& takee);
// The Carry order: carry_refusal, and when it is None the CarryDownedPawnDrafted
// job on the takee with count 1 taken as an order (TryTakeOrderedJob,
// JobTag.Misc). Returns the refusal.
CarryRefusal order_carry(World& world, AiContext& ctx, Pawn& carrier, Pawn& takee);

// The carry to a cell: carry_refusal, then the drafted move's checks for the
// clicked cell (as the float menu runs them while the carry job runs, from
// the carrier's cell); changes nothing.
CarryRefusal carry_to_cell_refusal(const World& world, const Pawn& carrier, const Pawn& takee, Cell destination);
// The carry to a cell: carry_to_cell_refusal, and when it is None the Carry
// order, then the drafted move to RCellFinder.BestOrderedGotoDestNear of the
// standable cell, shift-queued behind it (PawnGotoAction's Goto through
// TryTakeOrderedJob with queueing), and the Drop the carry waits for
// (AiState::carry_order). Returns the refusal. The carrier picks the takee
// up, the one-tick Wait_MaintainPosture of a job ending where the pawn stands
// passes, the queued move starts, and once it has ended with the carrier on
// its cell carrying the takee, carry_orders_tick drops it there.
CarryRefusal carry_to_cell(World& world, AiContext& ctx, Pawn& carrier, Pawn& takee, Cell destination);

// Why a Drop is refused.
enum class DropRefusal : std::uint8_t {
  None,
  // The carrier is dead, downed or not spawned.
  CasterUnable,
  // Pawn.CanTakeOrder: a pawn in a mental state takes no order (and a
  // mental state undrafts, which hides the command).
  MentalState,
  // Pawn_CarryTracker.GetGizmos: the command is shown only for a carried pawn.
  NotCarryingPawn,
};
std::string_view drop_refusal_name(DropRefusal refusal);

// The Drop command's legality query; changes nothing.
DropRefusal drop_refusal(const World& world, const Pawn& carrier);
// The Drop command: drop_refusal, and when it is None
// Pawn_CarryTracker.TryDropCarriedThing(carrier's cell, Near). A drop no spot
// within 12.9 cells takes leaves the pawn carried, as in the game. Returns
// the refusal.
DropRefusal drop_carried_pawn(World& world, AiContext& ctx, Pawn& carrier);

// The controllers' pending Drops (AiContext::carry_orders), run by the
// Simulation after each tick, where a player's click on the Drop command
// lands (the frame after the tick). A carry whose carrier died or left the
// map ends; one whose queued move is still queued or running waits; then the
// carrier drops the takee if it stands on the move's cell carrying it and the
// Drop command is legal (drop_refusal), and the carry ends either way.
void carry_orders_tick(World& world, AiContext& ctx);

}  // namespace rwsim
