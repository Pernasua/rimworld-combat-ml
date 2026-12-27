// Grenades and launchers: Verb_LaunchProjectile with a forced miss,
// Projectile_Explosive's fuse and landing warning (GenExplosion.NotifyNearbyPawnsOfDangerousExplosive),
// the molotov's fire, Projectile_DoomsdayRocket and Verb_ShootOneUse.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_grid.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

// A projectile of the def launched from the launcher's draw position at a
// cell, as Verb_LaunchProjectile launches one, on a stream of its own.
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

// Ticks the world until the predicate holds, at most max_ticks; the tick it
// first held, or -1.
template <class Predicate>
int tick_until(Scene& scene, Predicate&& predicate, int max_ticks = 600) {
  for (int i = 0; i < max_ticks; ++i) {
    scene.tick_world();
    if (predicate()) return scene.world.tick();
  }
  return -1;
}

Fire* fire_at(Scene& scene, Cell c) {
  for (Thing* thing : scene.map->thing_grid().things_at(c)) {
    if (Fire* fire = as_fire(*thing)) return fire;
  }
  return nullptr;
}

}  // namespace

TEST_CASE("a frag grenade misses by force, lands, warns the thrower's side and explodes 99 ticks after landing") {
  Scene scene(IntVec2{30, 20}, 3);
  scene.world.set_tick(100);
  Pawn& thrower = scene.spawn_human(scene.colony, {5, 10});
  Pawn& ally = scene.spawn_human(scene.colony, {15, 13});
  Pawn& pirate = scene.spawn_human(scene.pirates, {17, 12});
  Pawn& walled_ally = scene.spawn_human(scene.colony, {15, 6});
  for (int x = 12; x <= 18; ++x) scene.spawn_building("Wall", {x, 7}, "Steel");
  scene.equip(thrower, "Weapon_GrenadeFrag");
  const Cell target{15, 10};
  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, thrower, nullptr);
  REQUIRE(verb.has_value());
  REQUIRE(combat::start_attack(scene.world, thrower, *verb, LocalTarget(target)));

  // warmupTime 1.5 s * AimingDelayFactor 1 = 90 ticks: the throw comes on
  // tick 190, when Stance_Warmup expires.
  const int throw_tick = tick_until(scene, [&] { return !scene.listener.spawned_projectiles.empty(); });
  CHECK_EQ(throw_tick, 190);
  REQUIRE(scene.listener.spawned_projectiles.size() == 1u);
  Projectile& grenade = *as_projectile(*scene.world.find(scene.listener.spawned_projectiles[0]));

  // Verb_LaunchProjectile.TryCastShot on the thrower's first stream of the
  // tick: forcedMissRadius 1.9 kept whole at 10 cells (squared 100, at least
  // 49); Rand.Range(0, NumCellsInRadius(1.9) = 9) picks the radial cell; off
  // the target the hit flags are NonTargetWorld, or All on a coin flip; then
  // Projectile.Launch's Gen.RandomHorizontalVector(0.3), x then z.
  Rand shot(scene.world.seed(), RngStreamKey{190, static_cast<std::uint32_t>(thrower.id),
                                             combat::rng::kProjectileShot, 0});
  const int index = shot.range(0, gen_radial::num_cells_in_radius(1.9f));
  REQUIRE(index != 0);
  const Cell miss = target + gen_radial::radial_pattern()[static_cast<std::size_t>(index)];
  const ProjectileHitFlags flags = shot.chance(0.5f) ? ProjectileHitFlags::All : ProjectileHitFlags::NonTargetWorld;
  const float dx = shot.range(-0.3f, 0.3f);
  const float dz = shot.range(-0.3f, 0.3f);
  CHECK(grenade.projectile.used_target == LocalTarget(miss));
  CHECK(grenade.projectile.desired_hit_flags == flags);
  CHECK_EQ(grenade.projectile.destination.x, miss.to_vector3_shifted().x + dx);
  CHECK_EQ(grenade.projectile.destination.z, miss.to_vector3_shifted().z + dz);
  // speed 12: 0.12 cells a tick over the 3D distance from the thrower's draw
  // position (8.4 up) to the destination.
  const int flight = mathf::ceil_to_int((grenade.projectile.origin - grenade.projectile.destination).magnitude() / 0.12f);
  CHECK_EQ(grenade.projectile.ticks_to_impact, flight);

  // The grenade joins the tick list on 191 and impacts on 190 + flight:
  // Projectile_Explosive.Impact lands it with ticksToDetonation 100, which
  // its TickInterval burns down by 1 the same tick, and warns the pawns of
  // the launcher's faction: the thrower first, then the ally within 4.5 that
  // sees it; not the pirate, nor the ally behind the wall.
  const int land_tick = tick_until(scene, [&] { return grenade.projectile.landed; });
  CHECK_EQ(land_tick, 190 + flight);
  CHECK(grenade.position == miss);
  CHECK(!grenade.destroyed);
  CHECK_EQ(grenade.projectile.ticks_to_detonation, 99);
  const std::vector<std::pair<ThingId, ThingId>> warned{{thrower.id, grenade.id}, {ally.id, grenade.id}};
  CHECK(scene.listener.exploder_warnings == warned);
  static_cast<void>(pirate);
  static_cast<void>(walled_ally);
  // No impact clamor: Projectile_Explosive.Impact does not call the base.
  CHECK(std::ranges::find(scene.listener.events, "impact_clamor " + std::to_string(grenade.id)) ==
        scene.listener.events.end());

  // 99 more ticks to detonation: Explode destroys the grenade and spawns the
  // Bomb explosion of radius 1.9 at its cell.
  scene.tick_world(98);
  CHECK(!grenade.destroyed);
  CHECK(scene.spawned<Explosion>(ThingKind::Explosion).empty());
  scene.tick_world();
  CHECK_EQ(scene.world.tick(), land_tick + 99);
  CHECK(grenade.destroyed);
  const std::vector<Explosion*> explosions = scene.spawned<Explosion>(ThingKind::Explosion);
  REQUIRE(explosions.size() == 1u);
  const Explosion& explosion = *explosions[0];
  CHECK(explosion.position == miss);
  CHECK_EQ(explosion.explosion.radius, 1.9f);
  CHECK(explosion.explosion.dam_type == &scene.pack->get<DamageDef>("Bomb"));
  CHECK_EQ(explosion.explosion.dam_amount, 50);
  CHECK(explosion.explosion.instigator == &thrower);
}

