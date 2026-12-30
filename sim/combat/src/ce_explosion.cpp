// Combat Extended's explosions: CombatExtended.GenExplosionCE, ExplosionCE
// with Harmony_ExplosionCE, CompExplosiveCE, CompFragments and
// Harmony_CompExplosive_Detonate_Transpiler (combat/ce_explosion.hpp).

#include "rwsim/combat/ce_explosion.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/cell_indices.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat::ce {

namespace {

// GenExplosionCE.MinExplosionScale and MaxExplosionScale.
constexpr float kMinExplosionScale = 0.1f;
constexpr float kMaxExplosionScale = 10.0f;
// ExplosionCE.PressurePerDamage, MaxMergeTicks and MaxMergeRange.
constexpr float kPressurePerDamage = 0.3f;
constexpr float kMaxMergeTicks = 3.0f;
constexpr float kMaxMergeRange = 3.0f;
// AmmoUtility.ExplosiveArmorPenetrationMultiplier.
constexpr float kExplosiveArmorPenetrationMultiplier = 0.4f;
// Settings.explosionFalloffFactor and explosionPenMultiplier, at their
// defaults; Settings.mergeExplosions is on by default.
constexpr float kExplosionFalloffFactor = 1.0f;
constexpr float kExplosionPenMultiplier = 1.0f;
constexpr bool kMergeExplosions = true;
// CompFragments.TicksToSpawnAllFrag.
constexpr float kTicksToSpawnAllFrag = 10.0f;

// The defs CE's explosion rules name: CE_ThingDefOf.ExplosionCE,
// DamageDefOf.Bomb (CompProperties_ExplosiveCE.ResolveReferences' default) and
// ExplosionCE.defaultCurve, the curve of the last GameSetupStep_ExplosionCurve
// by GameSetupStepDef.order (the game runs the steps in that order, and each
// sets the static). Resolved once per pack; only the CE pack set has them.
struct CeExplosionDefs {
  explicit CeExplosionDefs(const DataPack& pack)
      : explosion_ce(pack.get<ThingDef>("ExplosionCE")),
        bomb(pack.get<DamageDef>("Bomb")),
        default_curve(find_default_curve(pack)) {}

  static const SimpleCurve& find_default_curve(const DataPack& pack) {
    std::vector<const GameSetupStepDef*> steps;
    for (const GameSetupStepDef& def : pack.defs<GameSetupStepDef>()) steps.push_back(&def);
    std::ranges::stable_sort(steps, {}, &GameSetupStepDef::order);
    const SimpleCurve* curve = nullptr;
    for (const GameSetupStepDef* def : steps) {
      if (def->setup_step == nullptr) continue;
      if (const auto* step = def->setup_step->as<GameSetupStep_ExplosionCurve>()) {
        curve = &step->default_explosion_falloff_curve;
      }
    }
    if (curve == nullptr) throw std::logic_error("the pack has no GameSetupStep_ExplosionCurve (ExplosionCE.defaultCurve)");
    return *curve;
  }

