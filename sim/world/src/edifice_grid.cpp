#include "rwsim/world/edifice_grid.hpp"

#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

EdificeGrid::EdificeGrid(CellIndices indices)
    : indices_(indices), grid_(static_cast<std::size_t>(indices.num_grid_cells()), nullptr) {}

void EdificeGrid::register_thing(Building& edifice) {
  for (const Cell c : gen_adj::occupied_rect(edifice)) set(c, &edifice);
}

void EdificeGrid::deregister(Building& edifice) {
  for (const Cell c : gen_adj::occupied_rect(edifice)) set(c, nullptr);
}

void EdificeGrid::set(Cell c, Building* edifice) {
  Building*& slot = grid_.at(static_cast<std::size_t>(indices_.cell_to_index(c)));
  if (slot == edifice) return;
  slot = edifice;
  ++version_;
}

}  // namespace rwsim
