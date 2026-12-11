#pragma once

// Verse.AI.Pawn_PathFollower: starting and stopping paths, advancing one
// movement tick, collision handling and the door opening wait.

#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/world/pather_state.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct Pawn;

// Pawn_PathFollower.StartPath. Returns false when no path starts (the
// destination is destroyed or unreachable, or the pawn cannot move); status
// and the WorldListener callback carry the failure or arrival. A pawn
// standing on a cell it cannot occupy first moves off it
// (try_recover_from_unwalkable_position, which ends its job) and the path
// goes on from the new cell; a pawn with nowhere to go is destroyed and
// starts no path. Each path request carries the pawn's own traverse
// parameters and its current job's locomotion urgency prices each step, as
// the game reads them when it makes the request and the step.
bool start_path(World& world, Pawn& pawn, LocalTarget dest, PathEndMode end_mode);

// Pawn_PathFollower.StopDead: cancels current and queued path work, resets the
// movement counters, and releases this pawn's destination claim.
void stop_path(World& world, Pawn& pawn);

// One Pawn_PathFollower.PatherTick. Full-body busy stances and stun pause the
// active path without discarding it.
void pather_tick(World& world, Pawn& pawn);

PathFollowerStatus movement_status(const Pawn& pawn);

// Pawn_PathFollower.ResetToCurrentPosition, used after spawning or teleporting.
void reset_path_to_current_position(World& world, Pawn& pawn);

// PawnUtility.ShouldCollideWithPawns: a pawn that is neither downed nor dead,
// had close hostiles recently, is not psychologically invisible and whose
// kind collides with pawns.
bool should_collide_with_pawns(const World& world, const Pawn& pawn);

// PawnUtility.PawnBlockingPathAt and PawnBlockedBy: the first pawn in the
// cell that blocks for_pawn, or null. A blocker collides with pawns
// (should_collide_with_pawns), is not for_pawn, cannot share the cell by body
// size, and is hostile to for_pawn or, when for_pawn's job collides with
// pawns (act_as_if_had_collide_with_pawns_job, or Job.collideWithPawns, its
// def's or its driver's), is on such a job itself; a drafted pawn walks
// through animals outside the path finder. With
// collide_only_with_standing_pawns a pawn moving now, or moving and moved in
// the last 60 ticks, does not block. PawnBlockedBy's useId term belongs to
// PatherTick's unstuck rule, which is deferred (docs/ARCHITECTURE.md,
// Deferred (world)); its own invisibility test repeats
// should_collide_with_pawns for every pawn but a shambler, which the sim does
// not make. A job whose def is cleared (Job.Clear) raises the game's
// NullReferenceException (GameNullReference).
Pawn* pawn_blocking_path_at(const World& world, Cell cell, const Pawn& for_pawn,
                            bool act_as_if_had_collide_with_pawns_job = false,
                            bool collide_only_with_standing_pawns = false, bool for_path_finder = false,
                            bool use_id = false);
// PawnUtility.PawnBlockedBy for one other pawn.
bool pawn_blocked_by(const World& world, const Pawn& for_pawn, const Pawn& other, bool collide_only_with_standing_pawns,
                     bool collide_with_non_hostile, bool for_path_finder, bool use_id = false);
// The test of PawnUtility.PawnBlockingPathAt and PathGridDoorsBlockedJob of
// the pawn's current job: Job.collideWithPawns, its def's or its driver's; a
// cleared job (Job.Clear) raises the game's NullReferenceException.
bool job_collides_with_pawns(const Pawn& pawn);
// Pawn_PathFollower.BestPathHadPawnsInTheWayRecently: the last path the pawn
// claimed or checked had a pawn in the way within 15 ticks for a pawn the
// player controls, 100 for any other.
bool best_path_had_pawns_in_the_way_recently(const World& world, const Pawn& pawn);

// Pawn.Notify_Teleported (resetTweenedPos is drawing): the path follower's
// Notify_Teleported_Int (StopDead, then ResetToCurrentPosition), then, with
// end_current_job, the listener's pawn_teleported, which ends the current
// job (Pawn_JobTracker.EndCurrentJob(InterruptForced, startNewJob: the job
// did not start this tick)).
void notify_teleported(World& world, Pawn& pawn, bool end_current_job = true);

// Pawn_PathFollower.TryRecoverFromUnwalkablePosition, which GenSpawn.Spawn
// runs (error: false) for each pawn on the cells of a new impassable thing
// and StartPath for a pawn on a cell it cannot occupy: the pawn moves to the first cell of GenRadial.RadialPattern around it that
// it can occupy (walkable for it, and not a closed door it cannot open) and
// is teleported there (Notify_Teleported, ending its job); a pawn already on
// such a cell stays. With no such cell the pawn is destroyed (the game logs an
// error). Returns whether it found a cell.
bool try_recover_from_unwalkable_position(World& world, Pawn& pawn);

// Pawn.TicksPerMoveCardinal and TicksPerMoveDiagonal, also used by PathFinder.
float ticks_per_move(const World& world, const Pawn& pawn, bool diagonal);

}  // namespace rwsim
