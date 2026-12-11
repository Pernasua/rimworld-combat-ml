#include "rwsim/combat/combat.hpp"
#include "rwsim/test/test.hpp"
#include "../../world/tests/world_fixture.hpp"

using namespace rwsim;

namespace {

struct StanceListener : WorldListener {
  int changes = 0;
  void stance_changed(World&, Pawn&) override { ++changes; }
};

}  // namespace

TEST_CASE("soft stance cancellation interrupts warmup without clearing verb cooldown") {
  world_test::Scene scene;
  StanceListener listener;
  scene.world.listener = &listener;
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  VerbInstance& verb = pawn.combat.verbs.emplace_back();
  verb.ref = {pawn.id, VerbSource::Native, 0};
  verb.last_shot_tick = 42;
  pawn.combat.stance.kind = StanceKind::Warmup;
  pawn.combat.stance.verb = verb.ref;
  pawn.combat.stance.focus = LocalTarget(Cell{4, 5});
  pawn.combat.stance.ticks_left = 17;

  combat::cancel_busy_stance(scene.world, pawn, combat::BusyCancelMode::Soft);

  CHECK_EQ(pawn.combat.stance.kind, StanceKind::Mobile);
  CHECK_EQ(listener.changes, 1);
  CHECK_EQ(verb.last_shot_tick, 42);
  CHECK_EQ(verb.state, VerbState::Idle);
}

TEST_CASE("soft cancellation preserves a burst cooldown and hard cancellation preserves the burst") {
  world_test::Scene scene;
  StanceListener listener;
  scene.world.listener = &listener;
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  VerbInstance& verb = pawn.combat.verbs.emplace_back();
  verb.ref = {pawn.id, VerbSource::Native, 0};
  verb.state = VerbState::Bursting;
  verb.burst_shots_left = 2;
  verb.last_shot_tick = 50;
  pawn.combat.stance.kind = StanceKind::Cooldown;
  pawn.combat.stance.verb = verb.ref;
  pawn.combat.stance.ticks_left = 16;

  combat::cancel_busy_stance(scene.world, pawn, combat::BusyCancelMode::Soft);
  CHECK_EQ(pawn.combat.stance.kind, StanceKind::Cooldown);
  CHECK_EQ(listener.changes, 0);

  combat::cancel_busy_stance(scene.world, pawn, combat::BusyCancelMode::Hard);
  CHECK_EQ(pawn.combat.stance.kind, StanceKind::Mobile);
  CHECK_EQ(verb.state, VerbState::Bursting);
  CHECK_EQ(verb.burst_shots_left, 2);
  CHECK_EQ(verb.last_shot_tick, 50);
  CHECK_EQ(listener.changes, 1);
}

TEST_CASE("hard cancellation removes a single-shot cooldown stance but keeps its last-shot tick") {
  world_test::Scene scene;
  StanceListener listener;
  scene.world.listener = &listener;
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  VerbInstance& verb = pawn.combat.verbs.emplace_back();
  verb.ref = {pawn.id, VerbSource::Native, 0};
  verb.last_shot_tick = 75;
  pawn.combat.stance.kind = StanceKind::Cooldown;
  pawn.combat.stance.verb = verb.ref;
  pawn.combat.stance.ticks_left = 30;

  combat::cancel_busy_stance(scene.world, pawn, combat::BusyCancelMode::Hard);

  CHECK_EQ(pawn.combat.stance.kind, StanceKind::Mobile);
  CHECK_EQ(verb.last_shot_tick, 75);
  CHECK_EQ(listener.changes, 1);
}
