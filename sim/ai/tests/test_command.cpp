// apply_command (DESIGN.md Override 2): Continue keeps everything; Idle
// clears the destination and target, ends only an aim, and waits without
// attacking; Move and Attack go through the player order path.

#include <algorithm>
#include <cmath>
#include <string>

#include "ai_fixture.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/path_follower.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

Command idle() { return Command{CommandKind::Idle, LocalTarget::invalid(), VerbRef{}, false}; }
Command keep() { return Command{}; }
Command move_to(Cell cell) { return Command{CommandKind::Move, LocalTarget(cell), VerbRef{}, false}; }
Command attack(Thing& target, VerbRef verb) { return Command{CommandKind::Attack, LocalTarget(&target), verb, false}; }

VerbRef rifle_verb(const Thing& rifle) { return VerbRef{rifle.id, VerbSource::Equipment, 0}; }

// The verb's runtime state, after combat syncs the pawn's verb list.
VerbInstance instance(Scene& scene, Pawn& pawn, VerbRef verb) {
  static_cast<void>(combat::available_verbs(scene.world, pawn));
  const auto found = std::ranges::find_if(pawn.combat.verbs, [&](const VerbInstance& v) { return v.ref == verb; });
  if (found == pawn.combat.verbs.end()) throw std::logic_error("the pawn has no such verb");
  return *found;
}

int projectiles(const Scene& scene) {
  int count = 0;
  for (const auto& thing : scene.world.things()) {
    if (thing->kind == ThingKind::Projectile && thing->spawned) ++count;
  }
  return count;
}

}  // namespace

TEST_CASE("Run and Gun: Move fires at a visible threat without abandoning the destination") {
  Scene scene;
  scene.world.run_and_gun = true;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Thing& rifle = scene.equip(pawn, "Gun_BoltActionRifle");
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(16, 15));
  set_drafted(scene.world, scene.ctx, pawn, true);
  const Cell goal(25, 5);
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, move_to(goal)));
  for (int i = 0; i < 10 && !pawn.combat.stance.busy(); ++i) scene.tick();
  REQUIRE(pawn.combat.stance.kind == StanceKind::Warmup);
  CHECK(pawn.combat.stance.focus.thing == &pirate);
  const Cell start = pawn.position;
  const int warmup = pawn.combat.stance.ticks_left;
  for (int i = 0; i <= warmup && projectiles(scene) == 0; ++i) scene.tick();
  CHECK(pawn.position.x > start.x);
  CHECK(instance(scene, pawn, rifle_verb(rifle)).last_shot_tick > 0);
  CHECK(projectiles(scene) > 0);
  CHECK(pawn.pather.moving);
  CHECK_EQ(Scene::job_name(pawn), std::string("Goto"));
  set_fire_at_will(scene.world, pawn, false);
  for (int i = 0; i < 500 && pawn.position != goal; ++i) scene.tick();
  CHECK_EQ(pawn.position, goal);
}

TEST_CASE("Run and Gun: another move keeps the current shot, while Idle cancels it") {
  Scene scene;
  scene.world.run_and_gun = true;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.equip(pawn, "Gun_BoltActionRifle");
  scene.spawn_human(scene.pirates, Cell(15, 14));
  set_drafted(scene.world, scene.ctx, pawn, true);
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, move_to(Cell(25, 5))));
  scene.tick(15);
  REQUIRE(pawn.combat.stance.kind == StanceKind::Warmup);
  const int left = pawn.combat.stance.ticks_left;
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, move_to(Cell(22, 7))));
  CHECK_EQ(pawn.combat.stance.ticks_left, left);
  scene.tick();
  CHECK_EQ(pawn.combat.stance.ticks_left, left - 1);
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, idle()));
  CHECK(!pawn.combat.stance.busy());
  CHECK(!pawn.pather.moving);
}

TEST_CASE("Run and Gun: vanilla movement, undrafted colonists and hold fire do not auto attack") {
  const auto check_move = [](bool enabled, bool drafted, bool fire_at_will) {
    Scene scene;
    scene.world.run_and_gun = enabled;
    Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
    Thing& rifle = scene.equip(pawn, "Gun_BoltActionRifle");
    scene.spawn_human(scene.pirates, Cell(17, 15));
    set_drafted(scene.world, scene.ctx, pawn, drafted);
    set_fire_at_will(scene.world, pawn, fire_at_will);
    REQUIRE(apply_command(scene.world, scene.ctx, pawn, move_to(Cell(25, 5))));
    scene.tick(140);
    CHECK(!pawn.combat.stance.busy());
    CHECK(pawn.pather.moving);
    CHECK(instance(scene, pawn, rifle_verb(rifle)).last_shot_tick < 0);
  };
  check_move(false, true, true);
  check_move(true, false, true);
  check_move(true, true, false);
}

