// The fight's item placements through GenPlace.TryPlaceThing
// (world/gen_place.hpp) on the Simulation. A pawn taking a combat drug from
// its inventory holds the dose (Toils_Misc.TakeItemFromInventoryToCarrier);
// when the Ingest job ends early the dose leaves its hands through
// Pawn_CarryTracker.TryDropCarriedThing(Near) and GenDrop.TryDropSpawn.
// Wallraise puts an item from a raised cell back through GenPlace when none
// of the nine cells around it is free.
//
// The training crash these cases pin: a pawn killed by a bullet while taking
// go-juice. Pawn.Kill despawns it (DeSpawnOrDeselect), Pawn.DeSpawn runs
// Pawn_JobTracker.StopAll, and CleanupCurrentJob drops the dose at the pawn's
// cell, which already held a dose another pawn had dropped there. The drop
// used to spawn the dose straight into that full cell, which threw
// "Spawning thing N (GoJuice) into the full cell (0, 59) moves an item aside
// through GenPlace, which the sim has not ported". Pawn.Kill then places the
// corpse on the pawn's cell, which moves a full cell's item aside; the sim
// makes no corpse but runs that move (the game listener's pawn_died).
//
// GenRadial.RadialPattern begins (0, 0), (1, 0), (0, 1), (0, -1), so around
// the corner (0, 59) of a 60 by 60 map the first cells on the map are the
// corner, (1, 59) and (0, 58).

#include <string>
#include <string_view>

#include "ability_fixture.hpp"
#include "game_fixture.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/drugs.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using combat::CastRefusal;
using game_test::ability_of;
using game_test::Fight;
using game_test::gain;
using game_test::Psycaster;

namespace {

const Cell kCorner(0, 59);

// A drafted colonist at the cell carrying one dose of the drug.
Pawn& drafted_with(Fight& fight, Cell cell, std::string_view drug) {
  Pawn& pawn = fight.make_human(fight.colony);
  Thing& dose = make_thing(fight.world, &fight.def(drug));
  pawn.inventory.push_back(&dose);
  dose.holder = &pawn;
  fight.sim.spawn(pawn, cell);
  return pawn;
}

// The ordered Ingest job (FoodUtility.IngestFromInventoryNow): the dose is in
// the pawn's hands at once.
Thing& start_taking(Fight& fight, Pawn& pawn, std::string_view drug) {
  REQUIRE(use_drug(fight.world, fight.sim.ai(), pawn, fight.def(drug)) == DrugRefusal::None);
  REQUIRE(Fight::job_name(pawn) == "Ingest");
  REQUIRE(pawn.carried != nullptr);
  return *pawn.carried;
}

std::string cell_contents(const Fight& fight, Cell c) {
  std::string text;
  for (const Thing* thing : fight.map->thing_grid().things_list_at(c)) {
    if (thing->def->category != ThingCategory::Item) continue;
    if (!text.empty()) text += ", ";
    text += thing->def->def_name + " x" + std::to_string(thing->stack_count);
  }
  return text;
}

}  // namespace

TEST_CASE("item placement: a pawn killed while taking go-juice on a corner with a dropped dose merges its dose there") {
  Fight fight({60, 60});
  Pawn& first = drafted_with(fight, kCorner, "GoJuice");
  Pawn& second = drafted_with(fight, kCorner, "GoJuice");
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), first, true);
  set_drafted(fight.world, fight.sim.ai(), second, true);
  fight.sim.run(2);

  // A move order while the first pawn chews: StartJob cleans the Ingest job
  // up, and CleanupCurrentJob drops the dose where the pawn stands. A
  // standing pawn leaves its cell Perfect, so the dose lies on the corner.
  Thing& first_dose = start_taking(fight, first, "GoJuice");
  fight.sim.tick();
  REQUIRE(order_goto(fight.world, fight.sim.ai(), first, Cell(5, 55)));
  CHECK(first.carried == nullptr);
  CHECK(first_dose.spawned);
  CHECK_EQ(first_dose.position, kCorner);

  // The second pawn takes its dose on the same cell and is killed. The
  // corner is full (one item allowed), but its go-juice has room below the
  // stack limit (1 of 150): PlaceSpotQualityAt rates it Perfect, and
  // TryPlaceDirect merges the dose into it. A dead pawn is not downed, so it
  // does not make its cell Bad. Then the corpse is placed on the corner
  // (Direct): the corner's go-juice fills it, so GenSpawn.Spawn moves the
  // stack aside to (1, 59), the first Perfect cell off the corner.
  Thing& second_dose = start_taking(fight, second, "GoJuice");
  fight.sim.tick();
  health::kill(fight.world, second, nullptr);
  CHECK(second.dead());
  CHECK(second_dose.destroyed);
  CHECK(!second_dose.spawned);
  CHECK(first_dose.spawned);
  CHECK_EQ(first_dose.stack_count, 2);
  CHECK_EQ(first_dose.position, Cell(1, 59));
  CHECK_EQ(cell_contents(fight, kCorner), "");
  CHECK_EQ(cell_contents(fight, Cell(1, 59)), "GoJuice x2");
}

