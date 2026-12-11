#pragma once

// CombatExtended.WeatherTracker, the map component of the Combat Extended
// ruleset that CE's fire rules (combat/ce_fire.hpp) and its
// StatWorker_Flammability read: the humidity, which rain raises and every dry
// tick lowers, and the wind, whose direction turns at random every 250 ticks
// and whose strength is the vanilla WindManager's speed (MapConditions) on
// the Beaufort scale CE uses, 0 indoors. The numbers come from the Fire def's
// FireSpreadExtension (CombatExtended.FireSpread.values).

#include "rwsim/core/types.hpp"

namespace rwsim {

class Map;
class World;
struct FireSpreadExtension;

struct CeWeatherTracker {
  // WeatherTracker._humidity, made at half of FireSpread.values.maxHumidity.
  float humidity = 0.0f;
  // WeatherTracker._windDirection and _windDirectionTarget, in degrees.
  float wind_direction = 0.0f;
  float wind_direction_target = 0.0f;
};

// CombatExtended.FireSpread.values: the Fire def's FireSpreadExtension.
// Throws for a pack without one (only the CE pack set has it).
const FireSpreadExtension& fire_spread_values(const World& world);
// The same, or null for a pack without them.
const FireSpreadExtension* find_fire_spread_values(const World& world);

// WeatherTracker.HumidityPercent.
float humidity_percent(const World& world, const CeWeatherTracker& tracker);
// WeatherTracker.WindDirection: Vector3Utility.FromAngleFlat(direction - 90).
Vector3 wind_direction(const CeWeatherTracker& tracker);
// WeatherTracker.GetWindStrengthAt: 0 for a cell that does not use the
// outdoor temperature, else min(3 * WindManager.WindSpeed, 9).
float wind_strength_at(const Map& map, Cell cell);

// GridsUtility.UsesOutdoorTemperature: the cell's room does (it touches the
// map edge, or a quarter of its cells, rounded up, are open to the sky; Room
// .UsesOutdoorTemperature), else an edifice there that a room around it does.
bool uses_outdoor_temperature(const Map& map, Cell cell);

// WeatherTracker.MapComponentTick: the humidity falls by humidityDecayPerTick
// (WeatherManager.RainRate is 0 without weather), clamped to 0 to
// maxHumidity; on ticks that are multiples of 250 the wind picks a new target
// (Rand.Range(0, 360)) once it is within a degree of the last, then turns
// toward it by Rand.Range(0, 5) degrees (Mathf.MoveTowardsAngle), on the
// kWorldCeWind stream. Game runs it with the map's components after the
// lords (Map.MapPostTick) under the Combat Extended ruleset.
void weather_tracker_tick(World& world);

}  // namespace rwsim
