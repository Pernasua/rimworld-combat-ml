#pragma once

// Verse.CellIndices: the row-major index of a cell in a map-sized grid.

#include <stdexcept>

#include "rwsim/core/types.hpp"

namespace rwsim {

// The IndexOutOfRangeException a map grid's array raises in the game for an
// index outside it: the grids do not check the cell, so a cell off the map
// only in x reads a neighbouring row's entry, and one off it in z (or past a
// corner) falls outside the array. TickList.Tick catches it, as it catches
// any exception of a thing's DoTick, and so does the Simulation's tick
// (docs/ARCHITECTURE.md, The Simulation). The grids whose off-grid reads the
// game reaches in a fight throw this type; the others throw plain
// std::out_of_range, which nothing catches.
class GridIndexOutOfRange : public std::out_of_range {
 public:
  using std::out_of_range::out_of_range;
};

class CellIndices {
 public:
  constexpr CellIndices() = default;
  constexpr explicit CellIndices(IntVec2 map_size)
      : size_x_(map_size.x), size_z_(map_size.z), num_grid_cells_(map_size.x * map_size.z) {}

  constexpr int size_x() const { return size_x_; }
  constexpr int size_z() const { return size_z_; }
  constexpr IntVec2 map_size() const { return {size_x_, size_z_}; }
  // CellIndices.NumGridCells.
  constexpr int num_grid_cells() const { return num_grid_cells_; }
  // CellIndices.CellToIndex.
  constexpr int cell_to_index(Cell c) const { return c.z * size_x_ + c.x; }
  constexpr int cell_to_index(int x, int z) const { return z * size_x_ + x; }
  // CellIndices.IndexToCell.
  constexpr Cell index_to_cell(int index) const { return {index % size_x_, index / size_x_}; }
  // CellIndices.Contains(index).
  constexpr bool contains(int index) const { return index >= 0 && index < num_grid_cells_; }

 private:
  int size_x_ = 0;
  int size_z_ = 0;
  int num_grid_cells_ = 0;
};

}  // namespace rwsim
