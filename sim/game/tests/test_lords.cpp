// Lords through the Simulation: Map.MapPostTick runs
// LordManager.LordManagerTick once a tick, after every thing of the tick.

#include "game_fixture.hpp"
#include "rwsim/core/ranges.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using game_test::Fight;

TEST_CASE("a staging raid assaults on the tick Trigger_TicksPassed predicts, after its pawns ticked") {
  Fight fight({40, 21});
  Pawn& shooter = fight.raider(Cell(3, 8), "Gun_AssaultRifle");
  Pawn& knifer = fight.raider(Cell(3, 12), "MeleeWeapon_Knife", "Steel");
  // The colony's pawn the assault goes for, out of the staging radius.
  fight.spawn_human(fight.colony, Cell(37, 10));
  // LordJob_StageThenAttack with a staging delay of [200, 201): the tick
  // limit is Rand.RangeSeeded(200, 201, raidSeed), 200 whatever the seed.
  auto job = std::make_unique<LordJob_StageThenAttack>(*fight.pirates, Cell(5, 10), 4321, true, false, false,
                                                       IntRange{200, 201});
  REQUIRE(job->tick_limit() == 200);
  fight.sim.start();
  make_lord(fight.world, fight.sim.ai(), *fight.pirates, std::move(job), fight.raiders);
  const Lord& lord = *fight.sim.ai().lords.front();
  REQUIRE(lord.cur_lord_toil()->class_name() == "LordToil_Stage");

  // Trigger_TicksPassed counts the lord's tick signals from the toil's start
  // and fires once the count exceeds the limit: on the 201st LordTick, which
  // the game runs on tick 201.
  fight.sim.run(200);
  CHECK(lord.cur_lord_toil()->class_name() == "LordToil_Stage");
  fight.sim.tick();
  CHECK(lord.cur_lord_toil()->class_name() == "LordToil_AssaultColony");
  CHECK_EQ(lord.last_transition.tick, 201);
  CHECK_EQ(lord.last_transition.trigger, std::string("Trigger_TicksPassed"));
  // Lord.GotoToil zeroes ticksInToil and LordTick counts the tick after the
  // transitions.
  CHECK_EQ(lord.ticks_in_toil, 1);
  // LordToil_AssaultColony.UpdateAllDuties ends each pawn's job and the new
  // duty's job starts in the lord's tick. Both raiders had already run
  // Pawn_JobTracker.JobTrackerTick, which zeroes jobsGivenThisTick, so the
  // new job still counts at the end of the tick: it reaches the pawns'
  // drivers on the next tick.
  for (const Pawn* pawn : {&shooter, &knifer}) {
    REQUIRE(pawn->ai.cur_job.has_value());
    CHECK_EQ(pawn->ai.cur_job->start_tick, 201);
    CHECK(pawn->ai.jobs_given_this_tick >= 1);
    REQUIRE(pawn->ai.mind.duty.has_value());
    CHECK_EQ(pawn->ai.mind.duty->def->def_name, std::string("AssaultColony"));
  }
  fight.sim.tick();
  for (const Pawn* pawn : {&shooter, &knifer}) CHECK_EQ(pawn->ai.jobs_given_this_tick, 0);
}
