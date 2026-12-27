#include "rwsim/combat/projectile.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "internal.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/explosion.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/replay_lock.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat {
namespace {

// ShootTuning's projectile constants.
constexpr float kInterceptPawnHitChancePerBodySize = 0.4f;
constexpr float kInterceptPawnHitChanceFactorNonStanding = 0.1f;
constexpr float kInterceptOpenDoorHitChance = 0.05f;
constexpr float kInterceptObjectHitChancePerFillPercent = 0.15f;
constexpr float kInterceptObjectAdjToTargetHitChancePerFillPercent = 1.0f;
constexpr float kImpactCellPawnHitChancePerBodySize = 0.5f;
constexpr float kImpactCellObjectHitChancePerFillPercent = 1.5f;
// Projectile.ImpactSomething and ShotReport: a lying pawn at least 4.5 cells
// from the shot's origin is missed half the time.
constexpr float kLayingTargetMissDistanceSquared = 20.25f;
// Difficulty.friendlyFireChanceFactor: every difficulty preset sets 0.4 in
// Difficulty.CopyFrom and the def has no field for it; custom difficulty is
// out of scope.
constexpr float kFriendlyFireChanceFactor = 0.4f;
// Pawn_DrawTracker.SeededYOffset's range, one Altitudes.AltInc either way.
constexpr float kAltInc = 0.03658537f;

const ProjectileProperties& projectile_props(const Thing& projectile) {
  if (!projectile.def->projectile) throw std::logic_error(describe(projectile) + " has no projectile properties");
  return *projectile.def->projectile;
}

bool is_beam(const Thing& projectile) { return is_a(projectile, "Beam"); }

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("projectile damage requires World.stats");
  return *world.stats;
}

// `thing is Building_Door { Open: true }`.
bool is_open_door(const Thing& thing) {
  const Building* building = as_building(thing);
  return building != nullptr && building->door.has_value() && building->door->open;
}

// The faction test of Projectile.CheckForFreeIntercept and ImpactSomething:
// both the pawn and the launcher have a faction and the pawn's is not hostile
// to the launcher's.
bool friendly_to_launcher(const World& world, const ProjectileState& state, const Pawn& pawn) {
  if (state.launcher == nullptr || pawn.faction == kNoFaction || state.launcher->faction == kNoFaction) return false;
  return !hostile_to(world.find_faction(pawn.faction), world.find_faction(state.launcher->faction));
}

// Projectile.CanHit.
bool can_hit(const World& world, const Projectile& projectile, const Thing& thing) {
  const ProjectileState& state = projectile.projectile;
  if (!thing.spawned) return false;
  if (&thing == state.launcher) return false;
  const ProjectileHitFlags flags = hit_flags(projectile);
  if (flags == ProjectileHitFlags::None) return false;
  if (thing.map != projectile.map) return false;
  if (thing_covered(thing, world.map())) return false;
  const bool intended = &thing == state.intended_target.thing;
  if (intended && has_flag(flags, ProjectileHitFlags::IntendedTarget)) return true;
  if (!intended) {
    if (as_pawn(thing) != nullptr) {
      if (has_flag(flags, ProjectileHitFlags::NonTargetPawns)) return true;
    } else if (has_flag(flags, ProjectileHitFlags::NonTargetWorld)) {
      return true;
    }
  }
  return intended && thing.def->fillage() == FillCategory::Full;
}

// Projectile.Impact: the impact clamor, then Destroy (the landed effecter is
// visual).
void base_impact(World& world, Projectile& projectile) {
  if (world.listener != nullptr) world.listener->impact_clamor(world, projectile);
  destroy(world, projectile);
}

// Bullet.Impact (Beam inherits it). The battle log is left out; after the
// base impact Bullet.NotifyImpact tells the things around the impact cell,
// of which the smokepop pack and the low-shield pack react
// (apparel_verbs.hpp). A projectile a shield stopped impacts nothing
// (blockedByShield only silences the ground hit's sound and flecks).
void bullet_impact(World& world, Projectile& projectile, Thing* hit_thing, Rand& rand) {
  const ProjectileState state = projectile.projectile;
  const ProjectileProperties& props = projectile_props(projectile);
  const Cell position = projectile.position;
  base_impact(world, projectile);
  bullet_notify_impact(world, projectile, hit_thing, position);
  if (hit_thing == nullptr) {
    // The ground hit's sound and flecks are visual; an incendiary damage type
    // may light the cell (igniteCellChance).
    if (rand.chance(props.damage_def->ignite_cell_chance)) {
      try_start_fire_in(world, projectile.position, rand.range(0.55f, 0.85f), state.launcher);
    }
    return;
  }
  const Pawn* launcher_pawn = state.launcher != nullptr ? as_pawn(*state.launcher) : nullptr;
  const bool instigator_guilty = launcher_pawn == nullptr || !launcher_pawn->drafted;
  const float angle = exact_rotation_yaw(projectile);
  DamageInfo dinfo;
  dinfo.def = props.damage_def;
  dinfo.amount = static_cast<float>(projectile_damage_amount(world, *projectile.def, state.equipment));
  dinfo.armor_penetration = projectile_armor_penetration(world, *projectile.def, state.equipment);
  dinfo.angle = angle;
  dinfo.instigator = state.launcher;
  dinfo.weapon = state.equipment_def;
  dinfo.intended_target = state.intended_target.thing;
  dinfo.instigator_guilty = instigator_guilty;
  dinfo.weapon_quality = state.equipment_quality;
  take_damage(world, *hit_thing, dinfo);
  if (Pawn* pawn = as_pawn(*hit_thing)) notify_bullet_impact(world, *pawn, state.stopping_power);
  for (const ExtraDamage& extra : props.extra_damages) {
    if (!rand.chance(extra.chance)) continue;
    DamageInfo extra_dinfo;
    extra_dinfo.def = extra.def;
    extra_dinfo.amount = extra.amount;
    // ExtraDamage.AdjustedArmorPenetration().
    extra_dinfo.armor_penetration = extra.armor_penetration < 0.0f ? extra.amount * 0.015f : extra.armor_penetration;
    extra_dinfo.angle = angle;
    extra_dinfo.instigator = state.launcher;
    extra_dinfo.weapon = state.equipment_def;
    extra_dinfo.intended_target = state.intended_target.thing;
    extra_dinfo.instigator_guilty = instigator_guilty;
    take_damage(world, *hit_thing, extra_dinfo);
  }
}

