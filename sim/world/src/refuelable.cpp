#include "rwsim/world/refuelable.hpp"

#include <stdexcept>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/glower.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

const CompProperties_Refuelable& refuelable_props(const Building& building) {
  if (!building.fuel.has_value()) throw std::logic_error(describe(building) + " has no CompRefuelable");
  return *building.def->comp_properties<CompProperties_Refuelable>();
}

// ThingWithComps.BroadcastCompSignal("RanOutOfFuel"): the thing's own receiver,
// then each comp in the def's order. No thing class acts on the signal (the
// ReceiveCompSignal overrides of Building_Vent, Building_Crate,
// Building_PowerSwitch, InsectLairEntrance, Building_VacBarrier and
// Building_FermentingBarrel handle other signals), and among the comps only
// CompPowerTrader and CompGlower do (CompAmbientSound and CompPowerBattery
// handle other signals).
void broadcast_ran_out_of_fuel(Building& building) {
  for (const Poly<CompProperties>& comp : building.def->comps) {
    if (comp == nullptr) continue;
    if (const auto* power = dynamic_cast<const CompProperties_Power*>(comp.get());
        power != nullptr && building.power_on.has_value()) {
      if (power_last_outputted(building)) set_power_on(building, false);
    } else if (comp->comp_class == "CompGlower" && building.spawned) {
      // An unspawned glower is dark and stays so.
      glower_update_lit(*building.map, building);
    }
  }
}

}  // namespace

bool has_fuel(const Building& building) {
  const float threshold = refuelable_props(building).minimum_fueled_threshold;
  return *building.fuel > 0.0f && *building.fuel >= threshold;
}

void consume_fuel(World& world, Building& building, float amount) {
  const CompProperties_Refuelable& props = refuelable_props(building);
  if (props.fuel_is_mortar_barrel) {
    if (world.difficulty == nullptr) throw std::logic_error("A mortar barrel's ConsumeFuel needs world.difficulty");
    if (world.difficulty->classic_mortars) return;
  }
  float& fuel = *building.fuel;
  if (fuel <= 0.0f) return;
  fuel -= amount;
  if (fuel <= 0.0f) {
    fuel = 0.0f;
    // CompRefuelable.Notify_RanOutOfFuel.
    if (props.destroy_on_no_fuel) destroy(world, building, DestroyMode::Vanish);
    broadcast_ran_out_of_fuel(building);
  }
}

}  // namespace rwsim
