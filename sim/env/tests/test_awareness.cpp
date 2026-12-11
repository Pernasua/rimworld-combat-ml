// Full map awareness against attack legality (DESIGN.md "Perception";
// SIM-BUILD-PLAYBOOK Override 1): an enemy behind an opaque wall is observed
// with its current position and drives Move candidates, while a ranged Attack
// on it is masked by Verb.CanHitTargetFrom and a melee attack around the wall
// stays legal.

#include "env_fixture.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// A colonist with a rifle at (5, 10) and a pirate at (15, 10) behind a granite
// wall along x = 10 from z = 4 to z = 16, open at both ends.
struct WallScene : Scene {
  Pawn* me = nullptr;
  Pawn* enemy = nullptr;

  WallScene() : Scene({30, 20}) {
    for (int z = 4; z <= 16; ++z) spawn_building("Wall", {10, z}, "BlocksGranite");
    me = &spawn_human(colony, {5, 10});
    equip(*me, "Gun_AssaultRifle");
    enemy = &spawn_human(pirates, {15, 10});
    equip(*enemy, "Gun_AssaultRifle");
  }
};

}  // namespace

TEST_CASE("awareness: an enemy behind a wall is observed with its current position") {
  WallScene scene;
  const EpisodeView episode = skirmish({scene.me}, {scene.enemy});
  scene.observe(episode, *scene.me);
  const int row = enemy_row(scene.builder, *scene.enemy);
  REQUIRE(row == 0);
  CHECK(scene.row_valid("enemy", 0));
  CHECK(!scene.row_valid("enemy", 1));
  // rel_pos: dx / 40, dz / 40, log1p(distance), dx / distance, dz / distance.
  CHECK_NEAR(scene.feature("enemy", 0, "pos", 0), 10.0f / 40.0f, 1e-6f);
  CHECK_NEAR(scene.feature("enemy", 0, "pos", 1), 0.0f, 1e-6f);
  CHECK_NEAR(scene.feature("enemy", 0, "pos", 2), std::log1p(10.0f), 1e-6f);
  CHECK_NEAR(scene.feature("enemy", 0, "pos", 3), 1.0f, 1e-6f);
  // The wall blocks the shot both ways.
  CHECK_EQ(scene.feature("enemy", 0, "can_shoot_now"), 0.0f);
  CHECK_EQ(scene.feature("enemy", 0, "my_hit_chance"), 0.0f);
  CHECK_EQ(scene.feature("enemy", 0, "their_hit_chance"), 0.0f);
  CHECK_EQ(scene.feature("enemy", 0, "sees_me"), 0.0f);
}

TEST_CASE("awareness: a ranged attack through a wall is masked, melee around it is legal") {
  WallScene scene;
  const EpisodeView episode = skirmish({scene.me}, {scene.enemy});
  scene.observe(episode, *scene.me);
  const ActionMask& mask = scene.builder.mask();
  CHECK_EQ(mask.attack[attack_option(0, kVerbSlotPrimary)], 0);
  CHECK_EQ(mask.attack[attack_option(0, kVerbSlotMelee)], 1);
  CHECK_EQ(mask.kinds[static_cast<int>(ActionKind::Attack)], 1);
  CHECK_EQ(mask.kinds[static_cast<int>(ActionKind::Move)], 1);
  CHECK_EQ(scene.feature("enemy", 0, "can_melee_now"), 1.0f);
  // The enemy still shapes the move options: a cell sees it past the wall end.
  bool firing_cell = false;
  for (const Candidate& candidate : scene.builder.candidates()) firing_cell |= candidate.my_hit_chance > 0.0f;
  CHECK(firing_cell);
  // The action mask in the buffer matches the builder's.
  const ObservationSchema& schema = ObservationSchema::v2();
  CHECK_EQ(scene.buffers.action_mask[static_cast<std::size_t>(schema.attack_mask_offset + attack_option(0, 0))], 0);
  CHECK_EQ(scene.buffers.action_mask[static_cast<std::size_t>(schema.attack_mask_offset + attack_option(0, 1))], 1);
}

TEST_CASE("awareness: without the wall the same shot is legal") {
  Scene scene({30, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& enemy = scene.spawn_human(scene.pirates, {15, 10});
  scene.equip(enemy, "Gun_AssaultRifle");
  const EpisodeView episode = skirmish({&me}, {&enemy});
  scene.observe(episode, me);
  CHECK_EQ(scene.builder.mask().attack[attack_option(0, kVerbSlotPrimary)], 1);
  CHECK_EQ(scene.feature("enemy", 0, "can_shoot_now"), 1.0f);
  CHECK(scene.feature("enemy", 0, "my_hit_chance") > 0.0f);
  CHECK(scene.feature("enemy", 0, "their_hit_chance") > 0.0f);
  CHECK_EQ(scene.feature("enemy", 0, "sees_me"), 1.0f);
}