// Vector3Utility.AngleToFlat: Vector2Utility.AngleTo of the (x, z) points,
// Atan2(-dz, dx) in degrees (counter-clockwise from east).
float angle_to_flat(Vector3 a, Vector3 b) {
  return mathf::atan2(-(b.z - a.z), b.x - a.x) * 57.29578f;
}

ExplosionParams projectile_blast(World& world, const Projectile& projectile) {
  const ProjectileState& state = projectile.projectile;
  const ProjectileProperties& props = projectile_props(projectile);
  ExplosionParams params;
  params.center = projectile.position;
  params.radius = props.explosion_radius;
  params.dam_type = props.damage_def;
  params.instigator = state.launcher;
  params.dam_amount = projectile_damage_amount(world, *projectile.def, state.equipment);
  params.armor_penetration = projectile_armor_penetration(world, *projectile.def, state.equipment);
  params.weapon = state.equipment_def;
  params.intended_target = state.intended_target.thing;
  params.chance_to_start_fire = props.explosion_chance_to_start_fire;
  params.propagation_speed = props.damage_def->explosion_propagation_speed;
  return params;
}

// Projectile_HellsphereCannon.Impact uses the base impact, then one blast without falloff.
void hellsphere_impact(World& world, Projectile& projectile) {
  base_impact(world, projectile);
  ExplosionParams blast = projectile_blast(world, projectile);
  blast.radius = 4.9f;  // Projectile_HellsphereCannon.ExtraExplosionRadius
  do_explosion(world, blast);
}

// Projectile_Explosive.Explode: Destroy, then GenExplosion.DoExplosion at the
// projectile's cell with its properties (the explosion effecter is visual).
void explode(World& world, Projectile& projectile, Rand& rand) {
  const ProjectileState state = projectile.projectile;
  const ProjectileProperties& props = projectile_props(projectile);
  destroy(world, projectile);
  ExplosionParams params = projectile_blast(world, projectile);
  params.post_explosion_spawn_thing_def = props.post_explosion_spawn_thing_def != nullptr ? props.post_explosion_spawn_thing_def
                                          : props.explosion_spawns_single_filth ? nullptr
                                                                                : props.filth;
  params.post_explosion_spawn_thing_def_water = props.post_explosion_spawn_thing_def_water;
  params.post_explosion_spawn_chance = props.post_explosion_spawn_chance;
  params.apply_damage_to_explosion_cells_neighbors = props.apply_damage_to_explosion_cells_neighbors;
  params.pre_explosion_spawn_thing_def = props.pre_explosion_spawn_thing_def;
  params.pre_explosion_spawn_chance = props.pre_explosion_spawn_chance;
  params.damage_falloff = props.explosion_damage_falloff;
  params.direction = angle_to_flat(state.origin, state.destination);
  params.post_explosion_spawn_single_thing_def = props.post_explosion_spawn_single_thing_def;
  params.pre_explosion_spawn_single_thing_def = props.pre_explosion_spawn_single_thing_def;
  params.post_explosion_gas_type = props.post_explosion_gas_type;
  do_explosion(world, params);
  // The single filth is deferred with filth; its chance is drawn.
  if (props.explosion_spawns_single_filth && props.filth != nullptr &&
      std::max(props.filth_count.min, props.filth_count.max) > 0) {
    static_cast<void>(rand.chance(props.filth_chance));
  }
}

// Projectile_Explosive.Impact: a projectile a shield stopped, or one with no
// fuse, explodes at once; a fused one lands and warns the pawns near it of the
// launcher's faction. There is no impact clamor.
void explosive_impact(World& world, Projectile& projectile, bool blocked_by_shield, Rand& rand) {
  const ProjectileProperties& props = projectile_props(projectile);
  if (blocked_by_shield || props.explosion_delay == 0) {
    explode(world, projectile, rand);
    return;
  }
  ProjectileState& state = projectile.projectile;
  state.landed = true;
  state.ticks_to_detonation = props.explosion_delay;
  if (state.launcher == nullptr) throw std::logic_error(describe(projectile) + " landed without a launcher");
  notify_nearby_pawns_of_dangerous_explosive(world, projectile, *props.damage_def,
                                             world.find_faction(state.launcher->faction), state.launcher);
}

