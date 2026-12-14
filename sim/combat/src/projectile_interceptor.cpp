// RimWorld.CompProjectileInterceptor.

#include "rwsim/combat/projectile_interceptor.hpp"

#include <stdexcept>

#include "internal.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/dormancy.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim::combat {
namespace {

ProjectileInterceptorState& state_of(Thing& thing) {
  interceptor_props(thing);
  if (!thing.interceptor.has_value()) throw std::logic_error(describe(thing) + " has no interceptor state");
  return *thing.interceptor;
}

const ProjectileInterceptorState& state_of(const Thing& thing) {
  interceptor_props(thing);
  if (!thing.interceptor.has_value()) throw std::logic_error(describe(thing) + " has no interceptor state");
  return *thing.interceptor;
}

// Vector2 arithmetic on the (x, z) plane in Unity's float order.
struct Flat {
  float x = 0.0f;
  float y = 0.0f;
};
Flat flat(Vector3 v) { return {v.x, v.z}; }
Flat operator-(Flat a, Flat b) { return {a.x - b.x, a.y - b.y}; }
Flat operator+(Flat a, Flat b) { return {a.x + b.x, a.y + b.y}; }
Flat operator*(Flat a, float d) { return {a.x * d, a.y * d}; }
float dot(Flat a, Flat b) { return a.x * b.x + a.y * b.y; }
float sqr_magnitude(Flat a) { return a.x * a.x + a.y * a.y; }

// GenGeo.IntersectLineCircle: the closest point of the segment to the centre
// lies within the radius.
bool intersect_line_circle(Flat center, float radius, Flat line_a, Flat line_b) {
  const Flat to_center = center - line_a;
  const Flat along = line_b - line_a;
  const float length_squared = dot(along, along);
  float t = dot(to_center, along) / length_squared;
  if (t < 0.0f) {
    t = 0.0f;
  } else if (t > 1.0f) {
    t = 1.0f;
  }
  const Flat closest = along * t + line_a - center;
  return dot(closest, closest) <= radius * radius;
}

// GenGeo.IntersectLineCircleOutline: a segment wholly inside the circle does
// not cross its outline.
bool intersect_line_circle_outline(Flat center, float radius, Flat line_a, Flat line_b) {
  const bool a_inside = sqr_magnitude(line_a - center) <= radius * radius;
  const bool b_inside = sqr_magnitude(line_b - center) <= radius * radius;
  if (a_inside && b_inside) return false;
  return intersect_line_circle(center, radius, line_a, line_b);
}

bool is_emp(const DamageDef* def) { return def != nullptr && def->def_name == "EMP"; }

// DamageInfo(def, amount): the constructor draws the angle,
// Rand.RangeInclusive(0, 359), for its default angle of -1.
DamageInfo damage_info(const DamageDef* def, float amount, Rand& rand) {
  DamageInfo dinfo;
  dinfo.def = def;
  dinfo.amount = amount;
  dinfo.angle = static_cast<float>(rand.range_inclusive(0, 359));
  return dinfo;
}

}  // namespace

void break_shield_emp(World& world, Thing& thing, DamageInfo dinfo) {
  const CompProperties_ProjectileInterceptor& props = interceptor_props(thing);
  dinfo.amount = static_cast<float>(props.disarmed_by_emp_for_ticks) / 30.0f;
  detail::stun_notify_damage_applied(world, thing, state_of(thing).stunner, dinfo);
}

void break_shield_hitpoints(World& world, Thing& thing, const DamageInfo& dinfo) {
  detail::stun_notify_damage_applied(world, thing, state_of(thing).stunner, dinfo);
}

const CompProperties_ProjectileInterceptor& interceptor_props(const Thing& thing) {
  const auto* props = thing.def->comp_properties<CompProperties_ProjectileInterceptor>();
  if (props == nullptr) throw std::logic_error(describe(thing) + " has no CompProjectileInterceptor");
  if (props->comp_class != "CompProjectileInterceptor") {
    throw std::logic_error(props->comp_class + " of " + describe(thing) +
                           " is deferred (docs/ARCHITECTURE.md, Deferred (combat))");
  }
  return *props;
}

int interceptor_hit_points_max(const Thing& thing) {
  return state_of(thing).max_hit_points_override.value_or(interceptor_props(thing).hit_points);
}

bool interceptor_on_cooldown(const World& world, const Thing& thing) {
  return world.tick() < state_of(thing).last_intercept_ticks + interceptor_props(thing).cooldown_ticks;
}

bool interceptor_charging(const World& world, const Thing& thing) {
  const int started = state_of(thing).started_charging_tick;
  return started >= 0 && world.tick() > started;
}

int interceptor_charging_ticks_left(const World& world, const Thing& thing) {
  const int started = state_of(thing).started_charging_tick;
  if (started < 0) return 0;
  return mathf::max(started + interceptor_props(thing).charge_duration_ticks - world.tick(), 0);
}

int interceptor_remaining_ticks(const World& world, const Thing& thing) {
  return state_of(thing).activated_tick + interceptor_props(thing).active_duration - world.tick();
}

bool interceptor_active(const World& world, const Thing& thing) {
  const ProjectileInterceptorState& state = state_of(thing);
  const CompProperties_ProjectileInterceptor& props = interceptor_props(thing);
  if (interceptor_on_cooldown(world, thing) || interceptor_charging(world, thing) || state.stunner.stunned() ||
      state.shut_down || state.current_hit_points == 0 || !thing.spawned) {
    return false;
  }
  if (props.activated && world.tick() > state.activated_tick + props.active_duration) return false;
  return comp_can_be_dormant_awake(world, thing);
}