  const ThingDef& explosion_ce;
  const DamageDef& bomb;
  const SimpleCurve& default_curve;
};

const CeExplosionDefs& defs_of(const World& world) { return world.pack().derived<CeExplosionDefs>(); }

ExplosionCeState& ce_of(Explosion& explosion) {
  if (!explosion.explosion.ce.has_value()) throw std::logic_error(describe(explosion) + " is not an ExplosionCE");
  return *explosion.explosion.ce;
}

// IntVec3.DistanceTo.
float distance_to(Cell a, Cell b) { return a.distance_to(b); }

// The falloff curve do_explosion resolved (falloff_curve).
const SimpleCurve& resolved_curve(const Explosion& explosion) {
  const SimpleCurve* curve = explosion.explosion.ce.value().falloff_curve;
  if (curve == nullptr) throw std::logic_error(describe(explosion) + " has no falloff curve resolved");
  return *curve;
}

void start_explosion(World& world, Explosion& explosion, const std::vector<Thing*>& ignored_things);

// ExplosionCE.MergeWith(other): whether the two explosions can be one, and
// which one goes on (the one that started last, or this one when neither
// started) with the other's damage, chances and reach added in.
bool merge_with(World& world, Explosion& self, Explosion& other, Explosion*& merged, Explosion*& non_merged) {
  ExplosionState& a = self.explosion;
  ExplosionState& b = other.explosion;
  const ExplosionCeState& a_ce = ce_of(self);
  const ExplosionCeState& b_ce = ce_of(other);
  // A start tick of 0 is an explosion that has not started: now.
  const int now = world.tick();
  const int start_diff = (b.start_tick == 0 ? now : b.start_tick) - (a.start_tick == 0 ? now : a.start_tick);
  if (mathf::abs(static_cast<float>(start_diff)) > kMaxMergeTicks) return false;
  if (b.damage_falloff != a.damage_falloff) return false;
  if (b.dam_type != a.dam_type) return false;
  if (mathf::sign(b_ce.height - kWallCollisionHeight) != mathf::sign(a_ce.height - kWallCollisionHeight)) return false;
  if (a.pre_explosion_spawn_thing_def != nullptr && b.pre_explosion_spawn_thing_def != nullptr &&
      b.pre_explosion_spawn_thing_def != a.pre_explosion_spawn_thing_def) {
    return false;
  }
  if (a.post_explosion_spawn_thing_def != nullptr && b.post_explosion_spawn_thing_def != nullptr &&
      b.post_explosion_spawn_thing_def != a.post_explosion_spawn_thing_def) {
    return false;
  }
  // The instigator "equal enough": the new instigator stays null unless the
  // two differ and at most one is a pawn.
  Thing* new_instigator = nullptr;
  if (b.instigator != nullptr && a.instigator != nullptr) {
    if (b.intended_target != nullptr && a.intended_target != nullptr &&
        hostile_to(world, *b.intended_target, *b.instigator) && hostile_to(world, *a.intended_target, *a.instigator)) {
      if (a.instigator->faction != kNoFaction && b.instigator->faction != kNoFaction &&
          a.instigator->faction != b.instigator->faction) {
        return false;
      }
    } else if (b.instigator != a.instigator) {
      const bool a_pawn = as_pawn(*a.instigator) != nullptr;
      const bool b_pawn = as_pawn(*b.instigator) != nullptr;
      if (a_pawn && b_pawn) return false;
      if (a_pawn) {
        new_instigator = a.instigator;
      } else if (b_pawn) {
        new_instigator = b.instigator;
      }
      const bool a_ammo = is_a(*a.instigator, "AmmoThing");
      const bool b_ammo = is_a(*b.instigator, "AmmoThing");
      if (a_ammo || b_ammo) {
        new_instigator = a_ammo ? b.instigator : a.instigator;
      } else {
        Rand rand = detail::open_stream(world, self, rng::kExplosion);
        new_instigator = rand.value() < 0.5f ? a.instigator : b.instigator;
      }
    }
  }
  if (b.weapon != nullptr && a.weapon != nullptr && b.weapon != a.weapon) return false;
  if (b.projectile != nullptr && a.projectile != nullptr && b.projectile != a.projectile) return false;
  if (b.need_los_to_cell1 != a.need_los_to_cell1) return false;
  if (b.need_los_to_cell2 != a.need_los_to_cell2) return false;

  merged = start_diff <= 0 ? &self : &other;
  non_merged = start_diff <= 0 ? &other : &self;
  ExplosionState& m = merged->explosion;
  const ExplosionState& n = non_merged->explosion;
  m.instigator = new_instigator;
  // The ignored things both lists hold (this one's order), then each
  // instigator its own list ignores; a HashSet listed in insertion order.
  std::vector<Thing*> ignored;
  const auto add = [&](Thing* thing) {
    if (std::ranges::find(ignored, thing) == ignored.end()) ignored.push_back(thing);
  };
  for (Thing* thing : a.ignored_things) {
    if (std::ranges::find(b.ignored_things, thing) != b.ignored_things.end()) add(thing);
  }
  if (std::ranges::find(a.ignored_things, a.instigator) != a.ignored_things.end()) add(a.instigator);
  if (std::ranges::find(b.ignored_things, b.instigator) != b.ignored_things.end()) add(b.instigator);
  // The pair's chances combine so the same spread of things comes out on
  // average; this one's values are read before the merged one is written,
  // which is this one or the other.
  const float a_fire = a.chance_to_start_fire;
  const float b_fire = b.chance_to_start_fire;
  const float a_pre = a.pre_explosion_spawn_chance;
  const float b_pre = b.pre_explosion_spawn_chance;
  const float a_post = a.post_explosion_spawn_chance;
  const float b_post = b.post_explosion_spawn_chance;
  const int a_pre_count = a.pre_explosion_spawn_thing_count;
  const int b_pre_count = b.pre_explosion_spawn_thing_count;
  const int a_post_count = a.post_explosion_spawn_thing_count;
  const int b_post_count = b.post_explosion_spawn_thing_count;
  const int a_damage = a.dam_amount;
  const int b_damage = b.dam_amount;
  const float a_pen = a.armor_penetration;
  const float b_pen = b.armor_penetration;
  const float a_radius = a.radius;
  const float b_radius = b.radius;
  m.ignored_things = std::move(ignored);
  m.chance_to_start_fire = 1.0f - (1.0f - a_fire) * (1.0f - b_fire);
  // Two chances of 0 divide 0 by 0, which Mathf.RoundToInt turns into
  // int.MinValue; the count is never read then (no spawn can pass the chance).
  const auto combined_count = [](int count_a, float chance_a, int count_b, float chance_b) {
    const float denominator = 1.0f - (1.0f - chance_a) * (1.0f - chance_b);
    if (denominator == 0.0f) return INT_MIN;
    return mathf::round_to_int((static_cast<float>(count_a) * chance_a + static_cast<float>(count_b) * chance_b) /
                               denominator);
  };
  m.pre_explosion_spawn_thing_count = combined_count(a_pre_count, a_pre, b_pre_count, b_pre);
  m.pre_explosion_spawn_chance = 1.0f - (1.0f - a_pre) * (1.0f - b_pre);
  m.post_explosion_spawn_thing_count = combined_count(a_post_count, a_post, b_post_count, b_post);
  m.post_explosion_spawn_chance = 1.0f - (1.0f - a_post) * (1.0f - b_post);
  // The damage adds up, as if both had gone off.
  m.armor_penetration = mathf::max(static_cast<float>(a_damage) * kPressurePerDamage, a_pen) +
                        mathf::max(static_cast<float>(b_damage) * kPressurePerDamage, b_pen);
  m.dam_amount = a_damage + b_damage;
  ExplosionCeState& m_ce = ce_of(*merged);
  if (!m.apply_damage_to_explosion_cells_neighbors && n.apply_damage_to_explosion_cells_neighbors) {
    m.apply_damage_to_explosion_cells_neighbors = true;
    m_ce.radius_change = true;
  }
  if (a_radius != b_radius && m.radius < n.radius) {
    m.radius = mathf::max(a_radius, b_radius);
    m_ce.radius_change = true;
  }
  return true;
}

// The first ExplosionCE in the cell's things other than this one and not yet
// merged away (Enumerable.FirstOrDefault).
Explosion* mergeable_explosion_in(World& world, Cell cell, const Explosion& self) {
  const ThingDef& def = defs_of(world).explosion_ce;
  for (Thing* thing : gen_grid::get_thing_list(cell, world.map())) {
    if (thing->def != &def || thing == &self) continue;
    Explosion* other = as_explosion(*thing);
    if (other != nullptr && !ce_of(*other).to_be_merged) return other;
  }
  return nullptr;
}

// ExplosionCE.RestartAfterMerge: an explosion not yet started, or one whose
// reach grew, starts (again) with its merged ignored things.
void restart_after_merge(World& world, Explosion& explosion) {
  ExplosionCeState& ce = ce_of(explosion);
  if (explosion.explosion.start_tick == 0 || ce.radius_change) {
    const std::vector<Thing*> ignored = explosion.explosion.ignored_things;
    start_explosion(world, explosion, ignored);
    ce.radius_change = false;
  }
}

// ExplosionCE.StartExplosionCE: with Settings.mergeExplosions, a mergeable
// ExplosionCE on the cell, else on the cells within MaxMergeRange in radial
// order, merges with this one; the merged explosion is (re)started and the
// other ends at its next tick. Otherwise the explosion takes the ignored
// things unless it already has some, lists its cells (ExplosionCellsToHit,
// never overrideCells) and their neighbours when asked, sorts them by affect
// tick, tells the pawns around and spawns its pre-explosion single thing.
// DamageWorker.ExplosionStart's heat and visual effects, the sound and the
// water splash are out of scope; their draws end the explosion's stream for
// the tick, so they are left out too.
void start_explosion(World& world, Explosion& explosion, const std::vector<Thing*>& ignored_things) {
  if (kMergeExplosions) {
    Explosion* existing = mergeable_explosion_in(world, explosion.position, explosion);
    if (existing == nullptr) {
      const int count = gen_radial::num_cells_in_radius(kMaxMergeRange);
      for (int i = 1; i < count && existing == nullptr; ++i) {
        const Cell c = explosion.position + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
        if (c.in_bounds(world.map().size())) existing = mergeable_explosion_in(world, c, explosion);
      }
    }
    if (existing != nullptr) {
      Explosion* merged = nullptr;
      Explosion* non_merged = nullptr;
      if (merge_with(world, explosion, *existing, merged, non_merged)) {
        ce_of(*non_merged).to_be_merged = true;
        restart_after_merge(world, *merged);
        return;
      }
    }
  }
  // An unspawned explosion logs an error and does nothing.
  if (!explosion.spawned) return;
  ExplosionState& state = explosion.explosion;
  if (state.ignored_things.empty()) state.ignored_things = ignored_things;
  state.start_tick = world.tick();
  state.cells_to_affect.clear();
  state.damaged_things.clear();
  state.added_cells_affected_only_by_damage.clear();
  state.cells_to_affect = explosion_cells_to_hit(world, explosion);
  if (state.apply_damage_to_explosion_cells_neighbors) detail::add_cells_neighbors(world.map(), state);
  detail::sort_cells_by_affect_tick(explosion);
  detail::notify_explosion(world, explosion);
  detail::try_spawn_explosion_single_thing(world, explosion, state.pre_explosion_spawn_single_thing_def, nullptr);
}

// CompFragments.FragRoutine's loop body for one fragment: spawned on the
// cell, launched at a random elevation and bearing within the ranges at the
// routine's speed, its shadow drawn, then ticked once (fragments often hit
// something at once).
void throw_one_fragment(World& world, const FragmentRoutine& routine, Rand& rand) {
  Thing& fragment = make_thing(world, routine.fragment);
  spawn(world, fragment, routine.cell);
  ProjectileCeState& state = state_of(fragment);
  state.can_target_self = routine.can_target_self;
  state.min_collision_distance = routine.min_collision_distance;
  // logMisses only changes the battle log.
  const float elevation = mathf::asin(rand.range(routine.angle_sin_range.min, routine.angle_sin_range.max));
  const float bearing = std::fmod(rand.range(routine.xz_angle_range.min, routine.xz_angle_range.max) + 360.0f, 360.0f);
  CeLaunchParams params;
  params.launcher = routine.instigator;
  params.origin = routine.exact_origin;
  params.shot_angle = elevation;
  params.shot_rotation = bearing;
  params.shot_height = routine.height;
  params.shot_speed = routine.speed_factor * routine.fragment->projectile->speed;
  // The fragment is its own equipment: its damage and penetration multipliers
  // are the fragment's stats.
  params.equipment = &fragment;
  launch(world, fragment, params, rand);
  // castShadow, which only the drawing reads.
  static_cast<void>(rand.value() < routine.shadow_chance);
  // projectile.Tick(): ThingWithComps.Tick, then the flight.
  tick_thing(world, fragment);
}

// One batch of the routine: up to per_batch fragments, from its source's
// kCeFragments stream.
void throw_batch(World& world, FragmentRoutine& routine) {
  Thing* source = world.find(routine.source);
  if (source == nullptr) throw std::logic_error("a FragRoutine lost the thing that threw it");
  Rand rand = detail::open_stream(world, *source, rng::kCeFragments);
  for (int thrown = 0; thrown < routine.per_batch && routine.left > 0; ++thrown) {
    --routine.left;
    throw_one_fragment(world, routine, rand);
  }
}

}  // namespace

