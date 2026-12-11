#pragma once

// Verse.AI.Pathing and Verse.AI.PathingContext: a map's path grids, one for
// each PathGridDef, and the grid a pawn or a set of traverse parameters uses.

#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/path_grid.hpp"

namespace rwsim {

class Map;
struct Pawn;
struct Thing;
struct TraverseParms;

// Verse.AI.PathingContext: the path grid of one kind of traverser on a map
// (path_grid.map() is the context's map).
struct PathingContext {
  PathGrid path_grid;
};

class Pathing {
 public:
  // Pathing's constructor: a context for each PathGridDef in database order.
  // The Flying def's context is deferred with Pawn_FlightTracker and is not
  // built. A workerType other than PathGrid (the assembly has no subclass) and
  // a pack without the Normal or the FenceBlocked def throw std::logic_error.
  explicit Pathing(const Map& map);
  Pathing(const Pathing&) = delete;
  Pathing& operator=(const Pathing&) = delete;

  // Pathing.Normal and Pathing.FenceBlocked.
  const PathingContext& normal() const { return *normal_; }
  const PathingContext& fence_blocked() const { return *fence_blocked_; }
  // Pathing.Get: the Flying def throws std::logic_error (deferred), a def
  // without a context std::out_of_range (the dictionary's KeyNotFoundException).
  const PathingContext& get(const PathGridDef& def) const;
  // Pathing.For(TraverseParms): FenceBlocked for fence-blocked parameters that
  // cannot bash fences, Normal otherwise.
  const PathingContext& for_traverse_parms(const TraverseParms& parms) const;
  // Pathing.For(Pawn) through Pawn.GetPathContext: Normal for no pawn;
  // FenceBlocked for a pawn that should avoid fences unless its current job can
  // bash them; Normal otherwise. The game first gives a flying pawn the Flying
  // context, and the sim does not track flight (Pawn_FlightTracker is
  // deferred), so a pawn that can ever fly (Pawn_FlightTracker.CanEverFly: a
  // MaxFlightTime above 0; the sim has no mutants or vacuum maps) throws
  // std::logic_error, as does a world without a StatSource or the stat.
  const PathingContext& for_pawn(const Pawn* pawn) const;

  // Pathing.RecalculateAllPerceivedPathCosts: each context in order.
  void recalculate_all_perceived_path_costs();
  // Pathing.RecalculatePerceivedPathCostUnderThing: nothing for a thing without
  // a path cost that is not impassable (Thing.SpawnSetup and Thing.DeSpawn test
  // the same before calling, so spawn and despawn call this for every thing);
  // otherwise each cell of its occupied rect, z outer and x inner.
  // PathFinderMapData.Notify_CellDelta is deferred with the path finder's map
  // data.
  void recalculate_perceived_path_cost_under_thing(const Thing& thing);
  // Pathing.RecalculatePerceivedPathCostAt: each context in order with one
  // shared notification flag (PathGrid::recalculate_perceived_path_cost_at).
  // MapEvents.Notify_PathCostRecalculated reaches only PathFinderMapData,
  // which is deferred.
  void recalculate_perceived_path_cost_at(Cell c);

 private:
  const Map* map_;
  std::vector<PathingContext> contexts_;
  const PathingContext* normal_ = nullptr;
  const PathingContext* fence_blocked_ = nullptr;
};

}  // namespace rwsim
