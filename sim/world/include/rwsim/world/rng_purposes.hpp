#pragma once

// The world area's random streams (sub purposes of rng_purpose::kWorld, which
// itself only appears in tests of the stream mechanics).

#include <cstdint>

#include "rwsim/core/rng.hpp"

namespace rwsim::rng_purpose {

// ThingMaker.MakeThing: the startingHpRange draw. Entity: the new thing's id.
inline constexpr std::uint16_t kWorldStartingHitPoints = kWorld + 1;
// GenSpawn.Spawn: Rot4.Random for a def with randomizeRotationOnSpawn.
// Entity: the spawned thing's id.
inline constexpr std::uint16_t kWorldSpawnRotation = kWorld + 2;
// MapCellsInRandomOrder's GenList.Shuffle of the map's cells. The game reseeds
// Verse.Rand with the world seed XOR the map tile's hash around it, so the
// order depends on the world and the map alone; the stream is keyed at tick 0,
// entity 0, so it does not matter when the list is first asked for.
inline constexpr std::uint16_t kWorldCellsInRandomOrder = kWorld + 3;
// GasGrid's constructor: cycleIndexDiffusion = Rand.Range(0, area / 2).
// Entity 0, at the tick the map is made.
inline constexpr std::uint16_t kWorldGasGridCycleStart = kWorld + 4;
// GasGrid.TryDiffuseGases: the GenList.Shuffle of the four cardinal
// directions, three draws for each cell with enough tox gas, rot stink or
// deadlife dust to diffuse. Entity 0; one stream for all of a tick's
// diffusion, in visiting order.
inline constexpr std::uint16_t kWorldGasDiffusion = kWorld + 5;
// CompProjectileInterceptor.PostPostMake: startedChargingTick = TicksGame +
// Rand.Range(0, chargeIntervalTicks) for a comp with a charge interval.
// Entity: the new thing's id.
inline constexpr std::uint16_t kWorldInterceptorChargeStart = kWorld + 6;
// Combat Extended's WeatherTracker.MapComponentTick, every 250 ticks: the
// wind's new target direction (when it has reached the last) and its turn
// toward it. Entity 0.
inline constexpr std::uint16_t kWorldCeWind = kWorld + 7;

// PowerNet.PowerNetTick, one stream per net keyed by its first transmitter.
inline constexpr std::uint16_t kWorldPowerNet = kWorld + 8;

}  // namespace rwsim::rng_purpose
