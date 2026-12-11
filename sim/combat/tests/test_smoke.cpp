// Gas in combat: explosions that leave gas (Explosion.AffectCell with
// postExplosionGasType, CompExplosive.Detonate with its gas fields) and the
// turret-only LOSBlockableByGas target validator of AttackTargetFinder.

#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/combat/attack_target_finder.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_radial.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

Projectile& launch_at(Scene& scene, Pawn& launcher, const char* def, Cell cell) {
  Projectile& projectile = *as_projectile(scene.make(def));
  spawn(scene.world, projectile, launcher.position);
  combat::LaunchParams params;
  params.launcher = &launcher;
  params.origin = combat::draw_pos(scene.world, launcher);
  params.used_target = LocalTarget(cell);
  params.intended_target = LocalTarget(cell);
  params.hit_flags = ProjectileHitFlags::NonTargetWorld;
  Rand rand = scene.world.rand(combat::rng::kProjectileShot, launcher.id, 50);
  combat::launch(scene.world, projectile, params, rand);
  return projectile;
}

// Ticks the world until the projectile and every explosion it made are gone.
void tick_until_done(Scene& scene, const Projectile& projectile) {
  for (int i = 0; i < 400; ++i) {
    scene.tick_world();
    if (projectile.destroyed && scene.spawned<Explosion>(ThingKind::Explosion).empty()) return;
  }
  REQUIRE(projectile.destroyed);
}

int density(const Scene& scene, Cell c, GasType gas) { return scene.map->gas_grid().density_at(c, gas); }

Building& spawn_turret(Scene& scene, Cell cell, const Faction* faction) {
  Thing& thing = scene.make("Turret_MiniTurret", "Steel");
  thing.faction = faction->id;
  spawn(scene.world, thing, cell);
  return *as_building(thing);
}

}  // namespace

TEST_CASE("a smoke launcher shell fills every cell of its 2.4 blast the centre sees with 255 blind smoke") {
  Scene scene({30, 20});
  scene.world.set_tick(100);
  Pawn& grenadier = scene.spawn_human(scene.colony, {3, 10});
  // A wall two cells east of the centre: its cell takes no gas (GasCanMoveTo),
  // and the cell behind it, out of the centre's sight, is not in the blast.
  scene.spawn_building("Wall", {17, 10}, "Steel");
  const Cell center{15, 10};
  Projectile& shell = launch_at(scene, grenadier, "Bullet_SmokeLauncher", center);
  tick_until_done(scene, shell);
  // Bullet_SmokeLauncher: Projectile_Explosive, Smoke damage (0 by default, so
  // no one is hurt), explosionRadius 2.4, postExplosionGasType BlindSmoke.
  // Explosion.AffectCell adds GasUtility.AddGas(c, BlindSmoke, 255) to each
  // affected cell within the radius; GenRadial.NumCellsInRadius(2.4) is 21
  // (distances 0, 1, sqrt 2, 2 and sqrt 5).
  CHECK_EQ(gen_radial::num_cells_in_radius(2.4f), 21);
  for (int i = 0; i < 21; ++i) {
    const Cell c = center + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    CHECK_EQ(density(scene, c, GasType::BlindSmoke), c == Cell(17, 10) ? 0 : 255);
  }
  CHECK_EQ(density(scene, {18, 10}, GasType::BlindSmoke), 0);
  CHECK_EQ(density(scene, {12, 10}, GasType::BlindSmoke), 0);
  CHECK(scene.map->gas_grid().calculate_gas_effects());
  CHECK(grenadier.health.hediffs.empty());
}

