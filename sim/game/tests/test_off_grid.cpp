// An index outside a map grid during a thing's tick: the game's arrays raise
// IndexOutOfRangeException and TickList.Tick catches it, ending that thing's
// DoTick for the tick (GridIndexOutOfRange, the Simulation's tick).
//
// The case a fight reaches: CompAbilityEffect_Burner's pre-cast action walks
// each flame stream from the caster's cell toward its reach
// (GenSight.LastPointOnLineOfSight with GenGrid.CanBeSeenOverFast) without a
// bounds check. A stream that reaches past the top edge reads the edifice
// grid at z * sizeX + x with z = sizeZ, outside the array. The action throws
// after spawning its IncineratorSpray and before it leaves the ability's
// pre-cast list, so it runs again on each later tick of the window until the
// cast clears the list. The training crash this pins: "internal: vector" on
// raid_killbox_full_suite seeds 125 and 142.

#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using game_test::Fight;

TEST_CASE("off grid: a burner whose streams run past the top edge casts after each pre-cast pass ends there") {
  // A 30 by 20 map. The colonist at (5, 15) aims the hellcat rifle's burner
  // (15 streams, reach 11 plus up to 0.4, a cone of 7.2 degrees, the
  // pre-cast action 5 ticks before the cast) at a drafted ally near the top
  // edge, (5, 18). A pawn target's CenterVector3 is its draw position, as
  // high as the caster's, so the streams run level: up through open soil to
  // z of about 26, and each walk passes (x, 20) with x from 4 to 6 before its end,
  // index 600 + x, past the 600 cells (LastPointOnLineOfSight returns the end
  // cell itself without asking the validator). Stream 0 throws in each pass,
  // so each pass leaves an IncineratorSpray without a motion, which its first
  // tick destroys.
  Fight fight({30, 20}, 11);
  Pawn& pawn = fight.spawn_human(fight.colony, Cell(5, 15), "Gun_HellcatRifle");
  Pawn& target = fight.spawn_human(fight.colony, Cell(5, 18));
  Thing& rifle = *pawn.equipment.front();
  REQUIRE(rifle.equippable_ability.has_value());
  const int burner = combat::all_abilities_for_reading(pawn).front()->id;
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  set_drafted(fight.world, fight.sim.ai(), target, true);
  fight.sim.run(2);
  REQUIRE(queue_casting_job(fight.world, fight.sim.ai(), pawn, burner, LocalTarget(&target)) ==
          combat::CastRefusal::None);
  int cast_tick = -1;
  for (int i = 0; i < 120 && cast_tick < 0; ++i) {
    fight.sim.tick();
    if (rifle.equippable_ability->charges < 2) cast_tick = fight.world.tick();
  }
  REQUIRE(cast_tick > 0);
  std::vector<const Thing*> sprays;
  for (const auto& thing : fight.world.things()) {
    if (thing->incinerator_spray.has_value()) sprays.push_back(thing.get());
  }
  // One pass on each of the window's ticks: the warmup's last 5.
  CHECK_EQ(sprays.size(), 5u);
  for (const Thing* spray : sprays) {
    CHECK(spray->incinerator_spray->motions.empty());
    CHECK(spray->destroyed);
  }
  CHECK(pawn.spawned);
  CHECK(!pawn.dead());
}
