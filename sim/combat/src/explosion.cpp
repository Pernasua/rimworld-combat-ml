// Verse.GenExplosion, Verse.Explosion and the explosion members of
// Verse.DamageWorker and DamageWorker_Flame.

#include "rwsim/combat/explosion.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "internal.hpp"
#include "rwsim/combat/ce_explosion.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/dotnet_hash_set.hpp"
#include "rwsim/core/dotnet_sort.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat {
namespace {

// Vector2Utility.AngleTo's degrees per radian, written as a literal there.
constexpr float kRadToDeg = 57.29578f;
// float.MinValue.
constexpr float kFloatMinValue = std::numeric_limits<float>::lowest();
// float.Epsilon.
constexpr float kFloatEpsilon = std::numeric_limits<float>::denorm_min();
// GenExplosion.PawnNotifyCellCount: GenRadial.NumCellsInRadius(4.5).
constexpr float kPawnNotifyRadius = 4.5f;

// The damage workers whose explosion members are DamageWorker's (among them
// DamageWorker_AddGlobal, which overrides only Apply), with
// the cell overrides of DamageWorker_Flame and DamageWorker_Vaporize.
std::string explosion_worker_refusal(const DamageDef& def) {
  const std::string& worker = def.worker_class;
  if (worker == "DamageWorker" || worker == "DamageWorker_AddInjury" || worker == "DamageWorker_Flame" ||
      worker == "DamageWorker_Vaporize" ||
      worker == "DamageWorker_Extinguish" || worker == "DamageWorker_Stun" || worker == "DamageWorker_Cut" ||
      worker == "DamageWorker_Blunt" || worker == "DamageWorker_Stab" || worker == "DamageWorker_Scratch" ||
      worker == "DamageWorker_Bite" || worker == "DamageWorker_Frostbite" || worker == "DamageWorker_Nerve" ||
      worker == "DamageWorker_AddGlobal") {
    return {};
  }
  return "explosions of " + def.def_name + " (" + worker + ") are deferred (docs/ARCHITECTURE.md, Deferred (combat))";
}

void require_supported_explosion_worker(const DamageDef& def) {
  if (std::string refusal = explosion_worker_refusal(def); !refusal.empty()) throw std::logic_error(std::move(refusal));
}

}  // namespace

namespace detail {

void calculate_needed_los_to_cells(const Map& map, Cell position, float direction, std::optional<Cell>& cell1,
                                   std::optional<Cell>& cell2) {
  cell1.reset();
  cell2.reset();
  if (gen_grid::can_be_seen_over_fast(position, map)) return;
  direction = genmath::positive_mod(direction, 360.0f);
  const Cell north = position + Cell(0, 1);
  const Cell south = position + Cell(0, -1);
  const Cell west = position + Cell(-1, 0);
  const Cell east = position + Cell(1, 0);
  auto open = [&](Cell c) { return c.in_bounds(map.size()) && gen_grid::can_be_seen_over_fast(c, map); };
  auto pick = [&](Cell first, Cell second) {
    if (open(first)) cell1 = first;
    if (open(second)) cell2 = second;
  };
  if (direction < 90.0f) {
    pick(west, north);
  } else if (direction < 180.0f) {
    pick(north, east);
  } else if (direction < 270.0f) {
    pick(east, south);
  } else {
    pick(south, west);
  }
}

void add_cells_neighbors(const Map& map, ExplosionState& state) {
  dotnet::HashSet<Cell> cells;
  state.added_cells_affected_only_by_damage.clear();
  for (const Cell c : state.cells_to_affect) cells.add(c);
  for (const Cell c : state.cells_to_affect) {
    if (!gen_grid::walkable(c, map)) continue;
    for (const Cell offset : gen_adj::kAdjacentCells) {
      const Cell neighbour = c + offset;
      if (neighbour.in_bounds(map.size()) && cells.add(neighbour)) {
        state.added_cells_affected_only_by_damage.push_back(neighbour);
      }
    }
  }
  state.cells_to_affect = cells.to_vector();
}

}  // namespace detail

