// RimWorld.Fire and RimWorld.FireUtility.

#include "rwsim/combat/fire.hpp"

#include <algorithm>
#include <stdexcept>
#include <vector>

#include "internal.hpp"
#include "rwsim/combat/ce_fire.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/vacuum_grid.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat {
namespace {

// Fire's constants.
constexpr int kComplexCalcsInterval = 150;
constexpr float kMinSizeForIgniteMovables = 0.4f;
constexpr float kFireBaseGrowthPerTick = 0.00055f;
constexpr IntRange kSmokeIntervalRange{130, 200};
constexpr int kFireCountParticlesOff = 15;

// FireUtility.ChanceToCatchFirePerSecondForPawnFromFlammability.
SimpleCurve chance_to_catch_fire_per_second_curve() {
  return SimpleCurve({{0.0f, 0.0f}, {0.1f, 0.07f}, {0.3f, 1.0f}, {1.0f, 1.0f}});
}

const StatDef& flammability_stat(const World& world) { return world.pack().get<StatDef>("Flammability"); }

float flammability(const World& world, const Thing& thing) {
  if (world.stats == nullptr) throw std::logic_error("flammability requires World.stats");
  return world.stats->stat_value(thing, flammability_stat(world), true);
}

}  // namespace

namespace {

// FireUtility.Flammable for a TerrainDef.
bool terrain_flammable(const World& world, const TerrainDef& terrain) {
  return terrain_stat_abstract(terrain, flammability_stat(world)) > 0.01f;
}

const ThingDef& fire_def(const World& world) { return world.pack().get<ThingDef>("Fire"); }

bool combat_extended(const World& world) { return world.ruleset() == Ruleset::CombatExtended; }

// Fire.SpreadInterval, which Harmony_Fire_SpreadInterval replaces under Combat
// Extended.
float spread_interval_of(const World& world, const Fire& fire) {
  return combat_extended(world) ? ce::spread_interval(world, fire) : spread_interval(fire);
}

// Fire.SpawnSetup's last statement, after the base, RecalcPathsOnAndAroundMe
// and the lesson: ticksSinceSpread starts at a random point of the interval.
void fire_spawn_setup(World& world, Fire& fire) {
  Rand rand = detail::open_stream(world, fire, rng::kFire);
  fire.fire.ticks_since_spread = static_cast<int>(spread_interval_of(world, fire) * rand.value());
}

Fire& make_fire(World& world, float fire_size, Thing* instigator) {
  Fire* fire = as_fire(make_thing(world, &fire_def(world)));
  if (fire == nullptr) throw std::logic_error("ThingDefOf.Fire is not a Fire");
  fire->fire.fire_size = fire_size;
  fire->fire.instigator = instigator;
  return *fire;
}

// Fire.SpawnSmokeParticles: the smoke and glow flecks are visual; the next
// smoke interval shrinks with the fire's size, plus up to 9 random ticks.
void spawn_smoke_particles(Fire& fire, Rand& rand) {
  const float size_factor = 1.0f - mathf::min(fire.fire.fire_size / 2.0f, 1.0f);
  const int lerped = kSmokeIntervalRange.min +
                     mathf::round_to_int(size_factor * static_cast<float>(kSmokeIntervalRange.max - kSmokeIntervalRange.min));
  fire.fire.ticks_until_smoke = lerped + static_cast<int>(10.0f * rand.value());
}

// Fire.DoFireDamage: 1.875 to 7.5 Flame damage by size, rounded at random and
// at least 1; a pawn takes it on an outside part and one random worn apparel
// takes it as well.
void do_fire_damage(World& world, Fire& fire, Thing& target, Rand& rand) {
  const FireState& state = fire.fire;
  int amount = 0;
  if (combat_extended(world)) {
    amount = ce::fire_damage_amount(fire, target, rand);
  } else {
    amount = rand.round_random(mathf::clamp(0.0125f + 0.0036f * state.fire_size, 0.0125f, 0.05f) * 150.0f);
    if (amount < 1) amount = 1;
  }
  const DamageDef& flame = world.pack().get<DamageDef>("Flame");
  Thing* instigator = state.instigator != nullptr ? state.instigator : &fire;
  auto flame_damage = [&]() {
    DamageInfo dinfo;
    dinfo.def = &flame;
    dinfo.amount = static_cast<float>(amount);
    dinfo.armor_penetration = 0.0f;
    // DamageInfo's constructor draws the angle for its -1 argument.
    dinfo.angle = static_cast<float>(rand.range_inclusive(0, 359));
    dinfo.instigator = instigator;
    return dinfo;
  };
  if (Pawn* pawn = as_pawn(target)) {
    DamageInfo dinfo = flame_damage();
    dinfo.height = BodyPartHeight::Undefined;
    dinfo.depth = BodyPartDepth::Outside;
    take_damage(world, *pawn, dinfo);
    // WornApparel.TryRandomElement: Rand.Range(0, Count) when it has any.
    if (!pawn->apparel.empty()) {
      Thing* apparel = pawn->apparel[static_cast<std::size_t>(rand.range(0, static_cast<int>(pawn->apparel.size())))];
      take_damage(world, *apparel, flame_damage());
    }
    return;
  }
  take_damage(world, target, flame_damage());
}

// Fire.TrySpread: usually to a neighbour (ManualRadialPattern 1 to 8) as a
// new 0.1 fire, else two or three cells away (10 to 20) as a Spark launched
// along a clear line; either only on the target cell's fire chance.
void try_spread(World& world, Fire& fire, Rand& rand) {
  if (combat_extended(world)) {
    ce::try_spread(world, fire, rand);
    return;
  }
  Cell c;
  bool adjacent = false;
  if (rand.chance(0.8f)) {
    c = fire.position + gen_radial::kManualRadialPattern[static_cast<std::size_t>(rand.range_inclusive(1, 8))];
    adjacent = true;
  } else {
    c = fire.position + gen_radial::kManualRadialPattern[static_cast<std::size_t>(rand.range_inclusive(10, 20))];
  }
  detail::try_spread_to(world, fire, c, adjacent, rand);
}

}  // namespace

