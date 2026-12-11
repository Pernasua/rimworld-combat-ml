// Pawn_JobTracker: starting, ending, expiring, queueing and interrupting jobs.

#include "ai_fixture.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

// The first tick at or after `from` on which Thing.IsHashIntervalTick(interval,
// delta 1) holds for the thing: (TicksGame + HashOffset(id)) % interval == 0.
int next_hash_interval_tick(int from, ThingId id, int interval) {
  int tick = from;
  while (!gen::is_hash_interval_tick(tick, id, interval, 1)) ++tick;
  return tick;
}

DamageInfo bullet(Scene& scene, Thing* instigator = nullptr) {
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>("Bullet");
  dinfo.amount = 1.0f;
  dinfo.instigator = instigator;
  return dinfo;
}

StartJobParams interrupt_forced() {
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  return params;
}

}  // namespace

TEST_CASE("a Wait job with expiryInterval 20 ends on its expiry tick and the next job starts that tick") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.world.set_tick(100);
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Wait"), 20));
  CHECK_EQ(pawn.ai.cur_job->start_tick, 100);
  // Pawn_JobTracker.JobTrackerTickInterval: the job expires on the first tick
  // T with startTick + 20 <= T and IsHashIntervalTick(20, delta 1).
  const int expiry = next_hash_interval_tick(120, pawn.id, 20);
  const int load_id = pawn.ai.cur_job->load_id;
  while (scene.world.tick() < expiry - 1) scene.tick();
  CHECK_EQ(pawn.ai.cur_job->load_id, load_id);
  scene.tick();
  // EndCurrentJob(Succeeded) for a Wait of a pawn that is not moving starts
  // Wait_MaintainPosture for 1 tick (Pawn_JobTracker.cs 459 to 467).
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait_MaintainPosture"));
  CHECK_EQ(pawn.ai.cur_job->start_tick, expiry);
  CHECK_EQ(pawn.ai.cur_job->expiry_interval, 1);
}

TEST_CASE("the eleventh job in one tick starts the error recover wait") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  for (int i = 0; i < 10; ++i) {
    StartJobParams params;
    params.last_job_end_condition = JobCondition::InterruptForced;
    start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Wait"), 1000), params);
  }
  CHECK_EQ(pawn.ai.jobs_given_this_tick, 10);
  CHECK_EQ(pawn.ai.cur_job->expiry_interval, 1000);
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Wait"), 1000), params);
  // StartJob: jobsGivenThisTick > 10 runs JobUtility.TryStartErrorRecoverJob,
  // which ends the job Errored without a new one, then starts Wait for 150.
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait"));
  CHECK_EQ(pawn.ai.cur_job->expiry_interval, 150);
  CHECK_EQ(pawn.ai.jobs_given_this_tick, 1);
}

TEST_CASE("an ordered job interrupts Wait_Combat and queues behind a job that is not idle") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  scene.tick();
  // JobGiver_Orders gives a drafted pawn Wait_Combat on its cell.
  REQUIRE(Scene::job_name(pawn) == std::string("Wait_Combat"));
  CHECK(pawn.ai.mind.last_job_tag == JobTag::DraftedOrder);

  CHECK(try_take_ordered_job(scene.world, scene.ctx, pawn,
                             make_job(scene.ctx, scene.job("Goto"), LocalTarget(Cell(12, 5)))));
  // The order goes to the front of the queue, the current job ends
  // InterruptForced and ThinkNode_QueuedJob starts it in the same call.
  REQUIRE(Scene::job_name(pawn) == std::string("Goto"));
  CHECK(pawn.ai.cur_job->player_forced);
  CHECK(pawn.ai.job_queue.empty());
  CHECK(pawn.ai.mind.last_job_tag == JobTag::Misc);
  const int goto_id = pawn.ai.cur_job->load_id;

  // Goto is not an idle job, so a queued order waits behind it.
  CHECK(try_take_ordered_job(scene.world, scene.ctx, pawn,
                             make_job(scene.ctx, scene.job("Goto"), LocalTarget(Cell(14, 5))), JobTag::Misc, true));
  CHECK_EQ(pawn.ai.cur_job->load_id, goto_id);
  REQUIRE(pawn.ai.job_queue.size() == 1U);
  CHECK_EQ(pawn.ai.job_queue.front().job.target_a.cell, Cell(14, 5));
  CHECK(pawn.ai.job_queue.front().job.player_forced);

  // The same order again is accepted at once and changes nothing.
  Job same = make_job(scene.ctx, scene.job("Goto"), LocalTarget(Cell(12, 5)));
  CHECK(try_take_ordered_job(scene.world, scene.ctx, pawn, same));
  CHECK_EQ(pawn.ai.cur_job->load_id, goto_id);
}

