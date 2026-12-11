// Combat Extended's projectiles: CombatExtended.ProjectileCE (launch, flight,
// collision and impact) and BulletCE (the damage it applies), with the
// lerped trajectory worker every bullet of the pack flies on
// (combat/ce_projectile.hpp).

#include "rwsim/combat/ce_projectile.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_explosion.hpp"
#include "rwsim/combat/ce_lighting.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/ce_trajectory.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/explosion.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/dotnet_sort.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_bounds.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/region.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/things_tracker.hpp"

namespace rwsim::combat::ce {

namespace {

// GenTicks.TicksPerRealSecond.
constexpr float kTicksPerRealSecond = 60.0f;
// AmmoUtility.ExplosiveArmorPenetrationMultiplier: a projectile explosion's
// penetration per point of damageAmountBase (GetExplosionArmorPenetration).
constexpr float kExplosiveArmorPenetrationMultiplier = 0.4f;
// ProjectileCE.collisionCheckSize.
constexpr int kCollisionCheckSize = 5;
// ProjectileCE_Flare.FLYOVER_FLARING_HEIGHT and FLYOVER_FLARING_CHANCE.
constexpr float kFlyoverFlaringHeight = 30.0f;
constexpr float kFlyoverFlaringChance = 0.2f;

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("Combat Extended's projectiles require World.stats");
  return *world.stats;
}

const ProjectileProperties& props_of(const Thing& projectile) { return *projectile.def->projectile; }

// Vector3Utility.InBounds (GenGrid.InBounds of a Vector3).
bool in_bounds(Vector3 v, const Map& map) {
  const IntVec2 size = map.size();
  return v.x >= 0.0f && v.z >= 0.0f && v.x < static_cast<float>(size.x) && v.z < static_cast<float>(size.z);
}

// ProjectileCE.ShotLine: the ray from LastPos through ExactPosition, made at
// its first use in a flight tick and kept for the rest of the tick.
Ray shot_line(ProjectileCeState& state) {
  if (state.shot_line_tick != state.flight_ticks) {
    const Ray ray(state.last_pos, state.exact_position - state.last_pos);
    state.shot_line_origin = ray.origin;
    state.shot_line_direction = ray.direction;
    state.shot_line_tick = state.flight_ticks;
  }
  Ray ray(state.shot_line_origin, Vector3(0.0f, 0.0f, 1.0f));
  ray.direction = state.shot_line_direction;
  return ray;
}

// The damage def: ProjectileCE.damageDefOverride, which only a weapon trait
// sets, else the projectile's.
const DamageDef& damage_def_of(const Thing& projectile) { return *props_of(projectile).damage_def; }

// ProjectileCE.InstigatorGuilty: not a drafted pawn's.
bool instigator_guilty(const ProjectileCeState& state) {
  const Pawn* pawn = state.launcher != nullptr ? as_pawn(*state.launcher) : nullptr;
  return pawn == nullptr || !pawn->drafted;
}

// ExactRotation.eulerAngles.y: Quaternion.AngleAxis(shotRotation,
// Vector3.down)'s yaw, -shotRotation brought into Unity's euler range
// (Quaternion.MakePositive flips below -0.0001 radians).
float exact_rotation_yaw(const ProjectileCeState& state) {
  constexpr float kNegativeFlip = -0.0001f * mathf::kRad2Deg;
  constexpr float kPositiveFlip = 360.0f + kNegativeFlip;
  float yaw = std::fmod(-state.shot_rotation, 360.0f);
  if (yaw < kNegativeFlip) {
    yaw += 360.0f;
  } else if (yaw > kPositiveFlip) {
    yaw -= 360.0f;
  }
  return yaw;
}

// A DamageInfo whose angle argument was ExactRotation's yaw: the constructor
// draws one for a negative yaw (Rand.RangeInclusive(0, 359)).
float damage_angle(const ProjectileCeState& state, Rand& rand) {
  const float yaw = exact_rotation_yaw(state);
  if (yaw < 0.0f) return static_cast<float>(rand.range_inclusive(0, 359));
  return yaw;
}

// ProjectileCE.damageAmount, the cached int amount DamageAmount scales.
int base_damage_amount(const World& world, const Thing& projectile) {
  return projectile_damage_amount(world, *projectile.def, state_of(projectile).equipment);
}

// DamageDefExtensionCE of the projectile's damage def, defaults without one.
DamageDefExtensionCE damage_extension(const DamageDef& def) {
  const auto* extension = def.mod_extension<DamageDefExtensionCE>();
  return extension != nullptr ? *extension : DamageDefExtensionCE{};
}

// ---- Collision ---------------------------------------------------------------

void impact(World& world, Thing& projectile, Thing* hit_thing, Rand& rand);

// ProjectileCE.CanCollideWith: the thing's bounds cross this tick's flight.
bool can_collide_with(World& world, Thing& projectile, Thing& thing, float& dist) {
  ProjectileCeState& state = state_of(projectile);
  dist = -1.0f;
  // globalTargetInfo is invalid for every projectile in the sim.
  if (&thing == state.launcher && !state.can_target_self) return false;
  const Bounds bounds = bounds_for(world, &thing);
  if (!bounds.intersect_ray(shot_line(state), dist)) return false;
  if (bounds.contains(state.last_pos) || bounds.contains(state.exact_position)) return true;
  return dist * dist <= (state.exact_position - state.last_pos).sqr_magnitude();
}

// ProjectileCE.TryCollideWith: a hit where the flight crosses the thing's
// bounds; a plant is hit only by a chance seeded with the tick and its id.
bool try_collide_with(World& world, Thing& projectile, Thing& thing, Rand& rand) {
  float dist = 0.0f;
  if (!can_collide_with(world, projectile, thing, dist)) return false;
  ProjectileCeState& state = state_of(projectile);
  if (thing.kind == ThingKind::Plant) {
    if (thing.position == state.last_pos.to_cell()) return false;
    // Trees near the shooter (its own cover) are seldom hit.
    const float accuracy_factor =
        props_of(projectile).always_free_intercept
            ? 1.0f
            : (thing.position - state.origin_iv3).length_horizontal() / 40.0f * state.accuracy_factor;
    const float chance = thing.def->fill_percent * accuracy_factor;
    // Rand.ChanceSeeded(chance, thing.HashOffsetTicks()).
    bool hit = chance >= 1.0f;
    if (chance > 0.0f && chance < 1.0f) {
      SeededRand seeded(gen::hash_offset_ticks(world.tick(), static_cast<int>(thing.id)));
      hit = seeded.value() < chance;
    }
    if (!hit) return false;
  }
  const Vector3 point = shot_line(state).get_point(dist);
  // A point off the map logs an error in the game (OffMapOrigin is false for
  // every projectile the sim launches) and the hit goes on.
  set_exact_position(projectile, point);
  state.landed = true;
  impact(world, projectile, &thing, rand);
  return true;
}

// ProjectileCE.TryCollideWithRoof.
bool try_collide_with_roof(World& world, Thing& projectile, Cell cell, Rand& rand) {
  ProjectileCeState& state = state_of(projectile);
  const RoofDef* roof = world.map().roof_grid().roof_at(cell);
  if (roof == nullptr || state.ignore_roof) return false;
  const Bounds bounds = bounds_for_roof(cell, roof);
  float dist = 0.0f;
  const Ray ray = shot_line(state);
  if (!bounds.intersect_ray(ray, dist)) return false;
  if (dist * dist > (state.exact_position - state.last_pos).sqr_magnitude()) return false;
  set_exact_position(projectile, ray.get_point(dist));
  state.landed = true;
  impact(world, projectile, nullptr, rand);
  return true;
}

// ProjectileCE.HasMidStepPawnAdjacent: a moving pawn around the cell drawn off
// its registered cell.
bool has_mid_step_pawn_adjacent(const World& world, Cell cell) {
  const Map& map = world.map();
  for (int x = -1; x <= 1; ++x) {
    for (int z = -1; z <= 1; ++z) {
      const Cell c = cell + Cell(x, z);
      if (!c.in_bounds(map.size())) continue;
      const Pawn* pawn = gen_grid::get_first_pawn(c, map);
      if (pawn != nullptr && pawn->spawned && pawn->pather.moving &&
          draw_pos(world, *pawn).to_cell() != pawn->position) {
        return true;
      }
    }
  }
  return false;
}

void add_distinct(std::vector<Thing*>& list, Thing* thing) {
  if (std::ranges::find(list, thing) == list.end()) list.push_back(thing);
}

// Rot4.FromAngleFlat: north below 45 degrees, then east, south, west.
int rot_from_angle_flat(float angle) {
  angle = genmath::positive_mod(angle, 360.0f);
  if (angle < 45.0f) return 0;
  if (angle < 135.0f) return 1;
  if (angle < 225.0f) return 2;
  if (angle < 315.0f) return 3;
  return 0;
}

// ProjectileCE.CheckCellForCollision.
bool check_cell_for_collision(World& world, Thing& projectile, Cell cell, Rand& rand) {
  ProjectileCeState& state = state_of(projectile);
  const Map& map = world.map();
  bool roof_checked = false;
  // A pawn mid-step makes the cell it walks into look empty, so a moving
  // neighbour keeps the cell in the check.
  if (highest_cover_at(world, cell) < mathf::min(state.last_pos.y, state.exact_position.y) &&
      !has_mid_step_pawn_adjacent(world, cell)) {
    return false;
  }
  std::vector<Thing*> candidates;
  for (Thing* thing : map.thing_grid().things_list_at_fast(cell)) {
    if (as_pawn(*thing) != nullptr || thing->def->fillage() != FillCategory::None) add_distinct(candidates, thing);
  }
  // The pawns of a box around the cell, seven cells across the shot line and
  // three along it (south and west fold to north and east).
  int rot = rot_from_angle_flat(state.shot_rotation);
  if (rot > 1) rot = (rot + 2) % 4;
  const int half_across = kCollisionCheckSize / 2 + 1;
  const int half_along = 1;
  const bool horizontal = rot == 1;
  const int extent_x = horizontal ? half_along : half_across;
  const int extent_z = horizontal ? half_across : half_along;
  for (int x = cell.x - extent_x; x <= cell.x + extent_x; ++x) {
    for (int z = cell.z - extent_z; z <= cell.z + extent_z; ++z) {
      const Cell c(x, z);
      if (c == cell || !c.in_bounds(map.size())) continue;
      for (Thing* thing : map.thing_grid().things_list_at_fast(c)) {
        if (as_pawn(*thing) != nullptr) add_distinct(candidates, thing);
      }
    }
  }
  if (state.last_pos.y > kWallCollisionHeight) {
    if (try_collide_with_roof(world, projectile, cell, rand)) return true;
    roof_checked = true;
  }
  // SortBy: List.Sort by the squared distance of the DrawPos from LastPos.
  const Vector3 last = state.last_pos;
  struct Keyed {
    Thing* thing;
    float key;
  };
  std::vector<Keyed> keyed;
  keyed.reserve(candidates.size());
  for (Thing* thing : candidates) keyed.push_back({thing, (draw_pos(world, *thing) - last).sqr_magnitude()});
  dotnet::sort(keyed, [](const Keyed& a, const Keyed& b) { return dotnet::compare_to(a.key, b.key); });
  const Vector3 origin_center = state.origin_iv3.to_vector3_shifted();
  for (const Keyed& entry : keyed) {
    Thing& thing = *entry.thing;
    if (thing.projectile_ce.has_value()) continue;
    if ((&thing == state.launcher || &thing == state.mount) && !state.can_target_self) continue;
    // The minimum collision distance from DrawPos, as the hitbox test.
    if (&thing == state.intended_target.thing || props_of(projectile).always_free_intercept ||
        (draw_pos(world, thing) - origin_center).magnitude_horizontal() >= state.min_collision_distance) {
      float dist = 0.0f;
      if (!can_collide_with(world, projectile, thing, dist)) continue;
      // BlockerRegistry's callbacks along the line to the thing: no
      // compatibility module registers one.
      if (try_collide_with(world, projectile, thing, rand)) return true;
    }
  }
  return !roof_checked && try_collide_with_roof(world, projectile, cell, rand);
}

// CE_Utility.IntersectionPoint: where the segment from p1 to p2 crosses the
// circle (a sphere when spherical) of the radius around center; nothing for
// a segment wholly inside it or one that misses it.
bool intersection_point(Vector3 p1, Vector3 p2, Vector3 center, float radius, std::array<Vector3, 2>& sect,
                        bool spherical) {
  const float rad_sq = radius * radius;
  Vector3 lp1 = p1 - center;
  Vector3 lp2 = p2 - center;
  if (!spherical) {
    lp1.y = 0.0f;
    lp2.y = 0.0f;
  }
  const float lp1_sq = lp1.sqr_magnitude();
  const float lp2_sq = lp2.sqr_magnitude();
  Vector3 displacement;
  float displacement_sq = 0.0f;
  if (lp1_sq < rad_sq) {
    if (lp2_sq < rad_sq) return false;
    displacement = lp2 - lp1;
    displacement_sq = displacement.sqr_magnitude();
  } else {
    displacement = lp2 - lp1;
    displacement_sq = displacement.sqr_magnitude();
    if (lp2_sq > rad_sq) {
      const float length = mathf::sqrt(displacement_sq);
      const Vector3 direction = displacement / length;
      const float projection = -lp1.x * direction.x - lp1.y * direction.y - lp1.z * direction.z;
      if (projection <= 0.0f || projection >= length) return false;
      const Vector3 closest = lp1 + (projection / length) * displacement;
      if (closest.sqr_magnitude() > rad_sq) return false;
    }
  }
  const float a = displacement_sq;
  const float b = 2.0f * (displacement.x * lp1.x + displacement.y * lp1.y + displacement.z * lp1.z);
  const float c = lp1_sq - rad_sq;
  const float det = b * b - 4.0f * a * c;
  // The game logs an error for a negative determinant here.
  if (det < 0.0f) return false;
  const float sqrt_det = mathf::sqrt(det);
  const float mu1 = (-b + sqrt_det) / (2.0f * a);
  const float mu2 = (-b - sqrt_det) / (2.0f * a);
  sect[0] = Vector3(p1.x + mu1 * displacement.x, p1.y + mu1 * displacement.y, p1.z + mu1 * displacement.z);
  sect[1] = Vector3(p1.x + mu2 * displacement.x, p1.y + mu2 * displacement.y, p1.z + mu2 * displacement.z);
  return true;
}

// ProjectileCE.CheckIntercept for one projectile shield.
bool check_intercept(World& world, Thing& projectile, Thing& interceptor, Rand& rand) {
  ProjectileCeState& state = state_of(projectile);
  const CompProperties_ProjectileInterceptor& props = interceptor_props(interceptor);
  ProjectileInterceptorState& shield = *interceptor.interceptor;
  const ProjectileProperties& projectile_props = props_of(projectile);
  // Position.ToVector3ShiftedWithAltitude(0.5).
  const Vector3 shield_position(static_cast<float>(interceptor.position.x) + 0.5f, 0.5f,
                                static_cast<float>(interceptor.position.z) + 0.5f);
  const float radius = props.radius;
  const float block_radius = radius + projectile_props.speed / 100.0f + 0.1f;
  Vector3 new_exact_pos = state.exact_position;
  if ((new_exact_pos - shield_position).sqr_magnitude() > block_radius * block_radius) return false;
  if (!interceptor_active(world, interceptor)) return false;
  const bool overhead = projectile_props.fly_overhead;
  if ((overhead && !props.intercept_air_projectiles) || (!overhead && !props.intercept_ground_projectiles)) {
    return false;
  }
  if ((state.launcher == nullptr || !hostile_to(world, *state.launcher, interceptor)) &&
      !props.intercept_non_hostile_projectiles) {
    return false;
  }
  if (!props.intercept_outgoing_projectiles && (shield_position - state.last_pos).sqr_magnitude() <= radius * radius) {
    return false;
  }
  std::array<Vector3, 2> sect;
  if (!intersection_point(state.last_pos, new_exact_pos, shield_position, radius, sect,
                          props.intercept_air_projectiles && overhead)) {
    return false;
  }
  // OrderBy (stable) the squared distance from OriginIV3.ToVector3().
  const Vector3 origin = state.origin_iv3.to_vector3();
  new_exact_pos = (origin - sect[1]).sqr_magnitude() < (origin - sect[0]).sqr_magnitude() ? sect[1] : sect[0];
  set_exact_position(projectile, new_exact_pos);
  state.landed = true;
  shield.last_intercept_ticks = world.tick();
  const ProjectilePropertiesCE& ce = props_ce(*projectile.def);
  // ProjectileCE.DamageDef, which a ProjectileCE_SpawnsThing (the turret
  // pack's grenade) does not have.
  const DamageDef* damage_def = props_of(projectile).damage_def;
  if (shield.current_hit_points < 0) {
    // An EMP round may break a shield without hit points (empShieldBreakChance
    // is 1 by default, so any round passes the roll).
    const bool lucky = rand.chance(ce.emp_shield_break_chance);
    if (lucky && props.disarmed_by_emp_for_ticks > 0) {
      const DamageDef* emp = nullptr;
      if (damage_def != nullptr && damage_def->def_name == "EMP") {
        emp = damage_def;
      } else {
        for (const SecondaryDamage& secondary : ce.secondary_damage) {
          if (secondary.def != nullptr && secondary.def->def_name == "EMP") {
            emp = secondary.def;
            break;
          }
        }
      }
      if (emp != nullptr) {
        DamageInfo dinfo;
        dinfo.def = emp;
        dinfo.amount = static_cast<float>(emp->default_damage);
        dinfo.angle = static_cast<float>(rand.range_inclusive(0, 359));
        break_shield_emp(world, interceptor, dinfo);
        shield.current_hit_points = 0;
        shield.started_charging_tick = world.tick();
      }
    }
  }
  if (shield.current_hit_points > 0) {
    // def.projectile.damageDef.GetModExtension raises the game's
    // NullReferenceException for a projectile without a damage def, which
    // TickList.Tick catches (Simulation::tick), the projectile left landed.
    if (damage_def == nullptr) {
      throw GameNullReference("ProjectileCE.CheckIntercept of " + describe(projectile) +
                              ", which has no damageDef, at a shield with hit points");
    }
    float secondary_amount = 0.0f;
    const DamageDefExtensionCE extension = damage_extension(*damage_def);
    float multiplier = ce.shield_damage_multiplier;
    if (damage_def->mod_extension<DamageDefExtensionCE>() != nullptr &&
        extension.shield_damage_multiplier > multiplier) {
      multiplier = extension.shield_damage_multiplier;
    }
    for (const SecondaryDamage& secondary : ce.secondary_damage) {
      const auto* secondary_extension = secondary.def->mod_extension<DamageDefExtensionCE>();
      const bool counts =
          secondary.def->harms_health ||
          (secondary_extension != nullptr && secondary_extension->secondary_damage_shield_override);
      if (counts && rand.chance(secondary.chance)) {
        float secondary_multiplier = secondary.shield_damage_multiplier;
        if (secondary_extension != nullptr && secondary_extension->shield_damage_multiplier != secondary_multiplier) {
          secondary_multiplier = secondary_extension->shield_damage_multiplier;
        }
        secondary_amount += static_cast<float>(secondary.amount) * secondary_multiplier;
      }
    }
    const float cached = static_cast<float>(base_damage_amount(world, projectile));
    const float shield_damage = damage_amount(world, projectile) * multiplier;
    int total = mathf::floor_to_int(shield_damage + secondary_amount);
    if (rand.value() > shield_damage - cached) ++total;
    shield.current_hit_points -= total;
    if (shield.current_hit_points <= 0) {
      shield.current_hit_points = 0;
      shield.started_charging_tick = world.tick();
      DamageInfo dinfo;
      dinfo.def = damage_def;
      dinfo.amount = static_cast<float>(total);
      dinfo.angle = static_cast<float>(rand.range_inclusive(0, 359));
      break_shield_hitpoints(world, interceptor, dinfo);
      return true;
    }
  }
  // The blocked projectile's effecter is visual.
  return true;
}

// The cells GenSight.PointsOnLineOfSight gives between two cells, each once,
// with both ends, in the order List.Sort leaves them by the squared horizontal
// distance of their centres from `from`.
std::vector<Cell> sorted_line_cells(Cell a, Cell b, Vector3 from) {
  std::vector<Cell> cells;
  for (const Cell cell : gen_sight::points_on_line_of_sight(a, b)) {
    if (std::ranges::find(cells, cell) == cells.end()) cells.push_back(cell);
  }
  if (std::ranges::find(cells, a) == cells.end()) cells.push_back(a);
  if (std::ranges::find(cells, b) == cells.end()) cells.push_back(b);
  dotnet::sort(cells, [from](Cell x, Cell y) {
    return dotnet::compare_to((x.to_vector3_shifted() - from).magnitude_horizontal_squared(),
                              (y.to_vector3_shifted() - from).magnitude_horizontal_squared());
  });
  return cells;
}

// ProjectileCE.RayCastSuppression: the pawns near this tick's flight from the
// muzzle (the last cell) to the destination, in front of it but not behind,
// less those within SuppressionRadius of the muzzle (LINQ's Except: each
// pawn once, in the first sequence's order), each through ApplySuppression.
void ray_cast_suppression(World& world, Thing& projectile, Cell muzzle, Cell destination) {
  if (muzzle == destination) return;
  const ProjectilePropertiesCE& ce = props_ce(*projectile.def);
  if (ce.suppression_factor <= 0.0f || ce.airborne_suppression_factor <= 0.0f) return;
  const ThingsTracker* tracker = world.map().things_tracker();
  if (tracker == nullptr) throw std::logic_error("Combat Extended's suppression needs the map's ThingsTracker");
  const auto radius = static_cast<float>(kSuppressionRadius);
  const std::vector<Thing*> near = tracker->pawns_near_segment(muzzle, destination, radius, false, true);
  const std::vector<Thing*> excluded = tracker->pawns_in_range_of(muzzle, radius);
  std::vector<Thing*> yielded;
  for (Thing* thing : near) {
    if (std::ranges::find(excluded, thing) != excluded.end() || std::ranges::find(yielded, thing) != yielded.end()) {
      continue;
    }
    yielded.push_back(thing);
    if (Pawn* pawn = as_pawn(*thing)) apply_suppression(world, projectile, *pawn);
  }
}

// ProjectileCE.CheckForCollisionBetween: the projectile shields, then each
// cell between the last and the new position, then the intended target pawn
// at its draw position, then the suppression of the pawns along the flight.
bool check_for_collision_between(World& world, Thing& projectile, Rand& rand) {
  ProjectileCeState& state = state_of(projectile);
  const Map& map = world.map();
  const Cell last_cell = state.last_pos.to_cell();
  const Cell new_cell = state.exact_position.to_cell();
  const std::vector<Thing*>& interceptors =
      map.lister_things().things_in_group(ThingRequestGroup::ProjectileInterceptor);
  for (std::size_t i = 0; i < interceptors.size(); ++i) {
    if (!check_intercept(world, projectile, *interceptors[i], rand)) continue;
    // A high shield absorbs a projectile that flies overhead without
    // detonating it; any other impacts where the shield stopped it (an
    // explosive with a fuse lands there).
    if (props_of(projectile).fly_overhead) {
      destroy(world, projectile);
      return true;
    }
    state.landed = true;
    impact(world, projectile, nullptr, rand);
    return true;
  }
  // BlockerRegistry.CheckForCollisionBetweenCallback: no compatibility module.
  if (state.ticks_to_impact < 0 || props_of(projectile).fly_overhead) return false;
  if (!last_cell.in_bounds(map.size()) || !new_cell.in_bounds(map.size())) return false;
  bool collided = false;
  Cell suppression_end = new_cell;
  for (const Cell cell : sorted_line_cells(last_cell, new_cell, state.last_pos)) {
    if (check_cell_for_collision(world, projectile, cell, rand)) {
      suppression_end = cell;
      collided = true;
      break;
    }
  }
  // A moving pawn's grid entry lags on its old cell, so the intended target is
  // tested at its draw position too.
  Thing* intended = state.intended_target.thing;
  if (!collided && intended != nullptr && as_pawn(*intended) != nullptr && intended != state.launcher &&
      intended != state.mount && try_collide_with(world, projectile, *intended, rand)) {
    collided = true;
  }
  // The suppression of the pawns along this tick's flight, hit or not: the
  // height is the end's (an impact's point), SuppressionRadius being no exact
  // limit.
  if (state.exact_position.y <= static_cast<float>(kSuppressionRadius)) {
    ray_cast_suppression(world, projectile, last_cell, suppression_end);
  }
  return collided;
}

// ProjectileCE.ImpactSomething: a projectile that flies overhead ends on a
// roof first, destroyed by a thick one (its sound aside), collapsing a thin
// one over a cell whose edifice is not full (RoofCollapserImmediate); then, in
// a cell whose cover stands above the flight, its first pawn, then its pawns
// and things with fill; else the ground.
void impact_something(World& world, Thing& projectile, Rand& rand) {
  ProjectileCeState& state = state_of(projectile);
  // BlockerRegistry.ImpactSomethingCallback: no compatibility module.
  const Cell pos = state.exact_position.to_cell();
  if (props_of(projectile).fly_overhead && detail::overhead_impact_blocked(world, pos, rand)) {
    destroy(world, projectile);
    return;
  }
  const Map& map = world.map();
  if (highest_cover_at(world, pos) > mathf::min(state.last_pos.y, state.exact_position.y)) {
    if (Pawn* pawn = gen_grid::get_first_pawn(pos, map);
        pawn != nullptr && try_collide_with(world, projectile, *pawn, rand)) {
      return;
    }
    std::vector<Thing*> list;
    for (Thing* thing : map.thing_grid().things_list_at(pos)) {
      if (as_pawn(*thing) != nullptr || thing->def->fillage() != FillCategory::None) list.push_back(thing);
    }
    for (Thing* thing : list) {
      if (try_collide_with(world, projectile, *thing, rand)) return;
    }
  }
  set_exact_position(projectile, state.exact_position);
  state.landed = true;
  impact(world, projectile, nullptr, rand);
}

// Vector2Utility.AngleTo, in degrees.
float angle_to(Vector2 a, Vector2 b) { return mathf::atan2(-(b.y - a.y), b.x - a.x) * 57.29578f; }

// The comps of the def whose properties are T, in comp order
// (ThingWithComps.GetComps).
template <class T>
std::vector<const T*> comps_of(const ThingDef& def) {
  std::vector<const T*> result;
  for (const Poly<CompProperties>& comp : def.comps) {
    if (comp == nullptr) continue;
    if (const auto* props = comp->as<T>()) result.push_back(props);
  }
  return result;
}

// ProjectileCE.Impact: the impact clamor, the pre-explosion spawn on the
// projectile's cell on its roll, then at the impact point (moved half a cell
// back off a cell edge it sits on while flying south or west, so the blast
// is in the cell hit) the fragments of a projectile without CompExplosiveCE,
// its explosion (GenExplosionCE.DoExplosion: FloorToInt(DamageAmount), 0.4
// MPa a point of damageAmountBase, the equipment's def as the weapon and the
// projectile's as the projectile, the flight's bearing from the origin, the
// impact height) and its comp's (CompExplosiveCE.Explode with the projectile
// as the instigator), the suppression of the pawns around a blast below
// SuppressionRadius and the DangerTracker's danger radius, or for a
// projectile without a blast the DangerTracker's mark on its cell, then
// Destroy. The flecks of ImpactFleckThrower (Settings.enableExtraEffects),
// the explosion and landed effecters and the detonation motes are drawing.
void base_impact(World& world, Thing& projectile, Thing* hit_thing, Rand& rand) {
  ProjectileCeState& state = state_of(projectile);
  if (world.listener != nullptr) world.listener->impact_clamor(world, projectile);
  const ProjectileProperties& props = props_of(projectile);
  std::vector<Thing*> ignored_things;
  if (projectile.position.is_valid() && props.pre_explosion_spawn_chance > 0.0f &&
      props.pre_explosion_spawn_thing_def != nullptr && rand.value() < props.pre_explosion_spawn_chance) {
    // Settings.enableAmmoSystem is on, so an AmmoDef qualifies too.
    const ThingDef& spawn_def = *props.pre_explosion_spawn_thing_def;
    if (spawn_def.category == ThingCategory::Filth && gen_grid::walkable(projectile.position, world.map())) {
      detail::try_make_explosion_filth(world, spawn_def, projectile.position, 1, rand);
    } else if (spawn_def.category != ThingCategory::Filth || detail::is_incendiary_fuel(spawn_def)) {
      // Settings.reuseNeolithicProjectiles (on): one of the def (an arrow, bolt
      // or pilum, or a puddle on a cell nobody walks), forbidden
      // (Settings.forbiddenNeolithicProjectiles, on), placed near the first
      // stack of its def in the impact cell's region with room, else near the
      // cell (GenPlace.TryPlaceThing Near, whose failure the game ignores),
      // and ignored by the blast. Filth the sim does not make
      // (docs/ARCHITECTURE.md, Deferred (combat)) is left out.
      Thing& reusable = make_thing(world, &spawn_def);
      reusable.stack_count = 1;
      set_forbidden(reusable, true);
      const Map& map = world.map();
      Cell at = projectile.position;
      if (const Region* region = region_at(projectile.position, map)) {
        for (const Thing* existing : region->lister_things().things_of_def(&spawn_def)) {
          if (existing->stack_count < existing->def->stack_limit) {
            at = existing->position;
            break;
          }
        }
      }
      static_cast<void>(try_place_thing(world, reusable, at, ThingPlaceMode::Near));
      // A puddle placed runs Filth's and IncendiaryFuel's SpawnSetup.
      if (reusable.filth.has_value() && reusable.spawned) detail::filth_spawn_setup(world, reusable, rand);
      ignored_things.push_back(&reusable);
    }
  }
  Vector3 explode_pos = state.exact_position;
  const Ray line = shot_line(state);
  if (line.direction.x < 0.0f && mathf::approximately(explode_pos.x, static_cast<float>(static_cast<int>(explode_pos.x)))) {
    explode_pos.x -= 0.5f;
  }
  if (line.direction.z < 0.0f && mathf::approximately(explode_pos.z, static_cast<float>(static_cast<int>(explode_pos.z)))) {
    explode_pos.z -= 0.5f;
  }
  // explodePos.ToIntVec3() is always valid (IntVec3(Vector3) sets y to 0),
  // and the sim's maps have no Space terrain (detonateInSpace).
  const bool exploding_comp = projectile.def->comp_properties<CompProperties_ExplosiveCE>() != nullptr;
  if (!exploding_comp) {
    for (const CompProperties_Fragments* fragments : comps_of<CompProperties_Fragments>(*projectile.def)) {
      throw_fragments(world, projectile, *fragments, explode_pos, state.launcher);
    }
  }
  // A weapon trait's explosion (traitExplosion) needs CompUniqueWeapon traits,
  // which no weapon has.
  const float radius = props.explosion_radius;
  const ProjectilePropertiesCE& ce = props_ce(*projectile.def);
  const auto suppression_radius = static_cast<float>(kSuppressionRadius);
  if (exploding_comp || (radius > 0.0f && props.damage_def != nullptr)) {
    float explosion_suppression_radius =
        suppression_radius + (props.apply_damage_to_explosion_cells_neighbors ? 1.5f : 0.0f);
    // A pawn the hit killed leaves its corpse ignored; the sim makes no corpses.
    static_cast<void>(hit_thing);
    // The pawns PawnsInRange gives around the blast (ThingsTracker), in turn
    // for the explosion and the comp: a pawn in both is suppressed twice.
    std::vector<Thing*> suppress_things;
    const auto pawns_in_range = [&](float range) {
      const ThingsTracker* tracker = world.map().things_tracker();
      if (tracker == nullptr) throw std::logic_error("Combat Extended's suppression needs the map's ThingsTracker");
      for (Thing* thing : tracker->pawns_in_range_of(explode_pos.to_cell(), range)) suppress_things.push_back(thing);
    };
    float danger_amount = 0.0f;
    const float direction = angle_to(state.origin, Vector2(state.exact_position.x, state.exact_position.z));
    if (radius > 0.0f) {
      CeExplosionParams params;
      params.center = explode_pos.to_cell();
      params.radius = radius;
      params.dam_type = &damage_def_of(projectile);
      params.instigator = state.launcher;
      params.dam_amount = mathf::floor_to_int(damage_amount(world, projectile));
      params.armor_penetration = static_cast<float>(props.damage_amount_base) * kExplosiveArmorPenetrationMultiplier;
      params.weapon = state.equipment_def;
      params.projectile = projectile.def;
      params.post_explosion_spawn_thing_def = props.post_explosion_spawn_thing_def;
      params.post_explosion_spawn_chance = props.post_explosion_spawn_chance;
      params.post_explosion_spawn_thing_count = props.post_explosion_spawn_thing_count;
      params.post_explosion_gas_type = props.post_explosion_gas_type;
      params.apply_damage_to_explosion_cells_neighbors = props.apply_damage_to_explosion_cells_neighbors;
      params.pre_explosion_spawn_thing_def = props.pre_explosion_spawn_thing_def;
      params.pre_explosion_spawn_chance = props.pre_explosion_spawn_chance;
      params.pre_explosion_spawn_thing_count = props.pre_explosion_spawn_thing_count;
      params.chance_to_start_fire = props.explosion_chance_to_start_fire;
      params.damage_falloff = props.explosion_damage_falloff;
      params.direction = direction;
      params.ignored_things = ignored_things;
      params.post_explosion_spawn_thing_def_water = props.post_explosion_spawn_thing_def_water;
      params.height = explode_pos.y;
      params.pre_explosion_spawn_single_thing_def = props.pre_explosion_spawn_single_thing_def;
      params.post_explosion_spawn_single_thing_def = props.post_explosion_spawn_single_thing_def;
      do_explosion(world, params);
      danger_amount = static_cast<float>(props.damage_amount_base);
      if (explode_pos.y < suppression_radius) {
        explosion_suppression_radius += radius;
        if (ce.suppression_factor > 0.0f) pawns_in_range(explosion_suppression_radius);
      }
    }
    if (exploding_comp) {
      const auto& comp = *projectile.def->comp_properties<CompProperties_ExplosiveCE>();
      danger_amount = comp.damage_amount_base;
      explode(world, projectile, &projectile, explode_pos, rand, 1.0f, direction, ignored_things);
      if (explode_pos.y < suppression_radius) {
        explosion_suppression_radius += comp.explosive_radius;
        // The comp's pawns are those within SuppressionRadius of its own
        // radius, whatever the explosion's added.
        if (ce.suppression_factor > 0.0f) pawns_in_range(suppression_radius + comp.explosive_radius);
      }
    }
    for (Thing* thing : suppress_things) {
      if (Pawn* pawn = as_pawn(*thing)) apply_suppression(world, projectile, *pawn);
    }
    if (ce.danger_factor > 0.0f) {
      notify_danger_radius_at(world, projectile.position, explosion_suppression_radius - suppression_radius,
                              danger_amount * ce.danger_factor);
    }
  } else if (ce.danger_factor > 0.0f) {
    // A projectile without a blast marks its last cell.
    notify_bullet_at(world, state.exact_position.to_cell(),
                     static_cast<float>(props.damage_amount_base) * ce.danger_factor);
  }
  destroy(world, projectile);
}

// ProjectileCE_Explosive.Impact (Projectile_FireTrail's and ProjectileCE_Flare's
// too): a pawn hit pulls the projectile onto its draw position (at the
// projectile's height); with no explosionDelay it explodes at once (the base
// impact); otherwise it lands there, its fuse lit, marks its blast's reach
// (its radius, 1.5 more with the neighbours) in the DangerTracker and warns
// the pawns of the launcher's faction around it of a dangerous explosive.
void explosive_impact(World& world, Thing& projectile, Thing* hit_thing, Rand& rand) {
  ProjectileCeState& state = state_of(projectile);
  if (hit_thing != nullptr && as_pawn(*hit_thing) != nullptr) {
    Vector3 position = draw_pos(world, *hit_thing);
    position.y = state.exact_position.y;
    set_exact_position(projectile, position);
    set_position(projectile, position.to_cell());
  }
  const ProjectileProperties& props = props_of(projectile);
  if (props.explosion_delay == 0) {
    base_impact(world, projectile, hit_thing, rand);
    return;
  }
  state.landed = true;
  state.ticks_to_detonation = props.explosion_delay;
  const float danger_factor = props_ce(*projectile.def).danger_factor;
  if (danger_factor > 0.0f) {
    notify_danger_radius_at(world, projectile.position,
                            props.explosion_radius + (props.apply_damage_to_explosion_cells_neighbors ? 1.5f : 0.0f),
                            static_cast<float>(props.damage_amount_base) * danger_factor);
    const Faction* faction = state.launcher != nullptr ? world.find_faction(state.launcher->faction) : nullptr;
    notify_nearby_pawns_of_dangerous_explosive(world, projectile, damage_def_of(projectile), faction);
  }
}

// ProjectileCE_SpawnsThing.Impact: the base impact, then the def's
// spawnsThingDef on the projectile's cell (GenSpawn.Spawn, WipeMode.Vanish),
// with the launcher's faction when the def can have one.
void spawns_thing_impact(World& world, Thing& projectile, Thing* hit_thing, Rand& rand) {
  Thing* launcher = state_of(projectile).launcher;
  base_impact(world, projectile, hit_thing, rand);
  Thing& thing = make_thing(world, props_of(projectile).spawns_thing_def);
  spawn(world, thing, projectile.position);
  if (thing.def->can_have_faction() && launcher != nullptr) set_faction(world, thing, launcher->faction);
}

// BulletCE.Impact.
void bullet_impact(World& world, Thing& projectile, Thing* hit_thing, Rand& rand, float damage_modifier = 1.0f) {
  ProjectileCeState& state = state_of(projectile);
  const Cell position = projectile.position;
  Thing* launcher = state.launcher;
  const ThingDef& def = *projectile.def;
  // A cook-off (an AmmoThing launcher) only changes the battle log.
  if (hit_thing != nullptr) {
    const ProjectilePropertiesCE& props_ce_ref = props_ce(def);
    const DamageDefExtensionCE extension = damage_extension(damage_def_of(projectile));
    DamageInfo dinfo = damage_info(world, projectile);
    dinfo.amount *= damage_modifier;
    dinfo.angle = damage_angle(state, rand);
    const BodyPartDepth depth = extension.harm_only_outside_layers ? BodyPartDepth::Outside : BodyPartDepth::Undefined;
    dinfo.height = collision_vertical(world, hit_thing).collision_body_height(state.exact_position.y);
    dinfo.depth = depth;
    if (extension.harm_only_outside_layers) {
      dinfo.height = BodyPartHeight::Undefined;
      dinfo.depth = BodyPartDepth::Outside;
    }
    static_cast<void>(take_damage(world, *hit_thing, dinfo));
    // Secondary damage for a thing that is no pawn (a pawn's is applied in
    // its damage worker, the ce-armor slice's).
    if (as_pawn(*hit_thing) == nullptr) {
      for (const SecondaryDamage& secondary : props_ce_ref.secondary_damage) {
        if (hit_thing->destroyed || !rand.chance(secondary.chance)) break;
        static_cast<void>(take_damage(world, *hit_thing, secondary_dinfo(secondary, dinfo)));
      }
    }
    // ExtraDamages: the projectile def's (a weapon trait adds none).
    for (const ExtraDamage& extra : props_of(projectile).extra_damages) {
      if (!rand.chance(extra.chance)) continue;
      DamageInfo extra_dinfo;
      extra_dinfo.def = extra.def;
      extra_dinfo.amount = extra.amount;
      extra_dinfo.armor_penetration = extra.armor_penetration;
      extra_dinfo.angle = damage_angle(state, rand);
      extra_dinfo.instigator = launcher;
      extra_dinfo.weapon = state.equipment_def;
      extra_dinfo.intended_target = state.intended_target.thing;
      extra_dinfo.instigator_guilty = instigator_guilty(state);
      static_cast<void>(take_damage(world, *hit_thing, extra_dinfo));
    }
    base_impact(world, projectile, hit_thing, rand);
  } else {
    // The ground hit's sound and flecks (in a pushed Rand state) are visual.
    base_impact(world, projectile, nullptr, rand);
  }
  // BulletCE.NotifyImpact through a vanilla Bullet of the def and launcher,
  // with the pawns' CompTacticalManager notifications.
  bullet_notify_impact(world, def, launcher, hit_thing, position);
}

// ProjectileCE_Flare.Impact, whatever it hit: a Flare (CE_ThingDefOf.Flare;
// a FlareModExtensionCE would name another, and no projectile has one) set to
// fly over from the projectile's height, which only draws, and spawned on the
// projectile's cell by Flare.SpawnSetup (GenSpawn.Spawn's other steps change
// nothing for it), then ProjectileCE_Explosive.Impact with no thing. A
// projectile ProjectileCE_Flare.Tick flares after its own flight destroyed it
// has no map: the Flare's spawn fails and the base impact finds nothing to do
// (the game logs errors), so the Flare's id is all it spends.
void flare_impact(World& world, Thing& projectile, Rand& rand) {
  state_of(projectile).landed = true;
  Thing& flare = make_thing(world, &world.pack().get<ThingDef>("Flare"));
  if (projectile.destroyed) return;
  spawn(world, flare, projectile.position);
  explosive_impact(world, projectile, nullptr, rand);
}

// ProjectileCE.Impact as the projectile's class overrides it.
void impact(World& world, Thing& projectile, Thing* hit_thing, Rand& rand) {
  if (is_a(projectile, "BulletCE")) {
    bullet_impact(world, projectile, hit_thing, rand);
  } else if (is_a(projectile, "ProjectileCE_Flare")) {
    flare_impact(world, projectile, rand);
  } else if (is_a(projectile, "ProjectileCE_Explosive")) {
    explosive_impact(world, projectile, hit_thing, rand);
  } else if (is_a(projectile, "ProjectileCE_SpawnsThing")) {
    spawns_thing_impact(world, projectile, hit_thing, rand);
  } else {
    // ProjectileCE_Bursting keeps the base.
    base_impact(world, projectile, hit_thing, rand);
  }
}

}  // namespace

