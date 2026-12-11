// Walking through the Simulation: the step cost of Pawn.TicksPerMove and
// Pawn_PathFollower.CostToMoveIntoCell paid one per tick from the tick the
// path is claimed.

#include "game_fixture.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using game_test::Fight;

TEST_CASE("a pawn of MoveSpeed 4.6 crosses ten soil cells in the ticks the step costs predict") {
  Fight fight({20, 7});
  Pawn& pawn = fight.spawn_human(fight.colony, Cell(2, 3));
  fight.sim.start();
  fight.sim.tick();
  const stats::StatDefOf defs(*fight.pack);
  // The human's base MoveSpeed, with no gear, injury or age factor.
  REQUIRE(fight.world.stats->stat_value(pawn, defs.move_speed, true) == 4.6f);

  // Pawn.TicksPerMove(cardinal): 1 / (4.6 / 60) under no roof with the
  // weather's multiplier 1. CostToMoveIntoCell adds the entered cell's
  // perceived cost, Soil's pathCost 2 (Terrain_Natural.xml), and a Jog
  // (the Goto's urgency) leaves it: 15.043478 a cell.
  const float step = 1.0f / (4.6f / 60.0f) + 2.0f;
  // Pawn_PathFollower.PatherTick pays CostToPayThisTick, 1 without stagger,
  // each tick from the tick the path is claimed and enters the cell once
  // nothing is left; SetupMoveIntoNextCell starts the next step at
  // max(step + min(left, 0), 1), so the overpaid part carries over.
  int paying_ticks = 0;
  float left = step;
  for (int cell = 0; cell < 10; ++cell) {
    while (left > 0.0f) {
      left -= 1.0f;
      ++paying_ticks;
    }
    left = std::max(step + std::min(left, 0.0f), 1.0f);
  }
  // 10 x 15.043478 = 150.43: the tenth cell is entered on the 151st tick paid.
  REQUIRE(paying_ticks == 151);

  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  const int ordered = fight.world.tick();
  REQUIRE(order_goto(fight.world, fight.sim.ai(), pawn, Cell(12, 3)));
  REQUIRE(Fight::job_name(pawn) == "Goto");
  // The path is claimed at ordered + 2 (docs/ARCHITECTURE.md, Path requests)
  // and paid from that tick on, so the pawn arrives at ordered + 2 + 151 - 1.
  const int arrival = ordered + 2 + paying_ticks - 1;
  while (fight.world.tick() < arrival - 1) {
    fight.sim.tick();
    REQUIRE(pawn.position != Cell(12, 3));
  }
  fight.sim.tick();
  CHECK_EQ(fight.world.tick(), arrival);
  CHECK(pawn.position == Cell(12, 3));
  // PatherArrived ends the Goto on the same tick.
  CHECK(Fight::job_name(pawn) != "Goto");
}
