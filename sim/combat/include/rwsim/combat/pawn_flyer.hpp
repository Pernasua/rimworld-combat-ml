#pragma once

// RimWorld.PawnFlyer with Verse.PawnFlyerWorker, and RimWorld.JumpUtility:
// a pawn's jump. The pawn takes off (its jobs set aside through the
// listener's pawn_flyer_take_off), despawns into a flyer spawned on the
// landing cell, flies for a time set by the distance and the flyer def's
// PawnFlyerProperties, and spawns again on the landing cell (the listener's
// pawn_flyer_landed restores its draft and jobs). In flight the pawn is off
// the map: nothing can target, shoot or hit it, explosions pass it by, and it
// ticks as the flyer's content (Thing.DoTick's holder pass) with the Carried
// job ai gives a pawn held by a flyer. The jump pack's Verb_Jump calls
// do_jump; an ability's jump (Biotech's Verb_CastAbilityJump) calls it with
// its own flyer def and no pack.

#include "rwsim/core/types.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct Thing;
struct Pawn;
struct ThingDef;

namespace combat {

// JumpUtility.ValidJumpTarget: an in-bounds cell, not impassable (fog is not
// modelled), walkable by the flying pawn (by any walker when the flying thing
// is not a pawn or is gone), and without a closed door.
bool valid_jump_target(const World& world, const Thing* flying, Cell cell);

// JumpUtility.CanHitTargetFrom: the target's cell within range of the pawn's
// own cell (the game measures from Pawn.Position, whatever the root) and in
// sight of root (GenSight.LineOfSight).
bool jump_can_hit_target_from(const World& world, const Pawn& pawn, Cell root, LocalTarget target, float range);

// JumpUtility.DoJump: with a reloadable pack (null for an ability's jump), a
// pack that cannot be used refuses; else a charge goes (UsedOnce) and the
// pawn takes off in a new flyer of flyer_def (ThingDefOf.PawnFlyer when null)
// for the target's cell (a pawn target's current cell), which spawns there.
// The dust puffs are drawing. True when the flyer spawned.
bool do_jump(World& world, Pawn& pawn, LocalTarget target, Thing* reloadable, const ThingDef* flyer_def = nullptr);

// PawnFlyer.MakeFlyer for a flyer of the def (which has PawnFlyerProperties):
// the start (the pawn's draw position), rotation, distance to the destination,
// the pawn's draft and fire at will, then the listener's pawn_flyer_take_off,
// the pawn's despawn (WillReplace) and the flyer taking it in. The carried
// thing of a verb with flyWithCarriedThing, a carried pawn too, stays carried
// (the game drops it, despawns it into the flyer and picks it up again on
// landing). Not spawned.
Thing& make_flyer(World& world, const ThingDef& flyer_def, Pawn& pawn, Cell dest_cell);

// PawnFlyer.SpawnSetup's flight time: SecondsToTicks of max(max(distance, 1)
// / flightSpeed, flightDurationMin). Combat's do_jump sets it once the flyer
// spawns.
int flight_ticks(const ThingDef& flyer_def, float flight_distance);

// PawnFlyer.FlyingPawn: the pawn in flight, null once it died in flight.
Pawn* flying_pawn(const Thing& flyer);
// The flyer a pawn is in (Pawn.ParentHolder is a PawnFlyer), null otherwise.
Thing* flyer_of(const Pawn& pawn);
// PawnFlyer.ShouldTickContents: the flight is not over.
bool should_tick_contents(const Thing& flyer);

// PawnFlyer.TickInterval (UpdateRateTicks 1: every tick): once the flight
// time has passed the pawn lands (RespawnPawn: it spawns on the landing cell
// with the flyer's rotation, the listener's pawn_flyer_landed, then the flyer
// def's stun, none for vanilla's) and the flyer is destroyed; otherwise, on
// the flyer's 15-tick hash interval, a landing cell that stopped being a valid
// jump target moves to the first valid cell within 3.9 (CheckDestination).
// The flight effecter is drawing.
void pawn_flyer_tick_interval(World& world, Thing& flyer, int delta);

// PawnFlyer.RecomputePosition, which the game runs when it draws the flyer:
// the flight fraction ticksFlying / ticksFlightTime, the worker's adjusted
// progress and height (GenMath.InverseParabola), the ground position between
// the start and the landing cell's centre, and the drawn position lifted by
// the height (Altitudes.AltIncVect) and pushed north by heightFactor * height.
struct PawnFlyerPose {
  float fraction = 0.0f;
  float progress = 0.0f;
  float height = 0.0f;
  Vector3 ground;
  Vector3 drawn;
};
PawnFlyerPose pawn_flyer_pose(const World& world, const Thing& flyer);

}  // namespace combat
}  // namespace rwsim
