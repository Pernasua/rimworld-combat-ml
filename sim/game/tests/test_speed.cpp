// Speed: ticks per second of rifle fights on a 60 by 60 soil map, raiders on
// LordJob_AssaultColony walking in from the west edge against defenders on
// LordJob_DefendPoint at the east edge, measured on one thread over 1000
// ticks. No assertion: the numbers are for the reports (the playbook's
// target is 60,000 ticks a second for a scripted 5 against 5).

#include <chrono>
#include <cstdio>

#include "game_fixture.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

void measure(int per_side) {
  Fight fight({60, 60}, 3);
  for (int i = 0; i < per_side; ++i) {
    const int z = 30 - per_side + 2 * i;
    fight.raider(Cell(5, z), "Gun_AssaultRifle");
    fight.defender(Cell(54, z), "Gun_AssaultRifle");
  }
  fight.sim.start();
  fight.make_lords(Cell(54, 30));
  constexpr int kTicks = 1000;
  const auto begin = std::chrono::steady_clock::now();
  fight.sim.run(kTicks);
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
  int standing = 0;
  for (const Pawn* pawn : fight.raiders) standing += Fight::out_of_fight(pawn) ? 0 : 1;
  for (const Pawn* pawn : fight.defenders) standing += Fight::out_of_fight(pawn) ? 0 : 1;
  std::printf("speed: %dv%d rifles on 60x60: %d ticks in %.3f s, %.0f ticks/s (%d of %d pawns standing at the end)\n",
              per_side, per_side, kTicks, seconds, kTicks / seconds, standing, 2 * per_side);
  CHECK_EQ(fight.world.tick(), kTicks);
}

}  // namespace

TEST_CASE("speed: rifle fights of 8 against 8, 5 against 5 and 1 against 1 for 1000 ticks") {
  measure(8);
  measure(5);
  measure(1);
}
