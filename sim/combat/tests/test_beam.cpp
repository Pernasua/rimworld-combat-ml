// Verse.Verb_ShootBeam through the incinerator's Verb_ArcSprayIncinerator:
// the warmup, the sweep's path, the 20 shots of the burst, the damage and
// fires along the sweep, the end of a burst without a shot line, and the
// IncineratorSpray the warmup spawns.

#include <algorithm>
#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/thing_grid.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

Thing* spray_at(Scene& scene, Cell c) {
  for (Thing* thing : scene.map->thing_grid().things_at(c)) {
    if (thing->def->def_name == "IncineratorSpray") return thing;
  }
  return nullptr;
}

const VerbInstance& instance_of(const Pawn& pawn, VerbRef ref) {
  return *std::ranges::find_if(pawn.combat.verbs, [&](const VerbInstance& verb) { return verb.ref == ref; });
}

bool burnt(const Scene& scene, const Pawn& pawn) {
  const HediffDef& burn = scene.pack->get<HediffDef>("Burn");
  return std::ranges::any_of(pawn.health.hediffs, [&](const HediffRecord& hediff) { return hediff.def == &burn; });
}

}  // namespace

TEST_CASE("the incinerator aims 30 ticks, sweeps a 21-point path across its target and fires 20 shots") {
  Scene scene({30, 20});
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {15, 10});
  scene.equip(shooter, "Gun_Incinerator");
  scene.world.set_tick(100);

  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, shooter, &target);
  REQUIRE(verb.has_value());
  // Gun_Incinerator: warmupTime 0.5 s, burstShotCount 20, ticksBetweenBurstShots
  // 2, RangedWeapon_Cooldown 3 s; a plain colonist's factors are 1.
  const std::optional<combat::VerbInfo> info = combat::verb_info(scene.world, shooter, *verb, &target);
  REQUIRE(info.has_value());
  CHECK_EQ(info->warmup_ticks, 30);
  CHECK_EQ(info->cooldown_ticks, 180);
  REQUIRE(combat::start_attack(scene.world, shooter, *verb, &target));
  CHECK_EQ(shooter.combat.stance.ticks_left, 30);

  std::vector<int> shot_ticks;
  int last_shot = -1;
  for (int i = 0; i < 200; ++i) {
    scene.tick_world();
    const VerbInstance& state = instance_of(shooter, *verb);
    if (state.last_shot_tick == scene.world.tick() && state.last_shot_tick != last_shot) {
      last_shot = state.last_shot_tick;
      shot_ticks.push_back(last_shot);
    }
    if (shot_ticks.size() == 1u && scene.world.tick() == shot_ticks.front()) {
      // Verb_ArcSprayIncinerator.WarmupComplete spawned the spray on the
      // shooter's cell; the first shot left 19 and a Stance_Cooldown of
      // ticksBetweenBurstShots + 1.
      CHECK(spray_at(scene, {5, 10}) != nullptr);
      CHECK_EQ(state.burst_shots_left, 19);
      CHECK_EQ(shooter.combat.stance.kind, StanceKind::Cooldown);
      CHECK_EQ(shooter.combat.stance.ticks_left, 3);
      // Verb_ShootBeam.CalculatePath toward the target's centre (15.5, 10.5):
      // the line is (10, 0, 0), so the sweep's side is the line turned -90
      // degrees, north, and the width factor is min(10 / beamFullWidthRange 11,
      // 1). It starts beamWidth 6 / 2 * 10 / 11 = 2.7273 south of the centre
      // and each of the 20 later points is (6 + 1) * 10 / 11 / 20 = 0.31818
      // further north, pushed back along the line by (Rand.Value * 0.5 - 0.5
      // - 0.25) * 10 / 11, so in (15.5 - 0.6818, 15.5 - 0.2273].
      REQUIRE(state.beam_path.size() == 21u);
      CHECK_NEAR(state.beam_path[0].x, 15.5f, 1e-4f);
      CHECK_NEAR(state.beam_path[0].z, 10.5f - 30.0f / 11.0f, 1e-4f);
      for (std::size_t p = 1; p < state.beam_path.size(); ++p) {
        CHECK_NEAR(state.beam_path[p].z, state.beam_path[0].z + static_cast<float>(p - 1) * 70.0f / 220.0f, 1e-4f);
        CHECK(state.beam_path[p].x > 15.5f - 7.5f / 11.0f);
        CHECK(state.beam_path[p].x <= 15.5f - 2.5f / 11.0f + 1e-5f);
      }
    }
    if (shot_ticks.size() == 20u) break;
  }
  // The first shot falls at the warmup's end (tick 130); the incinerator's
  // VerbTick runs after the stance tracker in the same Pawn.Tick, so the
  // second comes one tick later and the rest two ticks apart.
  REQUIRE(shot_ticks.size() == 20u);
  CHECK_EQ(shot_ticks[0], 130);
  for (std::size_t s = 1; s < shot_ticks.size(); ++s) CHECK_EQ(shot_ticks[s], 131 + 2 * static_cast<int>(s - 1));
  // Each shot reached the listener (a beam launches no projectile) from the
  // shooter's cell, open ground needing no lean, with the cell it hit: the
  // sweep's point under the shot, x in (14.8, 15.3], z from 7.8 to 14.1.
  REQUIRE(scene.listener.beam_shots.size() == 20u);
  for (const combat_test::CombatListener::BeamShot& shot : scene.listener.beam_shots) {
    CHECK_EQ(shot.caster, shooter.id);
    CHECK(shot.source == Cell(5, 10));
    CHECK(shot.hit.x == 14 || shot.hit.x == 15);
    CHECK(shot.hit.z >= 7);
    CHECK(shot.hit.z <= 14);
  }
  const VerbInstance& done = instance_of(shooter, *verb);
  CHECK(done.state == VerbState::Idle);
  CHECK_EQ(shooter.combat.stance.kind, StanceKind::Cooldown);
  CHECK_EQ(shooter.combat.stance.ticks_left, 180);
  // The sweep crosses the target's row: Flame burns it (directly, or as the
  // cardinal neighbour of a cell the beam hits).
  CHECK(burnt(scene, target));
  // Each shot added a motion to the spray; it goes once all have completed.
  Thing* spray = done.sprayer;
  REQUIRE(spray != nullptr);
  CHECK_EQ(spray->incinerator_spray->motions.size(), 20u);
  scene.tick_world(200);
  CHECK(spray->destroyed);
}

