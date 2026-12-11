#pragma once

// The lords a scenario gives its squads, made through ai's make_lord after
// the Simulation started (their duties start jobs, which move pawns):
//   - a raid (the edge team, or a side squad with assault_colony or
//     stage_then_attack) through RaidStrategyWorker.MakeLords: one raid seed
//     drawn for the raid, IncidentParmsUtility.SplitIntoGroups over the
//     arrival groups, one lord per group with the strategy's MakeLordJob;
//   - defend_point: LordJob_DefendPoint at the squad's point;
//   - exit_map_best: LordJob_ExitMapBest.
// Kidnapping and stealing are deferred in ai (their branches throw), so a
// raid's lords take canKidnap and canSteal false.

#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "rwsim/ai/lord.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/scenario/pawn_group.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {

class Rand;
class World;
struct AiContext;
struct Faction;
struct Pawn;

namespace scenario {

// RaidStrategyWorker.MakeLordJob for the strategy, with
// IncidentParms.canKidnap and canSteal false:
//   - ImmediateAttack: LordJob_AssaultColony(faction, canKidnap false,
//     canTimeoutOrFlee, sappers false, useAvoidGridSmart false, canSteal
//     false) for a faction hostile to the player. A raid with attackTargets
//     (LordJob_AssaultThings) does not exist in a scenario; a friendly
//     faction's LordJob_AssistColony, with
//     RCellFinder.TryFindRandomSpotJustOutsideColony, is deferred and throws
//     std::invalid_argument.
//   - StageThenAttack: LordJob_StageThenAttack(faction, stage cell, raidSeed)
//     with canKidnap and canSteal false and the job's other defaults
//     (canTimeoutFlee true). The scenario's stage cell stands in for
//     RCellFinder.FindSiegePositionFrom (deferred); it is required.
std::unique_ptr<LordJob> make_raid_lord_job(const World& world, RaidStrategy strategy, const Faction& faction,
                                            bool can_timeout_or_flee, std::optional<Cell> stage_cell, int raid_seed);

// RaidStrategyWorker.MakeLords: the raid seed (Rand.Int from rand,
// rng_purpose::kRaidSeed), then one lord per group of
// IncidentParmsUtility.SplitIntoGroups(pawns, pawn_groups) in that order
// (placement.hpp's split_into_groups: the last pawn first), each made by
// make_lord with make_raid_lord_job. pawn_groups is IncidentParms.pawnGroups
// as the arrival recorded it, empty for none. Returns the lords' ids in
// creation order.
std::vector<LordId> make_raid_lords(World& world, AiContext& ctx, RaidStrategy strategy, const Faction& faction,
                                    std::span<Pawn* const> pawns, const std::vector<int>& pawn_groups,
                                    bool can_timeout_or_flee, std::optional<Cell> stage_cell, Rand& rand);

// LordMaker.MakeNewLord with LordJob_DefendPoint(point) and its defaults
// (the toil's defend radius 28 unless the kind sets defendPointRadius, no
// wander radius, the flee toil).
LordId make_defend_point_lord(World& world, AiContext& ctx, const Faction& faction, Cell point,
                              std::span<Pawn* const> pawns);

// LordMaker.MakeNewLord with LordJob_ExitMapBest's defaults (Jog, no digging,
// no self-defence toil).
LordId make_exit_map_best_lord(World& world, AiContext& ctx, const Faction& faction, std::span<Pawn* const> pawns);

}  // namespace scenario
}  // namespace rwsim