ProjectileCeState& state_of(Thing& projectile) {
  if (!projectile.projectile_ce.has_value()) throw std::logic_error(describe(projectile) + " is not a ProjectileCE");
  return *projectile.projectile_ce;
}

const ProjectileCeState& state_of(const Thing& projectile) {
  if (!projectile.projectile_ce.has_value()) throw std::logic_error(describe(projectile) + " is not a ProjectileCE");
  return *projectile.projectile_ce;
}

void require_supported_projectile(const ThingDef& def) {
  if (std::string refusal = projectile_refusal(def); !refusal.empty()) throw std::logic_error(std::move(refusal));
}

std::string projectile_refusal(const ThingDef& def) {
  const auto refused = [&](const std::string& what) {
    return def.def_name + ": " + what + " (docs/ARCHITECTURE.md, Combat Extended explosives, Deferred)";
  };
  if (!def.projectile.has_value() || def.projectile->ce == nullptr) {
    return refused("a projectile without ProjectilePropertiesCE");
  }
  // BulletCE, ProjectileCE_Explosive with Projectile_FireTrail (the molotov,
  // whose trail motes draw in a pushed Rand state), ProjectileCE_Bursting,
  // ProjectileCE_SpawnsThing and the flare gun's ProjectileCE_Flare fly and
  // hit here. ProjectileCE_HeightFuse flies overhead with the mortar shells,
  // LaserBeamCE resolves a ray in its launch tick. ProjectileCE_Explosive_RL,
  // ProjectileCE_BunkerBuster, ProjectileCE_SpawnPawnkind and
  // ProjectileCE_CIWS are no projectile of a fight's weapons.
  const std::string& thing_class = def.thing_class;
  if (thing_class != "BulletCE" && thing_class != "ProjectileCE_Explosive" && thing_class != "Projectile_FireTrail" &&
      thing_class != "ProjectileCE_Bursting" && thing_class != "ProjectileCE_SpawnsThing" &&
      thing_class != "ProjectileCE_Flare" && thing_class != "LaserBeamCE") {
    return refused("Combat Extended's " + thing_class + " is not ported");
  }
  const ProjectileProperties& props = *def.projectile;
  const ProjectilePropertiesCE& ce = *props.ce;
  if (props.damage_def == nullptr && thing_class != "ProjectileCE_SpawnsThing") {
    return refused("a projectile without a damage def");
  }
  if (ce.is_instant && thing_class != "LaserBeamCE") return refused("instant projectiles require a LaserBeamCE");
  if (trajectory_worker(ce) != TrajectoryWorkerKind::Lerped) {
    return refused("BallisticsTrajectoryWorker's flight is not ported");
  }
  // ProjectileCE handles the overhead arc and roof impact for flares and
  // ordinary explosive thermal bolts. Mortar shells with a height fuse or
  // other specialized impact logic still require their own projectile class.
  if (props.fly_overhead && thing_class != "ProjectileCE_Flare" && thing_class != "ProjectileCE_Explosive") {
    return refused("overhead projectiles of this class are not ported");
  }
  if (ce.weapon_deterioration_chance > 0.0f) return refused("weapon deterioration (TryDamageWeapon) is not ported");
  // What an explosion spawns beyond filth (the deadlife and tox shells' gas
  // releasers) is deferred with Explosion.TrySpawnExplosionThing's things.
  for (const ThingDef* spawned : {props.post_explosion_spawn_thing_def, props.post_explosion_spawn_thing_def_water,
                                  props.pre_explosion_spawn_single_thing_def,
                                  props.post_explosion_spawn_single_thing_def}) {
    if (spawned != nullptr && spawned->category != ThingCategory::Filth) {
      return refused("an explosion spawning " + spawned->def_name + " is not ported");
    }
  }
  if (const auto* explosive = def.comp_properties<CompProperties_ExplosiveCE>()) {
    for (const ThingDef* spawned :
         {explosive->post_explosion_spawn_thing_def, explosive->pre_explosion_spawn_thing_def,
          explosive->pre_explosion_spawn_single_thing_def, explosive->post_explosion_spawn_single_thing_def}) {
      if (spawned != nullptr && spawned->category != ThingCategory::Filth) {
        return refused("an explosion spawning " + spawned->def_name + " is not ported");
      }
    }
    if (explosive->explosive_damage_type != nullptr) {
      if (std::string worker = detail::explosion_worker_refusal(*explosive->explosive_damage_type); !worker.empty()) {
        return worker;
      }
    }
  }
  if (props.explosion_radius > 0.0f && props.damage_def != nullptr) {
    if (std::string worker = detail::explosion_worker_refusal(*props.damage_def); !worker.empty()) return worker;
  }
  if (thing_class == "ProjectileCE_SpawnsThing" && props.spawns_thing_def == nullptr) {
    return refused("a ProjectileCE_SpawnsThing without spawnsThingDef");
  }
  return {};
}

