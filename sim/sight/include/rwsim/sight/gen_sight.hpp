#pragma once

// The GenSight overloads the world layer does not need. The cell-to-cell
// primitive remains in world/gen_sight.hpp for the avoid grid.

#include <functional>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/world/gen_sight.hpp"

namespace rwsim {

class Map;
struct Thing;

namespace gen_sight {

// GenSight.LineOfSight(start, end, map, startRect, endRect, validator,
// forLeaning): the end footprint is visible as soon as the line enters it;
// cells in the start footprint do not block the line.
bool line_of_sight(Cell start, Cell end, const Map& map, CellRect start_rect, CellRect end_rect,
                   const std::function<bool(Cell)>& validator = {}, bool for_leaning = false);

// GenSight.LineOfSightToEdges.
bool line_of_sight_to_edges(Cell start, Cell end, const Map& map, bool skip_first_cell = false,
                            const std::function<bool(Cell)>& validator = {});

// GenSight.PointsOnLineOfSight: includes both ends and keeps the same tie
// direction as the LOS primitive.
std::vector<Cell> points_on_line_of_sight(Cell start, Cell end);

// GenSight.LastPointOnLineOfSight: along PointsOnLineOfSight (the start
// skipped when asked), the end once reached, else the first cell the
// validator refuses; invalid when no cell is left after the skipped start.
Cell last_point_on_line_of_sight(Cell start, Cell end, const std::function<bool(Cell)>& validator,
                                 bool skip_first_cell = false);

// GenSight.LineOfSightToThing. The one-cell overload follows the game's
// direct LineOfSight call; larger things are visible through any occupied cell.
bool line_of_sight_to_thing(Cell start, const Thing& thing, const Map& map, bool skip_first_cell = false,
                            const std::function<bool(Cell)>& validator = {});

}  // namespace gen_sight
}  // namespace rwsim