TEST_CASE("a beam burst ends at the first shot without a shot line, and the minimum range refuses a close target") {
  Scene scene({30, 20});
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {15, 10});
  scene.equip(shooter, "Gun_Incinerator");
  const VerbRef verb = *combat::try_get_attack_verb(scene.world, shooter, &target);
  REQUIRE(combat::start_attack(scene.world, shooter, verb, &target));
  scene.tick_world(32);
  REQUIRE(instance_of(shooter, verb).state == VerbState::Bursting);
  const int shots_left = instance_of(shooter, verb).burst_shots_left;
  const std::size_t beams = scene.listener.beam_shots.size();
  CHECK(beams > 0u);
  // A wall across the field: Verb_ShootBeam.TryCastShot finds no shot line and
  // stopBurstWithoutLos ends the burst (the cast fails, so the shot count
  // drops to 0), with the full cooldown.
  for (int z = 0; z < 20; ++z) scene.spawn_building("Wall", {10, z}, "Steel");
  scene.tick_world(3);
  CHECK(instance_of(shooter, verb).state == VerbState::Idle);
  CHECK_EQ(instance_of(shooter, verb).burst_shots_left, 0);
  CHECK(shots_left > 0);
  CHECK_EQ(shooter.combat.stance.kind, StanceKind::Cooldown);
  // The failed cast fired nothing.
  CHECK_EQ(scene.listener.beam_shots.size(), beams);

  // minRange 5.9: a target 4 cells away cannot be hit (Verb.OutOfRange).
  Scene close({30, 20});
  Pawn& near_shooter = close.spawn_human(close.colony, {5, 10});
  Pawn& near_target = close.spawn_human(close.pirates, {9, 10});
  close.equip(near_shooter, "Gun_Incinerator");
  const VerbRef near_verb = *combat::try_get_attack_verb(close.world, near_shooter, &near_target);
  CHECK(!combat::can_hit_target(close.world, near_shooter, near_verb, &near_target));
}

TEST_CASE("IncineratorSpray: each motion ages a tick; the spray goes once every motion has completed") {
  Scene scene;
  Thing& spray = scene.make("IncineratorSpray");
  spray.incinerator_spray.emplace();
  spawn(scene.world, spray, {4, 4});
  // IncineratorProjectileMotion.Alpha is ticks / lifespanTicks clamped to 1;
  // numComplete counts the motions that reach 1.
  spray.incinerator_spray->motions = {{0, 3}, {0, 5}};
  for (int i = 0; i < 3; ++i) combat::incinerator_spray_tick(scene.world, spray);
  CHECK_EQ(spray.incinerator_spray->num_complete, 1);
  CHECK(!spray.destroyed);
  combat::incinerator_spray_tick(scene.world, spray);
  CHECK(!spray.destroyed);
  combat::incinerator_spray_tick(scene.world, spray);
  CHECK_EQ(spray.incinerator_spray->num_complete, 2);
  CHECK(spray.destroyed);
}