// Projectile_DoomsdayRocket.Impact: the base impact, a Bomb explosion with a
// fifth of the cells spawning fuel (filth, deferred; the chance is drawn) and
// a 0.4 fire chance, then three Flame explosions of radius 3.9 at random
// cells of the 5 by 5 square around it.
void doomsday_impact(World& world, Projectile& projectile, Rand& rand) {
  const ProjectileState state = projectile.projectile;
  const ProjectileProperties& props = projectile_props(projectile);
  base_impact(world, projectile);
  const int damage = projectile_damage_amount(world, *projectile.def, state.equipment);
  const float penetration = projectile_armor_penetration(world, *projectile.def, state.equipment);
  ExplosionParams blast;
  blast.center = projectile.position;
  blast.radius = props.explosion_radius;
  blast.dam_type = &world.pack().get<DamageDef>("Bomb");
  blast.instigator = state.launcher;
  blast.dam_amount = damage;
  blast.armor_penetration = penetration;
  blast.weapon = state.equipment_def;
  blast.intended_target = state.intended_target.thing;
  blast.post_explosion_spawn_thing_def = &world.pack().get<ThingDef>("Filth_Fuel");
  blast.post_explosion_spawn_chance = 0.2f;
  blast.chance_to_start_fire = 0.4f;
  do_explosion(world, blast);
  const CellRect rect = CellRect::centered_on(projectile.position, 5).clip_inside_map(world.map().size());
  for (int i = 0; i < 3; ++i) {
    // CellRect.RandomCell: x, then z.
    const int x = rand.range_inclusive(rect.min_x, rect.max_x);
    const int z = rand.range_inclusive(rect.min_z, rect.max_z);
    ExplosionParams fire;
    fire.center = Cell(x, z);
    fire.radius = 3.9f;
    fire.dam_type = &world.pack().get<DamageDef>("Flame");
    fire.instigator = state.launcher;
    fire.dam_amount = damage;
    fire.armor_penetration = penetration;
    fire.weapon = state.equipment_def;
    fire.intended_target = state.intended_target.thing;
    do_explosion(world, fire);
  }
}

// Spark.Impact: the base impact, then a 0.1 fire on the cell, the burning
// fire's instigator answering for it.
void spark_impact(World& world, Projectile& projectile) {
  Thing* launcher = projectile.projectile.launcher;
  base_impact(world, projectile);
  Thing* instigator = launcher;
  if (launcher != nullptr) {
    if (const Fire* fire = as_fire(*launcher)) instigator = fire->fire.instigator;
  }
  try_start_fire_in(world, projectile.position, 0.1f, instigator);
}

// FireArrow.Impact: off water, a fire of 0.5 to 0.8 on the cell (the fuel
// puddles it would spread first are filth, deferred), then the base impact.
// The arrow deals no damage.
void fire_arrow_impact(World& world, Projectile& projectile, Rand& rand) {
  if (!gen_grid::get_terrain(projectile.position, world.map()).is_water()) {
    try_start_fire_in(world, projectile.position, rand.range(0.5f, 0.8f), projectile.projectile.launcher);
  }
  base_impact(world, projectile);
}

// Projectile_SpawnsThing.Impact: the base impact, then the def's
// spawnsThingDef on the impact cell (with tryAdjacentFreeSpaces, the first
// adjacent cell without a building that is standable when a building stands
// there), with the launcher's faction when the def can have one (the turret
// pack's tactical turret).
void spawns_thing_impact(World& world, Projectile& projectile) {
  const ProjectileState state = projectile.projectile;
  const ProjectileProperties& props = projectile_props(projectile);
  base_impact(world, projectile);
  const Map& map = world.map();
  Cell loc = projectile.position;
  if (props.try_adjacent_free_spaces && gen_grid::get_first_building(loc, map) != nullptr) {
    // GenAdjFast.AdjacentCells8Way in GenAdj.AdjacentCells order; a cell off
    // the map has no things (the game logs it) and is not standable.
    for (const Cell offset : gen_adj::kAdjacentCells) {
      const Cell c = loc + offset;
      if (!c.in_bounds(map.size())) continue;
      if (gen_grid::get_first_building(c, map) == nullptr && gen_grid::standable(c, map)) {
        loc = c;
        break;
      }
    }
  }
  Thing& thing = make_thing(world, props.spawns_thing_def);
  spawn(world, thing, loc);
  if (thing.def->can_have_faction()) {
    if (state.launcher == nullptr) throw std::logic_error(describe(projectile) + " spawned a thing without a launcher");
    set_faction(world, thing, state.launcher->faction);
  }
}

// Projectile_SpawnsPawn and Projectile_SpawnsPawnZeroAge (Odyssey's
// Grenade_HunterPack): spawns a zero-age pawn of spawnsPawnKind on the impact
// cell (or first standable adjacent cell without a building) belonging to the
// launcher's faction.
void spawns_pawn_impact(World& world, Projectile& projectile) {
  const ProjectileState state = projectile.projectile;
  const ProjectileProperties& props = projectile_props(projectile);
  base_impact(world, projectile);
  const Map& map = world.map();
  Cell loc = projectile.position;
  if (props.try_adjacent_free_spaces && gen_grid::get_first_building(loc, map) != nullptr) {
    for (const Cell offset : gen_adj::kAdjacentCells) {
      const Cell c = loc + offset;
      if (!c.in_bounds(map.size())) continue;
      if (gen_grid::get_first_building(c, map) == nullptr && gen_grid::standable(c, map)) {
        loc = c;
        break;
      }
    }
  }
  const PawnKindDef& kind = *props.spawns_pawn_kind;
  Pawn& pawn = *as_pawn(make_thing(world, kind.race));
  pawn.kind_def = &kind;
  pawn.faction = state.launcher != nullptr ? state.launcher->faction : kNoFaction;
  pawn.gender = Gender::None;
  pawn.age_biological_ticks = 0;
  for (const AbilityDef* ability : kind.abilities) gain_ability(pawn, *ability);
  spawn(world, pawn, loc);
}

