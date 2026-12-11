#pragma once

// Combat Extended's projectiles (CombatExtended.ProjectileCE and BulletCE): a
// thing whose class derives from ProjectileCE, with its ProjectileCeState
// (combat/combat_state.hpp). It flies a 3D arc from the muzzle (ce_trajectory),
// and every tick tests the cells between its last and new position against
// the projectile shields and the vertical extent (ce_collision) of what stands
// there: walls stop it below their height, partial cover below its fill, a
// pawn by its standing, crouching or lying body. The first thing whose bounds
// the segment crosses is hit; a shot that comes down to the ground (or the
// arc's end for the lerped flight) hits what is in the cell below the cell's
// highest cover, else the ground. BulletCE.Impact then applies the damage
// with CE's sharp or blunt penetration on the body height it struck
// (CollisionVertical.GetCollisionBodyHeight) through Thing.TakeDamage.

#include <string>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/target.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat::ce {

// The arguments of ProjectileCE.Launch(launcher, origin, shotAngle,
// shotRotation, shotHeight, shotSpeed, equipment, distance); only
// ProjectileCE_Bursting reads the distance (its timed fuse).
struct CeLaunchParams {
  Thing* launcher = nullptr;
  Vector2 origin;
  float shot_angle = 0.0f;
  float shot_rotation = 0.0f;
  float shot_height = 0.0f;
  float shot_speed = -1.0f;
  Thing* equipment = nullptr;
  float distance = -1.0f;
};

// Throws std::logic_error unless flying and hitting a projectile of the def is
// ported: a BulletCE (not the instant LaserBeamCE), with
// ProjectilePropertiesCE, a lerped or ballistic trajectory and a damage def.
// The explosive classes (ProjectileCE_Explosive and its subclasses,
// ProjectileCE_Bursting, ProjectileCE_HeightFuse, ProjectileCE_SpawnsThing
// and the rest) are refused: CE's explosions are not ported.
void require_supported_projectile(const ThingDef& projectile_def);
// Why flying and hitting a projectile of the def is not ported, the message
// require_supported_projectile throws; empty when it is.
std::string projectile_refusal(const ThingDef& projectile_def);

// ProjectileCE.Launch on a spawned projectile: the arc's fields, the
// ballistic draws (ballisticCoefficient, mass and diameter RandomInRange, no
// draw for a fixed range), ignoreRoof for a shot fired at or above wall
// height from under a roof, the landing point of the arc, the initial
// velocity (whose magnitude becomes the shot speed), the flight time and the
// starting exact position (origin at shot height).
void launch(World& world, Thing& projectile, const CeLaunchParams& params, Rand& rand);

// ProjectileCE.Tick for a spawned projectile, every tick (TickerType Normal):
// a landed one does nothing; else it moves one tick along its trajectory,
// leaves the map (destroyed) or checks the shields and the cells crossed for
// a collision (CheckForCollisionBetween), and impacts something once it comes
// down (ShouldCollideWithSomething). A projectile that flies overhead (the
// flare gun's ProjectileCE_Flare) crosses no cell's things: a high shield
// absorbs it, and where it comes down a thick roof stops it and a thin one
// falls in. A flare past the middle of its way flares at 30 or lower on a 0.2
// chance a tick, leaving a burning Flare (flare_tick_interval) where it is.
void projectile_tick(World& world, Thing& projectile);

// CombatExtended.Flare.TickInterval, for the burning flare a ProjectileCE_Flare
// leaves: its smoke and glow motes and its landing glow are drawing, and it
// burns out (Destroy) at the first TickInterval its Progress, the ticks since
// it spawned over BURN_TICKS (35 seconds), reaches 0.99. While spawned its
// CompGlower lights the glow grid (radius 17); its CompHeatPusherPowered
// pushes heat, which the sim does not model.
void flare_tick_interval(World& world, Thing& flare);

// ProjectileCE.DamageAmount and PenetrationAmount (the weapon's
// RangedWeapon_DamageMultiplier and RangedWeapon_ArmorPenetrationMultiplier;
// armorPenetrationSharp for a Sharp damage def, armorPenetrationBlunt else;
// the ballistic worker scales them by the speed and energy left), and the
// DamageInfo BulletCE.Impact applies: the damage def, amount and penetration,
// ExactRotation's yaw, the launcher, the projectile's def as the weapon, the
// intended target and InstigatorGuilty (not a drafted pawn's).
float damage_amount(const World& world, const Thing& projectile);
float penetration_amount(const World& world, const Thing& projectile);
DamageInfo damage_info(const World& world, const Thing& projectile);

// ProjectileCE.ExactPosition and the setter's Position update: the cell
// under the exact position while it is on the map.
void set_exact_position(Thing& projectile, Vector3 position);

}  // namespace rwsim::combat::ce