TEST_CASE("Run and Gun: moving penalties follow the equipped weapon and a stun still stops movement") {
  for (const std::string_view name : {"Gun_Autopistol", "Gun_LMG"}) {
    Scene scene;
    scene.world.run_and_gun = true;
    Pawn& pawn = scene.spawn_human(scene.pirates, Cell(5, 5));
    Thing& gun = scene.equip(pawn, name);
    Pawn& enemy = scene.spawn_human(scene.colony, Cell(16, 13));
    const auto verb = combat::verb_info(scene.world, pawn, rifle_verb(gun), LocalTarget(&enemy));
    REQUIRE(verb);
    const auto accuracy = [&] { return weapon_accuracy(scene.world, *verb->properties, &gun, 12.0f); };
    const float standing = accuracy();
    const float ticks = ticks_per_move(scene.world, pawn, false);
    REQUIRE(apply_command(scene.world, scene.ctx, pawn, move_to(Cell(25, 5))));
    scene.tick(10);
    REQUIRE(pawn.combat.stance.kind == StanceKind::Warmup);
    REQUIRE(pawn.pather.moving);
    // RunAndGun.Settings: 10% for a light gun and 40% at or above 3.4 kg.
    const float factor = name == "Gun_Autopistol" ? 1.1f : 1.4f;
    CHECK_EQ(ticks_per_move(scene.world, pawn, false), std::floor(ticks * factor));
    CHECK_NEAR(accuracy(), 0.9f * standing, 1e-6f);
    const Cell before = pawn.position;
    pawn.combat.stunner.stun_ticks_left = 60;
    scene.tick(40);
    CHECK_EQ(pawn.position, before);
  }
}

TEST_CASE("Idle during movement stops the pawn on its cell") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, move_to(Cell(25, 5))));
  CHECK(pawn.ai.intent.kind == IntentKind::Move);
  CHECK_EQ(Scene::job_name(pawn), std::string("Goto"));
  scene.tick(40);
  REQUIRE(pawn.pather.moving);
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, idle()));
  // An undrafted pawn holds a Wait (an eternal Wait_Combat needs a draft).
  CHECK(pawn.ai.intent.kind == IntentKind::Idle);
  CHECK(!pawn.ai.intent.target.is_valid());
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait"));
  CHECK(!pawn.pather.moving);
  const Cell held = pawn.position;
  scene.tick(60);
  CHECK_EQ(pawn.position, held);
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait"));
}

TEST_CASE("Idle during warmup ends the aim and never starts another") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Thing& rifle = scene.equip(pawn, "Gun_BoltActionRifle");
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(15, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, attack(pirate, rifle_verb(rifle))));
  scene.tick();
  REQUIRE(pawn.combat.stance.kind == StanceKind::Warmup);
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, idle()));
  // TryTakeOrderedJob's CancelBusyStanceSoft ends the warmup.
  CHECK(pawn.combat.stance.kind == StanceKind::Mobile);
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait_Combat"));
  scene.tick(200);
  CHECK(pawn.combat.stance.kind == StanceKind::Mobile);
  CHECK_EQ(instance(scene, pawn, rifle_verb(rifle)).last_shot_tick, -999999);
}

TEST_CASE("Idle during a burst lets the burst finish and keeps the cooldown and the bullets") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Thing& rifle = scene.equip(pawn, "Gun_AssaultRifle");
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(15, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, attack(pirate, rifle_verb(rifle))));
  for (int i = 0; i < 300 && instance(scene, pawn, rifle_verb(rifle)).last_shot_tick < 0; ++i) scene.tick();
  const VerbInstance verb = instance(scene, pawn, rifle_verb(rifle));
  REQUIRE(verb.state == VerbState::Bursting);
  REQUIRE(pawn.combat.stance.kind == StanceKind::Cooldown);
  const int first_shot = verb.last_shot_tick;
  const int in_flight = projectiles(scene);
  REQUIRE(in_flight > 0);
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, idle()));
  // A cooldown between burst shots is not a warmup: it stays, and the
  // projectiles in flight are untouched.
  CHECK(pawn.combat.stance.kind == StanceKind::Cooldown);
  CHECK_EQ(projectiles(scene), in_flight);
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait_Combat"));
  for (int i = 0; i < 100 && instance(scene, pawn, rifle_verb(rifle)).state == VerbState::Bursting; ++i) scene.tick();
  // The verb finishes its burst (Verb.VerbTick) and the final cooldown runs.
  CHECK(instance(scene, pawn, rifle_verb(rifle)).last_shot_tick > first_shot);
  CHECK(pawn.combat.stance.kind == StanceKind::Cooldown);
  const int last_shot = instance(scene, pawn, rifle_verb(rifle)).last_shot_tick;
  scene.tick(300);
  // No new aim afterwards.
  CHECK_EQ(instance(scene, pawn, rifle_verb(rifle)).last_shot_tick, last_shot);
  CHECK(pawn.combat.stance.kind == StanceKind::Mobile);
}