TEST_CASE("item placement: a dose that cannot join the corner's item goes beside it") {
  Fight fight({60, 60});
  Pawn& first = drafted_with(fight, kCorner, "Yayo");
  Pawn& second = drafted_with(fight, kCorner, "GoJuice");
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), first, true);
  set_drafted(fight.world, fight.sim.ai(), second, true);
  fight.sim.run(2);

  Thing& yayo = start_taking(fight, first, "Yayo");
  fight.sim.tick();
  REQUIRE(order_goto(fight.world, fight.sim.ai(), first, Cell(5, 55)));
  CHECK_EQ(yayo.position, kCorner);

  // Yayo cannot take go-juice, so the full corner is Unusable; (1, 59) is
  // open soil in the same room: Perfect. Then the corpse placed on the
  // corner moves the yayo aside: (1, 59) is full now, (0, 58) is Perfect.
  Thing& juice = start_taking(fight, second, "GoJuice");
  fight.sim.tick();
  health::kill(fight.world, second, nullptr);
  CHECK(juice.spawned);
  CHECK_EQ(juice.position, Cell(1, 59));
  CHECK_EQ(yayo.position, Cell(0, 58));
  CHECK_EQ(cell_contents(fight, kCorner), "");
  CHECK_EQ(cell_contents(fight, Cell(1, 59)), "GoJuice x1");
  CHECK_EQ(cell_contents(fight, Cell(0, 58)), "Yayo x1");
}

TEST_CASE("item placement: a pawn downed while taking go-juice drops the dose beside itself") {
  // Pawn_HealthTracker.MakeDowned sets the downed state before
  // Pawn.DropAndForbidEverything drops the dose (the game listener's
  // `pawn_downed`), so the pawn's own cell holds a downed pawn and is Bad;
  // (6, 5), the pattern's next cell, is Perfect. PsychicShock caps
  // Consciousness at 0.1, which downs.
  Fight fight({20, 20});
  Pawn& pawn = drafted_with(fight, Cell(5, 5), "GoJuice");
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  fight.sim.run(2);
  Thing& dose = start_taking(fight, pawn, "GoJuice");
  fight.sim.tick();
  health::add_hediff(fight.world, pawn,
                     health::make_hediff(fight.world, pawn, fight.pack->get<HediffDef>("PsychicShock"), nullptr));
  REQUIRE(pawn.downed());
  CHECK(pawn.carried == nullptr);
  CHECK(dose.spawned);
  CHECK_EQ(dose.position, Cell(6, 5));
}

TEST_CASE("item placement: with no usable spot the pawn keeps carrying the dose") {
  // A 3 by 3 map with steel on every cell: no cell within 12.9 of the pawn
  // can take go-juice, so GenPlace.TryPlaceThing fails, ThingOwner.TryDrop
  // returns false and the dose stays in the pawn's hands.
  Fight fight({3, 3});
  for (int x = 0; x < 3; ++x) {
    for (int z = 0; z < 3; ++z) fight.sim.spawn(make_thing(fight.world, &fight.def("Steel")), Cell(x, z));
  }
  Pawn& pawn = drafted_with(fight, Cell(1, 1), "GoJuice");
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  fight.sim.run(2);
  Thing& dose = start_taking(fight, pawn, "GoJuice");
  fight.sim.tick();
  stop_all(fight.world, fight.sim.ai(), pawn);
  CHECK(!pawn.ai.cur_job.has_value());
  CHECK(pawn.carried == &dose);
  CHECK(dose.holder == &pawn);
  CHECK(!dose.spawned);
  CHECK(!dose.destroyed);
}

TEST_CASE("item placement: Wallraise puts an item with no free cell around it back through GenPlace Near") {
  // The pattern around (10, 10) covers (10, 10), (11, 10), (9, 10), (10, 11)
  // and (10, 9). Go-juice on (10, 11) is lifted off; of the nine radial cells
  // around (10, 11), four are rocks now and the other five hold steel, so
  // none is walkable and empty, and GenPlace.TryPlaceThing(Near) runs from
  // (10, 11). Its first pass finds rocks (not walkable) and full steel cells
  // (steel cannot take go-juice): Unusable. In the radius 3 pass (12, 11),
  // offset (2, 0), is open soil, but the centre is a rock now, with no
  // region and so no room, which differs from the soil's room; the soil is
  // reachable from the centre's walkable neighbours, so it is Bad, and no
  // later cell does better than Bad.
  Psycaster scene(4);
  Fight& fight = scene.fight;
  const int wallraise = gain(fight, scene.caster, "Wallraise");
  Thing& juice = make_thing(fight.world, &fight.def("GoJuice"));
  fight.sim.spawn(juice, Cell(10, 11));
  for (const Cell c : {Cell(11, 11), Cell(10, 12), Cell(9, 11), Cell(11, 12), Cell(9, 12)}) {
    fight.sim.spawn(make_thing(fight.world, &fight.def("Steel")), c);
  }
  REQUIRE(scene.cast(wallraise, LocalTarget(Cell(10, 10))) == CastRefusal::None);
  const int warmup = combat::warmup_ticks(fight.world, scene.caster, ability_of(scene.caster, wallraise));
  fight.sim.run(warmup);
  REQUIRE(gen_grid::get_edifice(Cell(10, 11), *fight.map) != nullptr);
  CHECK(juice.spawned);
  CHECK_EQ(juice.position, Cell(12, 11));
}
