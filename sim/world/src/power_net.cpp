#include "rwsim/world/power_net.hpp"

#include <algorithm>
#include <string_view>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/refuelable.hpp"
#include "rwsim/world/rng_purposes.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
namespace {

constexpr float kWattsToWattDaysPerTick = 1.6666667e-5f;
constexpr float kEnergyEpsilon = 1e-7f;
constexpr int kConnectorReach = 6;

bool transmits(const Building& building) {
  return building.spawned && building.power && building.power->properties->transmits_power &&
         (!is_a(building, "Building_PowerSwitch") || wants_to_be_on(building));
}

bool stunned_by_emp(const Building& building) {
  return building.stunner && building.stunner->stunned() && building.stunner->stun_from_emp;
}

bool is_connector(const Building& building) {
  const auto& properties = *building.power->properties;
  return !properties.transmits_power && (building.power_on.has_value() || properties.is_battery());
}

const CompProperties_Battery& battery_properties(const Building& building) {
  return dynamic_cast<const CompProperties_Battery&>(*building.power->properties);
}

CellRect water_use_rect(const Building& building) {
  const bool horizontal = building.rotation.is_horizontal();
  return CellRect::centered_on(building.position + building.rotation.facing_cell() * 4,
                               horizontal ? 7 : 13, horizontal ? 13 : 7);
}

float watts(const Building& building) {
  if (!building.spawned || stunned_by_emp(building)) return 0.0f;
  const auto& properties = *building.power->properties;
  if (!properties.is_producer()) {
    return building.power_on.value_or(false) || properties.idle_power_draw == -1.0f
               ? -properties.base_power_consumption : -properties.idle_power_draw;
  }
  if (!wants_to_be_on(building) || building.power->broken_down || (building.fuel.has_value() && !has_fuel(building))) {
    return 0.0f;
  }

  const float base = -properties.base_power_consumption;
  if (properties.comp_class == "CompPowerPlantSolar") {
    const CellRect rect = gen_adj::occupied_rect(building);
    int exposed = 0;
    for (const Cell cell : rect) {
      if (!gen_grid::roofed(cell, *building.map)) ++exposed;
    }
    return base * mathf::clamp01(building.map->conditions.sky_glow) *
           (static_cast<float>(exposed) / static_cast<float>(rect.area()));
  }
  if (properties.comp_class == "CompPowerPlantWind") return building.power->wind_watts;
  if (properties.comp_class == "CompPowerPlantWater") {
    const Cell forward = building.rotation.facing_cell();
    const Cell cross = building.rotation.rotated(RotationDirection::Counterclockwise).facing_cell();
    const Cell center = building.position + forward * 3;
    for (int offset = -2; offset <= 2; ++offset) {
      const Cell cell = center + cross * offset;
      if (!cell.in_bounds(building.map->size())) continue;
      const auto& affordances = gen_grid::get_terrain(cell, *building.map).affordances;
      if (std::ranges::find(affordances, "MovingFluid") == affordances.end()) return 0.0f;
    }
    // CompPowerPlantWater applies 30% production when another colony
    // watermill's belt overlaps this mill's water-use area.
    const CellRect used = water_use_rect(building).clip_inside_map(building.map->size());
    for (const Building* mill : building.map->lister_buildings().all_buildings_colonist()) {
      if (mill != &building && mill->def == building.def && used.overlaps(water_use_rect(*mill))) return base * 0.3f;
    }
  }
  if (properties.comp_class == "CompPowerPlantGravcore") {
    const TerrainDef* foundation = building.map->terrain_grid().foundation_at(building.position);
    return foundation != nullptr && foundation->is_substructure() ? base : 0.0f;
  }
  // Electroharvesters depend on occupied linked containment platforms.
  if (properties.comp_class == "CompPowerPlantElectroharvester") return 0.0f;
  return base;
}

// WindTurbineUtility.CalculateWindCells and CompPowerPlantWind.RecalculateBlockages.
float wind_watts(const Building& building) {
  const Rot4 rotation = building.rotation;
  const bool north_or_east = rotation == Rot4::north() || rotation == Rot4::east();
  const int offset = north_or_east ? 0 : -1;
  const int front = north_or_east ? 9 : 5;
  const int back = north_or_east ? 5 : 9;
  const bool horizontal = rotation.is_horizontal();
  const auto blocked_in = [&](int min, int max) {
    int count = 0;
    for (int along = min; along <= max; ++along) {
      for (int cross = -3; cross <= 3; ++cross) {
        const Cell cell = building.position + (horizontal ? Cell{along, cross} : Cell{cross, along});
        if (!cell.in_bounds(building.map->size())) continue;
        if (gen_grid::roofed(cell, *building.map) ||
            std::ranges::any_of(gen_grid::get_thing_list(cell, *building.map), [](const Thing* thing) {
              return thing->def->block_wind;
            })) ++count;
      }
    }
    return count;
  };
  const int blocked = blocked_in(2 + offset, 2 + offset + front) + blocked_in(-1 + offset - back, -1 + offset);
  const float available = mathf::max(0.0f, 1.0f - 0.2f * static_cast<float>(blocked));
  return -building.power->properties->base_power_consumption *
         mathf::min(building.map->conditions.wind_speed, 1.5f) * available;
}

float watts_into_battery(const Building& battery) {
  const auto& props = battery_properties(battery);
  if (battery.power->broken_down || stunned_by_emp(battery) || props.efficiency <= 0.0f) return 0.0f;
  return mathf::max(0.0f, props.stored_energy_max - battery.power->stored_energy) / props.efficiency;
}

void change_stored_energy(const std::vector<Building*>& batteries, float extra, Rand& rand,
                          std::vector<Building*>& available) {
  available.clear();
  if (extra > 0.0f) {
    for (Building* battery : batteries) {
      if (battery->spawned) available.push_back(battery);
    }
    for (std::size_t count = available.size(); count > 1;) {
      --count;
      const auto other = static_cast<std::size_t>(rand.range_inclusive(0, static_cast<int>(count)));
      std::swap(available[count], available[other]);
    }
    // PowerNet.DistributeEnergyAmongBatteries fills the next fullest battery,
    // then shares the remainder among the others.
    while (!available.empty()) {
      float share = extra / static_cast<float>(available.size());
      for (const Building* battery : available) share = mathf::min(share, watts_into_battery(*battery));
      const bool distributed_all = share * static_cast<float>(available.size()) >= extra;
      for (Building* battery : available) {
        if (share <= 0.0f) break;
        const auto& props = battery_properties(*battery);
        battery->power->stored_energy = mathf::min(
            props.stored_energy_max, battery->power->stored_energy + share * props.efficiency);
        extra -= share;
      }
      if (distributed_all || extra < 0.0005f) return;
      // A float addition need not reach capacity exactly even after an equal share.
      std::erase_if(available, [](const Building* b) { return watts_into_battery(*b) < kEnergyEpsilon; });
    }
    return;
  }

  if (extra >= -kEnergyEpsilon) return;
  for (Building* battery : batteries) {
    if (battery->spawned && battery->power->stored_energy > kEnergyEpsilon) available.push_back(battery);
  }
  if (available.empty()) return;
  float remaining = -extra;
  const float share = remaining / static_cast<float>(available.size());
  // PowerNet.ChangeStoredEnergy keeps the original share and retries it
  // when a battery cannot provide its share.
  for (int pass = 0; pass < 11; ++pass) {
    for (Building* battery : available) {
      const float amount = mathf::min(share, battery->power->stored_energy);
      battery->power->stored_energy -= amount;
      remaining -= amount;
      if (remaining < kEnergyEpsilon) return;
    }
  }
}

bool power_infrastructure(PowerRole role) {
  return role == PowerRole::Producer || role == PowerRole::Battery || role == PowerRole::Transmitter;
}

}  // namespace

