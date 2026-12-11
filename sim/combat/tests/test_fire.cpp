// RimWorld.Fire and FireUtility: starting fires, Fire.TickInterval's growth,
// spreading and burn damage, fires attached to pawns (CompAttachBase),
// DamageWorker_Flame and DamageWorker_Extinguish, the incendiary rolls of
// Bullet.Impact and Thing.TakeDamage, and the fire terms of the path grid.

#include <cstdint>
#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/path_grid.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/thing_grid.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

Fire* fire_at(Scene& scene, Cell c) {
  for (Thing* thing : scene.map->thing_grid().things_at(c)) {
    if (Fire* fire = as_fire(*thing)) return fire;
  }
  return nullptr;
}

Fire& start_fire(Scene& scene, Cell c, float size) {
  REQUIRE(combat::try_start_fire_in(scene.world, c, size, nullptr));
  Fire* fire = fire_at(scene, c);
  REQUIRE(fire != nullptr);
  return *fire;
}

// The first tick from `from` on which Fire.TickInterval(15) runs DoComplexCalcs
// (Thing.IsHashIntervalTick(150, 15)), or does not.
int complex_calcs_tick(const Thing& fire, int from, bool wanted = true) {
  int tick = from;
  while (gen::is_hash_interval_tick(tick, static_cast<int>(fire.id), 150, 15) != wanted) ++tick;
  return tick;
}

Rand fire_stream(const Scene& scene, const Thing& fire, int tick) {
  return Rand(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(tick), static_cast<std::uint32_t>(fire.id),
                                               combat::rng::kFire, 0});
}

float burn_severity(const Scene& scene, const Pawn& pawn) {
  const HediffDef& burn = scene.pack->get<HediffDef>("Burn");
  float total = 0.0f;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def == &burn) total += hediff.severity;
  }
  return total;
}

const HediffRecord* hediff_of(const Scene& scene, const Pawn& pawn, const char* def) {
  const HediffDef& wanted = scene.pack->get<HediffDef>(def);
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def == &wanted) return &hediff;
  }
  return nullptr;
}

DamageInfo damage(const Scene& scene, const char* def, float amount) {
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>(def);
  dinfo.amount = amount;
  return dinfo;
}

}  // namespace

TEST_CASE("a fire starts only where something can burn, and FireUtility reads terrain and things") {
  Scene scene;
  scene.world.set_tick(100);
  // Soil has no Flammability: nothing to burn, no fire.
  CHECK_EQ(combat::chance_to_start_fire_in(scene.world, {5, 5}), 0.0f);
  CHECK(!combat::try_start_fire_in(scene.world, {5, 5}, 0.5f, nullptr));
  // Straw matting: Flammability 1.5 (the stat's range reaches 2).
  scene.set_terrain(CellRect::single_cell({6, 5}), "StrawMatting");
  CHECK_EQ(combat::terrain_flammability(scene.world, {6, 5}), 1.5f);
  CHECK_EQ(combat::chance_to_start_fire_in(scene.world, {6, 5}), 1.5f);
  // A flammable item on soil: its Flammability (a wood log's 1).
  Thing& wood = scene.make("WoodLog");
  spawn(scene.world, wood, {7, 5});
  CHECK_EQ(combat::chance_to_start_fire_in(scene.world, {7, 5}), 1.0f);
  // A pawn does not count, and a cell that burns already takes no second fire.
  scene.spawn_human(scene.colony, {8, 5});
  CHECK_EQ(combat::chance_to_start_fire_in(scene.world, {8, 5}), 0.0f);
  Fire& fire = start_fire(scene, {6, 5}, 0.3f);
  CHECK_EQ(combat::chance_to_start_fire_in(scene.world, {6, 5}), 0.0f);
  // Fire.SpawnSetup: ticksSinceSpread = (int)(SpreadInterval * Rand.Value) on
  // the new fire's stream; SpreadInterval at 0.3 is 150 - (0.3 - 1) * 40 = 178.
  CHECK_EQ(combat::spread_interval(fire), 178.0f);
  Rand spawn_rand = fire_stream(scene, fire, 100);
  CHECK_EQ(fire.fire.ticks_since_spread, static_cast<int>(178.0f * spawn_rand.value()));
  CHECK(fire.fire.parent == nullptr);
  CHECK(combat::contains_static_fire(*scene.map, {6, 5}));
  // A wall (full fill, a fire bulwark) on straw keeps the terrain from burning.
  scene.set_terrain(CellRect::single_cell({9, 5}), "StrawMatting");
  scene.spawn_building("Wall", {9, 5}, "WoodLog");
  CHECK(!combat::terrain_flammable_now(scene.world, {9, 5}));
}