TEST_CASE("a tox launcher shell leaves tox gas, and a smoke IED's CompExplosive its own smoke cloud") {
  Scene scene({40, 30});
  scene.world.set_tick(100);
  Pawn& grenadier = scene.spawn_human(scene.colony, {3, 10});
  // Bullet_ToxbombLauncher: radius 1.9, ToxGas damage (0), postExplosionGasType ToxGas.
  Projectile& shell = launch_at(scene, grenadier, "Bullet_ToxbombLauncher", {15, 10});
  tick_until_done(scene, shell);
  for (int i = 0; i < gen_radial::num_cells_in_radius(1.9f); ++i) {
    const Cell c = Cell(15, 10) + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    CHECK_EQ(density(scene, c, GasType::ToxGas), 255);
    CHECK_EQ(density(scene, c, GasType::BlindSmoke), 0);
  }
  // TrapIED_Smoke: CompExplosive with explosiveRadius 8.6, Smoke and
  // postExplosionGasType BlindSmoke; a Bullet hit lights its 15-tick wick
  // (startWickOnDamageTaken), and the blast smokes the cells within 8.6.
  Building& ied = scene.spawn_building("TrapIED_Smoke", {25, 20});
  DamageInfo bullet;
  bullet.def = &scene.pack->get<DamageDef>("Bullet");
  bullet.amount = 1.0f;
  combat::take_damage(scene.world, ied, bullet);
  REQUIRE(ied.explosive.has_value());
  CHECK(ied.explosive->wick_started);
  for (int i = 0; i < 40 && !ied.destroyed; ++i) scene.tick_world();
  for (int i = 0; i < 40 && !scene.spawned<Explosion>(ThingKind::Explosion).empty(); ++i) scene.tick_world();
  CHECK(ied.destroyed);
  CHECK_EQ(density(scene, {25, 20}, GasType::BlindSmoke), 255);
  CHECK_EQ(density(scene, {33, 20}, GasType::BlindSmoke), 255);
  CHECK_EQ(density(scene, {25, 29}, GasType::BlindSmoke), 0);
}

TEST_CASE("a turret will not take a target behind blind smoke while a pawn still picks it") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, {5, 10}, scene.colony);
  Pawn& pirate = scene.spawn_human(scene.pirates, {15, 10});
  Pawn& colonist = scene.spawn_human(scene.colony, {5, 13});
  scene.equip(colonist, "Gun_AssaultRifle");
  for (int z = 7; z <= 14; ++z) scene.map->gas_grid().add_gas({10, z}, GasType::BlindSmoke, 255);

  // Building_TurretGun.TryFindNewTarget searches with LOSBlockableByGas:
  // every line CanSee tries from the turret (its cell and its lean sources)
  // to the pirate's shootable cells crosses the smoked cells (10, 7) to
  // (10, 14), so the search finds nothing on any hash tick.
  int ticks = 0;
  while (ticks < 60) {
    scene.tick_world();
    ++ticks;
    for (ThingId id : scene.listener.spawned_projectiles) destroy(scene.world, *scene.world.find(id));
    scene.listener.spawned_projectiles.clear();
  }
  CHECK(!turret.turret->target.is_valid());
  CHECK_EQ(turret.turret->burst_warmup_ticks_left, 0);

  // The same validator with LOSBlockableByGas refuses the pirate for the
  // colonist too, and JobGiver_AIFightEnemy's flags (no LOSBlockableByGas)
  // take it: smoke only costs a pawn the 0.7 aim factor.
  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, colonist, &pirate);
  REQUIRE(verb.has_value());
  combat::AttackTargetSearch pawn_search;
  pawn_search.flags = combat::TargetScanFlags::NeedLOSToPawns |
                      combat::TargetScanFlags::NeedReachableIfCantHitFromMyPos |
                      combat::TargetScanFlags::NeedThreat | combat::TargetScanFlags::NeedAutoTargetable;
  pawn_search.max_dist = 30.0f;
  Rand rand = scene.world.rand(combat::rng::kTurret, colonist.id, 9);
  CHECK(combat::best_shooting_attack_target(scene.world, colonist, *verb, pawn_search, rand) == &pirate);
  combat::AttackTargetSearch gas_search = pawn_search;
  gas_search.flags = gas_search.flags | combat::TargetScanFlags::LOSBlockableByGas;
  CHECK(combat::best_shooting_attack_target(scene.world, colonist, *verb, gas_search, rand) == nullptr);
  // The validator itself: the smoke on every line refuses the pirate, though
  // CanSee without the gas validator sees it.
  combat::AttackTargetValidator valid(scene.world, colonist, *verb, gas_search);
  CHECK(!valid(pirate));
  CHECK(combat::can_see(scene.world, colonist, pirate));
  CHECK(!combat::can_see(scene.world, colonist, pirate, [&](Cell c) {
    return !scene.map->gas_grid().any_gas(c, GasType::BlindSmoke);
  }));
}
