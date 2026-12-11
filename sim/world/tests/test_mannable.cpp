// CompMannable (world/mannable.hpp) on the vanilla mortar.

#include <stdexcept>

#include "rwsim/test/test.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::Scene;

TEST_CASE("a mortar is manned on the tick of ManForATick and the next, by a pawn that is still spawned") {
  Scene s;
  World& w = s.world;
  Building& mortar = s.spawn_building("Turret_Mortar", Cell(4, 4), s.colony, "Steel");
  Pawn& gunner = s.spawn_pawn("Colonist", s.colony, Cell(4, 2));
  // On tick 0 the starting lastManTick of -1 is within a tick, but nobody has
  // manned the mortar.
  CHECK(!manned_now(w, mortar));
  CHECK(manning_pawn(w, mortar) == nullptr);
  w.set_tick(300);
  man_for_a_tick(w, mortar, gunner);
  CHECK_EQ(mortar.mannable->last_man_tick, 300);
  CHECK_EQ(mortar.mannable->last_man_pawn, gunner.id);
  CHECK(manned_now(w, mortar));
  CHECK(manning_pawn(w, mortar) == &gunner);
  // MannedNow holds while TicksGame - lastManTick <= 1.
  w.set_tick(301);
  CHECK(manned_now(w, mortar));
  w.set_tick(302);
  CHECK(!manned_now(w, mortar));
  CHECK(manning_pawn(w, mortar) == nullptr);
  man_for_a_tick(w, mortar, gunner);
  CHECK(manned_now(w, mortar));
  despawn(w, gunner);
  CHECK(!manned_now(w, mortar));
  CHECK(manning_pawn(w, mortar) == nullptr);
}

TEST_CASE("the CompMannable functions throw for a building without the comp") {
  Scene s;
  Building& turret = s.spawn_building("Turret_MiniTurret", Cell(2, 2), s.colony, "Steel");
  Pawn& gunner = s.spawn_pawn("Colonist", s.colony, Cell(4, 2));
  CHECK_THROWS_AS(man_for_a_tick(s.world, turret, gunner), std::logic_error);
  CHECK_THROWS_AS(manned_now(s.world, turret), std::logic_error);
  CHECK_THROWS_AS(manning_pawn(s.world, turret), std::logic_error);
}