// Projectile_Liquid.DoImpact and GenConstruct.CanBuildOnTerrain. Combat maps
// have no construction blueprints. Super trees protect their cells from sludge.
void lay_liquid_terrain(World& world, Cell cell, const ProjectileProperties& props, Rand& rand) {
  if (!props.spawn_terrain || !rand.chance(props.terrain_chance)) return;
  const TerrainDef& ground = gen_grid::get_terrain(cell, world.map());
  if (!props.terrain_replaces_floors && !ground.natural && ground.is_floor()) return;
  const auto& needed = props.spawn_terrain->terrain_affordance_needed;
  if (!needed.empty() && std::ranges::find(ground.affordances, needed) == ground.affordances.end()) return;
  for (const Thing* thing : world.map().thing_grid().things_list_at(cell)) {
    if (thing->def->plant && thing->def->plant->tree_category == "Super") return;
  }
  world.map().terrain_grid().set_terrain(cell, props.spawn_terrain, &world);
}

// Projectile_Liquid.DoImpact on one cell (the projectile still on the map):
// with filth, its chance and count are drawn (the filth itself is deferred
// with filth) for a cell that is not filled; then every thing of the cell
// other than the thing hit (no mote or filth is a thing here) takes the
// projectile's damage, with no angle and no weapon, except a pawn that is not
// hostile to the launcher when friendly fire is prevented. The list is the
// cell's live list read by index, as the game reads it: a thing the damage
// removes (a fire put out) moves the next one into its place. The battle log
// is left out.
void liquid_do_impact(World& world, Projectile& projectile, Thing* hit_thing, Cell cell, Rand& rand) {
  const ProjectileState& state = projectile.projectile;
  const ProjectileProperties& props = projectile_props(projectile);
  const Map& map = world.map();
  if (props.filth != nullptr && std::max(props.filth_count.min, props.filth_count.max) > 0 &&
      rand.chance(props.filth_chance) && !gen_grid::filled(cell, map)) {
    static_cast<void>(props.filth_count.random_in_range(rand));
  }
  lay_liquid_terrain(world, cell, props, rand);
  const std::vector<Thing*>& things = map.thing_grid().things_list_at(cell);
  for (std::size_t i = 0; i < things.size(); ++i) {
    Thing* thing = things[i];
    if (thing == hit_thing) continue;
    if (state.prevent_friendly_fire && state.launcher != nullptr) {
      if (const Pawn* pawn = as_pawn(*thing); pawn != nullptr && !hostile_to(world, *pawn, *state.launcher)) continue;
    }
    DamageInfo dinfo;
    dinfo.def = props.damage_def;
    dinfo.amount = static_cast<float>(projectile_damage_amount(world, *projectile.def, nullptr));
    dinfo.armor_penetration = projectile_armor_penetration(world, *projectile.def, nullptr);
    dinfo.angle = -1.0f;
    dinfo.instigator = state.launcher;
    take_damage(world, *thing, dinfo);
  }
}

// Projectile_Liquid.Impact: DoImpact on the impact cell, then on the first
// numExtraHitCells cells of GenAdj.AdjacentCellsAndInside around it that are
// on the map, then the base impact (the impact sound is presentation).
void liquid_impact(World& world, Projectile& projectile, Thing* hit_thing, Rand& rand) {
  const ProjectileProperties& props = projectile_props(projectile);
  const Cell position = projectile.position;
  liquid_do_impact(world, projectile, hit_thing, position, rand);
  for (int i = 0; i < props.num_extra_hit_cells; ++i) {
    const Cell c = position + gen_adj::kAdjacentCellsAndInside[static_cast<std::size_t>(i)];
    if (c.in_bounds(world.map().size())) liquid_do_impact(world, projectile, hit_thing, c, rand);
  }
  base_impact(world, projectile);
}

// Projectile.Impact as the def's class overrides it; blocked_by_shield for a
// projectile a CompProjectileInterceptor stopped.
void impact(World& world, Projectile& projectile, Thing* hit_thing, Rand& rand, bool blocked_by_shield = false) {
  if (is_a(projectile, "Projectile_Liquid")) {
    liquid_impact(world, projectile, hit_thing, rand);
  } else if (is_a(projectile, "Projectile_SpawnsPawnZeroAge") || is_a(projectile, "Projectile_SpawnsPawn")) {
    spawns_pawn_impact(world, projectile);
  } else if (is_a(projectile, "Projectile_SpawnsThing")) {
    spawns_thing_impact(world, projectile);
  } else if (is_a(projectile, "Projectile_Explosive")) {
    explosive_impact(world, projectile, blocked_by_shield, rand);
  } else if (is_a(projectile, "Projectile_HellsphereCannon")) {
    hellsphere_impact(world, projectile);
  } else if (is_a(projectile, "Projectile_DoomsdayRocket")) {
    doomsday_impact(world, projectile, rand);
  } else if (is_a(projectile, "Spark")) {
    spark_impact(world, projectile);
  } else if (is_a(projectile, "FireArrow")) {
    fire_arrow_impact(world, projectile, rand);
  } else {
    bullet_impact(world, projectile, hit_thing, rand);
  }
}

