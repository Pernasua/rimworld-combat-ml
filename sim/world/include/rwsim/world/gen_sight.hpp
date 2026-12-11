#pragma once

// Verse.GenSight.LineOfSight between two cells, the primitive the avoid grid
// needs; the sight area builds the rest of GenSight on it.

#include <functional>

#include "rwsim/core/types.hpp"

namespace rwsim {

class Map;

namespace gen_sight {

// GenSight.LineOfSight(start, end, map, skipFirstCell, validator, halfXOffset,
// halfZOffset): false when either end is outside the map. The line walks one
// cell at a time from start, stepping in x or z by an integer error term (x
// first on a tie when start is left of end, or below it on a vertical line;
// the half offsets bias the error), and every cell before end must pass
// GenGrid.CanBeSeenOverFast and the validator. The end cell is never checked,
// and with skip_first_cell neither is start.
bool line_of_sight(Cell start, Cell end, const Map& map, bool skip_first_cell = false,
                   const std::function<bool(Cell)>& validator = {}, int half_x_offset = 0, int half_z_offset = 0);

}  // namespace gen_sight
}  // namespace rwsim
