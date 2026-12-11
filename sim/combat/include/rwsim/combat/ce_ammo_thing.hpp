#pragma once

// Combat Extended's ammunition stacks cooking off (CE 1.6.7.4.0):
// CombatExtended.AmmoThing, the class of CE's rounds and grenades. A spawned
// stack of a round that can cook off or detonate (its AmmoDef's
// cookOffProjectile or detonateProjectile) that takes external violence
// (fire, blasts) gets rounds to cook off, which then go one by one; a stack
// that would be killed detonates at once. Settings.realisticCookOff is on,
// so a cooking round launches no projectile (its flash and sounds are
// effects); a round with a CompExplosiveCE or a detonateProjectile may
// explode. The count is the stack's AmmoThingState (combat/combat_state.hpp).

#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat::ce {

// AmmoThing.CanCookOffOrDetonate: the def is an AmmoDef with a
// cookOffProjectile or a detonateProjectile.
bool can_cook_off_or_detonate(const Thing& ammo);
// AmmoThing.IsCookingOff: rounds left to cook off on a stack that can.
bool is_cooking_off(const Thing& ammo);

// AmmoThing.PreApplyDamage after ThingWithComps': unabsorbed external
// violence (DamageDef.ExternalViolenceFor) on a spawned stack that can cook
// off adds RoundToInt(stackLimit * amount / HitPoints * Rand.Range(1, 2) for
// a smallVolume def, else Rand.Range(0, 1)) rounds to cook off while the
// stack survives the hit; a hit that would kill it detonates the whole
// stack (TryDetonate(stackCount)) unless a CompExplosive with
// explodeOnKilled does that. Draws on the stack's kCeCookOff stream.
void ammo_thing_pre_apply_damage(World& world, Thing& ammo, const DamageInfo& dinfo, bool absorbed);

// AmmoThing.TickInterval: for each tick of the delta, with rounds left, the
// chance of rounds left over stackLimit that one goes
// (TryLaunchCookOffProjectile, else TryDetonate: TryDetonate draws its 0.75
// chance unless the stack is at full hit points, where CE's int division
// makes it 0, then CompExplosiveCE.Explode or the first CompFragments, and the
// detonateProjectile's GenExplosionCE blast, each scaled by stackCount^0.333
// for a whole stack); a round gone leaves the stack one smaller, the last
// destroys it (DestroyMode.KillFinalize). Settings.enableAmmoSystem is on, so
// no stack destroys itself (ShouldDestroy).
void ammo_thing_tick_interval(World& world, Thing& ammo, int delta);

}  // namespace rwsim::combat::ce
