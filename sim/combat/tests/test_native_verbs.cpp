// RimWorld.Pawn_NativeVerbs with Verb_BeatFire and Verb_Ignite
// (VerbDefsHardcodedNative): which pawns have them, beating a fire in reach
// and setting a building alight.

#include "combat_fixture.hpp"
#include "rwsim/test/test.hpp"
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

}  // namespace

TEST_CASE("Pawn_NativeVerbs: a tool user has BeatFire then Ignite, a mechanoid BeatFire only, an animal none") {
  Scene scene;
  Pawn& human = scene.spawn_human(scene.colony, {5, 5});
  // CheckCreateVerbProperties: intelligence ToolUser or more (or
  // giveNonToolUserBeatFireVerb) gives BeatFire; Ignite also needs a race that
  // is no mechanoid and does not disable it.
  const std::optional<VerbRef> beat = combat::beat_fire_verb(human);
  const std::optional<VerbRef> ignite = combat::ignite_verb(human);
  REQUIRE(beat.has_value());
  REQUIRE(ignite.has_value());
  CHECK(*beat == (VerbRef{human.id, VerbSource::NativeVerbs, 0, -1}));
  CHECK(*ignite == (VerbRef{human.id, VerbSource::NativeVerbs, 1, -1}));
  // The native verbs are not among the pawn's attack verbs.
  for (const VerbRef ref : combat::available_verbs(scene.world, human)) CHECK(ref.source != VerbSource::NativeVerbs);

  Pawn& scyther = *as_pawn(scene.make("Mech_Scyther"));
  CHECK(combat::beat_fire_verb(scyther).has_value());
  CHECK(!combat::ignite_verb(scyther).has_value());

  Pawn& muffalo = *as_pawn(scene.make("Muffalo"));
  CHECK(!combat::beat_fire_verb(muffalo).has_value());
  CHECK(!combat::ignite_verb(muffalo).has_value());
}

TEST_CASE("Verb_BeatFire: 32 Extinguish on a fire in reach, then a 66-tick cooldown") {
  Scene scene;
  scene.world.set_tick(100);
  scene.set_terrain(CellRect::centered_on({10, 10}, 3), "StrawMatting");
  Pawn& pawn = scene.spawn_human(scene.colony, {10, 10});
  Fire& fire = start_fire(scene, {11, 10}, 1.0f);
  fire.fire.ticks_since_spawn = 15;

  // No warmup: Verb.TryStartCastOn casts at once. DamageWorker_Extinguish
  // takes 32 * 0.01 = 0.32 off the fire; the verb's cooldown is
  // defaultCooldownTime 1.1 s * RangedCooldownFactor 1 = 66 ticks.
  CHECK(combat::try_beat_fire(scene.world, pawn, fire));
  CHECK_NEAR(fire.fire.fire_size, 0.68f, 1e-6f);
  CHECK(pawn.combat.stance.kind == StanceKind::Cooldown);
  CHECK_EQ(pawn.combat.stance.ticks_left, 66);
  CHECK(pawn.combat.stance.verb == *combat::beat_fire_verb(pawn));
  // Pawn_NativeVerbs.TryBeatFire refuses while full-body busy.
  CHECK(!combat::try_beat_fire(scene.world, pawn, fire));
  CHECK_NEAR(fire.fire.fire_size, 0.68f, 1e-6f);

  // A fire two cells away is out of the verb's 1.42 reach (CanReachImmediate
  // with PathEndMode.Touch).
  scene.tick_world(66);
  REQUIRE(pawn.combat.stance.kind == StanceKind::Mobile);
  Fire& far = start_fire(scene, {12, 12}, 0.5f);
  far.fire.ticks_since_spawn = 15;
  CHECK(!combat::try_beat_fire(scene.world, pawn, far));
  CHECK(pawn.combat.stance.kind == StanceKind::Mobile);

  // Verb_BeatFire.TryCastShot fails on a fire spawned this tick; the burst
  // still ends with the cooldown (Verb.TryCastNextBurstShot).
  Fire& fresh = start_fire(scene, {9, 10}, 0.5f);
  REQUIRE(fresh.fire.ticks_since_spawn == 0);
  CHECK(combat::try_beat_fire(scene.world, pawn, fresh));
  CHECK_NEAR(fresh.fire.fire_size, 0.5f, 1e-6f);
  CHECK(pawn.combat.stance.kind == StanceKind::Cooldown);

  // Down to 0.1 or below the fire goes out (Fire.MinFireSize).
  scene.tick_world(66);
  fire.fire.fire_size = 0.4f;
  CHECK(combat::try_beat_fire(scene.world, pawn, fire));
  CHECK(fire.destroyed);
}

TEST_CASE("Verb_Ignite: a 3-second aim, then a 0.3 fire in the target's cell nearest the pawn") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.pirates, {10, 10});
  Building& wall = scene.spawn_building("Wall", {11, 10}, "WoodLog");
  REQUIRE(combat::flammable_now(scene.world, wall));

  // Warmup 3 s * AimingDelayFactor 1 = 180 ticks of Stance_Warmup.
  CHECK(combat::try_start_ignite(scene.world, pawn, wall));
  CHECK(pawn.combat.stance.kind == StanceKind::Warmup);
  CHECK_EQ(pawn.combat.stance.ticks_left, 180);
  CHECK_EQ(pawn.combat.stance.focus.thing, &wall);
  scene.tick_world(179);
  CHECK(fire_at(scene, {11, 10}) == nullptr);
  // The warmup expires: Verb_Ignite.TryCastShot starts a fire of 0.3 on the
  // wall's cell (a one-cell wall has no inner cells, so the cell can burn),
  // then the cooldown of 1.3 s = 78 ticks.
  scene.tick_world();
  Fire* fire = fire_at(scene, {11, 10});
  REQUIRE(fire != nullptr);
  CHECK_NEAR(fire->fire.fire_size, 0.3f, 1e-6f);
  CHECK_EQ(fire->fire.instigator, static_cast<Thing*>(&pawn));
  CHECK(pawn.combat.stance.kind == StanceKind::Cooldown);
  CHECK_EQ(pawn.combat.stance.ticks_left, 78);
}

TEST_CASE("Verb_Ignite: the aim ends when the target can no longer be touched") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.pirates, {10, 10});
  Building& wall = scene.spawn_building("Wall", {11, 10}, "WoodLog");
  REQUIRE(combat::try_start_ignite(scene.world, pawn, wall));
  scene.tick_world(10);
  // Stance_Warmup.StanceTick: a target thing that is no longer spawned ends
  // the aim, and nothing is set alight.
  destroy(scene.world, wall);
  scene.tick_world();
  CHECK(pawn.combat.stance.kind == StanceKind::Mobile);
  scene.tick_world(200);
  CHECK(fire_at(scene, {11, 10}) == nullptr);
}
