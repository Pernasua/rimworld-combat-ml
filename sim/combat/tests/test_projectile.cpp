// Verse.Projectile and RimWorld.Bullet: launch, flight time, free
// interception on the way and the impact at the end.

#include <cmath>
#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

// Pawn altitude: AltitudeLayer.Pawn is layer 23 of Altitudes.Alts (index
// times 0.36585367).
constexpr float kPawnAltitude = 23.0f * 0.36585367f;

Projectile& fire(Scene& scene, Pawn& shooter, LocalTarget used, LocalTarget intended, ProjectileHitFlags flags,
                 std::string_view projectile_def = "Bullet_AssaultRifle") {
  Projectile& bullet = *as_projectile(make_thing(scene.world, &scene.def(projectile_def)));
  spawn(scene.world, bullet, shooter.position);
  combat::LaunchParams params;
  params.launcher = &shooter;
  params.origin = combat::draw_pos(scene.world, shooter);
  params.used_target = used;
  params.intended_target = intended;
  params.hit_flags = flags;
  Rand rand = scene.world.rand(combat::rng::kProjectileShot, shooter.id, 50);
  combat::launch(scene.world, bullet, params, rand);
  return bullet;
}

// The first draw of the projectile's impact stream on a tick: the stream its
// TickInterval opens first that tick (sub 0).
float first_impact_draw(const Scene& scene, const Projectile& bullet, int tick) {
  Rand rand(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(tick), static_cast<std::uint32_t>(bullet.id),
                                             combat::rng::kProjectileImpact, 0});
  return rand.value();
}

struct Flight {
  // The tick on which the flight entered the watched cell (and checked it),
  // or -1.
  int crossing_tick = -1;
  bool bystander_hit = false;
  int end_tick = -1;
};

Flight fly(Scene& scene, Projectile& bullet, Cell watch, const Pawn* bystander) {
  Flight flight;
  for (int i = 0; i < 200 && !bullet.destroyed; ++i) {
    scene.tick({});
    const bool hit = bystander != nullptr && !bystander->health.hediffs.empty();
    if (flight.crossing_tick < 0 && (bullet.position == watch || (hit && !flight.bystander_hit))) {
      flight.crossing_tick = scene.world.tick();
    }
    flight.bystander_hit = hit;
    if (bullet.destroyed) flight.end_tick = scene.world.tick();
  }
  return flight;
}

const ProjectileHitFlags kOnTargetPawn = ProjectileHitFlags::IntendedTarget | ProjectileHitFlags::NonTargetPawns;

}  // namespace

TEST_CASE("VerbUtility.InterceptChanceFactorFromDistance ramps from 5 to 12 cells") {
  const Vector3 origin{5.5f, kPawnAltitude, 10.5f};
  // Squared horizontal distance to the cell centre: 25 or less gives 0, 144
  // or more gives 1, InverseLerp(25, 144, d2) between.
  CHECK_EQ(combat::intercept_chance_factor_from_distance(origin, {10, 10}), 0.0f);
  CHECK_NEAR(combat::intercept_chance_factor_from_distance(origin, {13, 10}), 39.0f / 119.0f, 1e-6f);
  CHECK_NEAR(combat::intercept_chance_factor_from_distance(origin, {14, 13}), (81.0f + 9.0f - 25.0f) / 119.0f, 1e-6f);
  CHECK_EQ(combat::intercept_chance_factor_from_distance(origin, {17, 10}), 1.0f);
}