Explosion& do_explosion(World& world, const CeExplosionParams& params) {
  if (params.dam_type == nullptr) throw std::invalid_argument("GenExplosionCE.DoExplosion needs a damage type");
  detail::require_supported_explosion_worker(*params.dam_type);
  const float scale_factor =
      params.scale_factor <= 0.0f ? 1.0f : mathf::clamp(params.scale_factor, kMinExplosionScale, kMaxExplosionScale);
  int dam_amount = params.dam_amount;
  float armor_penetration = params.armor_penetration;
  if (dam_amount < 0) {
    dam_amount = params.dam_type->default_damage;
    armor_penetration = params.dam_type->default_armor_penetration;
    // An explosion without a defined damage logs an error and deals 1.
    if (dam_amount < 0) dam_amount = 1;
  }
  dam_amount = mathf::round_to_int(static_cast<float>(dam_amount) * scale_factor);
  const float radius = params.radius * scale_factor;
  armor_penetration *= scale_factor;

  Explosion* made = as_explosion(make_thing(world, &defs_of(world).explosion_ce));
  if (made == nullptr || !made->explosion.ce.has_value()) throw std::logic_error("CE_ThingDefOf.ExplosionCE is no ExplosionCE");
  Explosion& explosion = *made;
  // GenSpawn.Spawn logs an error for a cell off the map and returns null, and
  // the first field set on it raises the NullReferenceException.
  if (!params.center.in_bounds(world.map().size())) {
    throw GameNullReference("GenExplosionCE.DoExplosion at " + to_string(params.center) +
                            ", off the map, where GenSpawn.Spawn spawned no ExplosionCE");
  }
  spawn(world, explosion, params.center);
  ExplosionState& state = explosion.explosion;
  if (params.direction.has_value()) {
    detail::calculate_needed_los_to_cells(world.map(), params.center, *params.direction, state.need_los_to_cell1,
                                          state.need_los_to_cell2);
  }
  ExplosionCeState& ce = *state.ce;
  ce.height = params.height;
  state.radius = radius;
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
  state.post_explosion_spawn_chance = params.post_explosion_spawn_chance;
  state.post_explosion_spawn_thing_count = params.post_explosion_spawn_thing_count;
  state.apply_damage_to_explosion_cells_neighbors = params.apply_damage_to_explosion_cells_neighbors;
  state.chance_to_start_fire = params.chance_to_start_fire;
  state.damage_falloff = params.damage_falloff;
  state.post_explosion_gas_type = params.post_explosion_gas_type;
  state.post_explosion_gas_radius_override = params.post_explosion_gas_radius_override;
  state.post_explosion_gas_amount = params.post_explosion_gas_amount;
  state.affected_angle = params.affected_angle;
  state.propagation_speed = params.propagation_speed;
  state.exclude_radius = params.exclude_radius;
  state.post_explosion_spawn_thing_def_water = params.post_explosion_spawn_thing_def_water;
  state.flammability_chance_curve = params.flammability_chance_curve;
  state.override_cells = params.override_cells;
  state.post_explosion_spawn_single_thing_def = params.post_explosion_spawn_single_thing_def;
  state.pre_explosion_spawn_single_thing_def = params.pre_explosion_spawn_single_thing_def;
  if (params.falloff_curve != nullptr) ce.falloff_curve = params.falloff_curve;
  // ExplosionCE.FalloffCurve resolves on first use from defs alone, so at once.
  falloff_curve(world, explosion);
  start_explosion(world, explosion, params.ignored_things);
  // CompExplosive's stack: the parent dies with the explosion when asked.
  if (params.destroy_afterwards && !params.explosion_parent_to_destroy->destroyed) {
    if (Pawn* pawn = as_pawn(*params.explosion_parent_to_destroy)) {
      health::kill(world, *pawn, nullptr);
    } else {
      kill(world, *params.explosion_parent_to_destroy);
    }
  }
  return explosion;
}