PowerRole power_role(const ThingDef& def) {
  const auto* properties = def.comp_properties<CompProperties_Power>();
  if (properties == nullptr) return PowerRole::None;
  if (properties->is_battery()) return PowerRole::Battery;
  if (properties->is_producer()) return PowerRole::Producer;
  if (properties->is_transmitter()) return PowerRole::Transmitter;
  if (properties->is_consumer()) return PowerRole::Consumer;
  return PowerRole::None;
}

bool is_exposed_power_target(const ThingDef& def) {
  return power_infrastructure(power_role(def)) && def.building && def.selectable && def.use_hit_points &&
         def.destroyable && def.building->is_targetable && def.building->can_be_damaged_by_attacks &&
         !def.building->ai_never_trash_this;
}

bool is_untargetable_power_infrastructure(const ThingDef& def) {
  return power_infrastructure(power_role(def)) && !is_exposed_power_target(def);
}

const PowerNet* PowerGrid::net_for(const Building& building) const {
  if (building.map != &map_ || !building.power || building.power->net_index < 0) return nullptr;
  return &nets_[static_cast<std::size_t>(building.power->net_index)];
}

void PowerGrid::building_spawned(Building& building) {
  buildings_.push_back(&building);
  dirty_ = true;
  if (building.power->properties->transmits_power) transmitters_changed_ = true;
}