namespace {

using detail::add_cells_neighbors;
using detail::calculate_needed_los_to_cells;

// Explosion.ShouldCellBeAffectedOnlyByDamage.
bool should_cell_be_affected_only_by_damage(const ExplosionState& state, Cell c) {
  return state.apply_damage_to_explosion_cells_neighbors &&
         std::ranges::find(state.added_cells_affected_only_by_damage, c) != state.added_cells_affected_only_by_damage.end();
}

// Explosion.TrySpawnExplosionThing. Filth goes through FilthMaker.TryMakeFilth,
// of which only Combat Extended's IncendiaryFuel, a class of the CE pack set,
// is made (the rest is deferred: docs/ARCHITECTURE.md, Deferred (combat));
// the other things explosions spawn in vanilla are the gas-releasing shells
// of mortar shells and craters, which are deferred.
void try_spawn_explosion_thing(World& world, const ThingDef* def, Cell c, int count, Rand& rand) {
  if (def == nullptr) return;
  if (def->category == ThingCategory::Filth) {
    if (world.ruleset() == Ruleset::CombatExtended) detail::try_make_explosion_filth(world, *def, c, count, rand);
    return;
  }
  throw std::logic_error("an explosion spawning " + def->def_name + " is deferred (docs/ARCHITECTURE.md, " +
                         "Deferred (combat))");
}

// Explosion.TrySpawnSingleThing at the explosion's cell: the terrain
// affordance check reads terrain affordances, which only a non-filth thing
// (deferred) would need. A filth puddle that is made draws on the stream
// given, else on a stream of the explosion's opened for it; a filth that is
// deferred opens none.
void try_spawn_single_thing(World& world, Explosion& explosion, const ThingDef* def, Rand* rand) {
  if (def == nullptr) return;
  if (def->category == ThingCategory::Filth &&
      (world.ruleset() != Ruleset::CombatExtended || !detail::is_incendiary_fuel(*def))) {
    return;
  }
  std::optional<Rand> own;
  if (rand == nullptr) rand = &own.emplace(detail::open_stream(world, explosion, rng::kExplosion));
  try_spawn_explosion_thing(world, def, explosion.position, 1, *rand);
}

// DamageWorker.ExplosionDamageThing: each thing once per explosion; a Bomb
// puts out a fire; otherwise the cell's damage (the angle from the centre,
// random at the centre) and a pawn it wounds staggers.
void explosion_damage_thing(World& world, Explosion& explosion, Thing& thing, Cell cell, Rand& rand) {
  ExplosionState& state = explosion.explosion;
  const ThingCategory category = thing.def->category;
  if (category == ThingCategory::Mote || category == ThingCategory::Ethereal ||
      std::ranges::find(state.damaged_things, &thing) != state.damaged_things.end()) {
    return;
  }
  state.damaged_things.push_back(&thing);
  if (std::ranges::find(state.ignored_things, &thing) != state.ignored_things.end()) return;
  const DamageDef& def = *state.dam_type;
  if (def.def_name == "Bomb" && thing.def->def_name == "Fire" && !thing.destroyed) {
    destroy(world, thing);
    return;
  }
  // The angle comes before the amount in the constructor call's evaluation.
  DamageInfo dinfo;
  dinfo.def = &def;
  dinfo.angle = thing.position == explosion.position ? static_cast<float>(rand.range_inclusive(0, 359))
                                                       : (thing.position - explosion.position).angle_flat();
  dinfo.amount = static_cast<float>(damage_amount_at(explosion, cell, rand));
  dinfo.armor_penetration = armor_penetration_at(explosion, cell);
  dinfo.instigator = state.instigator;
  dinfo.weapon = state.weapon;
  dinfo.intended_target = state.intended_target;
  if (def.explosion_affect_outside_parts_only) {
    dinfo.height = BodyPartHeight::Undefined;
    dinfo.depth = BodyPartDepth::Outside;
  }
  Pawn* pawn = as_pawn(thing);
  const health::DamageResult result = take_damage(world, thing, dinfo);
  if (pawn != nullptr && result.wounded) stagger_for(world, *pawn, 95);
}

// DamageWorker.ExplosionAffectCell with DamageWorker_Flame's override. The
// cell motes and effecters are visual (the effecter's chance is still drawn).
// Snow melt and quest RectTriggers are out of scope.
void explosion_affect_cell(World& world, Explosion& explosion, Cell c, Rand& rand) {
  ExplosionState& state = explosion.explosion;
  const DamageDef& def = *state.dam_type;
  Map& map = world.map();
  if (!def.explosion_cell_effecter.empty() &&
      (def.explosion_cell_effecter_max_radius < kFloatEpsilon ||
       c.in_hor_dist_of(explosion.position, def.explosion_cell_effecter_max_radius))) {
    static_cast<void>(rand.chance(def.explosion_cell_effecter_chance));
  }
  // A full-fill thing shields the things below its altitude: only those at
  // or above the highest full-fill altitude take damage (all of them when
  // nothing fills the cell).
  std::vector<Thing*> things;
  float highest_full = kFloatMinValue;
  for (Thing* thing : map.thing_grid().things_list_at(c)) {
    if (thing->def->category == ThingCategory::Mote || thing->def->category == ThingCategory::Ethereal) continue;
    things.push_back(thing);
    if (thing->def->fillage() == FillCategory::Full && thing->def->altitude() > highest_full) {
      highest_full = thing->def->altitude();
    }
  }
  // DamageWorker_Vaporize.ExplosionDamageThing only damages things in the core.
  // Its ExplosionAffectCell can ignite the entire blast area.
  const bool vaporize = def.worker_class == "DamageWorker_Vaporize";
  if (!vaporize || c.distance_to(explosion.position) <= 2.9f) {
    for (Thing* thing : things) {
      if (thing->def->altitude() >= highest_full) explosion_damage_thing(world, explosion, *thing, c, rand);
    }
  }
  if (highest_full == kFloatMinValue && def.def_name == "Bomb") {
    TerrainGrid& grid = map.terrain_grid();
    const TerrainDef* foundation = grid.foundation_at(c);
    const TerrainDef* terrain = grid.terrain_at(c);
    const float floor_threshold = grid.can_remove_top_layer_at(c) ? terrain->destroy_on_bomb_damage_threshold : -1.0f;
    const float foundation_threshold = grid.can_remove_foundation_at(c) ? foundation->destroy_on_bomb_damage_threshold
                                                                        : -1.0f;
    if (floor_threshold >= 0.0f || foundation_threshold >= 0.0f) {
      const float amount = static_cast<float>(damage_amount_at(explosion, c, rand));
      if (floor_threshold >= 0.0f && amount >= floor_threshold) grid.notify_terrain_destroyed(world, c);
      if (foundation_threshold >= 0.0f && amount >= foundation_threshold) grid.notify_foundation_destroyed(world, c);
    }
  }
  if (vaporize) try_start_fire_in(world, c, rand.range(0.4f, 0.8f), state.instigator);
  if (def.worker_class == "DamageWorker_Flame" && def.def_name == "Flame" &&
      rand.chance(chance_to_start_fire_in(world, c))) {
    try_start_fire_in(world, c, rand.range(0.2f, 0.6f), state.instigator);
  }
}

// Explosion.AffectCell.
void affect_cell(World& world, Explosion& explosion, Cell c, Rand& rand) {
  ExplosionState& state = explosion.explosion;
  Map& map = world.map();
  if (!c.in_bounds(map.size()) ||
      (state.exclude_radius > 0.0f &&
       static_cast<float>(c.distance_to_squared(explosion.position)) < state.exclude_radius * state.exclude_radius)) {
    return;
  }
  if (world.listener != nullptr) world.listener->explosion_cell_affected(world, explosion, c);
  const TerrainDef& terrain = gen_grid::get_terrain(c, map);
  const bool damage_only = should_cell_be_affected_only_by_damage(state, c);
  if (!damage_only && rand.chance(state.pre_explosion_spawn_chance) && gen_grid::walkable(c, map)) {
    try_spawn_explosion_thing(world, state.pre_explosion_spawn_thing_def, c, state.pre_explosion_spawn_thing_count,
                              rand);
  }
  explosion_affect_cell(world, explosion, c, rand);
  if (!damage_only && rand.chance(state.post_explosion_spawn_chance) && gen_grid::walkable(c, map)) {
    const ThingDef* def = terrain.is_water() && state.post_explosion_spawn_thing_def_water != nullptr
                              ? state.post_explosion_spawn_thing_def_water
                              : state.post_explosion_spawn_thing_def;
    try_spawn_explosion_thing(world, def, c, state.post_explosion_spawn_thing_count, rand);
  }
  if (!damage_only && state.post_explosion_gas_type.has_value()) {
    // GasUtility.AddGas on the cells within the gas radius.
    const float gas_radius = state.post_explosion_gas_radius_override.value_or(state.radius);
    if (static_cast<float>(c.distance_to_squared(explosion.position)) <= gas_radius * gas_radius) {
      map.gas_grid().add_gas(c, *state.post_explosion_gas_type, state.post_explosion_gas_amount);
    }
  }
  float fire_chance = state.chance_to_start_fire;
  if (state.damage_falloff) fire_chance *= mathf::lerp(1.0f, 0.2f, c.distance_to(explosion.position) / state.radius);
  if (rand.chance(fire_chance)) {
    try_start_fire_in(world, c, rand.range(0.1f, 0.925f), state.instigator, state.flammability_chance_curve);
  }
  // Temporary terrain removed by explosions is not modelled by world.
}

// Explosion.StartExplosion after the spawn: the cells (overrideCells, else
// ExplosionCellsToHit, plus their neighbours when asked), the sort by affect
// tick from the latest down (List.Sort, unstable), then Pawn.Notify_Explosion.
// ExplosionStart's heat and visual effects are out of scope; its offsets are
// the only draws of their tick on the explosion, so they are left out too.
void start_explosion(World& world, Explosion& explosion, const std::vector<Thing*>& ignored_things) {
  ExplosionState& state = explosion.explosion;
  Map& map = world.map();
  state.start_tick = world.tick();
  state.ignored_things = ignored_things;
  state.damaged_things.clear();
  state.added_cells_affected_only_by_damage.clear();
  if (!state.override_cells.empty()) {
    state.cells_to_affect = state.override_cells;
  } else {
    state.cells_to_affect = explosion_cells_to_hit(world, explosion.position, state.radius, state.need_los_to_cell1,
                                                   state.need_los_to_cell2, state.affected_angle);
  }
  if (state.apply_damage_to_explosion_cells_neighbors) add_cells_neighbors(map, state);
  detail::sort_cells_by_affect_tick(explosion);
  detail::notify_explosion(world, explosion);
  try_spawn_single_thing(world, explosion, state.pre_explosion_spawn_single_thing_def, nullptr);
}

}  // namespace

