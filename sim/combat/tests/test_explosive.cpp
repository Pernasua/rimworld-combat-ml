// RimWorld.CompExplosive: the wick lit by damage, the detonation when it
// burns out or when damage would destroy the thing, and the explosion sized
// by the stack.

#include <cstdint>
#include <utility>
#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

DamageInfo damage(const Scene& scene, const char* def, float amount, Thing* instigator) {
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>(def);
  dinfo.amount = amount;
  dinfo.instigator = instigator;
  return dinfo;
}

Thing& spawn_chemfuel(Scene& scene, Cell c, int count) {
  Thing& chemfuel = scene.make("Chemfuel");
  chemfuel.stack_count = count;
  spawn(scene.world, chemfuel, c);
  return chemfuel;
}

}  // namespace

TEST_CASE("flame damage lights a chemfuel stack's wick, which detonates a flame blast sized by the stack") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& shooter = scene.spawn_human(scene.colony, {25, 10});
  Pawn& near = scene.spawn_human(scene.colony, {12, 10});
  Pawn& pirate = scene.spawn_human(scene.pirates, {10, 13});
  Pawn& walled = scene.spawn_human(scene.colony, {10, 6});
  for (int x = 8; x <= 12; ++x) scene.spawn_building("Wall", {x, 8}, "Steel");
  Thing& chemfuel = spawn_chemfuel(scene, {10, 10}, 75);
  REQUIRE(chemfuel.explosive.has_value());
  CHECK_EQ(chemfuel.hit_points, 50);
  // CompExplosive.ExplosiveRadius: explosiveRadius 1.1 plus
  // sqrt((75 - 1) * explosiveExpandPerStackcount 0.037) = sqrt(2.738) = 1.6547.
  const float radius = 1.1f + mathf::sqrt(74.0f * 0.037f);
  CHECK_EQ(combat::explosive_radius(chemfuel), radius);
  CHECK_NEAR(radius, 2.7547f, 1e-4f);

  // Flame 10 against 50 hit points: CompExplosive.PostPreApplyDamage does not
  // detonate (the amount is below the hit points) but Flame is in
  // startWickOnDamageTaken, so StartWick: wickTicks 70~150 on the stack's
  // kExplosive stream, and NotifyNearbyPawnsOfDangerousExplosive with no
  // faction filter: the instigator, then the pawns within 4.5 that see the
  // stack in radial order (the colonist 2 away, the pirate 3 away), not the
  // colonist behind the wall. Then the stack takes RoundRandom(10) = 10.
  combat::take_damage(scene.world, chemfuel, damage(scene, "Flame", 10.0f, &shooter));
  Rand wick(scene.world.seed(), RngStreamKey{100, static_cast<std::uint32_t>(chemfuel.id), combat::rng::kExplosive, 0});
  const int wick_ticks = wick.range_inclusive(70, 150);
  CHECK(chemfuel.explosive->wick_started);
  CHECK_EQ(chemfuel.explosive->wick_ticks_left, wick_ticks);
  CHECK(chemfuel.explosive->instigator == &shooter);
  CHECK_EQ(chemfuel.hit_points, 40);
  const std::vector<std::pair<ThingId, ThingId>> warned{
      {shooter.id, chemfuel.id}, {near.id, chemfuel.id}, {pirate.id, chemfuel.id}};
  CHECK(scene.listener.exploder_warnings == warned);
  static_cast<void>(walled);

  // CompExplosive.CompTick burns the wick down by one a tick from the next
  // tick (the stack's ThingWithComps.Tick); at 0 Detonate kills the stack
  // and sets off a Flame explosion of its radius at its cell, Flame's default
  // 10 damage and 0 armor penetration, instigated by the shooter (not hostile
  // to the factionless stack).
  scene.tick_world(wick_ticks - 1);
  CHECK(!chemfuel.destroyed);
  CHECK_EQ(chemfuel.explosive->wick_ticks_left, 1);
  scene.tick_world();
  CHECK(chemfuel.destroyed);
  CHECK(chemfuel.explosive->destroyed_through_detonation);
  CHECK(!chemfuel.explosive->wick_started);
  const std::vector<Explosion*> explosions = scene.spawned<Explosion>(ThingKind::Explosion);
  REQUIRE(explosions.size() == 1u);
  const Explosion& explosion = *explosions[0];
  CHECK(explosion.position == Cell(10, 10));
  CHECK_EQ(explosion.explosion.radius, radius);
  CHECK(explosion.explosion.dam_type == &scene.pack->get<DamageDef>("Flame"));
  CHECK_EQ(explosion.explosion.dam_amount, 10);
  CHECK_EQ(explosion.explosion.armor_penetration, 0.0f);
  CHECK(explosion.explosion.instigator == &shooter);
  // NumCellsInRadius(2.7547): the rings at 0, 1, sqrt 2, 2 and sqrt 5: 21 cells,
  // less the walls' shadow: none falls inside (the walls are 2 away, at z 8,
  // and hide only cells beyond them).
  CHECK_EQ(explosion.explosion.cells_to_affect.size(), 21u);
}