TEST_CASE("Fire.DoComplexCalcs grows a fire by its fuel's flammability and puts it out when nothing burns") {
  Scene scene;
  scene.world.set_tick(100);
  scene.set_terrain(CellRect::single_cell({10, 10}), "StrawMatting");
  Fire& fire = start_fire(scene, {10, 10}, 0.1f);
  const int tick = complex_calcs_tick(fire, 101);
  scene.world.set_tick(tick);
  combat::tick_thing_interval(scene.world, fire, 15);
  // Fire.TickInterval(15) on a hash tick of 150: ticksUntilSmoke (0) runs
  // out, so SpawnSmokeParticles draws the next interval,
  // SmokeIntervalRange.Lerped(1 - 0.1 / 2) = 130 + RoundToInt(0.95 * 70) = 196
  // (66.5 rounds to even), plus (int)(10 * Rand.Value); no sparks below 0.7
  // and no spreading at or below 1; then DoComplexCalcs: the straw's 1.5 is
  // the highest flammability, nothing in the cell burns but the fire itself
  // (Flammability 0), the snow chance is drawn, and the fire grows by
  // 0.00055 * 1.5 * 150 = 0.12375.
  Rand rand = fire_stream(scene, fire, tick);
  CHECK_EQ(fire.fire.ticks_until_smoke, 196 + static_cast<int>(10.0f * rand.value()));
  CHECK_EQ(fire.fire.ticks_since_spawn, 15);
  CHECK_EQ(fire.fire.flammability_max, 1.5f);
  CHECK_EQ(fire.fire.fire_size, 0.1f + 0.00055f * 1.5f * 150.0f);

  // A fire feeding on a wood log on soil burns the log (its only flammable
  // thing) and goes out once the log is gone.
  Thing& wood = scene.make("WoodLog");
  spawn(scene.world, wood, {20, 10});
  Fire& log_fire = start_fire(scene, {20, 10}, 0.2f);
  const int log_tick = complex_calcs_tick(log_fire, tick + 1);
  scene.world.set_tick(log_tick);
  const int wood_start = wood.hit_points;
  combat::tick_thing_interval(scene.world, log_fire, 15);
  // Fire.DoFireDamage: Max(1, RoundRandom(Clamp(0.0125 + 0.0036 * 0.2, 0.0125,
  // 0.05) * 150)) = RoundRandom(1.983), drawn after the smoke and the pick of
  // the only flammable thing (Rand.Range(0, 1)); the log takes it whole.
  Rand log_rand = fire_stream(scene, log_fire, log_tick);
  static_cast<void>(log_rand.value());
  CHECK_EQ(log_rand.range(0, 1), 0);
  const int burn = std::max(1, log_rand.round_random(mathf::clamp(0.0125f + 0.0036f * 0.2f, 0.0125f, 0.05f) * 150.0f));
  CHECK_EQ(wood.hit_points, wood_start - burn);
  CHECK_EQ(log_fire.fire.fire_size, 0.2f + 0.00055f * 1.0f * 150.0f);
  destroy(scene.world, wood);
  scene.world.set_tick(complex_calcs_tick(log_fire, log_tick + 1));
  combat::tick_thing_interval(scene.world, log_fire, 15);
  CHECK(log_fire.destroyed);
}