namespace detail {

void try_spread_to(World& world, Fire& fire, Cell c, bool adjacent, Rand& rand) {
  Map& map = world.map();
  if (!c.in_bounds(map.size()) || !rand.chance(chance_to_start_fire_in(world, c))) return;
  if (adjacent) {
    try_start_fire_in(world, c, 0.1f, fire.fire.instigator);
    return;
  }
  if (!gen_sight::line_of_sight(fire.position, c, map, CellRect::single_cell(fire.position), CellRect::single_cell(c))) {
    return;
  }
  Projectile* spark = as_projectile(make_thing(world, &world.pack().get<ThingDef>("Spark")));
  if (spark == nullptr) throw std::logic_error("ThingDefOf.Spark is not a Projectile");
  spawn(world, *spark, fire.position);
  // Projectile.Launch(launcher, usedTarget, intendedTarget, hitFlags) launches
  // from the projectile's own cell centre.
  LaunchParams params;
  params.launcher = &fire;
  params.origin = spark->position.to_vector3_shifted();
  params.used_target = LocalTarget(c);
  params.intended_target = LocalTarget(c);
  params.hit_flags = ProjectileHitFlags::All;
  launch(world, *spark, params, rand);
}

}  // namespace detail

namespace {

// FireUtility.GetEffectiveVacuumForFire handles a full, impassable
// edifice by looking at roof coverage around it.
float effective_vacuum_for_fire(const Map& map, Cell cell) {
  if (map.vacuum() == nullptr) return 0.0f;
  const Building* edifice = map.edifice_grid()[cell];
  if (edifice == nullptr || edifice->def->passability != Traversability::Impassable ||
      edifice->def->fillage() != FillCategory::Full) return vacuum_at(map, cell);
  if (!map.roof_grid().roofed(cell)) return 1.0f;
  for (Cell offset : {Cell{0, 1}, Cell{1, 0}, Cell{0, -1}, Cell{-1, 0}}) {
    const Cell neighbor = cell + offset;
    if (!neighbor.in_bounds(map.size()) || !map.roof_grid().roofed(neighbor)) return 1.0f;
  }
  return 0.0f;
}

// Fire.DoComplexCalcs. A door only damps heat. The snow chance is still drawn.
void do_complex_calcs(World& world, Fire& fire, Rand& rand) {
  FireState& state = fire.fire;
  Map& map = world.map();
  std::vector<Thing*> flammable;
  state.flammability_max = 0.0f;
  if (!gen_grid::get_terrain(fire.position, map).extinguishes_fire) {
    if (state.parent == nullptr) {
      if (terrain_flammable_now(world, fire.position)) state.flammability_max = terrain_flammability(world, fire.position);
      // The live list: a fire attached to a pawn here joins it and is read too.
      const std::vector<Thing*>& things = map.thing_grid().things_list_at(fire.position);
      for (std::size_t i = 0; i < things.size(); ++i) {
        Thing& thing = *things[i];
        const float value = flammability(world, thing);
        if (value < 0.01f) continue;
        flammable.push_back(&thing);
        if (value > state.flammability_max) state.flammability_max = value;
        if (state.parent == nullptr && state.fire_size > kMinSizeForIgniteMovables &&
            thing.def->category == ThingCategory::Pawn &&
            rand.chance(chance_to_attach_fire_cumulative(world, thing, static_cast<float>(kComplexCalcsInterval)))) {
          try_attach_fire(world, thing, state.fire_size * 0.2f, state.instigator);
        }
      }
    } else {
      flammable.push_back(state.parent);
      state.flammability_max = flammability(world, *state.parent);
    }
  }
  if (state.flammability_max < 0.01f) {
    destroy(world, fire);
    return;
  }
  Thing* target = state.parent;
  if (target == nullptr && !flammable.empty()) {
    target = flammable[static_cast<std::size_t>(rand.range(0, static_cast<int>(flammable.size())))];
  }
  if (target != nullptr &&
      (!(state.fire_size < kMinSizeForIgniteMovables) || target == state.parent ||
       target->def->category != ThingCategory::Pawn)) {
    do_fire_damage(world, fire, *target, rand);
  }
  if (!fire.spawned) return;
  static_cast<void>(rand.value() < 0.4f);
  // Harmony_Fire_DoComplexCalcs puts the wind into the growth under Combat Extended.
  const float growth = combat_extended(world) ? ce::growth_per_tick(world, fire) : kFireBaseGrowthPerTick;
  const float vacuum = effective_vacuum_for_fire(map, fire.position);
  state.fire_size += growth * state.flammability_max * static_cast<float>(kComplexCalcsInterval) * (1.0f - vacuum);
  if (state.fire_size > kMaxFireSize) state.fire_size = kMaxFireSize;
  if (vacuum > 0.0f) {
    DamageInfo damage;
    damage.def = &world.pack().get<DamageDef>("Extinguish");
    damage.amount = 20.0f * vacuum;
    take_damage(world, fire, damage);
  }
}

}  // namespace