TEST_CASE("a frag blast breaks a full shield belt, which still absorbs it, and destroys a steel wall") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& human = scene.spawn_human(scene.colony, {11, 10});
  Thing& belt = scene.make("Apparel_ShieldBelt");
  human.apparel.push_back(&belt);
  belt.holder = &human;
  // CompShield.CompTick recharges EnergyShieldRechargeRate 0.13 / 60 a tick up to EnergyShieldEnergyMax 1.1
  // (normal quality): 600 ticks fill it.
  for (int i = 0; i < 600; ++i) combat::gear_tick(scene.world, human);
  REQUIRE(human.combat.shield.has_value());
  CHECK_NEAR(human.combat.shield->energy, 1.1f, 1e-5f);
  Building& wall = scene.spawn_building("Wall", {9, 10}, "Steel");
  CHECK_EQ(wall.hit_points, 300);

  // The frag grenade's explosion: Bomb of radius 1.9 at Bomb's defaultDamage 50. The belt and the wall are
  // 1 cell from the centre, affected on tick 100 + (int)(1 * 1.5) = 101.
  combat::ExplosionParams params;
  params.center = {10, 10};
  params.radius = 1.9f;
  params.dam_type = &scene.pack->get<DamageDef>("Bomb");
  combat::do_explosion(scene.world, params);
  scene.tick_world(2);
  // CompShield.PostPreApplyDamage: Bomb is explosive, so the belt pays 50 * energyLossPerDamage 0.033 =
  // 1.65; 1.1 - 1.65 is below 0, so it breaks (energy 0, ticksToReset 3200) and still absorbs the blast.
  // The pawn ticks before the explosion, so its belt counts down once, on tick 102.
  CHECK_EQ(human.combat.shield->energy, 0.0f);
  CHECK_EQ(human.combat.shield->ticks_to_reset, 3199);
  CHECK(human.health.hediffs.empty());
  // Thing.TakeDamage: the Wall def's damageMultipliers double Bomb to 100, and DamageWorker.Apply's
  // buildingDamageFactorImpassable 4 makes it 400, past the steel wall's 300.
  CHECK(wall.destroyed);
}