namespace {

// ProjectileCE.Launch(launcher, origin, equipment): the origin, the arc's
// landing point, the initial velocity (whose magnitude becomes the shot
// speed), the equipment, the flight time and the starting exact position
// (origin at shot height).
void launch_from(Thing& projectile, ProjectileCeState& state, const CeLaunchParams& params) {
  state.launcher = params.launcher;
  state.origin = params.origin;
  state.origin_iv3 = Cell(static_cast<int>(params.origin.x), static_cast<int>(params.origin.y));
  const float distance =
      max_projectile_range(state.shot_height, state.shot_speed, state.shot_angle, state.gravity_per_width);
  state.destination = params.origin + Vector2(0.0f, 1.0f).rotated_by(state.shot_rotation) * distance;
  state.velocity = initial_velocity(state.shot_speed, state.shot_rotation, state.shot_angle);
  state.shot_speed = state.velocity.magnitude() * kTicksPerRealSecond;
  state.initial_speed = state.shot_speed;
  state.equipment = params.equipment;
  state.equipment_def = params.equipment != nullptr ? params.equipment->def : nullptr;
  state.starting_ticks_to_impact =
      flight_time(state.shot_angle, state.shot_speed, state.gravity_per_width, state.shot_height) * kTicksPerRealSecond;
  state.ticks_to_impact = mathf::ceil_to_int(state.starting_ticks_to_impact);
  const Vector3 start(params.origin.x, state.shot_height, params.origin.y);
  set_exact_position(projectile, start);
  state.last_pos = start;
}

// ProjectileCE_Bursting.Launch: the timed fuse, set to burst at the aimed
// distance (plus airburstDistanceOffset) over the launch speed's horizontal
// part and never before armingDelay, then the base's shot fields and the
// three-argument launch; it draws nothing and leaves the ballistic fields
// (coefficient, mass, radius, gravity) and ignoreRoof unset.
void bursting_launch(Thing& projectile, ProjectileCeState& state, const CeLaunchParams& params) {
  const ProjectileProperties& props = props_of(projectile);
  const ProjectilePropertiesCE& ce = props_ce(*projectile.def);
  const int arming_delay = ce.arming_delay;
  state.gravity_per_width = gravity_per_width(ce);
  if (params.distance > 0.0f) {
    const float cosine = mathf::cos(params.shot_angle);
    const float fuze_timing = (params.distance + ce.airburst_distance_offset) / ((params.shot_speed / 60.0f) * cosine);
    state.ticks_to_burst = static_cast<int>(fuze_timing);
  }
  if (state.ticks_to_burst < arming_delay) state.ticks_to_burst = arming_delay;
  state.shot_angle = params.shot_angle;
  state.shot_height = params.shot_height;
  state.shot_rotation = params.shot_rotation;
  state.shot_speed = mathf::max(params.shot_speed, props.speed);
  state.ticks_to_true_position = tick_to_true_pos(props);
  state.ballistic = trajectory_worker(ce) == TrajectoryWorkerKind::Ballistics;
  launch_from(projectile, state, params);
}

}  // namespace

