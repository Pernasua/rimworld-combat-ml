#pragma once

// The ai side of the utility packs and jumps: a controller's use of a worn
// pack (behind combat's pack_use_refusal, the legality query), and the jobs
// a jump sets aside at the take-off and gives back on the landing
// (PawnFlyer.MakeFlyer and RespawnPawn, combat/pawn_flyer.hpp). In flight a
// pawn's jobs keep running (it is held by a spawned flyer, not a world pawn):
// the HumanlikeConstant tree's Despawned subtree gives it the Carried job.

#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/combat_state.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;

// A controller's use of a pack verb (the pawn itself as the target of a
// self pop, a cell for an aimed pack): combat::pack_use_refusal, and when it
// is None the player's use: Verb.TryStartCastOn(the pawn) for a
// nonInterruptingSelfCast pop (Targeter.BeginTargeting), else the verb's
// OrderForceTarget (orders.hpp's order_force_target: JumpUtility.OrderJump's
// CastJump, UseVerbOnThingStatic, UseVerbOnThingStaticReserve) taken as an
// order. Returns the refusal; None means the pack went off or its job was
// taken (it starts at once, or waits for a busy stance or a stun). The
// pawn's training intent is left as it was.
combat::PackRefusal use_pack(World& world, AiContext& ctx, Pawn& pawn, VerbRef verb, LocalTarget target);

// The listener's pawn_flyer_take_off: a current CastJump job ends Succeeded,
// any other is suspended (InterruptForced); the queue is captured and cleared
// into AiState::flight_jobs.
void ai_on_pawn_flyer_take_off(World& world, AiContext& ctx, Pawn& pawn);
// The listener's pawn_flyer_landed: for a pawn with a draft controller (the
// player's humanlikes) Pawn_DraftController.Drafted and FireAtWill as at the
// take-off; then RestoreCapturedJobs with AiState::flight_jobs (which goes)
// and CheckForJobOverride(0, ignoreQueue: false).
void ai_on_pawn_flyer_landed(World& world, AiContext& ctx, Pawn& pawn, bool was_drafted, bool could_fire_at_will);

}  // namespace rwsim