// Projectile.ImpactSomething.
void impact_something(World& world, Projectile& projectile, Rand& rand) {
  if (projectile_props(projectile).fly_overhead && detail::overhead_impact_blocked(world, projectile.position, rand)) {
    destroy(world, projectile);
    return;
  }
  const ProjectileState& state = projectile.projectile;
  const float flight_squared = (state.origin - state.destination).magnitude_horizontal_squared();
  if (state.used_target.has_thing() && can_hit(world, projectile, *state.used_target.thing)) {
    Thing* target = state.used_target.thing;
    const Pawn* pawn = as_pawn(*target);
    if (pawn != nullptr && health::posture(*pawn) != PawnPosture::Standing &&
        flight_squared >= kLayingTargetMissDistanceSquared && !rand.chance(0.5f)) {
      impact(world, projectile, nullptr, rand);
    } else {
      impact(world, projectile, target, rand);
    }
    return;
  }
  // VerbUtility.ThingsToHit, then GenList.Shuffle.
  std::vector<Thing*> candidates;
  for (Thing* thing : gen_grid::get_thing_list(projectile.position, world.map())) {
    const ThingCategory category = thing->def->category;
    if ((category == ThingCategory::Building || category == ThingCategory::Pawn || category == ThingCategory::Item ||
         category == ThingCategory::Plant) &&
        can_hit(world, projectile, *thing)) {
      candidates.push_back(thing);
    }
  }
  for (std::size_t n = candidates.size(); n > 1;) {
    --n;
    const int k = rand.range_inclusive(0, static_cast<int>(n));
    std::swap(candidates[static_cast<std::size_t>(k)], candidates[n]);
  }
  for (Thing* thing : candidates) {
    float chance = 0.0f;
    if (const Pawn* pawn = as_pawn(*thing)) {
      chance = kImpactCellPawnHitChancePerBodySize * mathf::clamp(body_size(*pawn), 0.1f, 2.0f);
      if (health::posture(*pawn) != PawnPosture::Standing && flight_squared >= kLayingTargetMissDistanceSquared) {
        chance *= 0.5f;
      }
      if (friendly_to_launcher(world, state, *pawn)) {
        chance *= intercept_chance_factor_from_distance(state.origin, projectile.position);
      }
    } else {
      chance = kImpactCellObjectHitChancePerFillPercent * thing->def->fill_percent;
    }
    if (rand.chance(chance)) {
      impact(world, projectile, thing, rand);
      return;
    }
  }
  impact(world, projectile, nullptr, rand);
}

// Projectile.CheckForFreeIntercept.
bool check_for_free_intercept(World& world, Projectile& projectile, Cell c, Rand& rand) {
  if (!c.in_bounds(world.map().size())) return false;
  const ProjectileState& state = projectile.projectile;
  const Cell destination_cell = state.destination.to_cell();
  if (destination_cell == c) return false;
  const float distance_factor = intercept_chance_factor_from_distance(state.origin, c);
  if (distance_factor <= 0.0f) return false;
  const std::vector<Thing*>& things = gen_grid::get_thing_list(c, world.map());
  for (std::size_t i = 0; i < things.size(); ++i) {
    Thing& thing = *things[i];
    if (!can_hit(world, projectile, thing)) continue;
    bool open_door = false;
    if (thing.def->fillage() == FillCategory::Full) {
      if (!is_open_door(thing)) {
        impact(world, projectile, &thing, rand);
        return true;
      }
      open_door = true;
    }
    float chance = 0.0f;
    if (const Pawn* pawn = as_pawn(thing)) {
      chance = kInterceptPawnHitChancePerBodySize * mathf::clamp(body_size(*pawn), 0.1f, 2.0f);
      if (health::posture(*pawn) != PawnPosture::Standing) chance *= kInterceptPawnHitChanceFactorNonStanding;
      if (friendly_to_launcher(world, state, *pawn)) {
        chance = state.prevent_friendly_fire ? 0.0f : chance * kFriendlyFireChanceFactor;
      }
    } else if (thing.def->fill_percent > 0.2f) {
      if (open_door) {
        chance = kInterceptOpenDoorHitChance;
      } else if (destination_cell.adjacent_to_8way(c)) {
        chance = thing.def->fill_percent * kInterceptObjectAdjToTargetHitChancePerFillPercent;
      } else {
        chance = thing.def->fill_percent * kInterceptObjectHitChancePerFillPercent;
      }
    }
    chance *= distance_factor;
    if (chance > 1e-05f && rand.chance(chance)) {
      impact(world, projectile, &thing, rand);
      return true;
    }
  }
  return false;
}

// Projectile.CheckForFreeInterceptBetween: first each thing of the map's
// ProjectileInterceptor group in lister order (a shield that stops the
// projectile impacts it with blockedByShield on its cell before this flight),
// then the free intercepts along the segment.
bool check_for_free_intercept_between(World& world, Projectile& projectile, Vector3 last, Vector3 next, Rand& rand) {
  if (last == next) return false;
  const std::vector<Thing*>& interceptors =
      world.map().lister_things().things_in_group(ThingRequestGroup::ProjectileInterceptor);
  for (std::size_t i = 0; i < interceptors.size(); ++i) {
    if (check_intercept(world, *interceptors[i], projectile, last, next, rand)) {
      impact(world, projectile, nullptr, rand, true);
      return true;
    }
  }
  if (projectile_props(projectile).fly_overhead) return false;
  const Cell last_cell = last.to_cell();
  const Cell next_cell = next.to_cell();
  if (next_cell == last_cell) return false;
  const IntVec2 size = world.map().size();
  if (!last_cell.in_bounds(size) || !next_cell.in_bounds(size)) return false;
  if (next_cell.adjacent_to_cardinal(last_cell)) return check_for_free_intercept(world, projectile, next_cell, rand);
  if (intercept_chance_factor_from_distance(projectile.projectile.origin, next_cell) <= 0.0f) return false;
  Vector3 point = last;
  const Vector3 travel = next - last;
  const Vector3 step = travel.normalized() * 0.2f;
  const int steps = static_cast<int>(travel.magnitude_horizontal() / 0.2f);
  std::vector<Cell> checked;
  int taken = 0;
  Cell cell;
  do {
    point = point + step;
    cell = point.to_cell();
    if (!cell.in_bounds(size)) return false;
    if (std::ranges::find(checked, cell) == checked.end()) {
      if (check_for_free_intercept(world, projectile, cell, rand)) return true;
      checked.push_back(cell);
    }
    ++taken;
    if (taken > steps) return false;
  } while (cell != next_cell);
  return false;
}

