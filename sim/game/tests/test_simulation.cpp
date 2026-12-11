// The Simulation's construction, spawning and one tick in
// TickManager.DoSingleTick's order, checked through what each step leaves.

#include <stdexcept>

#include "game_fixture.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/path_finder.hpp"

using namespace rwsim;
using game_test::Fight;

TEST_CASE("the simulation installs the game's sources and the settings' difficulty") {
  Fight fight;
  // Page_SelectStoryteller's default DifficultyDef.
  REQUIRE(fight.world.difficulty != nullptr);
  CHECK_EQ(fight.world.difficulty->def_name, std::string("Rough"));
  CHECK(fight.world.stats != nullptr);
  CHECK(fight.world.listener != nullptr);
  CHECK(fight.sim.ai().trees == &fight.sim.think_trees());
  CHECK(fight.sim.think_trees().find_root(fight.pack->get<ThinkTreeDef>("Humanlike")) != nullptr);

  game::SimulationSettings medium;
  medium.difficulty = "Medium";
  Fight other({10, 10}, 7, medium);
  CHECK_EQ(other.world.difficulty->def_name, std::string("Medium"));
}

TEST_CASE("the simulation refuses settings it cannot run") {
  const auto pack = world_test::vanilla_pack();
  game::SimulationSettings slow;
  slow.update_rate_ticks = 16;
  CHECK_THROWS_AS(game::Simulation(pack, 1, slow), std::invalid_argument);
  game::SimulationSettings stopped;
  stopped.update_rate_ticks = 0;
  CHECK_THROWS_AS(game::Simulation(pack, 1, stopped), std::invalid_argument);
  game::SimulationSettings unknown;
  unknown.difficulty = "Impossible";
  CHECK_THROWS_AS(game::Simulation(pack, 1, unknown), std::invalid_argument);
  CHECK_THROWS_AS(game::Simulation(nullptr, 1), std::invalid_argument);
}

TEST_CASE("a tick needs start, which runs once, and advances TicksGame by one") {
  Fight fight({12, 12});
  fight.spawn_human(fight.colony, Cell(5, 5));
  CHECK_THROWS_AS(fight.sim.tick(), std::logic_error);
  fight.sim.start();
  CHECK_THROWS_AS(fight.sim.start(), std::logic_error);
  CHECK_EQ(fight.world.tick(), 0);
  fight.sim.tick();
  CHECK_EQ(fight.world.tick(), 1);
  fight.sim.run(9);
  CHECK_EQ(fight.world.tick(), 10);
  CHECK_THROWS_AS(fight.sim.run(-1), std::invalid_argument);
}

TEST_CASE("spawned pawns have their primary weapon's verb and fires spawn through combat") {
  Fight fight({12, 12});
  Pawn& pawn = fight.spawn_human(fight.pirates, Cell(5, 5), "Gun_AssaultRifle");
  Thing& rifle = *pawn.equipment.front();
  fight.sim.start();
  fight.sim.tick();
  // Pawn.TryGetAttackVerb: the primary's VerbTracker.PrimaryVerb, the
  // assault rifle's Verb_Shoot.
  const std::optional<VerbRef> verb = combat::try_get_attack_verb(fight.world, pawn, nullptr);
  REQUIRE(verb.has_value());
  CHECK_EQ(verb->owner, rifle.id);
  CHECK(verb->source == VerbSource::Equipment);
  CHECK(!combat::verb_is_melee(pawn, *verb));

  Thing& fire = make_thing(fight.world, &fight.def("Fire"));
  CHECK_THROWS_AS(fight.sim.spawn(fire, Cell(2, 2)), std::invalid_argument);
}

TEST_CASE("a bolt-action rifle's melee stats use its melee verb accuracy") {
  Fight fight({12, 12});
  Pawn& pawn = fight.make_human(fight.pirates, 10, 10);
  fight.equip(pawn, "Gun_BoltActionRifle");
  fight.sim.spawn(pawn, Cell(5, 5));
  const stats::StatDefOf defs(*fight.pack);

  // Verse.VerbUtility.DPS ranks the rifle's 9-damage stock and barrel
  // above the 8.2-damage fists. Best has 75% and Mid has 25%, for 8.8
  // damage on average. Both have a 2 s cooldown, and Melee 10 hits at 0.8.
  CHECK_NEAR(fight.world.stats->stat_value(pawn, defs.melee_dps, true), 3.52f, 1e-6f);
  CHECK_NEAR(fight.world.stats->stat_value(pawn, defs.melee_armor_penetration, true), 0.132f, 1e-6f);
}

