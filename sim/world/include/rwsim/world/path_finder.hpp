#pragma once

// Verse.PathFinder: deterministic cell path searches and the map-pre-tick
// schedule/resolve pass for pawn path requests.

#include <optional>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/world/pather_state.hpp"
#include "rwsim/world/target.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim {

class Map;
struct Building;
struct Pawn;

// PathFinder.FindPathNow. The result stores nodes from destination to start,
// matching Verse.AI.PawnPath.NodesReversed.
std::optional<PawnPath> find_path_now(const Map& map, Cell start, LocalTarget dest, PathEndMode end_mode,
                                      const TraverseParms& parms);

// PawnPathUtility.FirstBlockingBuilding: walking the path from its start, the
// first edifice the pawn cannot pass (a door it cannot open that gives no free
// passage, a fence a fence-blocked pawn meets, an impassable building),
// preceded by the first of a run of full pass-through-only edifices before it
// when there is one; null when nothing blocks.
Building* first_blocking_building(const Map& map, const PawnPath& path, const Pawn& pawn);

// Inclusive cell bounding box [min_x..max_x] x [min_z..max_z] written by a
// bounded path_cost_flood. Empty when min_x > max_x or min_z > max_z.
struct CellBox {
  int min_x = 0;
  int max_x = -1;
  int min_z = 0;
  int max_z = -1;

  bool empty() const { return min_x > max_x || min_z > max_z; }
  bool contains(Cell c) const { return c.x >= min_x && c.x <= max_x && c.z >= min_z && c.z <= max_z; }
};

// The path finder's step costs flooded from start without a heuristic: the
// moves and costs of FindPathNow (move ticks of a cardinal or diagonal step for
// the parameters' pawn, the entered cell's path cost with doors, fences and the
// avoid grid, 175 for a blocking pawn) in a Dijkstra search, so each reached
// cell holds the cheapest path cost from start. With no destination, a pawn
// far from the start blocks as in a search to the start's cell (within 32
// cells of it, PathGridDoorsBlockedJob.CanBlockEver). costs is resized to the
// map's cells and holds -1 where the flood did not reach within max_cost. The
// env reads it as travel ticks to its candidate cells (env/candidates.hpp).
void path_cost_flood(const Map& map, Cell start, const TraverseParms& parms, int max_cost, std::vector<int>& costs);

// Same Dijkstra flood, reusing costs across calls on the same map by clearing
// only the previously populated box and writing only the newly reached box.
// Returns the newly reached bounding box in box.
void path_cost_flood_boxed(const Map& map, Cell start, const TraverseParms& parms, int max_cost,
                           std::vector<int>& costs, CellBox& box);

// PathFinder.PathFinderTick. A request created on tick T is computed at the
// first map pre-tick after T and made ready at the following map pre-tick.
void path_finder_tick(Map& map);

}  // namespace rwsim