void ray_cast(World& world, Thing& projectile, const CeLaunchParams& params, float range, float spread_degrees,
              Rand& rand) {
  // ProjectileCE.RayCast walks the straight ray one cell-length at a time.
  // Unlike a traveling projectile it tests the sampled cell's thing list
  // against the whole ray, in grid order, with the close-cover exemption.
  constexpr float kAperture = 0.03f;
  constexpr float kBarrelLength = 0.9f;  // LaserGunDef's default, also used by ordinary equipment.
  constexpr float kHalfPi = static_cast<float>(3.14159 / 2.0);
  const float rotation = params.shot_rotation * mathf::kDeg2Rad + kHalfPi;
  const float cosine = mathf::cos(params.shot_angle);
  const Vector3 origin(params.origin.x, params.shot_height, params.origin.y);
  const Ray ray(origin, Vector3(mathf::cos(rotation) * cosine, mathf::sin(params.shot_angle),
                                mathf::sin(rotation) * cosine));
  ProjectileCeState& state = state_of(projectile);
  state.launcher = params.launcher;
  state.equipment = params.equipment;
  state.equipment_def = params.equipment != nullptr ? params.equipment->def : nullptr;
  state.origin = params.origin;
  state.origin_iv3 = origin.to_cell();
  state.shot_height = params.shot_height;
  state.shot_angle = params.shot_angle;
  state.shot_rotation = rotation;
  state.last_pos = origin;
  const Vector3 muzzle = ray.get_point(kBarrelLength);
  Vector3 end = ray.get_point(range);
  for (int distance = 1; static_cast<float>(distance) < range; ++distance) {
    const Vector3 point = ray.get_point(static_cast<float>(distance));
    if (point.y < 0.0f) {
      end = point;
      break;
    }
    const Cell cell = point.to_cell();
    if (!cell.in_bounds(world.map().size())) {
      end = ray.get_point(static_cast<float>(distance - 1));
      set_exact_position(projectile, end);
      state.landed = true;
      state.last_pos = end;
      ray_cast_suppression(world, projectile, muzzle.to_cell(), end.to_cell());
      bullet_impact(world, projectile, nullptr, rand);
      return;
    }
    for (Thing* thing : gen_grid::get_thing_list(cell, world.map())) {
      if (thing == &projectile || (distance < 2 && thing != state.intended_target.thing)) continue;
      float intersection = 0.0f;
      if (!bounds_for(world, thing).intersect_ray(ray, intersection)) continue;
      // Arena vegetation has full growth. Buildings roll their fill directly.
      if ((thing->kind == ThingKind::Building || thing->kind == ThingKind::Plant) &&
          !rand.chance(thing->def->fill_percent)) continue;

      set_exact_position(projectile, point);
      state.landed = true;
      state.last_pos = point;
      ray_cast_suppression(world, projectile, muzzle.to_cell(), cell);
      float modifier = 1.0f;
      if (props_ce(*projectile.def).damage_falloff) {
        const float reference = mathf::sin(0.03f * mathf::kDeg2Rad) + kAperture;
        const float radius = static_cast<float>(distance) * mathf::sin(spread_degrees * 0.5f * mathf::kDeg2Rad) +
                             kAperture;
        modifier = (reference * reference) / (radius * radius);
      }
      // Lasers.ThingExtensions.IsShielded probes apparel with a zero-damage bomb.
      if (Pawn* pawn = as_pawn(*thing); pawn != nullptr &&
          std::ranges::any_of(pawn->apparel, [&](const Thing* apparel) {
            return apparel->def->comp_properties<CompProperties_Shield>() != nullptr &&
                   (!pawn->combat.shield || pawn->combat.shield->ticks_to_reset <= 0);
          })) {
        modifier *= 0.5f;  // LaserBeamDefCE.shieldDamageMultiplier in the pinned defs.
      }
      bullet_impact(world, projectile, thing, rand, modifier);
      return;
    }
  }
  ray_cast_suppression(world, projectile, muzzle.to_cell(), end.to_cell());
  destroy(world, projectile);
}