namespace detail {

void require_supported_explosion_worker(const DamageDef& def) { combat::require_supported_explosion_worker(def); }

std::string explosion_worker_refusal(const DamageDef& def) { return combat::explosion_worker_refusal(def); }

void sort_cells_by_affect_tick(Explosion& explosion) {
  dotnet::sort(explosion.explosion.cells_to_affect, [&](Cell a, Cell b) {
    return dotnet::compare_to(cell_affect_tick(explosion, b), cell_affect_tick(explosion, a));
  });
}

void notify_explosion(World& world, Explosion& explosion) {
  // Thing.Notify_Explosion for every spawned thing listed in the 25 regions
  // a walk from the centre reaches through any region, each region's list
  // from the last thing to the first (a thing listed in several regions is
  // told once for each). Only Pawn.Notify_Explosion (the mind state) reacts;
  // ThingWithComps' CompWakeUpDormant is deferred with mechanoid clusters.
  breadth_first_traverse(
      explosion.position, world.map(), pass_all,
      [&](Region& region) {
        const std::vector<Thing*>& things = region.lister_things().all_things();
        for (int i = static_cast<int>(things.size()) - 1; i >= 0; --i) {
          Pawn* pawn = as_pawn(*things[static_cast<std::size_t>(i)]);
          if (pawn != nullptr && pawn->spawned && world.listener != nullptr) {
            world.listener->explosion_notified(world, *pawn, explosion);
          }
        }
        return false;
      },
      25);
}

void affect_explosion_cell(World& world, Explosion& explosion, Cell c, Rand& rand) {
  affect_cell(world, explosion, c, rand);
}

void try_spawn_explosion_single_thing(World& world, Explosion& explosion, const ThingDef* def, Rand* rand) {
  try_spawn_single_thing(world, explosion, def, rand);
}

}  // namespace detail

