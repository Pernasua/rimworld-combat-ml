#pragma once

// Verse.AI.PathGrid: the perceived cost of stepping into each cell for one
// pathing context (pathing.hpp builds one grid per PathGridDef), at least
// ImpassableCost where the context cannot walk.

#include <cstddef>
#include <optional>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

class Map;

class PathGrid {
 public:
  // PathGrid.ImpassableCost.
  static constexpr int kImpassableCost = 10000;

  // Every cost starts at 0 until a recalculation (Map::finalize_init runs
  // Pathing.RecalculateAllPerceivedPathCosts). A def for flying pawns throws
  // std::logic_error: the Flying context and the flying terms of
  // CalculatedCostAt are deferred.
  PathGrid(const Map& map, const PathGridDef& def);

  const Map& map() const { return *map_; }
  const PathGridDef& def() const { return *def_; }

  // PathGrid.Walkable: false outside the map.
  bool walkable(Cell c) const;
  // PathGrid.WalkableFast: no map check, like the game (a cell or index outside
  // the grid's array throws std::out_of_range).
  bool walkable_fast(Cell c) const { return cost(c) < kImpassableCost; }
  bool walkable_fast(int x, int z) const;
  bool walkable_fast(int index) const { return grid_.at(static_cast<std::size_t>(index)) < kImpassableCost; }
  // PathGrid.Cost: the stored perceived path cost of the cell.
  int cost(Cell c) const;
  const int* data() const noexcept { return grid_.data(); }

  // PathGrid.CalculatedCostAt: the cost of stepping into c from prev_cell
  // (Cell::invalid() for none). ImpassableCost for impassable terrain, an
  // impassable thing, or a fence when the def is not fence-passable. Otherwise
  // the base cost (base_cost_override, else the terrain's pathCost), raised to
  // the pathCost of each thing in the cell; a path-cost ignore-repeater (a
  // pathCost of at least 25 with pathCostIgnoreRepeat) does not raise it when
  // prev_cell holds one too, so walking along a line of sandbags pays their
  // pathCost only on entering the first. The snow and sand terms read grids the
  // sim does not have: both categories are None, whose MovementTicksAddOn is 0.
  // A door entered from a door edifice adds 45 when neither gives free passage.
  // With perceived_static, a fire in the cell adds 1000 and a fire in each
  // adjacent cell 150 (the first fire in a cell's list decides, and adds
  // nothing when it is attached to a pawn: AttachableThing.parent).
  int calculated_cost_at(Cell c, bool perceived_static, Cell prev_cell,
                         std::optional<int> base_cost_override = std::nullopt) const;

  // PathGrid.RecalculatePerceivedPathCostAt with the flag Pathing shares across
  // its contexts: nothing outside the map. While have_notified is false the
  // cell is recalculated with a walkability check (PathGrid.RecalcuateCellDirect),
  // and a change of walkability calls NotifyCellDirtied
  // (Reachability.ClearCache, RegionDirtyer.Notify_WalkabilityChanged with the
  // new walkability) and sets the flag; once it is set the cell is
  // recalculated without the check.
  void recalculate_perceived_path_cost_at(Cell c, bool& have_notified);
  // PathGrid.RecalculateAllPerceivedPathCosts: every cell in Map.AllCells
  // order (z outer, x inner), each with a flag of its own.
  void recalculate_all_perceived_path_costs();

 private:
  // PathGrid.ContainsPathCostIgnoreRepeater.
  bool contains_path_cost_ignore_repeater(Cell c) const;

  const Map* map_;
  const PathGridDef* def_;
  std::vector<int> grid_;
};

}  // namespace rwsim