TEST_CASE("a molotov bursts on impact and lights each flammable cell of its 1.1 radius") {
  Scene scene;
  scene.world.set_tick(100);
  scene.set_terrain(CellRect::centered_on({15, 10}, 2), "StrawMatting");
  Pawn& thrower = scene.spawn_human(scene.colony, {5, 10});
  Projectile& molotov = launch_at(scene, thrower, "Proj_GrenadeMolotov", {15, 10});
  const int impact_tick = tick_until(scene, [&] { return molotov.destroyed; });
  REQUIRE(impact_tick > 0);
  // explosionDelay 0: Explode at once, a Flame explosion of radius 1.1 (the
  // centre and its four neighbours) with Flame's defaultDamage 10.
  const std::vector<Explosion*> explosions = scene.spawned<Explosion>(ThingKind::Explosion);
  REQUIRE(explosions.size() == 1u);
  const Explosion& explosion = *explosions[0];
  CHECK(explosion.position == Cell(15, 10));
  CHECK_EQ(explosion.explosion.dam_amount, 10);
  CHECK_EQ(explosion.explosion.cells_to_affect.size(), 5u);

  // On the next tick the explosion affects all five (the centre's tick and
  // the neighbours' at 1). The 5 cells sort by an insertion sort, stable: the
  // neighbours in radial order, then the centre; Tick takes them from the
  // back. In each, DamageWorker_Flame.ExplosionAffectCell rolls
  // ChanceToStartFireIn, straw's Flammability 1.5 (no draw), and starts a
  // fire of Rand.Range(0.2, 0.6); the filth (preExplosionSpawnChance 1) and
  // the post spawn (chance 1) draw nothing.
  scene.tick_world();
  Rand rand(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(impact_tick + 1),
                                             static_cast<std::uint32_t>(explosion.id), combat::rng::kExplosion, 0});
  std::vector<Cell> order{Cell(15, 10)};
  for (int i = 4; i >= 1; --i) order.push_back(Cell(15, 10) + gen_radial::radial_pattern()[static_cast<std::size_t>(i)]);
  for (const Cell c : order) {
    const float size = rand.range(0.2f, 0.6f);
    Fire* fire = fire_at(scene, c);
    REQUIRE(fire != nullptr);
    CHECK_EQ(fire->fire.fire_size, size);
    CHECK(fire->fire.instigator == &thrower);
  }
  CHECK(fire_at(scene, {17, 10}) == nullptr);
}

TEST_CASE("a hellsphere cannon shell makes one full-strength vaporize explosion") {
  Scene scene;
  Pawn& gunner = scene.spawn_human(scene.colony, {5, 10});
  Pawn& inside = scene.spawn_human(scene.pirates, {15, 12});
  Pawn& outside = scene.spawn_human(scene.pirates, {15, 13});
  Projectile& shell = launch_at(scene, gunner, "Bullet_HellsphereCannonGun", {15, 10});
  REQUIRE(tick_until(scene, [&] { return shell.destroyed; }) > 0);
  const auto explosions = scene.spawned<Explosion>(ThingKind::Explosion);
  REQUIRE(explosions.size() == 1u);
  const auto& blast = explosions.front()->explosion;
  // Projectile_HellsphereCannon.Impact and DamageDef Vaporize.
  CHECK_EQ(blast.radius, 4.9f);
  CHECK(blast.dam_type == &scene.pack->get<DamageDef>("Vaporize"));
  CHECK_EQ(blast.dam_amount, 800);
  CHECK(!blast.damage_falloff);
  REQUIRE(tick_until(scene, [&] { return explosions.front()->destroyed; }) > 0);
  // At 3 cells the pawn can catch fire but takes no direct Vaporize hit.
  CHECK(std::ranges::find(blast.damaged_things, &inside) != blast.damaged_things.end());
  CHECK(std::ranges::find(blast.damaged_things, &outside) == blast.damaged_things.end());
}

TEST_CASE("a doomsday rocket's impact sets off a bomb and three flame blasts at random cells around it") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& gunner = scene.spawn_human(scene.colony, {5, 10});
  Projectile& rocket = launch_at(scene, gunner, "Bullet_DoomsdayRocket", {15, 10});
  const int impact_tick = tick_until(scene, [&] { return rocket.destroyed; });
  REQUIRE(impact_tick > 0);
  const std::vector<Explosion*> explosions = scene.spawned<Explosion>(ThingKind::Explosion);
  REQUIRE(explosions.size() == 4u);
  // Projectile_DoomsdayRocket.Impact: Bomb of explosionRadius 7.8 with the
  // projectile's damage (Bomb's default 50), a 0.2 chance of fuel filth per
  // cell and a 0.4 chance of fire; then three times CellRect.RandomCell of the
  // 11 by 11 square centred on the impact (x, then z, on the projectile's
  // impact stream, after no other draw: the flight met no one) for a Flame
  // explosion of radius 3.9 with the same damage.
  CHECK(explosions[0]->position == Cell(15, 10));
  CHECK_EQ(explosions[0]->explosion.radius, 7.8f);
  CHECK(explosions[0]->explosion.dam_type == &scene.pack->get<DamageDef>("Bomb"));
  CHECK_EQ(explosions[0]->explosion.chance_to_start_fire, 0.4f);
  CHECK_EQ(explosions[0]->explosion.post_explosion_spawn_chance, 0.2f);
  Rand rand(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(impact_tick),
                                             static_cast<std::uint32_t>(rocket.id), combat::rng::kProjectileImpact, 0});
  for (std::size_t i = 1; i <= 3; ++i) {
    const int x = rand.range_inclusive(10, 20);
    const int z = rand.range_inclusive(5, 15);
    CHECK(explosions[i]->position == Cell(x, z));
    CHECK_EQ(explosions[i]->explosion.radius, 3.9f);
    CHECK(explosions[i]->explosion.dam_type == &scene.pack->get<DamageDef>("Flame"));
    CHECK_EQ(explosions[i]->explosion.dam_amount, 50);
  }
}

