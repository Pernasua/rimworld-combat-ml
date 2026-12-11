#include "rwsim/world/cover_grid.hpp"

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_grid.hpp"

namespace rwsim {

CoverGrid::CoverGrid(CellIndices indices, const ThingGrid& thing_grid)
    : indices_(indices), thing_grid_(&thing_grid), grid_(static_cast<std::size_t>(indices.num_grid_cells()), nullptr) {}

void CoverGrid::register_thing(const Thing& thing) {
  if (thing.def->fillage() == FillCategory::None) return;
  for (const Cell c : gen_adj::occupied_rect(thing)) recalculate_cell(c, nullptr);
}

void CoverGrid::deregister(const Thing& thing) {
  if (thing.def->fillage() == FillCategory::None) return;
  for (const Cell c : gen_adj::occupied_rect(thing)) recalculate_cell(c, &thing);
}

void CoverGrid::recalculate_cell(Cell c, const Thing* ignore_thing) {
  // Strictly greater, so the first registered of equal fill percents wins.
  Thing* best = nullptr;
  float best_fill = 0.001f;
  for (Thing* thing : thing_grid_->things_list_at_fast(c)) {
    if (thing != ignore_thing && !thing->destroyed && thing->spawned && thing->def->fill_percent > best_fill) {
      best = thing;
      best_fill = thing->def->fill_percent;
    }
  }
  Thing*& slot = grid_.at(static_cast<std::size_t>(indices_.cell_to_index(c)));
  if (slot == best) return;
  slot = best;
  ++version_;
}

}  // namespace rwsim