void launch(World& world, Thing& projectile, const CeLaunchParams& params, Rand& rand) {
  ProjectileCeState& state = state_of(projectile);
  if (is_a(projectile, "ProjectileCE_Bursting")) {
    bursting_launch(projectile, state, params);
    return;
  }
  const ProjectileProperties& props = props_of(projectile);
  const ProjectilePropertiesCE& ce = props_ce(*projectile.def);
  state.shot_angle = params.shot_angle;
  state.shot_height = params.shot_height;
  state.shot_rotation = params.shot_rotation;
  state.shot_speed = mathf::max(params.shot_speed, props.speed);
  state.ticks_to_true_position = tick_to_true_pos(props);
  state.ballistic_coefficient = rand.range(ce.ballistic_coefficient.min, ce.ballistic_coefficient.max);
  state.mass = rand.range(ce.mass.min, ce.mass.max);
  state.radius = rand.range(ce.diameter.min, ce.diameter.max) / 2000.0f;
  state.gravity = gravity(ce);
  state.gravity_per_width = gravity_per_width(ce);
  state.gravity_per_height = gravity_per_height(ce);
  state.fuel_ticks = ce.fuel_ticks;
  state.ballistic = trajectory_worker(ce) == TrajectoryWorkerKind::Ballistics;
  if (params.shot_height >= kWallCollisionHeight && params.launcher != nullptr && params.launcher->spawned &&
      world.map().roof_grid().roofed(projectile.position)) {
    state.ignore_roof = true;
  }
  launch_from(projectile, state, params);
}

