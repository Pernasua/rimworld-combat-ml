#include "rwsim/world/mech_power_cell.hpp"

#include <stdexcept>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

bool mech_power_cell_depleted(const Thing& thing) {
  return thing.mech_power_cell.has_value() && thing.mech_power_cell->depleted;
}

void mech_power_cell_comp_tick(World& world, Thing& thing) {
  const auto* props = thing.def->comp_properties<CompProperties_MechPowerCell>();
  if (props == nullptr || !thing.mech_power_cell.has_value()) {
    throw std::logic_error(describe(thing) + " has no CompMechPowerCell");
  }
  MechPowerCellState& cell = *thing.mech_power_cell;
  if (cell.depleted) return;
  --cell.power_ticks_left;
  if (cell.power_ticks_left > 0) return;
  cell.power_ticks_left = 0;
  cell.depleted = true;
  if (props->kill_when_depleted) {
    if (Pawn* pawn = as_pawn(thing); pawn != nullptr && world.listener != nullptr) {
      world.listener->mech_power_cell_kill(world, *pawn);
    }
  }
}

}  // namespace rwsim