std::vector<Cell> explosion_cells_to_hit(const World& world, const Explosion& explosion) {
  const Map& map = world.map();
  const ExplosionState& state = explosion.explosion;
  const Cell center = explosion.position;
  const bool roofed = map.roof_grid().roofed(center);
  const bool above_roofs = state.ce.value().height >= kWallCollisionHeight;
  std::vector<Cell> open_cells;
  const int count = gen_radial::num_cells_in_radius(state.radius);
  for (int i = 0; i < count; ++i) {
    const Cell c = center + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (!c.in_bounds(map.size())) continue;
    if (above_roofs) {
      if ((!roofed && gen_sight::line_of_sight(center, c, map, false)) || !map.roof_grid().roofed(c)) {
        open_cells.push_back(c);
      }
    } else if (gen_sight::line_of_sight(center, c, map, true)) {
      if (state.need_los_to_cell1.has_value() || state.need_los_to_cell2.has_value()) {
        const bool seen1 =
            state.need_los_to_cell1.has_value() && gen_sight::line_of_sight(*state.need_los_to_cell1, c, map, false);
        const bool seen2 =
            state.need_los_to_cell2.has_value() && gen_sight::line_of_sight(*state.need_los_to_cell2, c, map, false);
        if (!seen1 && !seen2) continue;
      }
      open_cells.push_back(c);
    }
  }
  // The walls next to the open cells: CE adds a wall only when its list
  // already holds it, so none joins.
  return open_cells;
}

