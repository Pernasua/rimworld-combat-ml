#pragma once

// Combat Extended's projectile physics (Projectiles/TrajectoryWorkers and
// ProjectilePropertiesCE): gravity, the angle and rotation a shot is fired
// at, the flight time and range of the arc, and the two trajectory workers
// the pack's projectiles use. LerpedTrajectoryWorker (every projectile of the
// pack) moves the projectile along the straight line from origin to the
// arc's landing point by the share of the flight time gone, at the arc's
// height for the tick, rounded to three decimals; BallisticsTrajectoryWorker
// integrates a velocity with gravity and fuel. Speeds are in cells per
// second, angles in radians off the ground, rotations in degrees clockwise
// from north.

#include <optional>

#include "rwsim/core/types.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {
struct ProjectileProperties;
struct ProjectilePropertiesCE;
}  // namespace rwsim

namespace rwsim::combat::ce {

// ProjectilePropertiesCE.TrajectoryWorker: the trajectoryWorker type, else
// lerpPosition ("false" for ballistics), else the lerped worker.
enum class TrajectoryWorkerKind { Lerped, Ballistics };

// The CE part of a projectile def's properties; throws std::logic_error for a
// def without ProjectilePropertiesCE.
const ProjectilePropertiesCE& props_ce(const ThingDef& projectile_def);

// ProjectilePropertiesCE.TrajectoryWorker. Throws std::logic_error for a
// worker the pack does not use (homing, smart rockets).
TrajectoryWorkerKind trajectory_worker(const ProjectilePropertiesCE& props);

// ProjectilePropertiesCE.Gravity (CE_Utility.GravityConst * gravityFactor),
// GravityPerWidth (over MetersPerCellWidth) and GravityPerHeight (over
// MetersPerCellHeight), and TickToTruePos (tickToTruePos, else the larger of
// 3 and CeilToInt(600 / speed)).
double gravity(const ProjectilePropertiesCE& props);
float gravity_per_width(const ProjectilePropertiesCE& props);
float gravity_per_height(const ProjectilePropertiesCE& props);
int tick_to_true_pos(const ProjectileProperties& props);

// The worker's ShotAngle: BaseTrajectoryWorker.TryFindShotAngle (an instant
// projectile's straight angle; else the low arc, the high one for a
// projectile that flies overhead, at speed or the def's speed), 45 degrees
// when no arc reaches; BallisticsTrajectoryWorker with speedGain or fuelTicks
// first turns the speed into the flight's average speed.
float shot_angle(const ProjectileProperties& props, Vector3 source, Vector3 target, std::optional<float> speed);
// BaseTrajectoryWorker.ShotRotation: (-90 + atan2(dz, dx) in degrees) % 360.
float shot_rotation(Vector3 source, Vector3 target);
// BaseTrajectoryWorker.GetFlightTime in seconds: when the arc from
// shot_height comes down to 0.
float flight_time(float shot_angle, float shot_speed, float gravity_per_width, float shot_height);
// CE_Utility.MaxProjectileRange: the arc's landing distance.
float max_projectile_range(float shot_height, float shot_speed, float shot_angle, float gravity_per_width);
// BaseTrajectoryWorker.GetInitialVelocity in cells per tick.
Vector3 initial_velocity(float shot_speed, float rotation, float angle);
// LerpedTrajectoryWorker.GetHeightAtTicks: the arc's height after ticks,
// Math.Round to three decimals.
float height_at_ticks(float shot_height, float shot_speed, float shot_angle, int ticks, float gravity_per_width);
// LerpedTrajectoryWorker.Vec2Position.
Vector2 lerp_position(Vector2 origin, Vector2 destination, float starting_ticks_to_impact, int ticks);

}  // namespace rwsim::combat::ce