bool intercepts_projectile(const CompProperties_ProjectileInterceptor& props, const Projectile& projectile) {
  return intercepts_projectile(props, *projectile.def);
}

bool intercepts_projectile(const CompProperties_ProjectileInterceptor& props, const ThingDef& projectile_def) {
  const bool fly_overhead = projectile_def.projectile.has_value() && projectile_def.projectile->fly_overhead;
  if (props.intercept_ground_projectiles && props.intercept_air_projectiles) return true;
  if (props.intercept_ground_projectiles) return !fly_overhead;
  if (props.intercept_air_projectiles) return fly_overhead;
  return false;
}

bool check_intercept(World& world, Thing& thing, Projectile& projectile, Vector3 last_exact_pos,
                     Vector3 new_exact_pos, Rand& rand) {
  const CompProperties_ProjectileInterceptor& props = interceptor_props(thing);
  ProjectileInterceptorState& state = state_of(thing);
  const ProjectileProperties& projectile_props = *projectile.def->projectile;
  const Vector3 center = thing.position.to_vector3_shifted();
  const float reach = props.radius + projectile_props.speed / 100.0f + 0.1f;
  const float dx = new_exact_pos.x - center.x;
  const float dz = new_exact_pos.z - center.z;
  if (dx * dx + dz * dz > reach * reach) return false;
  if (!interceptor_active(world, thing)) return false;
  if (!intercepts_projectile(props, projectile)) return false;
  const Thing* launcher = projectile.projectile.launcher;
  if (launcher == nullptr && !props.intercept_non_hostile_projectiles) return false;
  if (thing.faction != kNoFaction && launcher != nullptr) {
    const Faction* faction = world.find_faction(thing.faction);
    if (launcher->spawned && !hostile_to(world, *launcher, faction)) return false;
    if (!launcher->spawned && !hostile_to(world.find_faction(launcher->faction), faction)) return false;
  }
  if (!props.intercept_outgoing_projectiles &&
      sqr_magnitude(flat(center) - flat(last_exact_pos)) <= props.radius * props.radius) {
    return false;
  }
  if (!intersect_line_circle_outline(flat(center), props.radius, flat(last_exact_pos), flat(new_exact_pos))) {
    return false;
  }
  state.last_intercept_ticks = world.tick();
  bool emp = is_emp(projectile_props.damage_def);
  for (const ExtraDamage& extra : projectile_props.extra_damages) {
    if (is_emp(extra.def)) {
      emp = true;
      break;
    }
  }
  if (emp && props.disarmed_by_emp_for_ticks > 0) {
    const DamageDef& emp_def = world.pack().get<DamageDef>("EMP");
    break_shield_emp(world, thing, damage_info(&emp_def, static_cast<float>(emp_def.default_damage), rand));
  }
  if (state.current_hit_points > 0) {
    state.current_hit_points -= projectile_damage_amount(world, *projectile.def, projectile.projectile.equipment);
    if (state.current_hit_points < 0) state.current_hit_points = 0;
    if (state.current_hit_points == 0) {
      state.started_charging_tick = world.tick();
      // BreakShieldHitpoints: the break effecter is visual.
      const DamageDef* def = projectile_props.damage_def;
      const float break_amount = def != nullptr ? static_cast<float>(def->default_damage) : 0.0f;
      detail::stun_notify_damage_applied(world, thing, state.stunner, damage_info(def, break_amount, rand));
      return true;
    }
  }
  return true;
}

void interceptor_comp_tick(World& world, Thing& thing) {
  const CompProperties_ProjectileInterceptor& props = interceptor_props(thing);
  ProjectileInterceptorState& state = state_of(thing);
  const int now = world.tick();
  const int hit_points_max = interceptor_hit_points_max(thing);
  if (hit_points_max > 0 && interceptor_charging_ticks_left(world, thing) == 0) {
    if (state.current_hit_points == 0 && props.hit_points_restore_instantly_after_charge) {
      state.current_hit_points = hit_points_max;
    }
    // HitPointsPerInterval is 1 (only the gravship shield overrides it).
    if (gen::is_hash_interval_tick(now, thing.id, props.recharge_hit_points_interval_ticks)) {
      state.current_hit_points = mathf::clamp(state.current_hit_points + 1, 0, hit_points_max);
    }
    if (state.started_charging_tick > 0) state.started_charging_tick = -1;
  }
  if (props.activated && !interceptor_charging(world, thing) && now == state.activated_tick + props.active_duration) {
    state.started_charging_tick = now;
  }
  // ReactivatedThisTick only spawns the reactivation effecter.
  if (props.charge_interval_ticks > 0 && now >= state.started_charging_tick + props.charge_duration_ticks) {
    state.started_charging_tick += props.charge_interval_ticks;
  }
  detail::stun_handler_tick(state.stunner, thing);
  // The active sound's sustainer is sound.
}

void interceptor_post_pre_apply_damage(World& world, Thing& thing, const DamageInfo& dinfo) {
  // Harmony_CompProjectileInterceptor_PostPreApplyDamage: under Combat
  // Extended only an active shield hears the damage.
  if (world.ruleset() == Ruleset::CombatExtended && !interceptor_active(world, thing)) return;
  if (is_emp(dinfo.def) && interceptor_props(thing).disarmed_by_emp_for_ticks > 0) {
    break_shield_emp(world, thing, dinfo);
  }
}

void interceptor_activate(World& world, Thing& thing) { state_of(thing).activated_tick = world.tick(); }

void interceptor_deactivate(World& world, Thing& thing) {
  ProjectileInterceptorState& state = state_of(thing);
  state.activated_tick = world.tick() - interceptor_props(thing).active_duration;
  state.started_charging_tick = world.tick();
}

}  // namespace rwsim::combat
