#include "rwsim/world/thing_utility.hpp"

#include <stdexcept>

#include "rwsim/core/types.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/target.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

Cell interaction_cell_when_at(const ThingDef& def, Cell center, Rot4 rot, const Map& map) {
  if (def.has_interaction_cell) return center + def.interaction_cell_offset.rotated_by(rot);
  if (def.size.x != 1 || def.size.z != 1) {
    throw std::logic_error("ThingUtility.InteractionCellWhenAt around the rect of " + def.def_name +
                           " (GenAdjFast.AdjacentCells8Way) is not ported");
  }
  const auto touches = [&](Cell c) {
    return can_reach_immediate(c, LocalTarget(center), map, PathEndMode::Touch, nullptr);
  };
  for (const Cell offset : gen_adj::kAdjacentCells) {
    const Cell c = center + offset;
    if (gen_grid::standable(c, map) && gen_grid::get_door(c, map) == nullptr && touches(c)) return c;
  }
  for (const Cell offset : gen_adj::kAdjacentCells) {
    const Cell c = center + offset;
    if (gen_grid::standable(c, map) && touches(c)) return c;
  }
  for (const Cell offset : gen_adj::kAdjacentCells) {
    const Cell c = center + offset;
    if (gen_grid::walkable(c, map) && touches(c)) return c;
  }
  return center;
}

Cell interaction_cell(const Thing& thing) {
  if (thing.map == nullptr) throw std::logic_error(describe(thing) + " has no interaction cell off the map");
  return interaction_cell_when_at(*thing.def, thing.position, thing.rotation, *thing.map);
}

}  // namespace rwsim
