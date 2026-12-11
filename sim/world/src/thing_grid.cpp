#include "rwsim/world/thing_grid.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

ThingGrid::ThingGrid(CellIndices indices)
    : indices_(indices), grid_(static_cast<std::size_t>(indices.num_grid_cells())) {}

void ThingGrid::register_thing(Thing& thing) {
  if (thing.def->size == IntVec2(1, 1)) {
    register_in_cell(thing, thing.position);
    return;
  }
  for (const Cell c : gen_adj::occupied_rect(thing)) register_in_cell(thing, c);
}

void ThingGrid::deregister(Thing& thing, bool do_even_if_despawned) {
  if (!thing.spawned && !do_even_if_despawned) return;
  if (thing.def->size == IntVec2(1, 1)) {
    deregister_in_cell(thing, thing.position);
    return;
  }
  for (const Cell c : gen_adj::occupied_rect(thing)) deregister_in_cell(thing, c);
}

void ThingGrid::register_in_cell(Thing& thing, Cell c) {
  if (!c.in_bounds(indices_.map_size())) {
    throw std::out_of_range(describe(thing) + " registered out of bounds at " + to_string(c));
  }
  grid_[static_cast<std::size_t>(indices_.cell_to_index(c))].push_back(&thing);
}

void ThingGrid::deregister_in_cell(Thing& thing, Cell c) {
  if (!c.in_bounds(indices_.map_size())) {
    throw std::out_of_range(describe(thing) + " deregistered out of bounds at " + to_string(c));
  }
  std::vector<Thing*>& list = grid_[static_cast<std::size_t>(indices_.cell_to_index(c))];
  const auto it = std::ranges::find(list, &thing);
  if (it != list.end()) list.erase(it);
}

const std::vector<Thing*>& ThingGrid::things_at(Cell c) const {
  if (!c.in_bounds(indices_.map_size())) return empty_;
  return grid_[static_cast<std::size_t>(indices_.cell_to_index(c))];
}

const std::vector<Thing*>& ThingGrid::things_list_at(Cell c) const {
  if (!c.in_bounds(indices_.map_size())) {
    throw std::out_of_range("ThingsListAt out of bounds at " + to_string(c));
  }
  return grid_[static_cast<std::size_t>(indices_.cell_to_index(c))];
}

Thing* ThingGrid::thing_at(Cell c, ThingCategory category) const {
  for (Thing* thing : things_at(c)) {
    if (thing->def->category == category) return thing;
  }
  return nullptr;
}

Thing* ThingGrid::thing_at(Cell c, const ThingDef* def) const {
  for (Thing* thing : things_at(c)) {
    if (thing->def == def) return thing;
  }
  return nullptr;
}

}  // namespace rwsim
