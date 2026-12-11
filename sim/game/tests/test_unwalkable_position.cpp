// A pawn standing on a cell it cannot occupy, and so in no region: a jump
// that lands on a rock raised under its destination. PawnFlyer.TickInterval
// checks the destination (CheckDestination) only every 15 ticks and lands
// the pawn with GenSpawn.Spawn, which moves other pawns off a new impassable
// thing but checks nothing for the pawn it spawns; Wallraise accepts a cell
// that holds the flyer (a standable, destroyable ethereal thing), so a rock
// raised there between the last check and the landing holds the pawn.
//
// The game copes in two places. Pawn_PathFollower.StartPath first moves a
// pawn off a cell it cannot occupy (TryRecoverFromUnwalkablePosition, which
// teleports it to the first radial cell it can occupy and ends its job). And
// an undrafted pawn told to take a drug looks for a chew spot around its
// region (RCellFinder.SpotToStandDuringJob), whose CellFinder.RandomRegionNear
// throws ArgumentNullException for a pawn in no region; JobDriver.
// TryActuallyStartNextToil catches it and starts the error recover job
// (JobUtility.TryStartErrorRecoverJob). The training crash these cases pin:
// "thing 242 (Human) has no region to stand in" (squad_4v4_full_suite seed
// 278 under a drug-heavy random policy).

#include <string>

#include "game_fixture.hpp"
#include "rwsim/ai/drugs.hpp"
#include "rwsim/ai/think_tree.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

StartJobParams interrupt_forced() {
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  return params;
}

// An idle insert after the queued job and the lord duty
// (Humanlike_PostDuty): orders run, and otherwise the pawn waits, as a policy
// pawn told to idle does, so no path of its own lifts it out of the rock.
game::SimulationSettings idle_settings() {
  game::SimulationSettings settings;
  ThinkTreeInsert insert;
  insert.insert_tag = "Humanlike_PostDuty";
  insert.root = make_think_node(*world_test::vanilla_pack(),
                                think_node_spec_from_json(R"({"@Class": "JobGiver_Idle", "ticks": "1000"})"));
  settings.think_tree_inserts.push_back(std::move(insert));
  return settings;
}

// A lordless, idling pirate at (5, 10) with a dose of go-juice that jumps to
// (12, 10) and lands on a rock raised there on the flight's last tick.
struct LandedInRock {
  Fight fight{{30, 20}, 7, idle_settings()};
  Pawn& pawn;
  Thing& dose;
  const Cell dest{12, 10};

  LandedInRock() : pawn(fight.make_human(fight.pirates)), dose(make_thing(fight.world, &fight.def("GoJuice"))) {
    pawn.inventory.push_back(&dose);
    dose.holder = &pawn;
    fight.sim.spawn(pawn, Cell(5, 10));
    fight.sim.start();
    fight.sim.run(2);
    REQUIRE(combat::do_jump(fight.world, pawn, LocalTarget(dest), nullptr));
    const Thing* flyer = combat::flyer_of(pawn);
    REQUIRE(flyer != nullptr);
    while (flyer->pawn_flyer->ticks_flying < flyer->pawn_flyer->ticks_flight_time) fight.sim.tick();
    // Wallraise's GenSpawn.Spawn of a RaisedRocks on the destination, after
    // the flyer's last CheckDestination: the next tick lands the pawn in it.
    fight.sim.spawn(make_thing(fight.world, &fight.def("RaisedRocks")), dest);
    fight.sim.tick();
  }
};

}  // namespace

TEST_CASE("unwalkable position: a jump lands its pawn in a rock raised on the destination after the last check") {
  LandedInRock scene;
  REQUIRE(scene.pawn.spawned);
  CHECK_EQ(scene.pawn.position, scene.dest);
  CHECK(get_region(scene.pawn) == nullptr);
  // The idle job paths nowhere, so the pawn stays in the rock.
  scene.fight.sim.run(30);
  CHECK_EQ(Fight::job_name(scene.pawn), std::string("Wait"));
  CHECK_EQ(scene.pawn.position, scene.dest);
}

TEST_CASE("unwalkable position: a drug order for a pawn in no region ends in the error recover job") {
  // Ingest from the inventory: TakeItemFromInventoryToCarrier puts the dose
  // in the pawn's hands, then CarryIngestibleToChewSpot looks for a chew
  // spot. The game's search throws for a pawn in no region and the driver
  // recovers: the Ingest job ends Errored (CleanupCurrentJob drops the dose
  // through GenPlace from the rock's cell: the rock's cell is Unusable, and
  // every open cell lies in another room than the regionless centre and is
  // reachable through the walkable neighbours, so Bad; the first, (13, 10),
  // offset (1, 0), takes it), then a Wait of 150 ticks starts.
  LandedInRock scene;
  Fight& fight = scene.fight;
  REQUIRE(use_drug(fight.world, fight.sim.ai(), scene.pawn, fight.def("GoJuice")) == DrugRefusal::None);
  CHECK_EQ(Fight::job_name(scene.pawn), std::string("Wait"));
  CHECK_EQ(scene.pawn.ai.cur_job->expiry_interval, 150);
  CHECK(scene.pawn.carried == nullptr);
  CHECK(scene.dose.spawned);
  CHECK_EQ(scene.dose.position, Cell(13, 10));
  CHECK_EQ(scene.pawn.position, scene.dest);
}

TEST_CASE("unwalkable position: the next path of a pawn in a rock first moves it to the nearest cell it can occupy") {
  // Pawn_PathFollower.StartPath: PawnCanOccupy fails on the rock, so
  // TryRecoverFromUnwalkablePosition takes the first radial cell around
  // (12, 10) the pawn can occupy, (13, 10) at offset (1, 0), teleports the
  // pawn there and ends its job.
  LandedInRock scene;
  Fight& fight = scene.fight;
  start_job(fight.world, fight.sim.ai(), scene.pawn,
            make_job(fight.sim.ai(), fight.job("Goto"), LocalTarget(Cell(20, 10))), interrupt_forced());
  CHECK_EQ(scene.pawn.position, Cell(13, 10));
  CHECK(get_region(scene.pawn) != nullptr);
  fight.sim.run(5);
  CHECK(scene.pawn.spawned);
}