namespace {

// ProjectileCE.Tick after ThingWithComps.Tick: the flight.
void flight_tick(World& world, Thing& projectile, Rand& rand) {
  ProjectileCeState& state = state_of(projectile);
  if (state.landed) return;
  // LerpedTrajectoryWorker: NotifyTicked keeps nothing to clear.
  state.last_pos = state.exact_position;
  --state.ticks_to_impact;
  ++state.flight_ticks;
  // LerpedTrajectoryWorker.MoveForward: the position at the flight tick.
  const Vector2 flat =
      lerp_position(state.origin, state.destination, state.starting_ticks_to_impact, state.flight_ticks);
  const Vector3 next(flat.x, height_at_ticks(state.shot_height, state.shot_speed, state.shot_angle, state.flight_ticks,
                                             state.gravity_per_width),
                     flat.y);
  if (!in_bounds(next, world.map())) {
    destroy(world, projectile);
    return;
  }
  set_exact_position(projectile, next);
  if (check_for_collision_between(world, projectile, rand)) return;
  set_position(projectile, next.to_cell());
  // ShouldCollideWithSomething: the lerped flight's end, or the ground.
  if (state.ticks_to_impact <= 0 || state.exact_position.y <= 0.0f) {
    impact_something(world, projectile, rand);
    return;
  }
  // The DangerTracker marks the cell a bullet flies through below wall height
  // more than 3 cells from its origin.
  const float danger_factor = props_ce(*projectile.def).danger_factor;
  const float dist_to_origin = state.origin_iv3.distance_to(projectile.position);
  if (danger_factor > 0.0f && next.y < kWallCollisionHeight && dist_to_origin > 3.0f) {
    notify_bullet_at(world, projectile.position,
                     static_cast<float>(props_of(projectile).damage_amount_base) * danger_factor);
  }
}

// ProjectileCE_Flare.Tick after its base, whether or not the flight ended
// this tick: once the descent has started, at FLYOVER_FLARING_HEIGHT (30) or
// lower it flares on a 0.2 chance a tick (Impact); the descent starts on the
// first tick the flare is nearer the intended target (CenterVector3, against
// its flat position) than half the target's distance from the origin (taken
// at the first tick and kept).
void flare_tick(World& world, Thing& projectile, Rand& rand) {
  ProjectileCeState& state = state_of(projectile);
  if (state.descent_started) {
    if (state.exact_position.y <= kFlyoverFlaringHeight && rand.chance(kFlyoverFlaringChance)) {
      flare_impact(world, projectile, rand);
    }
    return;
  }
  const Vector3 target = detail::center_vector3(world, state.intended_target);
  if (state.origin_to_target_dist == -1.0f) {
    state.origin_to_target_dist = (target - Vector3(state.origin.x, 0.0f, state.origin.y)).magnitude();
  }
  const Vector3 flat(state.exact_position.x, 0.0f, state.exact_position.z);
  if (state.origin_to_target_dist / 2.0f > (target - flat).magnitude()) state.descent_started = true;
}

}  // namespace