const SimpleCurve& falloff_curve(const World& world, Explosion& explosion) {
  ExplosionCeState& ce = ce_of(explosion);
  if (ce.falloff_curve != nullptr) return *ce.falloff_curve;
  const ThingDef* projectile = explosion.explosion.projectile;
  const ProjectilePropertiesCE* props =
      projectile != nullptr && projectile->projectile.has_value() ? projectile->projectile->ce.get() : nullptr;
  ce.falloff_curve = props != nullptr && !props->explosion_falloff_curve.empty() ? &props->explosion_falloff_curve
                                                                                 : &defs_of(world).default_curve;
  return *ce.falloff_curve;
}

int damage_amount_at(const Explosion& explosion, Cell cell, Rand& rand) {
  const ExplosionState& state = explosion.explosion;
  if (!state.damage_falloff) return state.dam_amount;
  const float dist = distance_to(cell, explosion.position) * kExplosionFalloffFactor;
  const SimpleCurve& curve = resolved_curve(explosion);
  return mathf::max(
      rand.round_random(static_cast<float>(state.dam_amount) * curve.evaluate(dist) * kExplosionPenMultiplier), 1);
}

float armor_penetration_at(const Explosion& explosion, Cell cell) {
  const ExplosionState& state = explosion.explosion;
  const float base_pen = mathf::max(static_cast<float>(state.dam_amount) * kPressurePerDamage, state.armor_penetration);
  if (!state.damage_falloff) return base_pen;
  const float dist = distance_to(cell, explosion.position) * kExplosionFalloffFactor;
  return base_pen * resolved_curve(explosion).evaluate(dist) * kExplosionPenMultiplier;
}

