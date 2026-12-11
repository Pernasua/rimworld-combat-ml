#pragma once

// Verse.EdificeGrid: the edifice building in each cell, at most one.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/world/cell_indices.hpp"

namespace rwsim {

struct Building;

class EdificeGrid {
 public:
  explicit EdificeGrid(CellIndices indices);

  // EdificeGrid.Register and DeRegister: every cell of the occupied rect is set
  // to the building, or cleared, without checking who held it.
  void register_thing(Building& edifice);
  void deregister(Building& edifice);

  // EdificeGrid's indexers; like the game's array they do not check the map
  // bounds, and an index outside the grid throws GridIndexOutOfRange (the
  // burner's flame streams reach past the map edge,
  // GenGrid.CanBeSeenOverFast).
  Building* operator[](Cell c) const { return (*this)[indices_.cell_to_index(c)]; }
  Building* operator[](int index) const {
    if (!indices_.contains(index)) [[unlikely]] {
      throw_out_of_range(index);
    }
    return grid_[static_cast<std::size_t>(index)];
  }
  Building* const* data() const noexcept { return grid_.data(); }

  // Counts the changes of the grid's contents: it grows whenever a register
  // or deregister changes a cell (Map::sight_version).
  std::uint64_t version() const { return version_; }

 private:
  [[noreturn]] [[gnu::noinline]] static void throw_out_of_range(int index) {
    throw GridIndexOutOfRange("EdificeGrid index " + std::to_string(index) + " is outside the grid");
  }
  void set(Cell c, Building* edifice);

  CellIndices indices_;
  std::vector<Building*> grid_;
  std::uint64_t version_ = 0;
};

}  // namespace rwsim