// Projectile.TickInterval: the flight of delta ticks, the free intercept
// checks along it and the impact once ticksToImpact runs out; a landed
// projectile only ages.
void fly(World& world, Projectile& projectile, int delta) {
  ProjectileState& state = projectile.projectile;
  state.lifetime -= delta;
  if (state.landed) return;
  const Vector3 previous = exact_position(projectile);
  state.ticks_to_impact -= delta;
  const Vector3 current = exact_position(projectile);
  if (world.replay_lock != nullptr) {
    if (const auto locked = world.replay_lock->lookup_projectile_impact(projectile)) {
      if (world.tick() < locked->impact_tick) {
        if (gen_grid::in_bounds(current, world.map())) set_position(projectile, current.to_cell());
        return;
      }
      const Cell target_cell = locked->impact_cell.is_valid() && locked->impact_cell.in_bounds(world.map().size())
                                   ? locked->impact_cell
                                   : (gen_grid::in_bounds(current, world.map()) ? current.to_cell() : projectile.position);
      set_position(projectile, target_cell);
      world.replay_lock->on_projectile_impact_consumed(projectile, world.tick(), target_cell);
      Rand rand = detail::open_stream(world, projectile, rng::kProjectileImpact);
      impact(world, projectile, locked->hit_thing, rand, locked->blocked_by_shield);
      return;
    }
  }
  if (!gen_grid::in_bounds(current, world.map())) {
    state.ticks_to_impact += delta;
    set_position(projectile, exact_position(projectile).to_cell());
    destroy(world, projectile);
    return;
  }
  Rand rand = detail::open_stream(world, projectile, rng::kProjectileImpact);
  if (check_for_free_intercept_between(world, projectile, previous, current, rand)) return;
  set_position(projectile, exact_position(projectile).to_cell());
  if (state.ticks_to_impact <= 0) {
    const Cell destination_cell = state.destination.to_cell();
    if (destination_cell.in_bounds(world.map().size())) set_position(projectile, destination_cell);
    impact_something(world, projectile, rand);
  }
}

}  // namespace

float intercept_chance_factor_from_distance(Vector3 origin, Cell c) {
  const float distance_squared = (c.to_vector3_shifted() - origin).magnitude_horizontal_squared();
  if (distance_squared <= 25.0f) return 0.0f;
  if (distance_squared >= 144.0f) return 1.0f;
  return mathf::inverse_lerp(25.0f, 144.0f, distance_squared);
}

Vector3 true_center(Cell loc, Rot4 rotation, IntVec2 size, float altitude) {
  Vector3 result{static_cast<float>(loc.x) + 0.5f, altitude, static_cast<float>(loc.z) + 0.5f};
  if (size.x == 1 && size.z == 1) return result;
  if (rotation.is_horizontal()) std::swap(size.x, size.z);
  const bool even_x = size.x % 2 == 0;
  const bool even_z = size.z % 2 == 0;
  switch (rotation.as_int()) {
    case 0:
      if (even_x) result.x += 0.5f;
      if (even_z) result.z += 0.5f;
      break;
    case 1:
      if (even_x) result.x += 0.5f;
      if (even_z) result.z -= 0.5f;
      break;
    case 2:
      if (even_x) result.x -= 0.5f;
      if (even_z) result.z -= 0.5f;
      break;
    default:
      if (even_x) result.x -= 0.5f;
      if (even_z) result.z += 0.5f;
      break;
  }
  return result;
}

namespace {

// GenThing.ItemCenterAt: a lone item at its cell's centre; a weapon among
// several items laid out along the cell by id, odd counts of items west of
// it raising the row; a stack of one def fanned diagonally; a mix on the
// corners of a regular polygon (GenGeo.RegularPolygonVertexPosition).
Vector3 item_center_at(const Thing& thing) {
  const Map& map = *thing.map;
  const Cell position = thing.position;
  int count = 0;
  int items_with_lower_id = 0;
  bool weapon = false;
  bool one_def = true;
  const ThingDef* first_def = nullptr;
  for (const Thing* other : map.thing_grid().things_list_at(position)) {
    if (other->def->category != ThingCategory::Item) continue;
    if (first_def == nullptr) first_def = other->def;
    ++count;
    if (other->def->is_weapon() && other->def->def_name != "WoodLog") weapon = true;
    if (other->id < thing.id) ++items_with_lower_id;
    if (other->def != first_def) one_def = false;
  }
  const float altitude_offset = static_cast<float>(items_with_lower_id) * 0.03658537f / 10.0f;
  const Vector3 center = position.to_vector3_shifted();
  const float altitude = thing.def->altitude();
  if (count <= 1) return {center.x, altitude, center.z};
  if (weapon) {
    const float step = 1.0f / static_cast<float>(count);
    // GetAdjacencyOffset of the cell to the west.
    int offset = items_with_lower_id;
    for (Cell x = position + Cell(-1, 0); x.in_bounds(map.size()); x = x + Cell(-1, 0)) {
      int item_count = 0;
      for (const Thing* other : map.thing_grid().things_list_at(x)) {
        if (other->def->category == ThingCategory::Item) ++item_count;
      }
      if (item_count <= 1) break;
      if (item_count % 2 == 1) ++offset;
    }
    return {center.x - 0.5f + step * (static_cast<float>(items_with_lower_id) + 0.5f), altitude + altitude_offset,
            center.z + (offset % 2 == 0 ? -0.02f : 0.2f)};
  }
  if (one_def) {
    return {center.x + static_cast<float>(items_with_lower_id) * 0.11f - 0.08f, altitude + altitude_offset,
            center.z + static_cast<float>(items_with_lower_id) * 0.24f - 0.05f};
  }
  // GenGeo.RegularPolygonVertexPosition(count, itemsWithLowerID, angleOffset) * 0.3.
  const float angle_offset = (position.x + position.z) % 2 == 0 ? 0.0f : 60.0f;
  float angle = mathf::kPi * 2.0f / static_cast<float>(count) * static_cast<float>(items_with_lower_id);
  angle += mathf::kPi;
  angle += mathf::kPi / 180.0f * angle_offset;
  const float vx = mathf::cos(angle) * 0.3f;
  const float vz = mathf::sin(angle) * 0.3f;
  return {vx + center.x, altitude + altitude_offset, vz + center.z};
}

}  // namespace