void explosion_tick(World& world, Explosion& explosion) {
  ExplosionState& state = explosion.explosion;
  const ExplosionCeState& ce = ce_of(explosion);
  Rand rand = detail::open_stream(world, explosion, rng::kExplosion);
  while (!ce.to_be_merged && !state.cells_to_affect.empty() &&
         world.tick() >= cell_affect_tick(explosion, state.cells_to_affect.back())) {
    const Cell c = state.cells_to_affect.back();
    detail::affect_explosion_cell(world, explosion, c, rand);
    state.cells_to_affect.pop_back();
  }
  if (!ce.to_be_merged && !state.cells_to_affect.empty()) return;
  // Explosion.ExplosionEnded.
  detail::try_spawn_explosion_single_thing(world, explosion, state.post_explosion_spawn_single_thing_def, &rand);
  destroy(world, explosion);
}

void explode(World& world, Thing& thing, Thing* instigator, Vector3 pos, Rand& rand, float scale_factor,
             std::optional<float> direction, std::vector<Thing*> ignored_things) {
  const auto* props = thing.def->comp_properties<CompProperties_ExplosiveCE>();
  if (props == nullptr) throw std::logic_error(describe(thing) + " has no CompExplosiveCE");
  const Cell cell = pos.to_cell();
  // Exploding off the map logs a warning and does nothing.
  if (!cell.in_bounds(world.map().size())) return;
  for (const Poly<CompProperties>& comp : thing.def->comps) {
    if (comp == nullptr) continue;
    if (const auto* fragments = comp->as<CompProperties_Fragments>()) {
      throw_fragments(world, thing, *fragments, pos, instigator);
    }
  }
  if (props->explosive_radius <= 0.0f) return;
  CeExplosionParams params;
  params.center = cell;
  params.radius = props->explosive_radius;
  params.dam_type = props->explosive_damage_type != nullptr ? props->explosive_damage_type : &defs_of(world).bomb;
  params.instigator = instigator;
  params.dam_amount = rand.round_random(props->damage_amount_base);
  params.armor_penetration = props->damage_amount_base * kExplosiveArmorPenetrationMultiplier;
  params.projectile = thing.def;
  params.post_explosion_spawn_thing_def = props->post_explosion_spawn_thing_def;
  params.post_explosion_spawn_chance = props->post_explosion_spawn_chance;
  params.post_explosion_spawn_thing_count = props->post_explosion_spawn_thing_count;
  params.post_explosion_gas_type = props->post_explosion_gas_type;
  params.post_explosion_gas_radius_override = props->post_explosion_gas_radius_override;
  params.post_explosion_gas_amount = props->post_explosion_gas_amount;
  params.apply_damage_to_explosion_cells_neighbors = props->apply_damage_to_explosion_cells_neighbors;
  params.pre_explosion_spawn_thing_def = props->pre_explosion_spawn_thing_def;
  params.pre_explosion_spawn_chance = props->pre_explosion_spawn_chance;
  params.pre_explosion_spawn_thing_count = props->pre_explosion_spawn_thing_count;
  params.chance_to_start_fire = props->chance_to_start_fire;
  params.damage_falloff = props->damage_falloff;
  params.direction = direction;
  params.ignored_things = std::move(ignored_things);
  params.height = pos.y;
  params.scale_factor = scale_factor;
  params.pre_explosion_spawn_single_thing_def = props->pre_explosion_spawn_single_thing_def;
  params.post_explosion_spawn_single_thing_def = props->post_explosion_spawn_single_thing_def;
  do_explosion(world, params);
}

