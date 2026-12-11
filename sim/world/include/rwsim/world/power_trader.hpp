#pragma once

// RimWorld.CompPowerTrader without power nets. Building::power_on (thing.hpp)
// holds CompPowerTrader.PowerOn: make_thing starts it as a powered net leaves
// it, the scenario may set it before finalize_init, and set_power_on changes
// it during a fight.

#include <string_view>

#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

struct Building;
struct Thing;

// Whether a comp of the class is a CompPowerTrader: the class or one of its
// subclasses (the CompPowerPlant family). CompPowerBattery and
// CompPowerTransmitter are not among them.
bool is_power_trader_class(std::string_view comp_class);

// Whether the def has a CompPowerTrader, which ThingWithComps.GetComp<CompPowerTrader> finds.
bool has_power_trader(const ThingDef& def);

// FlickUtility.WantsToBeOn. CompLightball and CompLoudspeaker
// (CompAutoPowered.WantsToBeOn) want power only in a ritual, which the sim does
// not model. A switch (CompFlickable.SwitchIsOn) and a schedule
// (CompSchedule.Allowed) are folded into Building::power_on: in the game they
// turn PowerOn off with themselves (CompPowerTrader.ReceiveCompSignal), and
// every vanilla glower with either has a CompPowerTrader.
bool wants_to_be_on(const Thing& thing);

// The CompPowerTrader.PowerOn setter, for power that changes during a fight.
// When the value changes it sets Building::power_on and broadcasts PowerTurnedOn
// or PowerTurnedOff (ThingWithComps.BroadcastCompSignal) to the receivers that
// act in a fight: the building's CompGlower relights (CompGlower.UpdateLit).
// Throws std::logic_error for a building without a CompPowerTrader, and for
// turning on one that does not want to be on, where the game warns and leaves
// the flag on without the signal. A breakdown (CompBreakdownable), whose
// warning the game also gives, is scenario state: the scenario keeps a broken
// building off.
void set_power_on(Building& building, bool power_on);

// CompPowerTrader.powerLastOutputted, which decides whether running out of fuel
// turns the power off (CompPowerTrader.ReceiveCompSignal). Without power nets
// it keeps the value CompPowerTrader.SetUpPowerVars gives it at spawn: whether
// the comp's basePowerConsumption is at most 0, true for a generator and false
// for a consumer. docs/ARCHITECTURE.md (World, Decisions) shows why the later
// outputs and the power upgrades of every vanilla def with fuel leave it so.
// Throws std::logic_error for a building without a CompPowerTrader.
bool power_last_outputted(const Building& building);

}  // namespace rwsim