void projectile_tick(World& world, Thing& projectile) {
  ProjectileCeState& state = state_of(projectile);
  // A landed projectile does nothing more unless its fuse burns.
  if (state.landed && state.ticks_to_detonation <= 0) return;
  Rand rand = detail::open_stream(world, projectile, rng::kCeProjectile);
  flight_tick(world, projectile, rand);
  if (is_a(projectile, "ProjectileCE_Explosive")) {
    // ProjectileCE_Explosive.Tick: a landed fuse burns down every tick, the
    // tick it landed included, and at 0 the base impact explodes it.
    if (state.ticks_to_detonation > 0) {
      --state.ticks_to_detonation;
      if (state.ticks_to_detonation <= 0) {
        base_impact(world, projectile, nullptr, rand);
        return;
      }
      // While it lies it suppresses the pawns PawnsInRange gives within
      // SuppressionRadius of its blast's reach (1.5 more with the neighbours).
      // CE's multiplier 1 - ticksToDetonation / explosionDelay divides ints,
      // and the fuse is below the delay here: full strength.
      const ProjectileProperties& props = props_of(projectile);
      if (props_ce(*projectile.def).suppression_factor > 0.0f && state.landed) {
        const ThingsTracker* tracker = world.map().things_tracker();
        if (tracker == nullptr) throw std::logic_error("Combat Extended's suppression needs the map's ThingsTracker");
        const float range = static_cast<float>(kSuppressionRadius) + props.explosion_radius +
                            (props.apply_damage_to_explosion_cells_neighbors ? 1.5f : 0.0f);
        const float multiplier = 1.0f - static_cast<float>(state.ticks_to_detonation / props.explosion_delay);
        for (Thing* thing : tracker->pawns_in_range_of(state.exact_position.to_cell(), range)) {
          if (Pawn* pawn = as_pawn(*thing)) apply_suppression(world, projectile, *pawn, multiplier);
        }
      }
    }
  } else if (is_a(projectile, "ProjectileCE_Bursting")) {
    // ProjectileCE_Bursting.Tick: the timed fuse bursts it at 0.
    if (--state.ticks_to_burst == 0 && !projectile.destroyed) base_impact(world, projectile, nullptr, rand);
  }
  if (is_a(projectile, "ProjectileCE_Flare")) flare_tick(world, projectile, rand);
}