TEST_CASE("a fire above size 1 spreads after SpreadInterval ticks to a neighbour or by a spark") {
  bool adjacent_seen = false;
  bool spark_seen = false;
  for (std::uint64_t seed = 1; seed <= 40 && !(adjacent_seen && spark_seen); ++seed) {
    Scene scene(IntVec2{30, 20}, seed);
    scene.world.set_tick(100);
    scene.set_terrain(CellRect::centered_on({15, 10}, 4), "StrawMatting");
    Fire& fire = start_fire(scene, {15, 10}, 1.2f);
    fire.fire.ticks_until_smoke = 100;
    fire.fire.ticks_since_spread = 130;
    const int tick = complex_calcs_tick(fire, 101, false);
    scene.world.set_tick(tick);
    combat::tick_thing_interval(scene.world, fire, 15);
    // Fire.TickInterval: the map's one fire (under 15) at 1.2 (above 0.7)
    // draws the spark fleck chance; SpreadInterval is 150 - 0.2 * 40 = 142 and
    // ticksSinceSpread reaches 145, so TrySpread: Rand.Chance(0.8) picks a
    // neighbour (ManualRadialPattern 1 to 8) or a cell two or three away (10
    // to 20); straw's 1.5 passes Rand.Chance without a draw. A neighbour gets
    // a 0.1 fire; a farther cell in sight gets a Spark launched at it.
    Rand rand = fire_stream(scene, fire, tick);
    static_cast<void>(rand.value());
    const bool adjacent = rand.chance(0.8f);
    const int index = adjacent ? rand.range_inclusive(1, 8) : rand.range_inclusive(10, 20);
    const Cell cell = Cell(15, 10) + gen_radial::kManualRadialPattern[static_cast<std::size_t>(index)];
    CHECK_EQ(fire.fire.ticks_since_spread, 0);
    if (adjacent) {
      adjacent_seen = true;
      Fire* spread = fire_at(scene, cell);
      REQUIRE(spread != nullptr);
      CHECK_EQ(spread->fire.fire_size, 0.1f);
      continue;
    }
    spark_seen = true;
    REQUIRE(scene.listener.spawned_projectiles.size() == 1u);
    Projectile& spark = *as_projectile(*scene.world.find(scene.listener.spawned_projectiles[0]));
    CHECK_EQ(spark.def->def_name, std::string("Spark"));
    CHECK(spark.projectile.used_target == LocalTarget(cell));
    CHECK(spark.projectile.launcher == &fire);
    // Spark: speed 1.5, flight of a few dozen ticks; Spark.Impact starts a 0.1
    // fire where it lands.
    for (int i = 0; i < 400 && !spark.destroyed; ++i) {
      scene.world.set_tick(scene.world.tick() + 1);
      combat::tick_thing_interval(scene.world, spark, 1);
    }
    REQUIRE(spark.destroyed);
    Fire* landed = fire_at(scene, spark.position);
    REQUIRE(landed != nullptr);
    CHECK_EQ(landed->fire.fire_size, 0.1f);
  }
  CHECK(adjacent_seen);
  CHECK(spark_seen);
}

