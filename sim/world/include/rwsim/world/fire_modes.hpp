#pragma once

// CombatExtended.CompFireModes on a weapon or a turret's gun: the fire and aim
// modes its def offers (InitAvailableFireModes) and the modes a new comp
// starts in (ResetModes), which make_thing gives the weapon's FireModesState
// (combat/combat_state.hpp).

#include <vector>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

// CompFireModes.InitAvailableFireModes for a def with CompProperties_FireModes,
// against the burstShotCount of its VerbTracker.PrimaryVerb (its first primary
// verb): AutoFire when that burst is above 1 or noSingleShot; BurstFire when
// aimedBurstShotCount is above 1 and below that burst (the game logs a warning
// otherwise); SingleFire unless noSingleShot. Aim modes: AimedShot, then
// Snapshot and SuppressFire unless noSnapshot. Throws std::logic_error for a
// def without the comp or without a primary verb in its verbs.
std::vector<FireMode> available_fire_modes(const ThingDef& def);
std::vector<AimMode> available_aim_modes(const ThingDef& def);

// A new comp's modes (newComp set, so ResetModes runs): the first available
// fire mode (AutoFire when none is), the def's aiAimMode whether or not it is
// available, and TargettingMode automatic (the field's initializer).
FireModesState make_fire_modes_state(const ThingDef& def);

}  // namespace rwsim