Explosion& do_explosion(World& world, const ExplosionParams& params) {
  if (params.dam_type == nullptr) throw std::invalid_argument("GenExplosion.DoExplosion needs a damage type");
  require_supported_explosion_worker(*params.dam_type);
  int dam_amount = params.dam_amount;
  float armor_penetration = params.armor_penetration;
  if (dam_amount < 0) {
    dam_amount = params.dam_type->default_damage;
    armor_penetration = params.dam_type->default_armor_penetration;
    if (dam_amount < 0) {
      throw std::logic_error("an explosion of " + params.dam_type->def_name + " has no damage amount");
    }
  }
  if (armor_penetration < 0.0f) armor_penetration = static_cast<float>(dam_amount) * 0.015f;

  Explosion* made = as_explosion(make_thing(world, &world.pack().get<ThingDef>("Explosion")));
  if (made == nullptr) throw std::logic_error("ThingDefOf.Explosion is not an Explosion");
  Explosion& explosion = *made;
  spawn(world, explosion, params.center);
  ExplosionState& state = explosion.explosion;
  if (params.direction.has_value()) {
    calculate_needed_los_to_cells(world.map(), params.center, *params.direction, state.need_los_to_cell1,
                                  state.need_los_to_cell2);
  }
  state.radius = params.radius;
  state.dam_type = params.dam_type;
  state.instigator = params.instigator;
  state.dam_amount = dam_amount;
  state.armor_penetration = armor_penetration;
  state.weapon = params.weapon;
  state.projectile = params.projectile;
  state.intended_target = params.intended_target;
  state.pre_explosion_spawn_thing_def = params.pre_explosion_spawn_thing_def;
  state.pre_explosion_spawn_chance = params.pre_explosion_spawn_chance;
  state.pre_explosion_spawn_thing_count = params.pre_explosion_spawn_thing_count;
  state.post_explosion_spawn_thing_def = params.post_explosion_spawn_thing_def;
  state.post_explosion_spawn_thing_def_water = params.post_explosion_spawn_thing_def_water;
  state.post_explosion_spawn_chance = params.post_explosion_spawn_chance;
  state.post_explosion_spawn_thing_count = params.post_explosion_spawn_thing_count;
  state.apply_damage_to_explosion_cells_neighbors = params.apply_damage_to_explosion_cells_neighbors;
  state.chance_to_start_fire = params.chance_to_start_fire;
  state.damage_falloff = params.damage_falloff;
  state.exclude_radius = params.exclude_radius;
  state.affected_angle = params.affected_angle;
  state.flammability_chance_curve = params.flammability_chance_curve;
  state.propagation_speed = params.propagation_speed;
  state.override_cells = params.override_cells;
  state.post_explosion_spawn_single_thing_def = params.post_explosion_spawn_single_thing_def;
  state.pre_explosion_spawn_single_thing_def = params.pre_explosion_spawn_single_thing_def;
  state.post_explosion_gas_type = params.post_explosion_gas_type;
  state.post_explosion_gas_radius_override = params.post_explosion_gas_radius_override;
  state.post_explosion_gas_amount = params.post_explosion_gas_amount;
  start_explosion(world, explosion, params.ignored_things);
  return explosion;
}

