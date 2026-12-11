#pragma once

// Verse.Projectile and its subclasses: launch, flight, free interception,
// impact. A projectile is a spawned world Projectile (world/thing.hpp) whose
// ProjectileState combat owns; the class its def names decides the impact:
// RimWorld.Bullet and Beam (damage), Verse.Projectile_Explosive (an explosion,
// at once or after the fuse once landed), Projectile_DoomsdayRocket (a bomb
// and three fire explosions), Spark and FireArrow (a fire on the cell),
// Projectile_SpawnsThing (a building on the cell) and Projectile_Liquid
// (damage to every other thing of the cell: acid, firefoam). Other classes
// are rejected at launch.

#include <optional>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat {

// VerbUtility.InterceptChanceFactorFromDistance: 0 within 5 cells of the
// origin (squared horizontal distance to the cell centre at most 25), 1 from
// 12 (144), InverseLerp between.
float intercept_chance_factor_from_distance(Vector3 origin, Cell c);

// Thing.DrawPos. A pawn's is Pawn_DrawTracker.DrawPos at rest: its tweened
// root (the pather's position toward the next cell by MovePercentage, with
// the crawl easing) at the pawn def's altitude plus SeededYOffset; the
// frame-rate tween, jitter, lean and collision offsets are visual and left
// out (docs/ARCHITECTURE.md, Combat approximations). A spawned item's is
// GenThing.ItemCenterAt (its place among the cell's items), a Combat
// Extended projectile's its trajectory worker's ExactPosToDrawPos; other
// things use GenThing.TrueCenter.
Vector3 draw_pos(const World& world, const Thing& thing);
// GenThing.TrueCenter(loc, rot, size, altitude): the footprint's centre at the altitude.
Vector3 true_center(Cell loc, Rot4 rotation, IntVec2 size, float altitude);

// ProjectileProperties.GetDamageAmount(weapon) and GetArmorPenetration(weapon)
// for the projectile def, with the weapon's RangedWeapon multiplier stats.
int projectile_damage_amount(const World& world, const ThingDef& projectile_def, const Thing* weapon);
float projectile_armor_penetration(const World& world, const ThingDef& projectile_def, const Thing* weapon);

// Throws std::logic_error unless launching and impacting a projectile of the
// def is ported: the classes above (and Projectile_Liquid, which lays no
// terrain), flying low, with a damage def (a Spark has none).
void require_supported_projectile(const ThingDef& projectile_def);
// Whether require_supported_projectile accepts the def.
bool projectile_supported(const ThingDef& projectile_def);

// Projectile.HitFlags, StartingTicksToImpact, ExactPosition (Beam.ExactPosition
// for a beam) and ExactRotation's yaw (Quaternion.LookRotation of the flight
// direction, eulerAngles.y in degrees from 0 to 360).
ProjectileHitFlags hit_flags(const Projectile& projectile);
float starting_ticks_to_impact(const Projectile& projectile);
Vector3 exact_position(const Projectile& projectile);
float exact_rotation_yaw(const Projectile& projectile);

// The arguments of Projectile.Launch.
struct LaunchParams {
  Thing* launcher = nullptr;
  Vector3 origin;
  LocalTarget used_target;
  LocalTarget intended_target;
  ProjectileHitFlags hit_flags = ProjectileHitFlags::All;
  bool prevent_friendly_fire = false;
  Thing* equipment = nullptr;
  const ThingDef* target_cover_def = nullptr;
  // Optional live-replay overrides (unset outside `rw_live_replay --lock-stochastic`).
  int locked_live_id = -1;
  std::optional<Vector3> locked_destination;
  std::optional<int> locked_ticks_to_impact;
};

// Projectile.Launch on a spawned projectile: the fields, the stopping power,
// the equipment's def and quality, the destination (the used target's cell
// centre plus Gen.RandomHorizontalVector(0.3), two draws from rand) and the
// ticks to impact. A Beam impacts at once (Beam.Launch).
void launch(World& world, Projectile& projectile, const LaunchParams& params, Rand& rand);

// Projectile.TickInterval: the flight of delta ticks, the free intercept
// checks along it and the impact once ticksToImpact runs out; then
// Projectile_Explosive's fuse, which burns by the delta from the impact tick on
// and explodes the projectile at 0.
void projectile_tick_interval(World& world, Projectile& projectile, int delta);

}  // namespace rwsim::combat