void PowerGrid::building_despawned(Building& building) {
  std::erase(buildings_, &building);
  building.power->net_index = -1;
  building.power->connection = nullptr;
  for (Building* connector : buildings_) {
    if (connector->power->connection != &building) continue;
    connector->power->connection = nullptr;
    if (map_.world().simulate_power_nets && connector->power_on) set_power_on(*connector, false);
  }
  dirty_ = true;
  if (building.power->properties->transmits_power) transmitters_changed_ = true;
}

Building* PowerGrid::first_connecting_transmitter(const Building& connector, bool require_power_source) const {
  // PowerNetManager.TryCreateNetAt registers the new net's transmitters in
  // traversal order, before queued connectors get their nearest-wire search.
  const CellRect footprint = gen_adj::occupied_rect(connector);
  for (const PowerNet& net : nets_) {
    if (require_power_source && !net.has_power_source_) continue;
    for (Building* transmitter : net.transmitters_) {
      if (transmitter->def->building && !transmitter->def->building->allow_wire_connection) continue;
      if (gen_adj::occupied_rect(*transmitter).expanded_by(kConnectorReach).overlaps(footprint)) {
        return transmitter;
      }
    }
  }
  return nullptr;
}

Building* PowerGrid::closest_transmitter(const Building& connector, bool require_power_source) const {
  Cell position = connector.position;
  if (connector.def->building->is_attachment) {
    position = position + connector.rotation.facing_cell();
  }
  const CellRect rect = CellRect::centered_on(position, kConnectorReach).clip_inside_map(map_.size());
  Building* closest = nullptr;
  int best_distance = 0;
  for (const Cell cell : rect) {
    for (Thing* thing : gen_grid::get_thing_list(cell, map_)) {
      Building* building = as_building(*thing);
      if (building == nullptr || !transmits(*building)) continue;
      if (building->def->building && !building->def->building->allow_wire_connection) continue;
      if (require_power_source) {
        const int net_idx = building->power->net_index;
        if (net_idx < 0 || !nets_[static_cast<std::size_t>(net_idx)].has_power_source_) continue;
      }
      const int distance = position.distance_to_squared(building->position);
      if (closest == nullptr || distance < best_distance) {
        closest = building;
        best_distance = distance;
      }
    }
  }
  return closest;
}

