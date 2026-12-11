#pragma once

// Verse.RoofGrid: the roof over each cell, null for none.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/cell_indices.hpp"
#include "rwsim/world/glow_grid.hpp"

namespace rwsim {

class RoofGrid {
 public:
  // glow_grid is the map's, which a roof change dirties.
  RoofGrid(CellIndices indices, GlowGrid& glow_grid)
      : indices_(indices), glow_grid_(&glow_grid), grid_(static_cast<std::size_t>(indices.num_grid_cells()), nullptr) {}

  // RoofGrid.RoofAt and Roofed, unchecked like the game's array (an index
  // outside the grid throws std::out_of_range).
  const RoofDef* roof_at(Cell c) const { return roof_at(indices_.cell_to_index(c)); }
  const RoofDef* roof_at(int index) const { return grid_.at(static_cast<std::size_t>(index)); }
  bool roofed(Cell c) const { return roof_at(c) != nullptr; }
  bool roofed(int index) const { return roof_at(index) != nullptr; }

  // RoofGrid.SetRoof: a change dirties the cell's glow (GlowGrid.DirtyCell).
  // VacuumGrid uses the version to refresh after a roof change.
  void set_roof(Cell c, const RoofDef* def) {
    const RoofDef*& roof = grid_.at(static_cast<std::size_t>(indices_.cell_to_index(c)));
    if (roof == def) return;
    roof = def;
    ++version_;
    glow_grid_->dirty_cell(c);
  }

  std::uint64_t version() const { return version_; }

 private:
  CellIndices indices_;
  GlowGrid* glow_grid_;
  std::vector<const RoofDef*> grid_;
  std::uint64_t version_ = 0;
};

}  // namespace rwsim
