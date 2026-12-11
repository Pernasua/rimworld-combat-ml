#pragma once

// RimWorld.CompExplosive on any thing whose def has CompProperties_Explosive
// (Thing::explosive): items such as chemfuel, grenades and shells, buildings
// such as IEDs, turrets and generators, and the pawns that carry one. Damage
// starts the wick or detonates the thing (take_damage runs the comp's
// PostPreApplyDamage and PostPostApplyDamage), comps_tick burns the wick down,
// and destroying the thing detonates it when the def explodes on being killed
// or destroyed (notify_comps_post_destroy).

#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat {

// CompProperties_Explosive.explosiveDamageType after ResolveReferences, which
// makes a missing one Bomb. Throws for a thing without the comp.
const DamageDef& explosive_damage_type(const World& world, const Thing& thing);

// CompExplosive.ExplosiveRadius: explosiveRadius, plus sqrt((stack - 1) *
// explosiveExpandPerStackcount) for a stack and sqrt(fuel *
// explosiveExpandPerFuel) for a refuelable thing.
float explosive_radius(const Thing& thing);

// CompExplosive.CanEverExplodeFromDamage: always below a 1e-5
// chanceNeverExplodeFromDamage, else the thing id's seeded Rand.Value against
// it; CompExplosivePowered never once its CompMechPowerCell is depleted.
bool can_ever_explode_from_damage(const Thing& thing);

// CompExplosive.StartWick: unless burning or of radius 0, lights the wick for
// wickTicks.RandomInRange (the thing's kExplosive stream) and warns the pawns
// near it (GenExplosion.NotifyNearbyPawnsOfDangerousExplosive, every faction).
void start_wick(World& world, Thing& thing, Thing* instigator = nullptr);
// CompExplosive.StopWick.
void stop_wick(Thing& thing);

// CompExplosive.Detonate: unless ignore_unspawned, only for a thing spawned or
// held by one; the explosion's instigator is the stored instigator unless it is
// hostile to the non-player owner (else the thing itself); a refuelable thing
// spends its fuel; the thing is killed when its radius reaches
// destroyThingOnExplosionSize; then GenExplosion.DoExplosion at its held
// position with the comp's properties.
void detonate(World& world, Thing& thing, bool ignore_unspawned = false);

}  // namespace rwsim::combat