void PowerGrid::update_connections() {
  if (!dirty_) return;
  dirty_ = false;
  nets_.clear();
  for (Building* building : buildings_) building->power->net_index = -1;

  const auto is_power_source = [](const Building& building) {
    const auto& props = *building.power->properties;
    return props.is_producer() || props.is_battery();
  };

  for (Building* root : buildings_) {
    if (root->power->net_index >= 0 || !transmits(*root)) continue;
    const int index = static_cast<int>(nets_.size());
    PowerNet& net = nets_.emplace_back();
    root->power->net_index = index;
    net.has_power_source_ = is_power_source(*root);
    net.transmitters_.push_back(root);
    for (std::size_t i = 0; i < net.transmitters_.size(); ++i) {
      for (const Cell cell : gen_adj::cells_adjacent_cardinal(*net.transmitters_[i])) {
        if (!cell.in_bounds(map_.size())) continue;
        for (Thing* thing : gen_grid::get_thing_list(cell, map_)) {
          Building* neighbor = as_building(*thing);
          if (neighbor == nullptr || !transmits(*neighbor) || neighbor->power->net_index >= 0) continue;
          neighbor->power->net_index = index;
          net.has_power_source_ = net.has_power_source_ || is_power_source(*neighbor);
          net.transmitters_.push_back(neighbor);
        }
      }
    }
  }

  for (Building* building : buildings_) {
    BuildingPowerState& power = *building->power;
    if (is_connector(*building)) {
      const bool valid_connection =
          power.connection != nullptr && power.connection->power->net_index >= 0 &&
          (!power.connection->def->building || power.connection->def->building->allow_wire_connection) &&
          gen_adj::occupied_rect(*power.connection)
              .expanded_by(kConnectorReach)
              .overlaps(gen_adj::occupied_rect(*building));
      if (power.connection != nullptr && !valid_connection) {
        power.connection = nullptr;
        if (map_.world().simulate_power_nets && building->power_on) set_power_on(*building, false);
      }
      if (power.connection != nullptr && transmitters_changed_ &&
          !nets_[static_cast<std::size_t>(power.connection->power->net_index)].has_power_source_) {
        if (Building* powered = first_connecting_transmitter(*building, true)) {
          power.connection = powered;
        }
      }
      if (power.connection == nullptr && transmitters_changed_) {
        power.connection = first_connecting_transmitter(*building, true);
        if (power.connection == nullptr) power.connection = first_connecting_transmitter(*building, false);
      }
      if (power.connection == nullptr) {
        power.connection = closest_transmitter(*building, true);
        if (power.connection == nullptr) power.connection = closest_transmitter(*building, false);
      }
      if (power.connection != nullptr) power.net_index = power.connection->power->net_index;
    }
    if (power.net_index < 0) {
      if (map_.world().simulate_power_nets && building->power_on) set_power_on(*building, false);
      continue;
    }
    PowerNet& net = nets_[static_cast<std::size_t>(power.net_index)];
    if (is_power_source(*building)) net.has_power_source_ = true;
    if (building->power_on) net.traders_.push_back(building);
    if (power.properties->is_battery()) net.batteries_.push_back(building);
    if (power.properties->is_consumer()) net.consumers_.push_back(building);
  }
  transmitters_changed_ = false;
}

void PowerGrid::energize_connected(std::span<const Building* const> explicit_off) {
  update_connections();
  if (!map_.world().simulate_power_nets || map_.conditions.electricity_disabled) return;
  const auto is_explicit_off = [&](const Building* building) {
    return std::ranges::find(explicit_off, building) != explicit_off.end();
  };
  for (PowerNet& net : nets_) {
    for (Building* trader : net.traders_) {
      if (!trader->spawned || !trader->power->properties->is_producer() || *trader->power_on) continue;
      if (is_explicit_off(trader) || !wants_to_be_on(*trader) || trader->power->broken_down ||
          stunned_by_emp(*trader)) {
        continue;
      }
      set_power_on(*trader, true);
    }
    float stored = 0.0f;
    for (const Building* battery : net.batteries_) {
      if (battery->spawned && !stunned_by_emp(*battery)) stored += battery->power->stored_energy;
    }
    float extra = 0.0f;
    for (const Building* trader : net.traders_) {
      if (trader->spawned && *trader->power_on) extra += watts(*trader) * kWattsToWattDaysPerTick;
    }
    const float reserve = !net.batteries_.empty() && stored >= 0.1f ? 5.0f : 0.0f;
    if (stored + extra < -kEnergyEpsilon || stored - reserve + extra < 0.0f) continue;
    for (Building* trader : net.traders_) {
      if (!trader->spawned || trader->power->properties->is_producer() || *trader->power_on) continue;
      if (is_explicit_off(trader) || !wants_to_be_on(*trader) || trader->power->broken_down ||
          stunned_by_emp(*trader)) {
        continue;
      }
      const float on_rate = -trader->power->properties->base_power_consumption * kWattsToWattDaysPerTick;
      if (stored + extra >= -(on_rate + kEnergyEpsilon) && stored - reserve + extra >= 0.0f) {
        set_power_on(*trader, true);
        extra += on_rate;
      }
    }
  }
}

void PowerGrid::tick() {
  if (!map_.world().simulate_power_nets) return;
  for (PowerNet& net : nets_) tick_net(net);
}

