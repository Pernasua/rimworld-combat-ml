// Enemy combat timing in the observation (SIM-BUILD-PLAYBOOK Override 3.1):
// the stance kind, remaining warmup and cooldown ticks, burst shots left,
// stun and stagger follow combat's state tick for tick while an enemy aims,
// fires a burst and cools down.

#include <cmath>
#include <optional>
#include <vector>

#include "env_fixture.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// The ticks encoding: log1p(t / 60) and an active flag.
float ticks_value(int t) { return static_cast<float>(std::log1p(static_cast<double>(static_cast<float>(t) * (1.0f / 60.0f)))); }

struct Timing {
  int stance = 0;
  int warmup = 0;
  int cooldown = 0;
  int burst = 0;
};

void check_timing(const Scene& scene, const Timing& expected) {
  for (int k = 0; k < 3; ++k) CHECK_EQ(scene.feature("enemy", 0, "stance", k), k == expected.stance ? 1.0f : 0.0f);
  CHECK_NEAR(scene.feature("enemy", 0, "warmup_ticks_left", 0), ticks_value(expected.warmup), 1e-6f);
  CHECK_EQ(scene.feature("enemy", 0, "warmup_ticks_left", 1), expected.warmup > 0 ? 1.0f : 0.0f);
  CHECK_NEAR(scene.feature("enemy", 0, "cooldown_ticks_left", 0), ticks_value(expected.cooldown), 1e-6f);
  CHECK_EQ(scene.feature("enemy", 0, "cooldown_ticks_left", 1), expected.cooldown > 0 ? 1.0f : 0.0f);
  CHECK_NEAR(scene.feature("enemy", 0, "burst_shots_left"), 0.1f * static_cast<float>(expected.burst), 1e-6f);
}

}  // namespace

TEST_CASE("enemy timing: warmup, burst and cooldown update tick for tick") {
  Scene scene({30, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  Pawn& enemy = scene.spawn_human(scene.pirates, {25, 10});
  scene.equip(enemy, "Gun_AssaultRifle");
  scene.world.set_tick(100);
  const EpisodeView episode = skirmish({&me}, {&enemy});

  scene.observe(episode, me);
  check_timing(scene, {0, 0, 0, 0});
  CHECK_EQ(scene.feature("enemy", 0, "aiming_at_me"), 0.0f);

  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, enemy, &me);
  REQUIRE(verb.has_value());
  REQUIRE(combat::start_attack(scene.world, enemy, *verb, &me));
  // combat's trace (test_attack.cpp): Gun_AssaultRifle warms up for 60 ticks
  // from tick 101, fires at 160, 169 and 179 with Stance_Cooldown(11) between
  // shots, and cools down for 102 after the last shot, Mobile again at 281.
  scene.observe(episode, me);
  check_timing(scene, {1, 60, 0, 0});
  CHECK_EQ(scene.feature("enemy", 0, "aiming_at_me"), 1.0f);

  std::vector<Timing> seen;
  while (scene.world.tick() < 282) {
    scene.tick({&me, &enemy});
    scene.observe(episode, me);
    const int tick = scene.world.tick();
    Timing expected;
    if (tick < 160) {
      expected = {1, 160 - tick, 0, 0};
    } else if (tick < 169) {
      // The first shot left two of three; Stance_Cooldown(11) from tick 160.
      expected = {2, 0, 11 - (tick - 160), 2};
    } else if (tick < 179) {
      expected = {2, 0, 11 - (tick - 169), 1};
    } else if (tick < 281) {
      expected = {2, 0, 102 - (tick - 179), 0};
    } else {
      expected = {0, 0, 0, 0};
    }
    check_timing(scene, expected);
    // The row reads combat's state, not a copy of it.
    CHECK_EQ(enemy.combat.stance.kind, static_cast<StanceKind>(expected.stance));
    seen.push_back(expected);
  }
  CHECK_EQ(seen.size(), 182u);
  CHECK_EQ(scene.feature("enemy", 0, "aiming_at_me"), 0.0f);
}

TEST_CASE("enemy timing: stun and stagger ticks and the stagger move speed factor") {
  Scene scene({30, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  Pawn& enemy = scene.spawn_human(scene.pirates, {12, 10});
  const EpisodeView episode = skirmish({&me}, {&enemy});

  combat::stun_for(enemy, 30);
  // StaggerHandler.StaggerFor: a pawn not staggered before takes the given
  // factor (combat's test_melee.cpp covers the first-stagger rule).
  REQUIRE(combat::stagger_for(scene.world, enemy, 95, 0.17f));
  scene.observe(episode, me);
  CHECK_NEAR(scene.feature("enemy", 0, "stun_ticks_left", 0), ticks_value(30), 1e-6f);
  CHECK_EQ(scene.feature("enemy", 0, "stun_ticks_left", 1), 1.0f);
  CHECK_NEAR(scene.feature("enemy", 0, "stagger_ticks_left", 0), ticks_value(enemy.combat.stagger_ticks_left), 1e-6f);
  CHECK_EQ(scene.feature("enemy", 0, "stagger_ticks_left", 1), 1.0f);
  CHECK_EQ(scene.feature("enemy", 0, "stagger_move_speed_factor"), enemy.combat.stagger_move_speed_factor);
  CHECK_EQ(enemy.combat.stagger_ticks_left, 95);

  for (int i = 0; i < 10; ++i) scene.tick({&me, &enemy});
  scene.observe(episode, me);
  CHECK_EQ(enemy.combat.stunner.stun_ticks_left, 20);
  CHECK_NEAR(scene.feature("enemy", 0, "stun_ticks_left", 0), ticks_value(20), 1e-6f);
  CHECK_NEAR(scene.feature("enemy", 0, "stagger_ticks_left", 0), ticks_value(85), 1e-6f);

  while (enemy.combat.stagger_ticks_left > 0) scene.tick({&me, &enemy});
  scene.observe(episode, me);
  CHECK_EQ(scene.feature("enemy", 0, "stun_ticks_left", 1), 0.0f);
  CHECK_EQ(scene.feature("enemy", 0, "stagger_ticks_left", 1), 0.0f);
  CHECK_EQ(scene.feature("enemy", 0, "stagger_move_speed_factor"), 0.0f);
}

TEST_CASE("enemy timing: the deciding pawn's own stance is in the self row") {
  Scene scene({30, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& enemy = scene.spawn_human(scene.pirates, {25, 10});
  scene.world.set_tick(100);
  const EpisodeView episode = skirmish({&me}, {&enemy});
  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, me, &enemy);
  REQUIRE(verb.has_value());
  REQUIRE(combat::start_attack(scene.world, me, *verb, &enemy));
  for (int i = 0; i < 20; ++i) scene.tick({&me, &enemy});
  scene.observe(episode, me);
  CHECK_EQ(scene.feature("self", 0, "stance", 1), 1.0f);
  CHECK_NEAR(scene.feature("self", 0, "warmup_ticks_left", 0), ticks_value(40), 1e-6f);
  // An aim does not mask attacks: the attack job waits for the stance.
  CHECK_EQ(scene.builder.mask().attack[attack_option(0, kVerbSlotPrimary)], 1);
}