TEST_CASE("Projectile.StartingTicksToImpact divides the launch distance by speed / 100, the draw height included") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  // Pawn_DrawTracker.DrawPos of a pawn at rest: its cell centre at the pawn
  // altitude plus SeededYOffset, Rand.RangeSeeded(-AltInc, AltInc, id).
  const Vector3 origin = combat::draw_pos(scene.world, shooter);
  CHECK_EQ(origin.x, 5.5f);
  CHECK_EQ(origin.z, 10.5f);
  const float seeded_y_offset = rand_range_seeded(-0.03658537f, 0.03658537f, static_cast<std::int32_t>(shooter.id));
  CHECK_EQ(origin.y, kPawnAltitude + seeded_y_offset);

  // Bullet_AssaultRifle: speed 70, so SpeedTilesPerTick 0.7; a flat 20-cell
  // flight is 20 / 0.7 = 28.571 ticks, ceil 29.
  Projectile& flat = *as_projectile(make_thing(scene.world, &scene.def("Bullet_AssaultRifle")));
  spawn(scene.world, flat, {5, 10});
  flat.projectile.origin = {5.5f, 0.0f, 10.5f};
  flat.projectile.destination = {25.5f, 0.0f, 10.5f};
  CHECK_NEAR(combat::starting_ticks_to_impact(flat), 20.0f / 0.7f, 1e-4f);
  CHECK_EQ(mathf::ceil_to_int(combat::starting_ticks_to_impact(flat)), 29);

  // Launched by the pawn, the origin is its draw position, about 8.41 above
  // the ground, and the destination the target cell's centre plus
  // Gen.RandomHorizontalVector(0.3) (x then z from the launch stream): the
  // magnitude is the 3D one, sqrt((20 + dx)^2 + y^2 + dz^2), about 21.7, so
  // the shot takes about 31 ticks, not 29.
  Rand preview = scene.world.rand(combat::rng::kProjectileShot, shooter.id, 50);
  const float dx = preview.range(-0.3f, 0.3f);
  const float dz = preview.range(-0.3f, 0.3f);
  Projectile& bullet = fire(scene, shooter, Cell{25, 10}, Cell{25, 10}, ProjectileHitFlags::NonTargetWorld);
  const Vector3 destination{25.5f + dx, 0.0f, 10.5f + dz};
  CHECK_EQ(bullet.projectile.destination.x, destination.x);
  CHECK_EQ(bullet.projectile.destination.z, destination.z);
  const Vector3 span = origin - destination;
  const int expected = mathf::ceil_to_int(span.magnitude() / 0.7f);
  CHECK(expected == 31 || expected == 32);
  CHECK_EQ(bullet.projectile.ticks_to_impact, expected);
  CHECK_EQ(bullet.projectile.lifetime, expected);
  // Bullet_AssaultRifle sets no stoppingPower, so the ProjectileProperties
  // default 0.5 applies.
  CHECK_EQ(bullet.projectile.stopping_power, 0.5f);
}

TEST_CASE("a bullet lands on its predicted tick and deals the pack damage to a wall") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Building& wall = scene.spawn_building("Wall", {15, 10}, "Steel");
  const int start_hit_points = wall.hit_points;
  Projectile& bullet = fire(scene, shooter, &wall, &wall,
                            kOnTargetPawn | ProjectileHitFlags::NonTargetWorld);
  const int launch_tick = scene.world.tick();
  const int ticks_to_impact = bullet.projectile.ticks_to_impact;
  for (int i = 1; i < ticks_to_impact; ++i) {
    scene.tick({});
    REQUIRE(!bullet.destroyed);
  }
  scene.tick({});
  CHECK(bullet.destroyed);
  CHECK_EQ(scene.world.tick(), launch_tick + ticks_to_impact);
  // Bullet_AssaultRifle: damageAmountBase 11 times RangedWeapon_DamageMultiplier
  // (no weapon: 1), Bullet's building damage factors all 1, so the wall loses
  // RoundRandom(11) = 11 hit points (DamageWorker.Apply).
  CHECK_EQ(wall.hit_points, start_hit_points - 11);
  CHECK(std::ranges::find(scene.listener.events, "impact_clamor " + std::to_string(bullet.id)) !=
        scene.listener.events.end());
}

