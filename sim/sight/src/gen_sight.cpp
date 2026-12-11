#include "rwsim/sight/gen_sight.hpp"

#include <cstdlib>

#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim::gen_sight {

bool line_of_sight(Cell start, Cell end, const Map& map, CellRect start_rect, CellRect end_rect,
                   const std::function<bool(Cell)>& validator, bool for_leaning) {
  (void)for_leaning;
  if (!start.in_bounds(map.size()) || !end.in_bounds(map.size())) return false;
  const bool step_x_on_tie = start.x != end.x ? start.x < end.x : start.z < end.z;
  const int dx = std::abs(end.x - start.x);
  const int dz = std::abs(end.z - start.z);
  const int step_x = end.x > start.x ? 1 : -1;
  const int step_z = end.z > start.z ? 1 : -1;
  const int doubled_dx = dx * 2;
  const int doubled_dz = dz * 2;
  int error = dx - dz;
  int cells_left = 1 + dx + dz;
  Cell cell = start;
  while (cells_left > 1) {
    if (end_rect.contains(cell)) return true;
    if (!start_rect.contains(cell)) {
      if (!gen_grid::can_be_seen_over_fast(cell, map)) return false;
      if (validator && !validator(cell)) return false;
    }
    if (error > 0 || (error == 0 && step_x_on_tie)) {
      cell.x += step_x;
      error -= doubled_dz;
    } else {
      cell.z += step_z;
      error += doubled_dx;
    }
    --cells_left;
  }
  return true;
}

bool line_of_sight_to_edges(Cell start, Cell end, const Map& map, bool skip_first_cell,
                            const std::function<bool(Cell)>& validator) {
  if (rwsim::gen_sight::line_of_sight(start, end, map, skip_first_cell, validator)) return true;
  const Cell doubled_start = start * 2;
  const int start_distance = doubled_start.distance_to_squared(end * 2);
  for (const Cell offset : gen_adj::kCardinalDirections) {
    if (doubled_start.distance_to_squared(end * 2 + offset) <= start_distance &&
        rwsim::gen_sight::line_of_sight(start, end, map, skip_first_cell, validator, offset.x, offset.z)) {
      return true;
    }
  }
  return false;
}

std::vector<Cell> points_on_line_of_sight(Cell start, Cell end) {
  std::vector<Cell> points;
  const int dx = std::abs(end.x - start.x);
  const int dz = std::abs(end.z - start.z);
  points.reserve(static_cast<std::size_t>(dx + dz + 1));
  const bool step_x_on_tie = start.x != end.x ? start.x < end.x : start.z < end.z;
  const int step_x = end.x > start.x ? 1 : -1;
  const int step_z = end.z > start.z ? 1 : -1;
  const int doubled_dx = dx * 2;
  const int doubled_dz = dz * 2;
  int error = dx - dz;
  int cells_left = 1 + dx + dz;
  Cell cell = start;
  while (cells_left > 0) {
    points.push_back(cell);
    if (error > 0 || (error == 0 && step_x_on_tie)) {
      cell.x += step_x;
      error -= doubled_dz;
    } else {
      cell.z += step_z;
      error += doubled_dx;
    }
    --cells_left;
  }
  return points;
}

Cell last_point_on_line_of_sight(Cell start, Cell end, const std::function<bool(Cell)>& validator,
                                 bool skip_first_cell) {
  for (const Cell cell : points_on_line_of_sight(start, end)) {
    if (skip_first_cell && cell == start) continue;
    if (cell == end) return end;
    if (!validator(cell)) return cell;
  }
  return Cell::invalid();
}

bool line_of_sight_to_thing(Cell start, const Thing& thing, const Map& map, bool skip_first_cell,
                            const std::function<bool(Cell)>& validator) {
  if (thing.def->size.x == 1 && thing.def->size.z == 1) {
    return rwsim::gen_sight::line_of_sight(start, thing.position, map);
  }
  const CellRect occupied = gen_adj::occupied_rect(thing);
  for (const Cell cell : occupied) {
    if (rwsim::gen_sight::line_of_sight(start, cell, map, skip_first_cell, validator)) return true;
  }
  return false;
}

}  // namespace rwsim::gen_sight