TEST_CASE("Verb_ShootOneUse destroys a triple rocket launcher with its third shot") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& gunner = scene.spawn_human(scene.colony, {3, 10});
  Thing& launcher = scene.equip(gunner, "Gun_TripleRocket");
  // onlyManualCast: Pawn.TryGetAttackVerb offers it only with manual casts
  // allowed (a non-colonist's CurrentEffectiveVerb, or the player's order) or
  // a job other than Wait_Combat; a colonist with no job bashes with it.
  const std::optional<VerbRef> bash = combat::try_get_attack_verb(scene.world, gunner, nullptr);
  REQUIRE(bash.has_value());
  CHECK(combat::verb_is_melee(gunner, *bash));
  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, gunner, nullptr, true);
  REQUIRE(verb.has_value());
  CHECK_EQ(verb->owner, launcher.id);
  CHECK(!combat::verb_is_melee(gunner, *verb));
  REQUIRE(combat::start_attack(scene.world, gunner, *verb, LocalTarget(Cell(28, 10))));
  // warmupTime 4.5 s: 270 ticks. burstShotCount 3, ticksBetweenBurstShots 20;
  // the held launcher (tickerType Normal) ticks its verbs after the pawn, so
  // the countdown's first step falls on the shot's tick: shots at 370, 389
  // and 409. Verb_ShootOneUse.TryCastShot consumes the weapon when the shot
  // that goes off leaves at most one in the burst, so on the third.
  std::vector<int> shots;
  for (int i = 0; i < 400 && shots.size() < 3; ++i) {
    const std::size_t before = scene.listener.spawned_projectiles.size();
    scene.tick_world();
    if (scene.listener.spawned_projectiles.size() > before) {
      shots.push_back(scene.world.tick());
      CHECK_EQ(launcher.destroyed, shots.size() == 3);
    }
  }
  const std::vector<int> expected_shots{370, 389, 409};
  CHECK(shots == expected_shots);
  CHECK(launcher.destroyed);
  CHECK(gunner.equipment.empty());
  // The burst still ends as Verb.TryCastNextBurstShot ends it: Stance_Cooldown
  // of the verb's cooldown, RangedWeapon_Cooldown 4.5 s = 270 ticks.
  CHECK_EQ(gunner.combat.stance.kind, StanceKind::Cooldown);
  CHECK_EQ(gunner.combat.stance.ticks_left, 270);
}

TEST_CASE("every explosive projectile a weapon fires low lands and explodes without a deferred rule in the way") {
  // The defaultProjectile of each verb of each def that is not apparel (apparel
  // verbs are deferred): smoke and tox launchers and grenades leave their gas,
  // molotovs and incendiary launchers explode without their fuel filth
  // (deferred); the rest of each explosion runs in full.
  std::vector<std::string> names;
  for (const ThingDef& def : world_test::vanilla_pack()->defs<ThingDef>()) {
    if (def.apparel) continue;
    for (const VerbProperties& verb : def.verbs) {
      const ThingDef* projectile = verb.default_projectile;
      if (projectile == nullptr || !projectile->projectile || projectile->projectile->fly_overhead) continue;
      if (!is_a(projectile->thing_class, "Projectile_Explosive") &&
          !is_a(projectile->thing_class, "Projectile_DoomsdayRocket")) {
        continue;
      }
      if (std::ranges::find(names, projectile->def_name) == names.end()) names.push_back(projectile->def_name);
    }
  }
  CHECK(names.size() >= 10u);
  for (const std::string& name : names) {
    Scene scene;
    scene.world.set_tick(100);
    scene.set_terrain(CellRect::centered_on({18, 10}, 4), "StrawMatting");
    Pawn& thrower = scene.spawn_human(scene.colony, {5, 10});
    Projectile& projectile = launch_at(scene, thrower, name.c_str(), {18, 10});
    const int done = tick_until(scene, [&] {
      return projectile.destroyed && scene.spawned<Explosion>(ThingKind::Explosion).empty();
    });
    CHECK(done > 0);
  }
}