bool flammable_now(const World& world, const Thing& thing) {
  if (flammability(world, thing) < 0.01f) return false;
  if (thing.spawned && !fire_bulwark(thing)) {
    for (const Thing* other : gen_grid::get_thing_list(thing.position, world.map())) {
      if (fire_bulwark(*other)) return false;
    }
  }
  return true;
}

bool terrain_flammable_now(const World& world, Cell c) {
  const Map& map = world.map();
  if (!terrain_flammable(world, gen_grid::get_terrain(c, map))) return false;
  for (const Thing* thing : gen_grid::get_thing_list(c, map)) {
    if (fire_bulwark(*thing)) return false;
  }
  return true;
}

float terrain_flammability(const World& world, Cell c) {
  if (!terrain_flammable_now(world, c)) return 0.0f;
  return terrain_stat_abstract(gen_grid::get_terrain(c, world.map()), flammability_stat(world));
}

float chance_to_start_fire_in(const World& world, Cell c, const SimpleCurve* flammability_chance_curve) {
  const Map& map = world.map();
  const std::vector<Thing*>& things = gen_grid::get_thing_list(c, map);
  float chance = terrain_flammability(world, c);
  const bool under_ce = combat_extended(world);
  for (const Thing* thing : things) {
    if (thing->kind == ThingKind::Fire) return 0.0f;
    // Harmony_FireUtility_ChanceToStartFireIn: under Combat Extended pawns burn too.
    if ((under_ce || thing->def->category != ThingCategory::Pawn) && flammable_now(world, *thing)) {
      chance = mathf::max(chance, flammability(world, *thing));
    }
  }
  if (flammability_chance_curve != nullptr) chance = flammability_chance_curve->evaluate(chance);
  if (chance > 0.0f) {
    // An impassable edifice burns only on its border cells, and a filth that
    // does not allow fire forbids the cell. The sim's only filth is Combat
    // Extended's IncendiaryFuel, so only that ruleset looks.
    const Building* edifice = gen_grid::get_edifice(c, map);
    if (edifice != nullptr && edifice->def->passability == Traversability::Impassable &&
        gen_adj::occupied_rect(*edifice).contracted_by(1).contains(c)) {
      return 0.0f;
    }
    if (under_ce) {
      for (const Thing* thing : things) {
        if (thing->def->category == ThingCategory::Filth && !thing->def->filth->allows_fire) return 0.0f;
      }
    }
  }
  return chance;
}

bool try_start_fire_in(World& world, Cell c, float fire_size, Thing* instigator,
                       const SimpleCurve* flammability_chance_curve) {
  if (chance_to_start_fire_in(world, c, flammability_chance_curve) <= 0.0f) return false;
  Fire& fire = make_fire(world, fire_size, instigator);
  spawn(world, fire, c, Rot4::north());
  fire_spawn_setup(world, fire);
  if (combat_extended(world)) ce::try_start_fire_in_postfix(world, c, fire_size, fire);
  return true;
}

bool can_ever_attach_fire(const World& world, const Thing& thing) {
  if (thing.destroyed || !flammable_now(world, thing)) return false;
  if (thing.def->category != ThingCategory::Pawn) return false;
  return has_comp_class(*thing.def, "CompAttachBase");
}