void flare_tick_interval(World& world, Thing& flare) {
  // Flare.BURN_TICKS: 35 * GenTicks.TicksPerRealSecond. Flare.spawnTick is
  // the tick of its one spawn, Thing.spawnedTick.
  constexpr float kBurnTicks = 35.0f * kTicksPerRealSecond;
  const float progress = static_cast<float>(world.tick() - flare.spawned_tick) / kBurnTicks;
  if (progress >= 0.99f) destroy(world, flare);
}

float damage_amount(const World& world, const Thing& projectile) {
  // RemainingKineticEnergyPct is 1 on the lerped trajectory.
  return static_cast<float>(base_damage_amount(world, projectile));
}

float penetration_amount(const World& world, const Thing& projectile) {
  const ProjectileCeState& state = state_of(projectile);
  const ProjectilePropertiesCE& ce = props_ce(*projectile.def);
  const bool sharp = damage_def_of(projectile).armor_category == &CeDefOf::of(world.pack()).sharp;
  float multiplier = 1.0f;
  if (state.equipment != nullptr) {
    multiplier = require_stats(world).stat_value(
        *state.equipment, stats::StatDefOf::of(world.pack()).ranged_weapon_armor_penetration_multiplier, true);
  }
  // RemainingSpeedPct and RemainingKineticEnergyPct are 1 on the lerped trajectory.
  return multiplier * (sharp ? ce.armor_penetration_sharp : ce.armor_penetration_blunt);
}

DamageInfo damage_info(const World& world, const Thing& projectile) {
  const ProjectileCeState& state = state_of(projectile);
  DamageInfo dinfo;
  dinfo.def = &damage_def_of(projectile);
  dinfo.amount = damage_amount(world, projectile);
  dinfo.armor_penetration = penetration_amount(world, projectile);
  dinfo.angle = exact_rotation_yaw(state);
  dinfo.instigator = state.launcher;
  dinfo.weapon = projectile.def;
  dinfo.intended_target = state.intended_target.thing;
  dinfo.instigator_guilty = instigator_guilty(state);
  return dinfo;
}

void set_exact_position(Thing& projectile, Vector3 position) {
  ProjectileCeState& state = state_of(projectile);
  state.exact_position = position;
  if (projectile.map == nullptr || in_bounds(position, *projectile.map)) {
    if (projectile.map != nullptr) {
      set_position(projectile, position.to_cell());
    } else {
      projectile.position = position.to_cell();
    }
  }
}

}  // namespace rwsim::combat::ce