TEST_CASE("an on-target bullet wounds its pawn target and staggers it by stopping power") {
  Scene scene(IntVec2{30, 20}, 3);
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {15, 10});
  Projectile& bullet = fire(scene, shooter, &target, &target, kOnTargetPawn, "Bullet_BoltActionRifle");
  while (!bullet.destroyed) scene.tick({});
  // Bullet_BoltActionRifle: damageAmountBase 18, stoppingPower 1.5. The hit
  // adds Gunshot injuries (the damage spread over the part and its outer
  // parents) and, with body size 1 <= 1.5, StaggerHandler.Notify_BulletImpact
  // staggers the pawn for 95 * StaggerDurationFactor 1 ticks at factor
  // min(0, 0.17) = 0: the speed factor field starts at 0.
  float gunshot_severity = 0.0f;
  for (const HediffRecord& hediff : target.health.hediffs) {
    if (hediff.def->def_name == "Gunshot") gunshot_severity = mathf::max(gunshot_severity, hediff.severity);
  }
  CHECK(gunshot_severity > 0.0f);
  CHECK(gunshot_severity <= 18.0f);
  CHECK_EQ(target.combat.stagger_ticks_left, 95);
  CHECK_EQ(target.combat.stagger_move_speed_factor, 0.0f);
}

TEST_CASE("an on-target bullet passes a target that left the map") {
  Scene scene(IntVec2{30, 20}, 3);
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {15, 10});
  Projectile& bullet = fire(scene, shooter, &target, &target, kOnTargetPawn, "Bullet_BoltActionRifle");
  despawn(scene.world, target);
  while (!bullet.destroyed) scene.tick({});
  // Projectile.ImpactSomething tries its used target only through CanHit,
  // which refuses a thing that is not spawned, and the cells it checks hold
  // only the map's things: unlike Combat Extended's bullet (ce_collision's
  // case), the vanilla one never reaches a pawn that left.
  CHECK(!target.spawned);
  CHECK(target.health.hediffs.empty());
}

TEST_CASE("a hostile pawn in the flight path intercepts with 0.4 * body size * the distance factor") {
  // The bystander stands 8 cells from the shooter's cell centre: squared
  // distance 64, factor InverseLerp(25, 144, 64) = 39 / 119, so its chance to
  // stop the shot is 0.4 * 1 * 0.3277 = 0.1311 (Projectile.CheckForFreeIntercept).
  // On the tick the flight enters its cell, that roll is the first draw of
  // the projectile's impact stream, so each seed's outcome follows from it.
  const float chance = 0.4f * (39.0f / 119.0f);
  int intercepted = 0;
  int passed = 0;
  for (std::uint64_t seed = 1; seed <= 60; ++seed) {
    Scene scene(IntVec2{30, 20}, seed);
    Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
    Pawn& bystander = scene.spawn_human(scene.pirates, {13, 10});
    Pawn& target = scene.spawn_human(scene.pirates, {25, 10});
    Projectile& bullet = fire(scene, shooter, &target, &target, kOnTargetPawn);
    const Flight flight = fly(scene, bullet, bystander.position, &bystander);
    REQUIRE(flight.crossing_tick > 0);
    const bool expect_intercept = first_impact_draw(scene, bullet, flight.crossing_tick) < chance;
    CHECK_EQ(flight.bystander_hit, expect_intercept);
    (flight.bystander_hit ? intercepted : passed) += 1;
  }
  CHECK(intercepted > 0);
  CHECK(passed > 0);
}