TEST_CASE("Idle during the cooldown leaves the cooldown counting down") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Thing& rifle = scene.equip(pawn, "Gun_BoltActionRifle");
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(15, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, attack(pirate, rifle_verb(rifle))));
  for (int i = 0; i < 300 && pawn.combat.stance.kind != StanceKind::Cooldown; ++i) scene.tick();
  REQUIRE(pawn.combat.stance.kind == StanceKind::Cooldown);
  scene.tick(5);
  const int left = pawn.combat.stance.ticks_left;
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, idle()));
  CHECK(pawn.combat.stance.kind == StanceKind::Cooldown);
  CHECK_EQ(pawn.combat.stance.ticks_left, left);
  scene.tick();
  CHECK_EQ(pawn.combat.stance.ticks_left, left - 1);
}

TEST_CASE("Idle again and Continue change nothing, and Move or Attack resume") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Thing& rifle = scene.equip(pawn, "Gun_BoltActionRifle");
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(15, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  scene.tick();
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, idle()));
  REQUIRE(Scene::job_name(pawn) == std::string("Wait_Combat"));
  const int idle_job = pawn.ai.cur_job->load_id;
  CHECK(apply_command(scene.world, scene.ctx, pawn, idle()));
  CHECK_EQ(pawn.ai.cur_job->load_id, idle_job);
  scene.tick(10);
  CHECK(apply_command(scene.world, scene.ctx, pawn, keep()));
  CHECK_EQ(pawn.ai.cur_job->load_id, idle_job);
  CHECK(pawn.ai.intent.kind == IntentKind::Idle);
  CHECK(pawn.combat.stance.kind == StanceKind::Mobile);

  REQUIRE(apply_command(scene.world, scene.ctx, pawn, move_to(Cell(8, 9))));
  CHECK(pawn.ai.intent.kind == IntentKind::Move);
  CHECK_EQ(Scene::job_name(pawn), std::string("Goto"));
  REQUIRE(apply_command(scene.world, scene.ctx, pawn, attack(pirate, rifle_verb(rifle))));
  CHECK(pawn.ai.intent.kind == IntentKind::Attack);
  CHECK_EQ(Scene::job_name(pawn), std::string("AttackStatic"));
  CHECK(pawn.ai.cur_job->verb_to_use == rifle_verb(rifle));
  CHECK(pawn.ai.cur_job->end_if_cant_shoot_in_melee);
  scene.tick();
  CHECK(pawn.combat.stance.kind == StanceKind::Warmup);
}

TEST_CASE("an idle pawn never attacks an adjacent enemy while a drafted waiting pawn does") {
  Scene scene;
  Pawn& idle_pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& waiting = scene.spawn_human(scene.colony, Cell(5, 12));
  Pawn& near_idle = scene.spawn_human(scene.pirates, Cell(6, 5));
  Pawn& near_waiting = scene.spawn_human(scene.pirates, Cell(6, 12));
  set_drafted(scene.world, scene.ctx, idle_pawn, true);
  REQUIRE(apply_command(scene.world, scene.ctx, idle_pawn, idle()));
  set_drafted(scene.world, scene.ctx, waiting, true);
  scene.tick(30);
  // JobDriver_Wait.CheckForAutoAttack is suppressed for the Idle intent.
  CHECK(near_idle.ai.mind.melee_threat != &idle_pawn);
  CHECK(idle_pawn.ai.mind.last_attack_target_tick == -99999);
  CHECK_EQ(Scene::job_name(idle_pawn), std::string("Wait_Combat"));
  CHECK_EQ(near_waiting.ai.mind.melee_threat, &waiting);
  CHECK(waiting.ai.mind.last_attack_target_tick > 0);
}

TEST_CASE("a downed pawn takes no command and Continue is always accepted") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  pawn.health.state = PawnHealthState::Down;
  CHECK(!apply_command(scene.world, scene.ctx, pawn, idle()));
  CHECK(apply_command(scene.world, scene.ctx, pawn, keep()));
  CHECK(pawn.ai.intent.kind == IntentKind::Native);
}