TEST_CASE("a fire attached to a pawn burns it, follows it, adds no path cost and dies with it") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& pawn = scene.spawn_human(scene.colony, {10, 10});
  // FireUtility.TryAttachFire: a pawn (flammable, with CompAttachBase) gets the
  // fire on its cell, then Pawn_JobTracker.StopAll.
  combat::try_attach_fire(scene.world, pawn, 0.1f, nullptr);
  Fire* fire = combat::attached_fire(pawn);
  REQUIRE(fire != nullptr);
  CHECK(fire->fire.parent == &pawn);
  CHECK(fire->position == pawn.position);
  CHECK(combat::is_burning(pawn));
  CHECK(scene.listener.jobs_stopped == std::vector<ThingId>{pawn.id});
  // A burning pawn catches no second fire (ChanceToAttachFireCumulative is 0).
  CHECK_EQ(combat::chance_to_attach_fire_from_event(scene.world, pawn), 0.0f);
  combat::try_attach_fire(scene.world, pawn, 0.5f, nullptr);
  CHECK_EQ(pawn.combat.attachments.size(), 1u);

  // PathGrid.CalculatedCostAt skips a fire with a parent: the pawn's cell and
  // its neighbours cost what they did. A fire on the ground adds 1000 on its
  // cell and 150 around it.
  const PathGrid& grid = scene.map->pathing().normal().path_grid;
  CHECK_EQ(grid.cost({10, 10}), grid.calculated_cost_at({10, 10}, false, Cell::invalid()));
  CHECK_EQ(grid.cost({11, 10}), grid.calculated_cost_at({11, 10}, false, Cell::invalid()));
  scene.set_terrain(CellRect::single_cell({20, 10}), "StrawMatting");
  start_fire(scene, {20, 10}, 0.5f);
  CHECK_EQ(grid.cost({20, 10}), grid.calculated_cost_at({20, 10}, false, Cell::invalid()) + 1000);
  CHECK_EQ(grid.cost({21, 10}), grid.calculated_cost_at({21, 10}, false, Cell::invalid()) + 150);

  // DoComplexCalcs of an attached fire: the parent is the only fuel, burnt
  // whatever the size: Max(1, RoundRandom(Clamp(0.0125 + 0.0036 * 0.1,
  // 0.0125, 0.05) * 150)) = RoundRandom(1.929) Flame on an outside part, drawn
  // after the smoke, then DamageInfo's angle; the pawn has no apparel to burn.
  // The fire grows by 0.00055 * the pawn's Flammability * 150.
  const int tick = complex_calcs_tick(*fire, 101);
  scene.world.set_tick(tick);
  combat::tick_thing_interval(scene.world, *fire, 15);
  Rand rand = fire_stream(scene, *fire, tick);
  static_cast<void>(rand.value());
  const int burn = std::max(1, rand.round_random(mathf::clamp(0.0125f + 0.0036f * 0.1f, 0.0125f, 0.05f) * 150.0f));
  CHECK_EQ(burn_severity(scene, pawn), static_cast<float>(burn));
  const float flammability = scene.stat(pawn, "Flammability");
  CHECK_EQ(fire->fire.flammability_max, flammability);
  CHECK_EQ(fire->fire.fire_size, 0.1f + 0.00055f * flammability * 150.0f);

  // CompAttachBase.CompTick (ThingWithComps.Tick, first in Pawn.Tick) moves
  // the fire to the pawn's cell.
  set_position(pawn, {11, 10});
  CHECK(fire->position == Cell(10, 10));
  combat::comps_tick(scene.world, pawn);
  CHECK(fire->position == Cell(11, 10));

  // CompAttachBase.PostDestroy destroys the fire with its pawn, and
  // AttachableThing.Destroy detaches it.
  destroy(scene.world, pawn);
  CHECK(fire->destroyed);
  CHECK(pawn.combat.attachments.empty());
}

TEST_CASE("a fire on the ground sets a pawn in its cell alight once it is above 0.4") {
  Scene scene;
  scene.world.set_tick(100);
  scene.set_terrain(CellRect::single_cell({10, 10}), "StrawMatting");
  Pawn& pawn = scene.spawn_human(scene.colony, {10, 10});
  Fire& fire = start_fire(scene, {10, 10}, 0.5f);
  scene.world.set_tick(complex_calcs_tick(fire, 101));
  combat::tick_thing_interval(scene.world, fire, 15);
  // DoComplexCalcs over the cell's things: the pawn (Flammability 0.7) burns,
  // and at 0.5 the fire attaches: ChanceToAttachFireCumulative(pawn, 150) =
  // 1 - (1 - 1)^(150 / 60) = 1 (the per-second curve gives 1 from 0.3), a
  // fire of 0.5 * 0.2 = 0.1.
  Fire* attached = combat::attached_fire(pawn);
  REQUIRE(attached != nullptr);
  CHECK_EQ(attached->fire.fire_size, 0.5f * 0.2f);
  CHECK(scene.listener.jobs_stopped == std::vector<ThingId>{pawn.id});
  // At 0.5 the ground fire also burns the pawn it picked.
  CHECK(burn_severity(scene, pawn) > 0.0f);
}