Vector3 draw_pos(const World& world, const Thing& thing) {
  if (thing.projectile_ce.has_value()) {
    // Combat Extended's ProjectileCE.DrawPos: BaseTrajectoryWorker.ExactPosToDrawPos.
    const ProjectileCeState& state = *thing.projectile_ce;
    float shadow = mathf::max(0.0f, state.exact_position.y * 0.84f);
    if (state.flight_ticks < state.ticks_to_true_position) {
      shadow *= static_cast<float>(state.flight_ticks) / static_cast<float>(state.ticks_to_true_position);
    }
    return {state.exact_position.x, thing.def->altitude(), state.exact_position.z + shadow};
  }
  if (const Pawn* pawn = as_pawn(thing)) {
    // Pawn_DrawTracker.DrawPos: PawnTweener.TweenedPosRoot (the position when
    // unspawned), then WithY(def.Altitude + SeededYOffset).
    Vector3 root = pawn->position.to_vector3_shifted();
    if (pawn->spawned) {
      float move = pawn->pather.cached_move_percentage;
      if (health::crawling(world, *pawn)) {
        const float third = 1.0f / 3.0f;
        const float within = std::fmod(move, third);
        move = move - within + mathf::pow(within * 3.0f, 3.0f) * third;
      }
      root = pawn->pather.next_cell.to_vector3_shifted() * move + pawn->position.to_vector3_shifted() * (1.0f - move);
    }
    root.y = pawn->def->altitude() + rand_range_seeded(-kAltInc, kAltInc, static_cast<std::int32_t>(pawn->id));
    return root;
  }
  if (thing.def->category == ThingCategory::Item && thing.spawned) return item_center_at(thing);
  return true_center(thing.position, thing.rotation, thing.def->size, thing.def->altitude());
}

int projectile_damage_amount(const World& world, const ThingDef& projectile_def, const Thing* weapon) {
  const ProjectileProperties& props = *projectile_def.projectile;
  int base = 0;
  if (props.damage_amount_base != -1) {
    base = props.damage_amount_base;
  } else {
    // ProjectileProperties.GetDamageAmount: returns 1 when neither
    // damageAmountBase nor damageDef is set (e.g. Odyssey's Grenade_HunterPack
    // or a turret-pack capsule hitting a projectile interceptor).
    if (props.damage_def == nullptr) return 1;
    base = props.damage_def->default_damage;
  }
  float multiplier = 1.0f;
  if (weapon != nullptr) {
    const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
    multiplier = require_stats(world).stat_value(*weapon, defs.ranged_weapon_damage_multiplier, true);
  }
  return mathf::round_to_int(static_cast<float>(base) * multiplier);
}

float projectile_armor_penetration(const World& world, const ThingDef& projectile_def, const Thing* weapon) {
  const ProjectileProperties& props = *projectile_def.projectile;
  if (props.damage_def == nullptr) throw std::logic_error(projectile_def.def_name + " has no damageDef");
  if (props.damage_def->armor_category == nullptr) return 0.0f;
  float penetration = props.damage_amount_base != -1 || props.armor_penetration_base >= 0.0f
                          ? props.armor_penetration_base
                          : props.damage_def->default_armor_penetration;
  if (penetration < 0.0f) {
    penetration = static_cast<float>(projectile_damage_amount(world, projectile_def, nullptr)) * 0.015f;
  }
  if (weapon != nullptr) {
    const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
    penetration *= require_stats(world).stat_value(*weapon, defs.ranged_weapon_armor_penetration_multiplier, true);
  }
  return penetration;
}

namespace {

// Why launching a projectile of the def is not ported, or nothing.
std::optional<std::string> unsupported_projectile(const ThingDef& projectile_def) {
  if (!projectile_def.projectile) return projectile_def.def_name + " has no projectile properties";
  const std::string& thing_class = projectile_def.thing_class;
  const bool spark = is_a(thing_class, "Spark");
  const bool spawns_thing = is_a(thing_class, "Projectile_SpawnsThing");
  const bool spawns_pawn = is_a(thing_class, "Projectile_SpawnsPawnZeroAge") || is_a(thing_class, "Projectile_SpawnsPawn");
  const bool liquid = is_a(thing_class, "Projectile_Liquid");
  if (!is_a(thing_class, "Bullet") && !is_a(thing_class, "Projectile_Explosive") &&
      !is_a(thing_class, "Projectile_DoomsdayRocket") && !is_a(thing_class, "Projectile_HellsphereCannon") &&
      !spark && !is_a(thing_class, "FireArrow") &&
      !spawns_thing && !spawns_pawn && !liquid) {
    return "the impact of " + thing_class + " (" + projectile_def.def_name +
           ") is deferred (docs/ARCHITECTURE.md, Deferred (combat))";
  }
  const ProjectileProperties& props = *projectile_def.projectile;
  if (spawns_pawn) {
    if (props.spawns_pawn_kind == nullptr || props.spawns_pawn_kind->race == nullptr) {
      return projectile_def.def_name + ": a Projectile_SpawnsPawn without spawnsPawnKind is unsupported";
    }
    return std::nullopt;
  }
  if (spawns_thing) {
    const bool building = props.spawns_thing_def != nullptr && props.spawns_thing_def->category == ThingCategory::Building;
    const bool flare = props.spawns_thing_def != nullptr &&
                       props.spawns_thing_def->comp_properties<CompProperties_DisruptorFlare>() != nullptr;
    if (!building && !flare) {
      return projectile_def.def_name + ": a Projectile_SpawnsThing that spawns no building or disruptor flare is deferred";
    }
    return std::nullopt;
  }
  if (!spark && props.damage_def == nullptr) return projectile_def.def_name + " has no damageDef";
  return std::nullopt;
}

}  // namespace

