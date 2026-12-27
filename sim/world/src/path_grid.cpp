#include "rwsim/world/path_grid.hpp"

#include <algorithm>
#include <stdexcept>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

namespace {

// PathGrid.CalculatedCostAt's additions: entering a door from another door when
// neither gives free passage, and a fire in the cell or next to it.
constexpr int kDoorToDoorCost = 45;
constexpr int kFireInCellCost = 1000;
constexpr int kFireAdjacentCost = 150;

// PathGrid.IsPathCostIgnoreRepeater.
bool is_path_cost_ignore_repeater(const ThingDef& def) { return def.path_cost >= 25 && def.path_cost_ignore_repeat; }

// The thing as a Building_Door (C# `is Building_Door`), null otherwise.
const Building* as_door(const Thing* thing) {
  const Building* building = thing == nullptr ? nullptr : as_building(*thing);
  return building != nullptr && building->door.has_value() ? building : nullptr;
}

}  // namespace

PathGrid::PathGrid(const Map& map, const PathGridDef& def)
    : map_(&map), def_(&def), grid_(static_cast<std::size_t>(map.cell_indices().num_grid_cells()), 0) {}

bool PathGrid::walkable(Cell c) const { return c.in_bounds(map_->size()) && walkable_fast(c); }

bool PathGrid::walkable_fast(int x, int z) const { return walkable_fast(map_->cell_indices().cell_to_index(x, z)); }

int PathGrid::cost(Cell c) const { return grid_.at(static_cast<std::size_t>(map_->cell_indices().cell_to_index(c))); }

int PathGrid::calculated_cost_at(Cell c, bool perceived_static, Cell prev_cell,
                                 std::optional<int> base_cost_override) const {
  const TerrainDef& terrain = *map_->terrain_grid().terrain_at(c);
  if (terrain.passability == Traversability::Impassable &&
      !(def_->flying && terrain.force_passable_by_flying_pawns)) return kImpassableCost;
  int cost = base_cost_override.value_or(def_->flying ? 0 : terrain.path_cost);
  bool door_to_door = false;
  for (const Thing* thing : map_->thing_grid().things_list_at(c)) {
    const ThingDef& def = *thing->def;
    if (def.passability == Traversability::Impassable &&
        !(def_->flying && def.force_passable_by_flying_pawns)) return kImpassableCost;
    if (!def_->fence_passable && def.building.has_value() && def.building->is_fence) return kImpassableCost;
    if (!is_path_cost_ignore_repeater(def) || !prev_cell.is_valid() || !contains_path_cost_ignore_repeater(prev_cell)) {
      cost = std::max(cost, def.path_cost);
    }
    const Building* door = as_door(thing);
    if (door != nullptr && prev_cell.is_valid()) {
      const Building* prev_door = as_door(map_->edifice_grid()[prev_cell]);
      if (prev_door != nullptr && !free_passage(map_->world(), *door) && !free_passage(map_->world(), *prev_door)) {
        door_to_door = true;
      }
    }
  }
  // WeatherBuildupUtility.MovementTicksAddOn of the snow and the sand category,
  // both None without those grids.
  cost = std::max(cost, 0);
  if (door_to_door) cost += kDoorToDoorCost;
  if (perceived_static) {
    for (const Cell offset : gen_adj::kAdjacentCellsAndInside) {
      const Cell around = c + offset;
      if (!around.in_bounds(map_->size())) continue;
      // The first Fire in the cell's list decides: a fire attached to a pawn
      // (AttachableThing.parent) adds nothing, even over a static one.
      const std::vector<Thing*>& things = map_->thing_grid().things_list_at_fast(around);
      const auto fire = std::ranges::find_if(things, [](const Thing* t) { return t->kind == ThingKind::Fire; });
      if (fire != things.end() && as_fire(**fire)->fire.parent == nullptr) {
        cost += offset == Cell(0, 0) ? kFireInCellCost : kFireAdjacentCost;
      }
    }
  }
  return cost;
}

void PathGrid::recalculate_perceived_path_cost_at(Cell c, bool& have_notified) {
  if (!c.in_bounds(map_->size())) return;
  int& cost = grid_[static_cast<std::size_t>(map_->cell_indices().cell_to_index(c))];
  const bool was_walkable = cost < kImpassableCost;
  cost = calculated_cost_at(c, true, Cell::invalid());
  if (!have_notified && was_walkable != (cost < kImpassableCost)) {
    // PathGrid.NotifyCellDirtied.
    map_->reachability().clear_cache();
    map_->region_dirtyer().notify_walkability_changed(c, cost < kImpassableCost);
    have_notified = true;
  }
}

void PathGrid::recalculate_all_perceived_path_costs() {
  const IntVec2 size = map_->size();
  for (int z = 0; z < size.z; ++z) {
    for (int x = 0; x < size.x; ++x) {
      bool have_notified = false;
      recalculate_perceived_path_cost_at(Cell(x, z), have_notified);
    }
  }
}

bool PathGrid::contains_path_cost_ignore_repeater(Cell c) const {
  return std::ranges::any_of(map_->thing_grid().things_list_at(c),
                             [](const Thing* t) { return is_path_cost_ignore_repeater(*t->def); });
}

}  // namespace rwsim
