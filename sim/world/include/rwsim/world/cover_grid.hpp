#pragma once

// Verse.CoverGrid: the thing in each cell with the highest fill percent, the
// one that gives cover there.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/world/cell_indices.hpp"

namespace rwsim {

struct Thing;
class ThingGrid;

class CoverGrid {
 public:
  CoverGrid(CellIndices indices, const ThingGrid& thing_grid);

  // CoverGrid.Register and DeRegister: a thing with some fillage recalculates
  // each cell of its occupied rect; on deregistration the thing itself is
  // ignored.
  void register_thing(const Thing& thing);
  void deregister(const Thing& thing);

  // CoverGrid's indexers, unchecked like the game's array (an index outside the
  // grid throws std::out_of_range).
  Thing* operator[](Cell c) const { return (*this)[indices_.cell_to_index(c)]; }
  Thing* operator[](int index) const { return grid_.at(static_cast<std::size_t>(index)); }

  // Counts the changes of the grid's contents: it grows whenever a
  // recalculation puts another thing (or none) in a cell (Map::sight_version).
  std::uint64_t version() const { return version_; }

 private:
  // CoverGrid.RecalculateCell.
  void recalculate_cell(Cell c, const Thing* ignore_thing);

  CellIndices indices_;
  const ThingGrid* thing_grid_;
  std::vector<Thing*> grid_;
  std::uint64_t version_ = 0;
};

}  // namespace rwsim
