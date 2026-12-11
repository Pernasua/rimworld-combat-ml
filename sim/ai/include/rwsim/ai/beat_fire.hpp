#pragma once

// Beating out the fire on a burning pawn, as a player orders it, for a
// controller: FloatMenuOptionProvider_PutOutFireOnPawn's order, the BeatFire
// job on the fire attached to the pawn (JobDriver_BeatFire, job_drivers.hpp:
// the walk to touch the fire, then Pawn_NativeVerbs.TryBeatFire each time the
// BeatFire verb's cooldown allows, Extinguish 32 a beat, 48 under Combat
// Extended). It has the shape of the other controller uses (ai/drugs.hpp,
// ai/packs.hpp): beat_fire_refusal is exactly the sequence of checks the
// player's path runs, and order_beat_fire orders the job behind it, so a mask
// built from the query never disagrees with the order.
//
// The game gives no order for a pawn's own fire: the option cannot target the
// selected pawn (FloatMenuOptionProvider.CanSelfTarget is false),
// WorkGiver_FightFires leaves a pawn's own fire out, ExtinguishFiresNearby
// needs a fire on the ground, and JobDriver_Wait's beating skips the fire on
// the pawn itself. A burning pawn puts itself out through the BurningResponse
// subtree of the Humanlike tree (JobGiver_JumpInWater, then
// JobGiver_ExtinguishSelf one think in ten, else JobGiver_RunRandom), which
// sits above the queued and drafted orders and above the env's insert, so it
// answers a burning pawn whoever controls it, and an order a burning pawn
// takes waits in its queue until the fire is out.

#include <cstdint>
#include <string_view>

namespace rwsim {

class World;
struct AiContext;
struct Pawn;

// Why the order is refused, in the order the player's path checks.
enum class BeatFireRefusal : std::uint8_t {
  None,
  // The pawn is dead, downed, not spawned, deathresting or a mechanoid
  // (FloatMenuMakerMap.ShouldGenerateFloatMenuForPawn, the provider's
  // MechanoidCanDo).
  CasterUnable,
  // Pawn.CanTakeOrder: a pawn in a mental state takes no order.
  MentalState,
  // The target is the pawn itself (FloatMenuOptionProvider.CanSelfTarget).
  SelfTarget,
  // The target is not a spawned, living pawn.
  InvalidTarget,
  // FireUtility.IsBurning: no fire burns on the target.
  NotBurning,
  // The target is neither of the pawn's faction nor hosted by it (or by the
  // pawn's own host).
  NotAlly,
  // The pawn cannot reach the target (CanReach, Touch, Deadly).
  NoPath,
};
std::string_view beat_fire_refusal_name(BeatFireRefusal refusal);

// The legality query: the provider's checks for the pawn beating out the
// fire on the target now, with no change to the world. The player-control
// rules of the float menu (Pawn.CanTakeOrder's colonist test; the provider
// offers the order drafted or not) are the human player's UI: a controller's
// pawn counts as the player's.
BeatFireRefusal beat_fire_refusal(const World& world, const Pawn& pawn, const Pawn& target);

// The controller's order: beat_fire_refusal, and when it is None, the BeatFire
// job on the fire attached to the target taken as an order
// (TryTakeOrderedJob, JobTag.Misc). Returns the refusal.
BeatFireRefusal order_beat_fire(World& world, AiContext& ctx, Pawn& pawn, Pawn& target);

}  // namespace rwsim