std::vector<Cell> explosion_cells_to_hit(const World& world, Cell center, float radius,
                                         std::optional<Cell> need_los_to_cell1, std::optional<Cell> need_los_to_cell2,
                                         std::optional<FloatRange> affected_angle) {
  const Map& map = world.map();
  std::vector<Cell> open_cells;
  std::vector<Cell> adj_wall_cells;
  const float min_angle = affected_angle ? affected_angle->min : 0.0f;
  const float max_angle = affected_angle ? affected_angle->max : 0.0f;
  const int count = gen_radial::num_cells_in_radius(radius);
  for (int i = 0; i < count; ++i) {
    const Cell c = center + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (!c.in_bounds(map.size()) || !gen_sight::line_of_sight(center, c, map, true)) continue;
    if (affected_angle.has_value()) {
      const float length = (c - center).length_horizontal();
      const float fraction = length / radius;
      if (!(length > 0.5f)) continue;
      const float angle = mathf::atan2(static_cast<float>(-(c.z - center.z)), static_cast<float>(c.x - center.x)) *
                          kRadToDeg;
      if (angle - min_angle < -0.5f * fraction || angle - max_angle > 0.5f * fraction) continue;
    }
    if (need_los_to_cell1.has_value() || need_los_to_cell2.has_value()) {
      const bool seen1 = need_los_to_cell1.has_value() && gen_sight::line_of_sight(*need_los_to_cell1, c, map);
      const bool seen2 = need_los_to_cell2.has_value() && gen_sight::line_of_sight(*need_los_to_cell2, c, map);
      if (!seen1 && !seen2) continue;
    }
    open_cells.push_back(c);
  }
  for (const Cell c : open_cells) {
    const Building* edifice = gen_grid::get_edifice(c, map);
    const bool closed_full_edifice = edifice != nullptr && edifice->def->fillage() == FillCategory::Full &&
                                     !(edifice->door.has_value() && edifice->door->open);
    if (!gen_grid::walkable(c, map) || closed_full_edifice) continue;
    for (const Cell direction : gen_adj::kCardinalDirections) {
      const Cell wall = c + direction;
      if (wall.in_hor_dist_of(center, radius) && wall.in_bounds(map.size()) && !gen_grid::standable(wall, map) &&
          gen_grid::get_edifice(wall, map) != nullptr && std::ranges::find(open_cells, wall) == open_cells.end() &&
          std::ranges::find(adj_wall_cells, wall) == adj_wall_cells.end()) {
        adj_wall_cells.push_back(wall);
      }
    }
  }
  open_cells.insert(open_cells.end(), adj_wall_cells.begin(), adj_wall_cells.end());
  return open_cells;
}

