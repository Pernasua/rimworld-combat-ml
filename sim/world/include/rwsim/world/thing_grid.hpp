#pragma once

// Verse.ThingGrid: the spawned things in each cell, in registration order. A
// thing larger than one cell is listed in every cell of its occupied rect.

#include <cstddef>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/cell_indices.hpp"

namespace rwsim {

struct Thing;

class ThingGrid {
 public:
  explicit ThingGrid(CellIndices indices);

  // ThingGrid.Register: the occupied rect, z outer and x inner. A cell outside
  // the map throws std::out_of_range (the game logs and destroys the thing;
  // GenSpawn.Spawn has already rejected such a rect).
  void register_thing(Thing& thing);
  // ThingGrid.Deregister: nothing for an unspawned thing unless asked; a cell
  // outside the map throws std::out_of_range (the game logs it).
  void deregister(Thing& thing, bool do_even_if_despawned = false);

  // ThingGrid.ThingsAt: nothing outside the map.
  const std::vector<Thing*>& things_at(Cell c) const;
  // ThingGrid.ThingsListAt: throws std::out_of_range outside the map, where the
  // game logs an error and returns an empty list.
  const std::vector<Thing*>& things_list_at(Cell c) const;
  // ThingGrid.ThingsListAtFast: no map check, like the game.
  const std::vector<Thing*>& things_list_at_fast(Cell c) const {
    return things_list_at_fast(indices_.cell_to_index(c));
  }
  const std::vector<Thing*>& things_list_at_fast(int index) const { return grid_.at(static_cast<std::size_t>(index)); }

  // ThingGrid.ThingAt and CellContains: the first thing in the cell with that
  // category or def; null outside the map.
  Thing* thing_at(Cell c, ThingCategory category) const;
  Thing* thing_at(Cell c, const ThingDef* def) const;
  bool cell_contains(Cell c, ThingCategory category) const { return thing_at(c, category) != nullptr; }
  bool cell_contains(Cell c, const ThingDef* def) const { return thing_at(c, def) != nullptr; }

 private:
  void register_in_cell(Thing& thing, Cell c);
  void deregister_in_cell(Thing& thing, Cell c);

  CellIndices indices_;
  std::vector<std::vector<Thing*>> grid_;
  std::vector<Thing*> empty_;
};

}  // namespace rwsim
