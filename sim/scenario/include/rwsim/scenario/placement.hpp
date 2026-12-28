#pragma once

// Where a scenario's pawns start: side placement for the teams on the west,
// east and defender sides, and the game's edge walk-in for the raid
// (PawnsArrivalModeWorker_EdgeWalkIn and PawnsArrivalModeWorker_EdgeWalkInGroups
// with PawnsArrivalModeWorkerUtility and IncidentParmsUtility). The functions
// choose cells and rotations without spawning: a pawn's def is Standable, so
// a spawned pawn changes no cell any later choice tests, and build_scenario
// spawns the pawns afterwards in the order given here.

#include <functional>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/scenario/arena.hpp"
#include "rwsim/scenario/scenario_spec.hpp"

namespace rwsim {

class Map;
class Rand;
class World;

namespace scenario {

struct PawnStart {
  Cell cell;
  Rot4 rotation;
  friend bool operator==(const PawnStart&, const PawnStart&) = default;
};

// The starts of one team, per squad and per pawn in the spec's order; empty
// for the raid team.
struct TeamPlacement {
  std::vector<std::vector<PawnStart>> squads;
};

// The pawn count of each squad of each team in spec order: the listed pawns,
// or the size of the group generated from a squad's points.
using SquadSizes = std::vector<std::vector<int>>;

// Reserve each explicit start_cell before splitting the zones. Saved starts
// consume no draws and turn off implicit mirroring for this encounter.
// Side placement, teams in spec order. A team's zone is the layout's west,
// east or defender zone; teams on the same side share it, and a cell holds
// one pawn. The squads split the zone into slots: for the west and east zones
// bands along the edge (squad s of S takes the rows from s * height / S up
// to (s + 1) * height / S), for the defender zone runs of its cells in
// row-major order. Each remaining pawn takes a free cell of its squad's slot,
// one Range(0, free cells) draw, and faces the map centre (Map.Center through
// Rot4.FromAngleFlat). On a mirrored map an east team whose squad sizes equal
// those of an earlier west team not yet mirrored takes the reflected cells
// and facings of that team, with no draws, when those cells are all free.
// Draws from rand (rng_purpose::kSidePlacement). Throws std::invalid_argument
// for a blocked, duplicate or off-map start or when a slot runs out of cells.
std::vector<TeamPlacement> place_teams(const World& world, const ScenarioSpec& spec, const ArenaLayout& layout,
                                       const SquadSizes& sizes, Rand& rand);

struct RaidArrivalGroup {
  Cell center;
  // Indices into the raid's pawn list: the raid team's squads in order, each
  // squad's pawns in order.
  std::vector<int> pawns;
};

struct RaidArrival {
  // IncidentParms.spawnRotation.
  Rot4 spawn_rotation;
  // EdgeWalkIn: one group at IncidentParms.spawnCenter with every pawn.
  // EdgeWalkInGroups: SplitIntoRandomGroupsNearMapEdge's list.
  std::vector<RaidArrivalGroup> groups;
  // IncidentParms.pawnGroups as SetPawnGroupsInfo fills it: each pawn's group
  // index; empty when the arrival records none (EdgeWalkIn).
  std::vector<int> pawn_groups;
  // Each pawn's spawn cell. Arrive spawns group by group, each group's pawns
  // in its order, all with spawn_rotation.
  std::vector<Cell> cells;
};

// Accepts the entry cells a raid may use.
using EntryValidator = std::function<bool(Cell)>;

// The raid's arrival (the spec's groups: one is EdgeWalkIn, random is
// EdgeWalkInGroups), drawing from rand (rng_purpose::kRaidArrival) in the
// game's order:
//   - EdgeWalkIn.TryResolveRaidSpawnCenter: the centre from
//     RCellFinder.TryFindRandomPawnEntryCell with EdgeRoadChance_Hostile, the
//     rotation Rot4.FromAngleFlat of the angle from the centre to Map.Center;
//     Arrive: CellFinder.RandomClosewalkCellNear(centre, map, 8) per pawn.
//   - EdgeWalkInGroups.TryResolveRaidSpawnCenter: Rot4.Random; Arrive:
//     SplitIntoRandomGroupsNearMapEdge, SetPawnGroupsInfo, then
//     RandomClosewalkCellNear(group centre, map, 8) per pawn, group by group.
// The entry cells are limited to the spec's edges, else the layout's attacker
// edges, through TryFindRandomPawnEntryCell's extra validator (all four edges
// accept every cell, as the game does). Entry cells must reach the colony
// (Reachability.CanReachColony), so the defenders spawn first. The game's
// drop pod fallback (DropCellFinder.FindRaidDropCenterDistant) is deferred:
// throws std::invalid_argument when no entry cell exists.
RaidArrival arrive_raid(const World& world, const RaidSpec& raid, const ArenaLayout& layout, int pawn_count,
                        Rand& rand);

// PawnsArrivalModeWorkerUtility.SplitIntoRandomGroupsNearMapEdge with
// arriveInPods false: no groups for no pawns; one group for one pawn, else
// Rand.RangeInclusive(2, clamp(count / 2, 2, 3)) groups (no draw when the
// bound is 2); the first pawns seed the groups in order, each group's centre
// from FindNewMapEdgeGroupCenter (four entry cells, the one farthest, by
// squared distance, from the nearest existing centre; the first group takes
// its first cell); every other pawn joins a random group (List.RandomElement,
// Rand.Range(0, groups)).
std::vector<RaidArrivalGroup> split_into_random_groups_near_map_edge(const Map& map, int pawn_count,
                                                                     const EntryValidator& validator, Rand& rand);

// IncidentParmsUtility.SplitIntoGroups: groups taken from the end of the
// pawn list: the last pawn left starts a group and every earlier pawn of its
// recorded group joins it, scanning backwards; a pawn without a recorded
// group (pawn_groups empty) is in group -1, so without records every pawn
// forms one group, last pawn first. RaidStrategyWorker.MakeLords makes one
// Lord per group in this order, with the group's first pawn as pawns[0].
std::vector<std::vector<int>> split_into_groups(int pawn_count, const std::vector<int>& pawn_groups);

}  // namespace scenario
}  // namespace rwsim
