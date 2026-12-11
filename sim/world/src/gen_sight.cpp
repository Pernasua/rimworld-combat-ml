#include "rwsim/world/gen_sight.hpp"

#include <cstdlib>

#include "rwsim/world/edifice_grid.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim::gen_sight {

bool line_of_sight(Cell start, Cell end, const Map& map, bool skip_first_cell,
                   const std::function<bool(Cell)>& validator, int half_x_offset, int half_z_offset) {
  const IntVec2 size = map.size();
  if (!start.in_bounds(size) || !end.in_bounds(size)) return false;
  const bool step_x_on_tie = start.x != end.x ? start.x < end.x : start.z < end.z;
  const int step_x = end.x > start.x ? 1 : -1;
  const int step_z = end.z > start.z ? 1 : -1;
  const int scaled_dx = std::abs(end.x - start.x) * 4 + half_x_offset * 2;
  const int scaled_dz = std::abs(end.z - start.z) * 4 + half_z_offset * 2;
  int cells_left = 1 + std::abs(end.x - start.x) + std::abs(end.z - start.z);
  int error = scaled_dx / 2 - scaled_dz / 2;
  const int stride_z = step_z * size.x;
  Building* const* edifices = map.edifice_grid().data();
  int idx = start.z * size.x + start.x;

  if (!validator) {
    if (skip_first_cell && cells_left > 1) {
      if (error > 0 || (error == 0 && step_x_on_tie)) {
        idx += step_x;
        error -= scaled_dz;
      } else {
        idx += stride_z;
        error += scaled_dx;
      }
      --cells_left;
    }
    while (cells_left > 1) {
      // GenGrid.CanBeSeenOverFast: no edifice, or one that can be seen over.
      if (const Building* edifice = edifices[idx]; edifice != nullptr && !gen_grid::can_be_seen_over(*edifice)) {
        return false;
      }
      if (error > 0 || (error == 0 && step_x_on_tie)) {
        idx += step_x;
        error -= scaled_dz;
      } else {
        idx += stride_z;
        error += scaled_dx;
      }
      --cells_left;
    }
    return true;
  }

  Cell c = start;
  while (cells_left > 1) {
    if (!skip_first_cell || c != start) {
      if (const Building* edifice = edifices[idx]; edifice != nullptr && !gen_grid::can_be_seen_over(*edifice)) {
        return false;
      }
      if (!validator(c)) return false;
    }
    if (error > 0 || (error == 0 && step_x_on_tie)) {
      c.x += step_x;
      idx += step_x;
      error -= scaled_dz;
    } else {
      c.z += step_z;
      idx += stride_z;
      error += scaled_dx;
    }
    --cells_left;
  }
  return true;
}

}  // namespace rwsim::gen_sight