TEST_CASE("a path started at tick T moves the pawn from T plus 2") {
  Fight fight({20, 9});
  Pawn& pawn = fight.spawn_human(fight.colony, Cell(2, 4));
  fight.sim.start();
  fight.sim.tick();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  // FloatMenuOptionProvider_DraftedMove: a Goto taken as an order starts its
  // path at once, at tick T = 1 (Pawn_PathFollower.StartPath).
  REQUIRE(order_goto(fight.world, fight.sim.ai(), pawn, Cell(12, 4)));
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK(!pawn.pather.cur_path_request->computed);
  // T + 1: MapPreTick's PathFinderTick computes the request; the pawn waits.
  fight.sim.tick();
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK(pawn.pather.cur_path_request->computed);
  CHECK(!pawn.pather.cur_path.has_value());
  // T + 2: PathFinderTick resolves it before the things tick, and the pawn's
  // PatherTick claims the path and pays the first tick of its first step.
  fight.sim.tick();
  REQUIRE(pawn.pather.cur_path.has_value());
  CHECK(pawn.pather.next_cell == Cell(3, 4));
  CHECK_EQ(pawn.pather.next_cell_cost_left, pawn.pather.next_cell_cost_total - 1.0f);
}

TEST_CASE("a job with an expiry interval ends on its hash interval tick") {
  Fight fight({12, 12});
  Pawn& pawn = fight.spawn_human(fight.colony, Cell(5, 5));
  fight.sim.start();
  fight.sim.tick();
  // A Wait of expiry 50 started at tick 1 with nothing else to end it.
  // Pawn_JobTracker.JobTrackerTickInterval expires it on the first tick t at
  // or after 1 + 50 with IsHashIntervalTick(50, delta): at update rate 1 the
  // delta is 1, so (t + HashOffset(id)) % 50 == 0.
  const int expiry = 50;
  Job wait = make_job(fight.sim.ai(), fight.job("Wait"), expiry);
  start_job(fight.world, fight.sim.ai(), pawn, std::move(wait));
  const int wait_id = pawn.ai.cur_job->load_id;
  int expected = 1 + expiry;
  while (!gen::is_hash_interval_tick(expected, pawn.id, expiry)) ++expected;
  while (fight.world.tick() < expected - 1) {
    fight.sim.tick();
    REQUIRE(pawn.ai.cur_job.has_value());
    REQUIRE(pawn.ai.cur_job->load_id == wait_id);
  }
  fight.sim.tick();
  CHECK_EQ(fight.world.tick(), expected);
  CHECK(!pawn.ai.cur_job.has_value() || pawn.ai.cur_job->load_id != wait_id);
}

TEST_CASE("a worn shield belt charges once a tick as a held thing") {
  Fight fight({12, 12});
  Pawn& pawn = fight.make_human(fight.colony);
  Thing& belt = fight.wear(pawn, "Apparel_ShieldBelt");
  fight.sim.spawn(pawn, Cell(5, 5));
  fight.sim.start();
  // The belt (tickerType Normal) ticks in Thing.DoTick's holder pass after the
  // pawn: CompShield.CompTick adds EnergyShieldRechargeRate / 60 a tick,
  // from the empty shield CompShield starts with.
  const stats::StatDefOf defs(*fight.pack);
  const float per_tick = fight.world.stats->stat_value(belt, defs.energy_shield_recharge_rate, true) / 60.0f;
  float expected = 0.0f;
  for (int i = 0; i < 10; ++i) {
    fight.sim.tick();
    expected += per_tick;
  }
  REQUIRE(pawn.combat.shield.has_value());
  CHECK_EQ(pawn.combat.shield->energy, expected);
}