TEST_CASE("damage that would destroy a chemfuel stack detonates it at once and is absorbed") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& shooter = scene.spawn_human(scene.pirates, {25, 10});
  Thing& chemfuel = spawn_chemfuel(scene, {10, 10}, 1);
  chemfuel.faction = scene.colony->id;
  // Bomb 60 against 50 hit points: CompExplosive.PostPreApplyDamage stores
  // the instigator and detonates; Detonate kills the stack, which absorbs the
  // damage. The shooter is hostile to the stack's owner, the colony, which is
  // the player's, so the shooter stays the instigator. One chemfuel: radius 1.1.
  const health::DamageResult result = combat::take_damage(scene.world, chemfuel, damage(scene, "Bomb", 60.0f, &shooter));
  CHECK_EQ(result.total_damage_dealt, 0.0f);
  CHECK(chemfuel.destroyed);
  CHECK_EQ(chemfuel.hit_points, 50);
  const std::vector<Explosion*> explosions = scene.spawned<Explosion>(ThingKind::Explosion);
  REQUIRE(explosions.size() == 1u);
  CHECK_EQ(explosions[0]->explosion.radius, 1.1f);
  CHECK(explosions[0]->explosion.instigator == &shooter);

  // A pirate's stack hit by a hostile colonist: Detonate makes the stack its
  // own instigator.
  Pawn& colonist = scene.spawn_human(scene.colony, {25, 15});
  Thing& theirs = spawn_chemfuel(scene, {15, 15}, 1);
  theirs.faction = scene.pirates->id;
  combat::take_damage(scene.world, theirs, damage(scene, "Bomb", 60.0f, &colonist));
  const std::vector<Explosion*> both = scene.spawned<Explosion>(ThingKind::Explosion);
  REQUIRE(both.size() == 2u);
  CHECK(both[1]->explosion.instigator == &theirs);
}

TEST_CASE("a turret's wick lights below a fifth of its hit points when its id lets it ever explode") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& shooter = scene.spawn_human(scene.pirates, {25, 10});
  // chanceNeverExplodeFromDamage 0.5: CanEverExplodeFromDamage is the id's
  // seeded Rand.Value (Rand.Seed = thingIDNumber) above 0.5, fixed per turret.
  std::vector<Building*> turrets;
  for (int i = 0; i < 6; ++i) turrets.push_back(&scene.spawn_building("Turret_MiniTurret", {4 + 3 * i, 5}, "Steel"));
  Building* exploding = nullptr;
  Building* inert = nullptr;
  for (Building* turret : turrets) {
    const bool ever = rand_value_seeded(static_cast<std::int32_t>(turret->id)) > 0.5f;
    CHECK_EQ(combat::can_ever_explode_from_damage(*turret), ever);
    if (ever && exploding == nullptr) exploding = turret;
    if (!ever && inert == nullptr) inert = turret;
  }
  REQUIRE(exploding != nullptr);
  REQUIRE(inert != nullptr);
  // CompExplosive.PostPostApplyDamage: once external violence leaves the hit
  // points at or below RoundToInt(startWickHitPointsPercent 0.2 * MaxHitPoints),
  // the wick lights for the mini turret's wickTicks 240 (one value, no draw).
  const int max_hit_points = mathf::round_to_int(scene.stat(*exploding, "MaxHitPoints"));
  const int threshold = mathf::round_to_int(0.2f * static_cast<float>(max_hit_points));
  for (Building* turret : {exploding, inert}) {
    turret->hit_points = threshold + 5;
    combat::take_damage(scene.world, *turret, damage(scene, "Bullet", 5.0f, &shooter));
    CHECK_EQ(turret->hit_points, threshold);
  }
  CHECK(exploding->explosive->wick_started);
  CHECK_EQ(exploding->explosive->wick_ticks_left, 240);
  CHECK(!inert->explosive->wick_started);
  // Stun damage puts a burning wick out.
  combat::take_damage(scene.world, *exploding, damage(scene, "Stun", 1.0f, &shooter));
  CHECK(!exploding->explosive->wick_started);
}
