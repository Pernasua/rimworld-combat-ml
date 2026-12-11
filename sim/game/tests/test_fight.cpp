// Vanilla against vanilla through the Simulation: raiders on
// LordJob_AssaultColony against defenders on LordJob_DefendPoint, each pawn
// on the game's Humanlike trees, fight to an end; the same seed replays the
// fight's state hash tick for tick and another seed plays a different fight.

#include <cstdint>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

struct FightRecord {
  std::vector<std::uint64_t> hashes;
  bool decided = false;
  int raiders_hurt = 0;
  int defenders_hurt = 0;
};

FightRecord run_fight(std::uint64_t seed) {
  Fight fight({40, 21}, seed);
  fight.raider(Cell(3, 6), "Gun_AssaultRifle");
  fight.raider(Cell(3, 10), "Gun_AssaultRifle");
  fight.raider(Cell(4, 14), "MeleeWeapon_Knife", "Steel");
  fight.defender(Cell(36, 8), "Gun_AssaultRifle");
  fight.defender(Cell(36, 12), "Gun_AssaultRifle");
  fight.defender(Cell(34, 10), "MeleeWeapon_Knife", "Steel");
  fight.sim.start();
  fight.make_lords(Cell(35, 10));
  FightRecord record;
  record.hashes.push_back(fight.sim.state_hash());
  for (int i = 0; i < 8000 && !fight.decided(); ++i) {
    fight.sim.tick();
    record.hashes.push_back(fight.sim.state_hash());
  }
  record.decided = fight.decided();
  for (const Pawn* pawn : fight.raiders) record.raiders_hurt += pawn->health.hediffs.empty() ? 0 : 1;
  for (const Pawn* pawn : fight.defenders) record.defenders_hurt += pawn->health.hediffs.empty() ? 0 : 1;
  return record;
}

}  // namespace

TEST_CASE("a three against three vanilla fight replays bit for bit and differs with another seed") {
  const FightRecord first = run_fight(21);
  const FightRecord second = run_fight(21);
  // Both sides shot or struck each other, and one side ended down, dead or
  // gone (a fleeing raid leaves the map).
  CHECK(first.decided);
  CHECK(first.raiders_hurt + first.defenders_hurt > 1);
  CHECK_EQ(first.hashes.size(), second.hashes.size());
  CHECK(first.hashes == second.hashes);
  const FightRecord other = run_fight(22);
  CHECK(other.decided);
  CHECK(other.hashes != first.hashes);
}