TEST_CASE("damage checks for a job override at most once every 180 ticks") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.world.set_tick(100);
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Wait"), 5000));
  const int first = pawn.ai.cur_job->load_id;
  jobs_notify_damage_taken(scene.world, scene.ctx, pawn, bullet(scene));
  // Wait's checkOverrideOnDamage is Always: the tree's JobGiver_Idle gives a
  // Wait from another node, so it replaces the job (InterruptOptional).
  CHECK_EQ(pawn.ai.last_damage_check_tick, 100);
  REQUIRE(pawn.ai.cur_job->load_id != first);
  const int second = pawn.ai.cur_job->load_id;
  CHECK_EQ(pawn.ai.cur_job->expiry_interval, 1000);

  scene.world.set_tick(279);
  jobs_notify_damage_taken(scene.world, scene.ctx, pawn, bullet(scene));
  CHECK_EQ(pawn.ai.last_damage_check_tick, 100);
  CHECK_EQ(pawn.ai.cur_job->load_id, second);

  scene.world.set_tick(280);
  jobs_notify_damage_taken(scene.world, scene.ctx, pawn, bullet(scene));
  // The check runs; the same node's Wait is a continuation, so it stays.
  CHECK_EQ(pawn.ai.last_damage_check_tick, 280);
  CHECK_EQ(pawn.ai.cur_job->load_id, second);
}

TEST_CASE("a player-forced job is not overridden by damage") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Job ordered = make_job(scene.ctx, scene.job("Wait"), 5000);
  ordered.player_forced = true;
  start_job(scene.world, scene.ctx, pawn, ordered);
  const int id = pawn.ai.cur_job->load_id;
  jobs_notify_damage_taken(scene.world, scene.ctx, pawn, bullet(scene));
  CHECK_EQ(pawn.ai.cur_job->load_id, id);
  CHECK_EQ(pawn.ai.last_damage_check_tick, -99999);
}

TEST_CASE("ending a job InterruptForced cancels an aim but not a cooldown, and the next job starts that tick") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.equip(shooter, "Gun_BoltActionRifle");
  Pawn& target = scene.spawn_human(scene.pirates, Cell(15, 5));
  static_cast<void>(target);
  start_job(scene.world, scene.ctx, shooter, make_job(scene.ctx, scene.job("AttackStatic"), LocalTarget(&target)));
  scene.tick();
  REQUIRE(shooter.combat.stance.kind == StanceKind::Warmup);
  end_current_job(scene.world, scene.ctx, shooter, JobCondition::InterruptForced);
  // CleanupCurrentJob cancels the busy stance softly: the aim ends.
  CHECK(shooter.combat.stance.kind == StanceKind::Mobile);
  CHECK_EQ(Scene::job_name(shooter), std::string("Wait"));
  CHECK_EQ(shooter.ai.cur_job->start_tick, scene.world.tick());

  start_job(scene.world, scene.ctx, shooter, make_job(scene.ctx, scene.job("AttackStatic"), LocalTarget(&target)),
            interrupt_forced());
  for (int i = 0; i < 400 && shooter.combat.stance.kind != StanceKind::Cooldown; ++i) scene.tick();
  REQUIRE(shooter.combat.stance.kind == StanceKind::Cooldown);
  const int cooldown_left = shooter.combat.stance.ticks_left;
  end_current_job(scene.world, scene.ctx, shooter, JobCondition::InterruptForced);
  // A soft cancel leaves a cooldown running.
  CHECK(shooter.combat.stance.kind == StanceKind::Cooldown);
  CHECK_EQ(shooter.combat.stance.ticks_left, cooldown_left);
  CHECK_EQ(Scene::job_name(shooter), std::string("Wait"));
  CHECK_EQ(shooter.ai.cur_job->start_tick, scene.world.tick());
}

