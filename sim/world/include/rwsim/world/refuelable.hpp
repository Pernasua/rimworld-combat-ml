#pragma once

// RimWorld.CompRefuelable. Building::fuel (thing.hpp) holds CompRefuelable.fuel:
// make_thing fills it to CompRefuelable.Initialize's level, the scenario may
// set it before finalize_init, and shots use it up through consume_fuel. The
// burn over time and refuelling are deferred.

namespace rwsim {

struct Building;
class World;

// CompRefuelable.HasFuel: more than none and at least minimumFueledThreshold.
// The sim's map is not in a vacuum biome, so ThingComp_VacuumAware.InVacuum,
// which HasFuel reads for a def that does not function in vacuum, is false.
// Throws std::logic_error for a building without a CompRefuelable.
bool has_fuel(const Building& building);

// CompRefuelable.ConsumeFuel, which Verb.TryCastNextBurstShot calls with the
// verb's consumeFuelPerShot after each shot and its consumeFuelPerBurst after
// the burst. A mortar barrel (fuelIsMortarBarrel) does not wear down under the
// classic mortars difficulty setting, and an empty tank stays empty; otherwise
// the fuel drops by amount, and at 0 or below it becomes 0 and
// CompRefuelable.Notify_RanOutOfFuel runs: a destroyOnNoFuel building is
// destroyed (DestroyMode.Vanish), then the RanOutOfFuel signal reaches the
// building's comps in the def's order (ThingWithComps.BroadcastCompSignal).
// The CompPowerTrader turns the power off when it last outputted power
// (power_last_outputted, power_trader.hpp), so a generator stops and a
// consumer keeps its power, and the CompGlower relights (CompGlower.UpdateLit).
// Throws std::logic_error for a building without a CompRefuelable, and for a
// mortar barrel when world.difficulty (Find.Storyteller.difficulty) is null.
void consume_fuel(World& world, Building& building, float amount);

}  // namespace rwsim