void throw_fragments(World& world, Thing& thing, const CompProperties_Fragments& props, Vector3 pos,
                     Thing* instigator) {
  if (props.fragments.empty()) return;
  // Throwing off the map logs a warning and does nothing.
  if (!pos.to_cell().in_bounds(world.map().size())) return;
  float height = 0.0f;
  FloatRange y_angle_range = props.frag_angle_range;
  FloatRange xz_angle_range = props.frag_xz_angle_range;
  if (thing.projectile_ce.has_value()) {
    const ProjectileCeState& projectile = *thing.projectile_ce;
    height = projectile.exact_position.y;
    // Fragments of the default range flying off at building height are
    // launched down, -30 degrees a vertical cell, so they do not fly over
    // the pawns below.
    if (height > 0.1f && mathf::approximately(props.frag_angle_range.min, 0.5f)) y_angle_range.min = -30.0f * height;
    xz_angle_range = FloatRange{projectile.shot_rotation + props.frag_xz_angle_range.min,
                                projectile.shot_rotation + props.frag_xz_angle_range.max};
  }
  for (const ThingDefCountClass& fragment : props.fragments) {
    // newCount.count = RoundToInt(count * scaleFactor) on the def's own entry,
    // which every caller's scale of 1 leaves as it is.
    FragmentRoutine routine;
    routine.source = thing.id;
    routine.cell = pos.to_cell();
    routine.exact_origin = Vector2(pos.x, pos.z);
    routine.height = height < 0.001f ? 0.001f : height;
    routine.instigator = instigator;
    routine.fragment = fragment.thing_def;
    routine.left = fragment.count;
    routine.per_batch = mathf::ceil_to_int(static_cast<float>(fragment.count) / kTicksToSpawnAllFrag);
    routine.speed_factor = props.frag_speed_factor;
    routine.shadow_chance = props.frag_shadow_chance;
    routine.angle_sin_range = FloatRange{mathf::sin(y_angle_range.min * mathf::kDeg2Rad),
                                         mathf::sin(y_angle_range.max * mathf::kDeg2Rad)};
    routine.xz_angle_range = xz_angle_range;
    // StartCoroutine runs the routine to its first WaitForEndOfFrame.
    throw_batch(world, routine);
    if (routine.left > 0) world.ce_combat.fragment_routines.push_back(routine);
  }
}