TEST_CASE("friendly pawns within 5 cells of the shooter are never hit; at 8 cells the friendly fire chance applies") {
  int near_hits = 0;
  int far_hits = 0;
  int far_misses = 0;
  // A friendly pawn's chance is 0.4 * body size * friendlyFireChanceFactor 0.4
  // * the distance factor. At 5 cells the squared distance is 25 and the
  // factor 0, so CheckForFreeIntercept returns before drawing; at 8 cells the
  // chance is 0.16 * 39 / 119 = 0.0524.
  const float far_chance = 0.4f * 0.4f * (39.0f / 119.0f);
  for (std::uint64_t seed = 1; seed <= 80; ++seed) {
    Scene scene(IntVec2{30, 20}, seed);
    Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
    Pawn& near_friend = scene.spawn_human(scene.colony, {10, 10});
    Pawn& far_friend = scene.spawn_human(scene.colony, {13, 10});
    Pawn& target = scene.spawn_human(scene.pirates, {25, 10});
    Projectile& bullet = fire(scene, shooter, &target, &target, kOnTargetPawn);
    const Flight flight = fly(scene, bullet, far_friend.position, &far_friend);
    if (!near_friend.health.hediffs.empty()) ++near_hits;
    REQUIRE(flight.crossing_tick > 0);
    const bool expect_hit = first_impact_draw(scene, bullet, flight.crossing_tick) < far_chance;
    CHECK_EQ(flight.bystander_hit, expect_hit);
    (flight.bystander_hit ? far_hits : far_misses) += 1;
  }
  CHECK_EQ(near_hits, 0);
  CHECK(far_hits > 0);
  CHECK(far_misses > 0);
}

TEST_CASE("a shot that avoids friendly fire never stops on a friendly pawn") {
  for (std::uint64_t seed = 1; seed <= 30; ++seed) {
    Scene scene(IntVec2{30, 20}, seed);
    Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
    Pawn& friend_pawn = scene.spawn_human(scene.colony, {16, 10});
    Pawn& target = scene.spawn_human(scene.pirates, {25, 10});
    Projectile& bullet = *as_projectile(make_thing(scene.world, &scene.def("Bullet_AssaultRifle")));
    spawn(scene.world, bullet, shooter.position);
    combat::LaunchParams params;
    params.launcher = &shooter;
    params.origin = combat::draw_pos(scene.world, shooter);
    params.used_target = &target;
    params.intended_target = &target;
    params.hit_flags = kOnTargetPawn;
    params.prevent_friendly_fire = true;
    Rand rand = scene.world.rand(combat::rng::kProjectileShot, shooter.id, 50);
    combat::launch(scene.world, bullet, params, rand);
    fly(scene, bullet, friend_pawn.position, &friend_pawn);
    CHECK(friend_pawn.health.hediffs.empty());
  }
}

TEST_CASE("a pawn lying at least 4.5 cells away is missed half the time by a shot on target") {
  // Projectile.ImpactSomething: the used target is a pawn not standing and
  // the flight's squared horizontal length is at least 20.25, so
  // !Rand.Chance(0.5) misses into the ground. The final tick crosses only the
  // destination cell, which CheckForFreeIntercept skips without drawing, so
  // the roll is the first draw of that tick's impact stream.
  int hits = 0;
  int misses = 0;
  for (std::uint64_t seed = 1; seed <= 40; ++seed) {
    Scene scene(IntVec2{30, 20}, seed);
    Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
    Pawn& target = scene.spawn_human(scene.pirates, {15, 10});
    target.health.state = PawnHealthState::Down;
    Projectile& bullet = fire(scene, shooter, &target, &target, kOnTargetPawn);
    const Flight flight = fly(scene, bullet, Cell{-1, -1}, nullptr);
    const bool hit = !target.health.hediffs.empty();
    CHECK_EQ(hit, first_impact_draw(scene, bullet, flight.end_tick) < 0.5f);
    (hit ? hits : misses) += 1;
  }
  CHECK(hits > 0);
  CHECK(misses > 0);
}