TEST_CASE("flame damage sets a pawn alight; extinguish damage shrinks and puts out fires") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& pawn = scene.spawn_human(scene.colony, {10, 10});
  // DamageWorker_Flame: a hit that is not deflected rolls
  // ChanceToAttachFireFromEvent, 1 for a human (no draw), and attaches a fire
  // of Rand.Range(0.15, 0.25).
  combat::take_damage(scene.world, pawn, damage(scene, "Flame", 4.0f));
  CHECK(burn_severity(scene, pawn) > 0.0f);
  Fire* fire = combat::attached_fire(pawn);
  REQUIRE(fire != nullptr);
  CHECK(fire->fire.fire_size >= 0.15f);
  CHECK(fire->fire.fire_size <= 0.25f);

  // DamageWorker_Extinguish on the pawn: its fire loses 10 * 0.01 = 0.1 and
  // goes out below 0.1; the pawn gets CoveredInFirefoam at the amount.
  fire->fire.fire_size = 0.15f;
  combat::take_damage(scene.world, pawn, damage(scene, "Extinguish", 10.0f));
  CHECK(fire->destroyed);
  CHECK(combat::attached_fire(pawn) == nullptr);
  const HediffRecord* foam = hediff_of(scene, pawn, "CoveredInFirefoam");
  REQUIRE(foam != nullptr);
  CHECK_EQ(foam->severity, 10.0f);

  // On fires on the ground: 0.5 becomes 0.4; 0.15 becomes 0.05 and goes out.
  scene.set_terrain(CellRect::centered_on({20, 10}, 2), "StrawMatting");
  Fire& big = start_fire(scene, {20, 10}, 0.5f);
  Fire& small = start_fire(scene, {21, 10}, 0.15f);
  combat::take_damage(scene.world, big, damage(scene, "Extinguish", 10.0f));
  combat::take_damage(scene.world, small, damage(scene, "Extinguish", 10.0f));
  CHECK_NEAR(big.fire.fire_size, 0.4f, 1e-6f);
  CHECK(!big.destroyed);
  CHECK(small.destroyed);
}

TEST_CASE("incendiary damage lights the ground a bullet misses into and the victim it hits") {
  Scene scene;
  scene.world.set_tick(100);
  scene.set_terrain(CellRect::centered_on({20, 10}, 1), "StrawMatting");
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  // Bullet.Impact on the ground: Rand.Chance(igniteCellChance) (EnergyBolt's 1,
  // no draw), then TryStartFireIn with Rand.Range(0.55, 0.85), the first draw
  // of the projectile's impact stream on the impact tick (the flight met no one).
  ThingDef bolt = scene.def("Bullet_AssaultRifle");
  bolt.projectile->damage_def = &scene.pack->get<DamageDef>("EnergyBolt");
  Projectile& bullet = *as_projectile(make_thing(scene.world, &bolt));
  spawn(scene.world, bullet, shooter.position);
  combat::LaunchParams params;
  params.launcher = &shooter;
  params.origin = combat::draw_pos(scene.world, shooter);
  params.used_target = LocalTarget(Cell(20, 10));
  params.intended_target = LocalTarget(Cell(20, 10));
  params.hit_flags = ProjectileHitFlags::NonTargetWorld;
  Rand launch_rand = scene.world.rand(combat::rng::kProjectileShot, shooter.id, 50);
  combat::launch(scene.world, bullet, params, launch_rand);
  int impact_tick = -1;
  for (int i = 0; i < 100 && !bullet.destroyed; ++i) {
    scene.world.set_tick(scene.world.tick() + 1);
    combat::tick_thing_interval(scene.world, bullet, 1);
    if (bullet.destroyed) impact_tick = scene.world.tick();
  }
  REQUIRE(impact_tick > 0);
  Rand impact(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(impact_tick),
                                               static_cast<std::uint32_t>(bullet.id), combat::rng::kProjectileImpact, 0});
  Fire* lit = fire_at(scene, bullet.position);
  REQUIRE(lit != nullptr);
  CHECK_EQ(lit->fire.fire_size, impact.range(0.55f, 0.85f));
  CHECK(lit->fire.instigator == &shooter);

  // Thing.TakeDamage: a flammable victim of a damage type with
  // igniteChanceByTargetFlammability rolls the curve at its Flammability (a
  // curve at 1 everywhere: no draw) and catches a fire of Rand.Range(0.55, 0.85).
  DamageDef incendiary = scene.pack->get<DamageDef>("Bullet");
  incendiary.ignite_chance_by_target_flammability = SimpleCurve({{0.0f, 1.0f}, {1.0f, 1.0f}});
  Pawn& victim = scene.spawn_human(scene.pirates, {12, 15});
  DamageInfo dinfo;
  dinfo.def = &incendiary;
  dinfo.amount = 3.0f;
  dinfo.instigator = &shooter;
  combat::take_damage(scene.world, victim, dinfo);
  Fire* burning = combat::attached_fire(victim);
  REQUIRE(burning != nullptr);
  CHECK(burning->fire.fire_size >= 0.55f);
  CHECK(burning->fire.fire_size <= 0.85f);
  CHECK(burning->fire.instigator == &shooter);
}

