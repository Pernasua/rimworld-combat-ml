// CombatExtended.WeatherTracker and GridsUtility.UsesOutdoorTemperature
// (world/ce_weather.hpp).

#include "rwsim/world/ce_weather.hpp"

#include <stdexcept>

#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/region.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/rng_purposes.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
namespace {

// WeatherTracker.BaseWindStrength, MaxWindStrength and MaxDirectionDelta.
constexpr float kBaseWindStrength = 3.0f;
constexpr float kMaxWindStrength = 9.0f;
constexpr float kMaxDirectionDelta = 5.0f;
// GenTicks.TickRareInterval.
constexpr int kTickRareInterval = 250;

// Room.UsesOutdoorTemperature: a room touching the map edge, or one with at
// least a quarter of its cells (rounded up) open to the sky (OpenRoofCount).
bool room_uses_outdoor_temperature(const Map& map, Room& room) {
  int open = 0;
  for (const District* district : room.districts()) {
    if (district->touches_map_edge()) return true;
  }
  for (const District* district : room.districts()) {
    for (const Region* region : district->regions()) {
      for (const Cell c : region->cells()) {
        if (!map.roof_grid().roofed(c)) ++open;
      }
    }
  }
  return open >= mathf::ceil_to_int(static_cast<float>(room.cell_count()) * 0.25f);
}

}  // namespace

const FireSpreadExtension* find_fire_spread_values(const World& world) {
  const ThingDef* fire = world.pack().find<ThingDef>("Fire");
  return fire != nullptr ? fire->mod_extension<FireSpreadExtension>() : nullptr;
}

const FireSpreadExtension& fire_spread_values(const World& world) {
  const FireSpreadExtension* values = find_fire_spread_values(world);
  if (values == nullptr) throw std::logic_error("the Fire def has no FireSpreadExtension (Combat Extended's FireSpread)");
  return *values;
}

float humidity_percent(const World& world, const CeWeatherTracker& tracker) {
  return tracker.humidity / fire_spread_values(world).max_humidity;
}

Vector3 wind_direction(const CeWeatherTracker& tracker) {
  const float angle = (tracker.wind_direction - 90.0f) * (mathf::kPi / 180.0f);
  return Vector3(mathf::cos(angle), 0.0f, 0.0f - mathf::sin(angle));
}

float wind_strength_at(const Map& map, Cell cell) {
  if (!uses_outdoor_temperature(map, cell)) return 0.0f;
  return mathf::min(kBaseWindStrength * map.conditions.wind_speed, kMaxWindStrength);
}

bool uses_outdoor_temperature(const Map& map, Cell cell) {
  if (Room* room = room_at(cell, map)) return room_uses_outdoor_temperature(map, *room);
  const Building* edifice = gen_grid::get_edifice(cell, map);
  if (edifice == nullptr) return false;
  for (const Cell c : gen_adj::cells_adjacent_8way(*edifice)) {
    if (!c.in_bounds(map.size())) continue;
    Room* room = room_at(c, map);
    if (room != nullptr && room_uses_outdoor_temperature(map, *room)) return true;
  }
  return false;
}

void weather_tracker_tick(World& world) {
  CeWeatherTracker* tracker = world.map().weather_tracker();
  if (tracker == nullptr) throw std::logic_error("the map has no Combat Extended WeatherTracker");
  const FireSpreadExtension& values = fire_spread_values(world);
  // The Humidity setter clamps.
  tracker->humidity = mathf::clamp(tracker->humidity - values.humidity_decay_per_tick, 0.0f, values.max_humidity);
  if (world.tick() % kTickRareInterval != 0) return;
  Rand rand = world.rand(rng_purpose::kWorldCeWind, ThingId{0});
  if (mathf::abs(tracker->wind_direction - tracker->wind_direction_target) < 1.0f) {
    tracker->wind_direction_target = static_cast<float>(rand.range(0, 360));
  }
  tracker->wind_direction =
      mathf::move_towards_angle(tracker->wind_direction, tracker->wind_direction_target, rand.range(0.0f, kMaxDirectionDelta));
}

}  // namespace rwsim