int cell_affect_tick(const Explosion& explosion, Cell cell) {
  const ExplosionState& state = explosion.explosion;
  return state.start_tick +
         static_cast<int>((cell - explosion.position).length_horizontal() * 1.5f / state.propagation_speed);
}

int damage_amount_at(const Explosion& explosion, Cell cell, Rand& rand) {
  const ExplosionState& state = explosion.explosion;
  // Harmony_ExplosionCE_GetDamageAmountAt: an ExplosionCE's own rule.
  if (state.ce.has_value()) return ce::damage_amount_at(explosion, cell, rand);
  if (!state.damage_falloff) return state.dam_amount;
  const float t = cell.distance_to(explosion.position) / state.radius;
  const float amount = static_cast<float>(state.dam_amount);
  return mathf::max(rand.round_random(mathf::lerp(amount, amount * 0.2f, t)), 1);
}

float armor_penetration_at(const Explosion& explosion, Cell cell) {
  const ExplosionState& state = explosion.explosion;
  // Harmony_ExplosionCE_GetArmorPenetrationAt: an ExplosionCE's own rule.
  if (state.ce.has_value()) return ce::armor_penetration_at(explosion, cell);
  if (!state.damage_falloff) return state.armor_penetration;
  const float t = cell.distance_to(explosion.position) / state.radius;
  return mathf::lerp(state.armor_penetration, state.armor_penetration * 0.2f, t);
}