TEST_CASE("a fire arrow lights the cell it lands on and deals no damage") {
  Scene scene;
  scene.world.set_tick(100);
  scene.set_terrain(CellRect::centered_on({18, 10}, 1), "StrawMatting");
  Pawn& archer = scene.spawn_human(scene.colony, {5, 10});
  Projectile& arrow = *as_projectile(scene.make("Proj_FireArrow"));
  spawn(scene.world, arrow, archer.position);
  combat::LaunchParams params;
  params.launcher = &archer;
  params.origin = combat::draw_pos(scene.world, archer);
  params.used_target = LocalTarget(Cell(18, 10));
  params.intended_target = LocalTarget(Cell(18, 10));
  params.hit_flags = ProjectileHitFlags::NonTargetWorld;
  Rand launch_rand = scene.world.rand(combat::rng::kProjectileShot, archer.id, 50);
  combat::launch(scene.world, arrow, params, launch_rand);
  int impact_tick = -1;
  for (int i = 0; i < 100 && !arrow.destroyed; ++i) {
    scene.world.set_tick(scene.world.tick() + 1);
    combat::tick_thing_interval(scene.world, arrow, 1);
    if (arrow.destroyed) impact_tick = scene.world.tick();
  }
  REQUIRE(impact_tick > 0);
  // FireArrow.Impact off water: TryStartFireIn with FireSizeRange (0.5, 0.8)
  // .RandomInRange, the first draw of the impact stream (the flight met no
  // one; the fuel it would spread first is filth, deferred), then the base
  // impact's clamor and Destroy.
  Rand impact(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(impact_tick),
                                               static_cast<std::uint32_t>(arrow.id), combat::rng::kProjectileImpact, 0});
  Fire* fire = fire_at(scene, arrow.position);
  REQUIRE(fire != nullptr);
  CHECK_EQ(fire->fire.fire_size, impact.range(0.5f, 0.8f));
  CHECK(fire->fire.instigator == &archer);
  CHECK(std::ranges::find(scene.listener.events, "impact_clamor " + std::to_string(arrow.id)) !=
        scene.listener.events.end());
}

TEST_CASE("a ground fire chars wood flooring at 7500 ticks") {
  Scene scene;
  const Cell cell{6, 6};
  TerrainGrid& grid = scene.map->terrain_grid();
  const auto* wood = &scene.pack->get<TerrainDef>("WoodPlankFloor");
  grid.set_terrain(cell, wood);
  Fire& fire = start_fire(scene, cell, 0.1f);
  fire.fire.ticks_since_spawn = 7498;
  combat::fire_tick_interval(scene.world, fire, 1);
  CHECK(grid.terrain_at(cell) == wood);
  combat::fire_tick_interval(scene.world, fire, 1);
  CHECK(grid.terrain_at(cell) == &scene.pack->get<TerrainDef>("BurnedWoodPlankFloor"));
}