void fragment_routines_frame_end(World& world) {
  std::vector<FragmentRoutine>& routines = world.ce_combat.fragment_routines;
  // A routine a batch starts waits for the next frame's end.
  const std::size_t waiting = routines.size();
  std::size_t kept = 0;
  for (std::size_t i = 0; i < waiting; ++i) {
    FragmentRoutine routine = routines[i];
    try {
      throw_batch(world, routine);
      if (routine.left > 0) routines[kept++] = routine;
    } catch (const GameNullReference&) {
    } catch (const GridIndexOutOfRange&) {
    }
  }
  routines.erase(routines.begin() + static_cast<std::ptrdiff_t>(kept),
                 routines.begin() + static_cast<std::ptrdiff_t>(waiting));
}

void detonate_explosion(World& world, Thing& thing, const ExplosionParams& params, bool destroyed_through_detonation) {
  CeExplosionParams ce_params;
  static_cast<ExplosionParams&>(ce_params) = params;
  ce_params.height = 0.0f;
  ce_params.scale_factor = mathf::pow(static_cast<float>(thing.stack_count), 0.333f);
  ce_params.destroy_afterwards = destroyed_through_detonation;
  ce_params.explosion_parent_to_destroy = &thing;
  do_explosion(world, ce_params);
  // ThrowFragments: the parent's first CompFragments, from
  // parent.PositionHeld.ToVector3(), the corner of the cell at the ground.
  if (const auto* fragments = thing.def->comp_properties<CompProperties_Fragments>()) {
    const Cell held = thing.position_held();
    throw_fragments(world, thing, *fragments,
                    Vector3(static_cast<float>(held.x), 0.0f, static_cast<float>(held.z)), params.instigator);
  }
}

}  // namespace rwsim::combat::ce
