#include "rwsim/combat/ce_trajectory.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/thing_defs.hpp"

namespace rwsim::combat::ce {

namespace {

// GenTicks.TicksPerRealSecond.
constexpr int kTicksPerRealSecond = 60;

// Math.Round(double, digits) with MidpointRounding.ToEven (the reference
// source's InternalRound: scale by the power of ten, round, scale back).
double round_digits(double value, int digits) {
  const double power = std::pow(10.0, digits);
  if (std::fabs(value) >= 1e16) return value;
  return std::nearbyint(value * power) / power;
}

// BaseTrajectoryWorker.TryFindShotAngle: nothing when the arc cannot reach.
std::optional<float> try_find_shot_angle(const ProjectileProperties& props, Vector3 source, Vector3 target,
                                         std::optional<float> speed) {
  const ProjectilePropertiesCE& ce = *props.ce;
  const float target_height = target.y;
  const float shot_height = source.y;
  const Vector2 new_target_loc(target.x, target.z);
  const Vector2 source_v2(source.x, source.z);
  if (ce.is_instant) return mathf::atan2(target_height - shot_height, (new_target_loc - source_v2).magnitude());
  const float s = speed.has_value() ? *speed : props.speed;
  const float g = gravity_per_width(ce);
  const float height_difference = target_height - shot_height;
  const float range = (new_target_loc - source_v2).magnitude();
  const float square_root_check = mathf::sqrt(
      mathf::pow(s, 4.0f) - g * (g * mathf::pow(range, 2.0f) + 2.0f * height_difference * mathf::pow(s, 2.0f)));
  if (std::isnan(square_root_check)) return std::nullopt;
  return mathf::atan((mathf::pow(s, 2.0f) + (props.fly_overhead ? 1.0f : -1.0f) * square_root_check) / (g * range));
}

// BaseTrajectoryWorker.ShotAngle: the arc, or 45 degrees when it cannot
// reach (the game logs a warning).
float base_shot_angle(const ProjectileProperties& props, Vector3 source, Vector3 target, std::optional<float> speed) {
  if (const std::optional<float> angle = try_find_shot_angle(props, source, target, speed)) return *angle;
  return 45.0f * mathf::kDeg2Rad;
}

}  // namespace

const ProjectilePropertiesCE& props_ce(const ThingDef& projectile_def) {
  if (!projectile_def.projectile.has_value() || projectile_def.projectile->ce == nullptr) {
    throw std::logic_error(projectile_def.def_name + " has no ProjectilePropertiesCE");
  }
  return *projectile_def.projectile->ce;
}

TrajectoryWorkerKind trajectory_worker(const ProjectilePropertiesCE& props) {
  if (!props.trajectory_worker.empty()) {
    if (props.trajectory_worker == "BallisticsTrajectoryWorker") return TrajectoryWorkerKind::Ballistics;
    if (props.trajectory_worker == "LerpedTrajectoryWorker") return TrajectoryWorkerKind::Lerped;
    throw std::logic_error("Combat Extended's " + props.trajectory_worker +
                           " is not ported (docs/ARCHITECTURE.md, Combat Extended shooting, Deferred)");
  }
  if (!props.lerp_position.empty()) {
    // lerpPosition.ToLower().Trim() == "false".
    std::string value;
    for (const char c : props.lerp_position) {
      if (c != ' ' && c != '\t' && c != '\n' && c != '\r') value += static_cast<char>(std::tolower(c));
    }
    return value == "false" ? TrajectoryWorkerKind::Ballistics : TrajectoryWorkerKind::Lerped;
  }
  return TrajectoryWorkerKind::Lerped;
}

double gravity(const ProjectilePropertiesCE& props) {
  return static_cast<double>(kGravityConst * props.gravity_factor);
}

float gravity_per_width(const ProjectilePropertiesCE& props) {
  return static_cast<float>(gravity(props)) / kMetersPerCellWidth;
}

float gravity_per_height(const ProjectilePropertiesCE& props) {
  return static_cast<float>(gravity(props)) / kMetersPerCellHeight;
}

int tick_to_true_pos(const ProjectileProperties& props) {
  const ProjectilePropertiesCE& ce = *props.ce;
  if (ce.tick_to_true_pos.has_value()) return *ce.tick_to_true_pos;
  return mathf::max(3, mathf::ceil_to_int(600.0f / props.speed));
}

float shot_angle(const ProjectileProperties& props, Vector3 source, Vector3 target, std::optional<float> speed) {
  const ProjectilePropertiesCE& ce = *props.ce;
  if (trajectory_worker(ce) == TrajectoryWorkerKind::Lerped) return base_shot_angle(props, source, target, speed);
  // BallisticsTrajectoryWorker.ShotAngle: a thrust (speedGain over fuelTicks)
  // turns the speed into the flight's average speed over the 3D distance.
  const float d = (target - source).magnitude();
  const float initial_speed = speed.has_value() ? *speed : props.speed;
  const float acceleration = ce.speed_gain;
  const float fuel_limit = static_cast<float>(ce.fuel_ticks) / static_cast<float>(kTicksPerRealSecond);
  if (acceleration == 0.0f && fuel_limit == 0.0f) return base_shot_angle(props, source, target, speed);
  const float d_accel = initial_speed * fuel_limit + 0.5f * acceleration * fuel_limit * fuel_limit;
  if (d_accel < d) {
    const float final_speed = initial_speed + acceleration * fuel_limit;
    const float d_remaining = d - d_accel;
    const float time = fuel_limit + d_remaining / final_speed;
    return base_shot_angle(props, source, target, d / time);
  }
  const float a = acceleration / 2.0f;
  const float b = initial_speed;
  const float c = -d;
  const float discriminant = b * b - 4.0f * a * c;
  const float time = (-b + mathf::sqrt(discriminant)) / (2.0f * a);
  return base_shot_angle(props, source, target, d / time);
}

float shot_rotation(Vector3 source, Vector3 target) {
  const Vector3 w = target - source;
  return std::fmod(-90.0f + mathf::kRad2Deg * mathf::atan2(w.z, w.x), 360.0f);
}

float flight_time(float shot_angle, float shot_speed, float gravity_per_width, float shot_height) {
  // The positive root of (g/2)t^2 - v0y t - h0 = 0.
  return (mathf::sin(shot_angle) * shot_speed +
          mathf::sqrt(mathf::pow(mathf::sin(shot_angle) * shot_speed, 2.0f) + 2.0f * gravity_per_width * shot_height)) /
         gravity_per_width;
}

float max_projectile_range(float shot_height, float shot_speed, float shot_angle, float gravity_per_width) {
  // A fragment fired from the ground opts out early.
  if (shot_height < 0.001f) {
    return (mathf::pow(shot_speed, 2.0f) / gravity_per_width) * mathf::sin(2.0f * shot_angle);
  }
  return ((shot_speed * mathf::cos(shot_angle)) / gravity_per_width) *
         (shot_speed * mathf::sin(shot_angle) +
          mathf::sqrt(mathf::pow(shot_speed * mathf::sin(shot_angle), 2.0f) + 2.0f * gravity_per_width * shot_height));
}

Vector3 initial_velocity(float shot_speed, float rotation, float angle) {
  rotation = (rotation + 90.0f) * mathf::kDeg2Rad;
  const float ss = shot_speed / static_cast<float>(kTicksPerRealSecond);
  return {mathf::cos(rotation) * mathf::cos(angle) * ss, mathf::sin(angle) * ss,
          mathf::sin(rotation) * mathf::cos(angle) * ss};
}

float height_at_ticks(float shot_height, float shot_speed, float shot_angle, int ticks, float gravity_per_width) {
  const float seconds = static_cast<float>(ticks) / static_cast<float>(kTicksPerRealSecond);
  const float height =
      shot_height + shot_speed * mathf::sin(shot_angle) * seconds - (gravity_per_width * seconds * seconds) / 2.0f;
  return static_cast<float>(round_digits(static_cast<double>(height), 3));
}

Vector2 lerp_position(Vector2 origin, Vector2 destination, float starting_ticks_to_impact, int ticks) {
  return Vector2::lerp_unclamped(origin, destination, static_cast<float>(ticks) / starting_ticks_to_impact);
}

}  // namespace rwsim::combat::ce