TEST_CASE("a Goto to a walled-off cell ends ErroredPather and the tracker waits 250 ticks") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  const Cell enclosed(15, 10);
  for (const Cell offset : gen_adj::kAdjacentCells) scene.spawn_building("Wall", enclosed + offset, "Steel");
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Goto"), LocalTarget(enclosed)));
  // Pawn_PathFollower.StartPath finds no route and calls PatherFailed, whose
  // JobDriver.Notify_PatherFailed ends the job ErroredPather; EndCurrentJob
  // then starts Wait for 250 ticks (Pawn_JobTracker.cs 450 to 452).
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait"));
  CHECK_EQ(pawn.ai.cur_job->expiry_interval, 250);
  REQUIRE(!scene.listener.events.empty());
  CHECK_EQ(scene.listener.events.front(), "failed " + std::to_string(pawn.id));
}

TEST_CASE("an unregistered driver class throws from start_job before the current job changes") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Wait"), 5000));
  const int id = pawn.ai.cur_job->load_id;
  // TakeInventory's driver is registered under Combat Extended's ruleset only.
  CHECK_THROWS_AS(start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("TakeInventory"))),
                  std::invalid_argument);
  CHECK_EQ(pawn.ai.cur_job->load_id, id);
}

TEST_CASE("suspending a job queues it first and the next think tree pass resumes it") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Goto"), LocalTarget(Cell(20, 5))));
  const int goto_id = pawn.ai.cur_job->load_id;
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  params.resume_cur_job_afterwards = true;
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Wait"), 3), params);
  // Goto is suspendable: Pawn_JobTracker.SuspendCurrentJob queues it first.
  REQUIRE(pawn.ai.job_queue.size() == 1U);
  CHECK_EQ(pawn.ai.job_queue.front().job.load_id, goto_id);
  scene.tick(10);
  REQUIRE(pawn.ai.cur_job.has_value());
  CHECK_EQ(pawn.ai.cur_job->load_id, goto_id);
}

namespace {

// The job and stance of every pawn on every tick of a short drafted
// firefight: two riflemen against two armed pirates.
std::vector<std::string> fight_log(std::uint64_t seed) {
  Scene scene({30, 20}, seed);
  std::vector<Pawn*> pawns;
  for (int i = 0; i < 2; ++i) {
    Pawn& colonist = scene.spawn_human(scene.colony, Cell(4, 6 + 4 * i));
    scene.equip(colonist, "Gun_AssaultRifle");
    set_drafted(scene.world, scene.ctx, colonist, true);
    pawns.push_back(&colonist);
    Pawn& pirate = scene.spawn_human(scene.pirates, Cell(20, 6 + 4 * i));
    scene.equip(pirate, "Gun_Revolver");
    pawns.push_back(&pirate);
  }
  std::vector<std::string> log;
  for (int t = 0; t < 400; ++t) {
    scene.tick();
    for (const Pawn* pawn : pawns) {
      log.push_back(std::to_string(scene.world.tick()) + " " + std::to_string(pawn->id) + " " + Scene::job_name(*pawn) +
                    " " + std::to_string(pawn->ai.cur_job ? pawn->ai.cur_job->load_id : -1) + " " +
                    std::to_string(static_cast<int>(pawn->combat.stance.kind)) + " " +
                    std::to_string(static_cast<int>(pawn->health.state)));
    }
  }
  return log;
}

}  // namespace

TEST_CASE("two runs of the same seeded fight give the same jobs tick for tick") {
  const std::vector<std::string> first = fight_log(11);
  const std::vector<std::string> second = fight_log(11);
  REQUIRE(first.size() == second.size());
  for (std::size_t i = 0; i < first.size(); ++i) CHECK_EQ(first[i], second[i]);
}