void explosion_tick(World& world, Explosion& explosion) {
  ExplosionState& state = explosion.explosion;
  // ExplosionCE.Tick replaces Explosion.Tick.
  if (state.ce.has_value()) {
    ce::explosion_tick(world, explosion);
    return;
  }
  Rand rand = detail::open_stream(world, explosion, rng::kExplosion);
  while (!state.cells_to_affect.empty() && world.tick() >= cell_affect_tick(explosion, state.cells_to_affect.back())) {
    const Cell c = state.cells_to_affect.back();
    affect_cell(world, explosion, c, rand);
    state.cells_to_affect.pop_back();
  }
  if (!state.cells_to_affect.empty()) return;
  // Explosion.ExplosionEnded.
  try_spawn_single_thing(world, explosion, state.post_explosion_spawn_single_thing_def, &rand);
  destroy(world, explosion);
}

void notify_nearby_pawns_of_dangerous_explosive(World& world, Thing& exploder, const DamageDef& damage,
                                                const Faction* only_faction, Thing* instigator) {
  if (world.listener == nullptr) return;
  const Map& map = world.map();
  auto can_notify = [&](const Pawn& pawn) {
    return race_props(pawn).humanlike() && (only_faction == nullptr || pawn.faction == only_faction->id) &&
           health::external_violence_for(damage, pawn);
  };
  // The rooms the exploder overlaps: those of the ring around an impassable
  // exploder's rect, else its own (null for none).
  std::vector<Room*> exploder_overlap_rooms;
  if (exploder.def->passability == Traversability::Impassable) {
    for (const Cell edge : gen_adj::occupied_rect(exploder).expanded_by(1).edge_cells()) {
      Room* room = room_at(edge, map);
      if (std::ranges::find(exploder_overlap_rooms, room) == exploder_overlap_rooms.end()) {
        exploder_overlap_rooms.push_back(room);
      }
    }
  } else {
    exploder_overlap_rooms.push_back(get_room(exploder));
  }
  Pawn* instigator_pawn = instigator != nullptr ? as_pawn(*instigator) : nullptr;
  if (instigator_pawn != nullptr && instigator_pawn->spawned && can_notify(*instigator_pawn)) {
    world.listener->dangerous_exploder_about_to_explode(world, *instigator_pawn, exploder);
  }
  const int count = gen_radial::num_cells_in_radius(kPawnNotifyRadius);
  for (int i = 0; i < count; ++i) {
    const Cell c = exploder.position + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (!c.in_bounds(map.size())) continue;
    const std::vector<Thing*> things = gen_grid::get_thing_list(c, map);
    for (Thing* thing : things) {
      Pawn* pawn = as_pawn(*thing);
      if (pawn == nullptr || !can_notify(*pawn) || pawn == instigator_pawn) continue;
      Room* room = get_room(*pawn);
      if (room == nullptr || room->cell_count() == 1 ||
          (std::ranges::find(exploder_overlap_rooms, room) != exploder_overlap_rooms.end() &&
           gen_sight::line_of_sight_to_thing(pawn->position, exploder, map, true))) {
        world.listener->dangerous_exploder_about_to_explode(world, *pawn, exploder);
      }
    }
  }
}

}  // namespace rwsim::combat
