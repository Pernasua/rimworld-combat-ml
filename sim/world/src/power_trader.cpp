#include "rwsim/world/power_trader.hpp"

#include <stdexcept>
#include <string_view>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/glower.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim {

bool is_power_trader_class(std::string_view comp_class) {
  return comp_class == "CompPowerTrader" || CompProperties_Power::is_plant_class(comp_class);
}

bool has_power_trader(const ThingDef& def) {
  const auto* power = def.comp_properties<CompProperties_Power>();
  return power != nullptr && (is_power_trader_class(power->comp_class) || power->is_producer() || power->is_consumer());
}

bool wants_to_be_on(const Thing& thing) {
  const Building* building = as_building(thing);
  if (building != nullptr && building->power && !building->power->switch_on) return false;
  return !has_comp_class(*thing.def, "CompLightball") && !has_comp_class(*thing.def, "CompLoudspeaker");
}

void set_power_on(Building& building, bool power_on) {
  if (!building.power_on.has_value()) throw std::logic_error(describe(building) + " has no CompPowerTrader");
  if (*building.power_on == power_on) return;
  if (power_on && !wants_to_be_on(building)) {
    throw std::logic_error("Tried to power on " + describe(building) + ", which does not want to be on");
  }
  building.power_on = power_on;
  // CompGlower.ReceiveCompSignal. An unspawned glower is dark and stays so.
  if (building.spawned && has_glower(building)) glower_update_lit(*building.map, building);
}

bool power_last_outputted(const Building& building) {
  if (building.power && building.power_on.has_value()) {
    return building.power->properties->base_power_consumption <= 0.0f;
  }
  throw std::logic_error(describe(building) + " has no CompPowerTrader");
}

}  // namespace rwsim
