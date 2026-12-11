#pragma once

// Combat Extended's reactions to suppression (CE 1.6.7.4.0) under its
// ruleset. Combat owns CompSuppressable (combat/ce_suppression.hpp); the jobs
// a suppressed pawn takes are ai's:
//   - SuppressionUtility.GetRunForCoverJob: the cell within 10 of a pawn
//     whose cover from the suppressor's cell rates best (GetCoverPositionFrom
//     and GetCellCoverRatingForPawn), a Sprint RunForCover job to it.
//   - The reaction CompSuppressable.AddSuppression starts once a pawn is
//     suppressed (WorldListener::suppression_reaction): run for cover, else
//     HunkerDown while it hunkers. CE 1.6.7.4.0's think tree patches insert
//     none of its suppression nodes, so this direct start is how a pawn of
//     the game's AI reacts. A pawn a controller drives (a think tree insert
//     with ThinkTreeInsert::drives_pawns: the env's policy and bots) is not
//     sent running for cover, its moves being its controller's, as CE sends
//     no drafted pawn when Settings.suppressionCausesRunning is off; it still
//     hunkers, the state's penalty (docs/ARCHITECTURE.md, Combat Extended
//     suppression (ai)).
//   - The mental break a long hunker may bring (suppression_mental_break).
// The four node classes (ThinkNode_ConditionalSuppressed,
// ThinkNode_ConditionalHunkering, JobGiver_ReactToSuppression,
// JobGiver_HunkerDown) are in the node registry and JobDriver_HunkerDown in
// the driver registry.

#include <optional>

#include "rwsim/ai/ai_state.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct MentalStateDef;

// SuppressionUtility.GetRunForCoverJob: none for a pawn without
// CompSuppressable or when GetCoverPositionFrom finds no better cell than its
// own (rated from the comp's suppressorLoc within maxCoverDist 10); else a
// RunForCover job to the cell, at Sprint, playerForced.
std::optional<Job> get_run_for_cover_job(World& world, AiContext& ctx, Pawn& pawn);

// CompSuppressable.AddSuppression's reaction (suppression_reaction): the
// run-for-cover job unless an insert drives the pawn
// (ThinkTrees::externally_driven), else HunkerDown at the pawn while it
// hunkers; a job of another def than the current one is started
// InterruptForced (resumeCurJobAfterwards while manning a turret) after
// PawnDestinationReservationManager.Reserve of its target A's cell. Returns
// whether it started one.
bool ai_on_suppression_reaction(World& world, AiContext& ctx, Pawn& pawn);
// CompSuppressable.CompTickInterval's mental break
// (suppression_mental_break): MentalStateHandler.TryStartMentalState with
// the defaults.
void ai_on_suppression_mental_break(World& world, AiContext& ctx, Pawn& pawn, const MentalStateDef& state);

}  // namespace rwsim