float chance_to_attach_fire_cumulative(const World& world, const Thing& thing, float freq_in_ticks) {
  if (!can_ever_attach_fire(world, thing)) return 0.0f;
  if (attached_fire(thing) != nullptr) return 0.0f;
  const float per_second = chance_to_catch_fire_per_second_curve().evaluate(flammability(world, thing));
  return 1.0f - mathf::pow(1.0f - per_second, freq_in_ticks / 60.0f);
}

float chance_to_attach_fire_from_event(const World& world, const Thing& thing) {
  return chance_to_attach_fire_cumulative(world, thing, 60.0f);
}

void try_attach_fire(World& world, Thing& thing, float fire_size, Thing* instigator) {
  if (!can_ever_attach_fire(world, thing) || attached_fire(thing) != nullptr) return;
  if (!thing.spawned) {
    throw std::logic_error("FireUtility.TryAttachFire on unspawned " + describe(thing) +
                           " spawns the fire on a null map, a defect in the game");
  }
  Fire& fire = make_fire(world, fire_size, instigator);
  // AttachableThing.AttachTo: the parent, then CompAttachBase.AddAttachment
  // (can_ever_attach_fire found the comp, which only pawns carry).
  fire.fire.parent = &thing;
  Pawn* pawn = as_pawn(thing);
  pawn->combat.attachments.push_back(&fire);
  spawn(world, fire, thing.position, Rot4::north());
  fire_spawn_setup(world, fire);
  // Pawn_JobTracker.StopAll; the TimesOnFire record is out of scope.
  if (world.listener != nullptr) world.listener->jobs_stop_all(world, *pawn);
}

Fire* attached_fire(const Thing& thing) {
  const Pawn* pawn = as_pawn(thing);
  if (pawn == nullptr) return nullptr;
  for (Thing* attachment : pawn->combat.attachments) {
    if (Fire* fire = as_fire(*attachment)) return fire;
  }
  return nullptr;
}

bool is_burning(const Thing& thing) {
  if (thing.destroyed || !thing.spawned) return false;
  if (thing.def->size == IntVec2(1, 1)) {
    if (as_pawn(thing) != nullptr) return attached_fire(thing) != nullptr;
    return contains_static_fire(*thing.map, thing.position);
  }
  for (const Cell c : gen_adj::occupied_rect(thing)) {
    if (contains_static_fire(*thing.map, c)) return true;
  }
  return false;
}

bool contains_static_fire(const Map& map, Cell c) {
  return std::ranges::any_of(map.thing_grid().things_list_at(c), [](const Thing* thing) {
    const Fire* fire = as_fire(*thing);
    return fire != nullptr && fire->fire.parent == nullptr;
  });
}

float spread_interval(const Fire& fire) {
  float interval = 150.0f - (fire.fire.fire_size - 1.0f) * 40.0f;
  if (interval < 75.0f) interval = 75.0f;
  return interval;
}

void fire_tick_interval(World& world, Fire& fire, int delta) {
  FireState& state = fire.fire;
  state.ticks_since_spawn += delta;
  FireCountCache& cache = world.fire_count_cache;
  if (cache.last_update_tick != world.tick()) {
    cache.fire_count = static_cast<int>(world.map().lister_things().things_of_def(fire.def).size());
    cache.last_update_tick = world.tick();
  }
  Rand rand = detail::open_stream(world, fire, rng::kFire);
  // The burning sound, smoke, glow and spark flecks are visual; their draws stay.
  state.ticks_until_smoke -= delta;
  if (state.ticks_until_smoke <= 0) spawn_smoke_particles(fire, rand);
  if (cache.fire_count < kFireCountParticlesOff && state.fire_size > 0.7f) {
    static_cast<void>(rand.value() < state.fire_size * 0.01f);
  }
  // Harmony_Fire_TickInterval: Combat Extended's fires spread above 0.6.
  if (state.fire_size > (combat_extended(world) ? 0.6f : 1.0f)) {
    state.ticks_since_spread += delta;
    if (static_cast<float>(state.ticks_since_spread) >= spread_interval_of(world, fire)) {
      try_spread(world, fire, rand);
      state.ticks_since_spread = 0;
    }
  }
  if (gen::is_hash_interval_tick(world.tick(), static_cast<int>(fire.id), kComplexCalcsInterval, delta)) {
    do_complex_calcs(world, fire, rand);
    if (combat_extended(world)) ce::complex_calcs_postfix(world, fire);
  }
  // Fire.TryBurnFloor only burns the terrain beneath a free-standing fire.
  if (state.ticks_since_spawn >= 7500 && state.parent == nullptr && fire.spawned &&
      terrain_flammable_now(world, fire.position)) {
    world.map().terrain_grid().notify_terrain_burned(world, fire.position);
  }
}

}  // namespace rwsim::combat