TEST_CASE("a stray shot at the ground can stop on sandbags in its cell and damages them") {
  // ImpactSomething with a cell target: VerbUtility.ThingsToHit, shuffled,
  // each with 1.5 * fillPercent (Sandbags 0.55: 0.825), else the ground.
  int hits = 0;
  for (std::uint64_t seed = 1; seed <= 20; ++seed) {
    Scene scene(IntVec2{30, 20}, seed);
    Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
    Building& sandbags = scene.spawn_building("Sandbags", {15, 10}, "Cloth");
    const int start = sandbags.hit_points;
    Projectile& bullet = fire(scene, shooter, Cell{15, 10}, Cell{15, 10}, ProjectileHitFlags::NonTargetWorld);
    const Flight flight = fly(scene, bullet, Cell{-1, -1}, nullptr);
    const bool hit = sandbags.hit_points < start;
    CHECK_EQ(hit, first_impact_draw(scene, bullet, flight.end_tick) < 1.5f * 0.55f);
    if (hit) {
      CHECK_EQ(sandbags.hit_points, start - 11);
      ++hits;
    }
  }
  CHECK(hits > 0);
}

TEST_CASE("a beam impacts as it launches") {
  // RimWorld.Beam.Launch calls ImpactSomething at once, from the cell it was
  // spawned in; its used target is the wall it was aimed at.
  // Bullet_BeamRepeater: damageAmountBase 5 of BeamBypassShields, a Beam
  // damage def whose buildingDamageFactorImpassable is 0.4: a wall loses
  // RoundRandom(5 * 0.4) = 2 hit points.
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Building& wall = scene.spawn_building("Wall", {12, 10}, "Steel");
  const int start = wall.hit_points;
  Projectile& beam = fire(scene, shooter, &wall, &wall, kOnTargetPawn | ProjectileHitFlags::NonTargetWorld,
                          "Bullet_BeamRepeater");
  CHECK(beam.destroyed);
  CHECK_EQ(wall.hit_points, start - 2);
  // Beam.ExactPosition is the destination at the projectile's altitude.
  CHECK_EQ(combat::exact_position(beam).x, beam.projectile.destination.x);
  CHECK_EQ(combat::exact_position(beam).y, scene.def("Bullet_BeamRepeater").altitude());
}

TEST_CASE("a fast bullet skimming the east map border does not step out of bounds during free intercept checks") {
  // Reproduces the 70x70 east-edge free-intercept overshoot where the 0.2-cell
  // march from (68, 14) to (69, 15) takes steps + 1 iterations and lands at (70, 15).
  Scene scene(IntVec2{70, 70}, 7);
  Pawn& shooter = scene.spawn_human(scene.colony, {60, 13});
  Projectile& bullet = fire(scene, shooter, Cell{69, 15}, Cell{69, 15},
                            kOnTargetPawn | ProjectileHitFlags::NonTargetWorld, "Bullet_AssaultRifle");
  const Flight flight = fly(scene, bullet, Cell{-1, -1}, nullptr);
  CHECK(bullet.destroyed);
  CHECK(flight.end_tick > 0);
}

TEST_CASE("an overhead shell crosses a wall, breaks thin roofs and stops at thick rock") {
  for (bool thick : {false, true}) {
    Scene scene({35, 20});
    const Cell destination{25, 10};
    Pawn& shooter = scene.spawn_human(scene.colony, {4, 10});
    Building& wall = scene.spawn_building("Wall", {15, 10}, "Steel");
    const int wall_hp = wall.hit_points;
    const auto* roof = &scene.pack->get<RoofDef>(thick ? "RoofRockThick" : "RoofConstructed");
    scene.map->roof_grid().set_roof(destination, roof);
    const LocalTarget target(destination);
    Projectile& shell = fire(scene, shooter, target, target, ProjectileHitFlags::All, "Bullet_Shell_HighExplosive");
    REQUIRE(fly(scene, shell, {15, 10}, nullptr).crossing_tick >= 0);
    CHECK(shell.destroyed);
    CHECK_EQ(wall.hit_points, wall_hp);
    CHECK(scene.map->roof_grid().roof_at(destination) == (thick ? roof : nullptr));
    scene.tick_world(6);
    CHECK_EQ(scene.listener.explosion_cells.empty(), thick);
  }
}