bool projectile_supported(const ThingDef& projectile_def) { return !unsupported_projectile(projectile_def).has_value(); }

void require_supported_projectile(const ThingDef& projectile_def) {
  if (const std::optional<std::string> reason = unsupported_projectile(projectile_def)) throw std::logic_error(*reason);
}

ProjectileHitFlags hit_flags(const Projectile& projectile) {
  const ProjectileProperties& props = projectile_props(projectile);
  if (props.always_free_intercept) return ProjectileHitFlags::All;
  if (props.fly_overhead) return ProjectileHitFlags::None;
  return projectile.projectile.desired_hit_flags;
}

float starting_ticks_to_impact(const Projectile& projectile) {
  const ProjectileState& state = projectile.projectile;
  // ProjectileProperties.SpeedTilesPerTick.
  const float speed_tiles_per_tick = projectile_props(projectile).speed / 100.0f;
  float ticks = (state.origin - state.destination).magnitude() / speed_tiles_per_tick;
  if (ticks <= 0.0f) ticks = 0.001f;
  return ticks;
}

Vector3 exact_position(const Projectile& projectile) {
  const ProjectileState& state = projectile.projectile;
  const float altitude = projectile.def->altitude();
  if (is_beam(projectile)) return state.destination + Vector3{0.0f, altitude, 0.0f};
  // Projectile.DistanceCoveredFraction.
  const float covered =
      mathf::clamp01(1.0f - static_cast<float>(state.ticks_to_impact) / starting_ticks_to_impact(projectile));
  const Vector3 travelled = (state.destination - state.origin).y_to_0() * covered;
  return state.origin.y_to_0() + travelled + Vector3{0.0f, altitude, 0.0f};
}

float exact_rotation_yaw(const Projectile& projectile) {
  const Vector3 direction = (projectile.projectile.destination - projectile.projectile.origin).y_to_0();
  if (direction.x == 0.0f && direction.z == 0.0f) return 0.0f;
  float angle = mathf::atan2(direction.x, direction.z) * mathf::kRad2Deg;
  if (angle < 0.0f) angle += 360.0f;
  return angle;
}

void launch(World& world, Projectile& projectile, const LaunchParams& params, Rand& rand) {
  require_supported_projectile(*projectile.def);
  if (!projectile.spawned) throw std::logic_error("Projectile.Launch on unspawned " + describe(projectile));
  const ProjectileProperties& props = projectile_props(projectile);
  ProjectileState& state = projectile.projectile;
  state.launcher = params.launcher;
  state.origin = params.origin;
  state.used_target = params.used_target;
  state.intended_target = params.intended_target;
  state.target_cover_def = params.target_cover_def;
  state.prevent_friendly_fire = params.prevent_friendly_fire;
  state.desired_hit_flags = params.hit_flags;
  state.stopping_power = props.stopping_power;
  if (state.stopping_power == 0.0f && props.damage_def != nullptr) {
    state.stopping_power = props.damage_def->default_stopping_power;
  }
  if (params.equipment != nullptr) {
    state.equipment = params.equipment;
    state.equipment_def = params.equipment->def;
    // QualityUtility.TryGetQuality: Normal without a CompQuality.
    state.equipment_quality = params.equipment->quality.value_or(QualityCategory::Normal);
  } else {
    state.equipment_def = nullptr;
  }
  // Gen.RandomHorizontalVector(0.3): x, then z.
  if (params.locked_destination.has_value()) {
    state.destination = *params.locked_destination;
  } else {
    const float offset_x = rand.range(-0.3f, 0.3f);
    const float offset_z = rand.range(-0.3f, 0.3f);
    state.destination = params.used_target.cell_of().to_vector3_shifted() + Vector3{offset_x, 0.0f, offset_z};
  }
  if (params.locked_ticks_to_impact.has_value()) {
    state.ticks_to_impact = *params.locked_ticks_to_impact;
  } else {
    state.ticks_to_impact = mathf::ceil_to_int(starting_ticks_to_impact(projectile));
  }
  if (state.ticks_to_impact < 1) state.ticks_to_impact = 1;
  state.lifetime = state.ticks_to_impact;
  if (world.replay_lock != nullptr && params.locked_live_id >= 0) {
    world.replay_lock->bind_projectile_id(projectile, params.locked_live_id);
  }
  if (is_beam(projectile)) {
    Rand impact_rand = detail::open_stream(world, projectile, rng::kProjectileImpact);
    impact_something(world, projectile, impact_rand);
  }
}

void projectile_tick_interval(World& world, Projectile& projectile, int delta) {
  fly(world, projectile, delta);
  // Projectile_Explosive.TickInterval after the base: the fuse of a landed
  // projectile burns by the delta, the impact tick's included.
  ProjectileState& state = projectile.projectile;
  if (state.ticks_to_detonation <= 0 || !is_a(projectile, "Projectile_Explosive")) return;
  state.ticks_to_detonation -= delta;
  if (state.ticks_to_detonation <= 0) {
    Rand rand = detail::open_stream(world, projectile, rng::kProjectileImpact);
    explode(world, projectile, rand);
  }
}

}  // namespace rwsim::combat