void PowerGrid::tick_net(PowerNet& net) {
  float stored = 0.0f;
  for (const Building* battery : net.batteries_) {
    if (battery->spawned && !stunned_by_emp(*battery)) stored += battery->power->stored_energy;
  }
  float extra = 0.0f;
  for (const Building* trader : net.traders_) {
    if (*trader->power_on) extra += watts(*trader) * kWattsToWattDaysPerTick;
  }

  World& world = map_.world();
  const int tick = world.tick();
  Rand rand = world.rand(rng_purpose::kWorldPowerNet, net.transmitters_.front()->id);
  auto& traders = candidate_traders_;
  traders.clear();
  if (stored + extra >= -kEnergyEpsilon && !map_.conditions.electricity_disabled) {
    const float reserve = !net.batteries_.empty() && stored >= 0.1f ? 5.0f : 0.0f;
    if (stored - reserve + extra >= 0.0f) {
      for (Building* trader : net.traders_) {
        if (trader->spawned && !*trader->power_on && wants_to_be_on(*trader) && !trader->power->broken_down) {
          traders.push_back(trader);
        }
      }
      const int count = static_cast<int>(traders.size());
      if (count > 0 && tick % std::max(30, 200 / count) == 0) {
        const int attempts = std::max(1, mathf::round_to_int(static_cast<float>(count) * 0.05f));
        for (int i = 0; i < attempts; ++i) {
          Building& choice = *traders[static_cast<std::size_t>(rand.range(0, count))];
          const float rate = watts(choice) * kWattsToWattDaysPerTick;
          if (!*choice.power_on && stored + extra >= -(rate + kEnergyEpsilon)) {
            set_power_on(choice, true);
            extra += rate;
          }
        }
      }
    }
    change_stored_energy(net.batteries_, extra, rand, available_batteries_);
  } else if (tick % 20 == 0) {
    for (Building* trader : net.traders_) {
      if (*trader->power_on && watts(*trader) < 0.0f) traders.push_back(trader);
    }
    const int count = static_cast<int>(traders.size());
    const int attempts = std::max(1, mathf::round_to_int(static_cast<float>(count) * 0.05f));
    for (int i = 0; count > 0 && i < attempts; ++i) {
      Building& choice = *traders[static_cast<std::size_t>(rand.range(0, count))];
      set_power_on(choice, false);
    }
  }
}

void set_power_switch(Building& building, bool on) {
  if (!building.power || building.power->switch_on == on) return;
  building.power->switch_on = on;
  if (!on && building.power_on) set_power_on(building, false);
  if (building.spawned && building.power->properties->transmits_power && is_a(building, "Building_PowerSwitch")) {
    building.map->power_grid().topology_changed();
  }
}

void set_power_breakdown(Building& building, bool broken) {
  if (!building.power || building.power->broken_down == broken) return;
  building.power->broken_down = broken;
  if (!broken) return;
  if (building.power_on) set_power_on(building, false);
  if (building.power->properties->is_battery()) building.power->stored_energy = 0.0f;
}

void tick_power_building(Building& building) {
  if (!building.power) return;
  BuildingPowerState& power = *building.power;
  if (power.properties->is_battery()) {
    power.stored_energy = mathf::max(0.0f, power.stored_energy - 5.0f * kWattsToWattDaysPerTick);
  }
  // CompRefuelable.CompTick for powered buildings. Weapon-fired barrels
  // and external ticking keep their own existing consumption paths.
  if (building.fuel.has_value()) {
    const auto* fuel = building.def->comp_properties<CompProperties_Refuelable>();
    if (!fuel->consume_fuel_only_when_used && !fuel->external_ticking && power.switch_on &&
        (!fuel->consume_fuel_only_when_powered || building.power_on.value_or(false))) {
      consume_fuel(building.map->world(), building, fuel->fuel_consumption_rate * kWattsToWattDaysPerTick);
      if (building.destroyed) return;
    }
  }
  if (power.properties->comp_class == "CompPowerPlantWind") {
    if (!building.power_on.value_or(false)) {
      power.wind_watts = 0.0f;
      power.wind_cached_watts = 0.0f;
    } else {
      power.wind_watts = power.wind_cached_watts;
      if (++power.wind_ticks == 250) {
        power.wind_ticks = 0;
        power.wind_cached_watts = wind_watts(building);
      }
    }
  }
}

}  // namespace rwsim
