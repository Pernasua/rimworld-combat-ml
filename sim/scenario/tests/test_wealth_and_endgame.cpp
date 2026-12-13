#include "rwsim/test/test.hpp"

#include <filesystem>
#include <string>

#include "ce_scenario_fixture.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/scenario/wealth.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "scenario_run_fixture.hpp"

namespace {

using namespace rwsim;
using namespace rwsim::scenario;

std::filesystem::path data_dir() { return scenario_test::data_dir(); }

TEST_CASE("implants: bionic and archotech augments install cleanly, affect combat stats, and raise pawn wealth") {
  const auto pack = scenario_test::vanilla_pack();
  const Json doc = Json::parse(R"({
    "format": "rwsim-scenario-1",
    "name": "test_implants_stats",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {
        "faction": "PlayerColony",
        "side": "west",
        "squads": [{
          "pawns": [
            {"kind": "Colonist", "weapon": "Gun_AssaultRifle"},
            {
              "kind": "Colonist",
              "weapon": "Gun_AssaultRifle",
              "implants": [
                {"def": "ArchotechEye", "part": "left eye"},
                {"def": "ArchotechEye", "part": "right eye"},
                {"def": "ArchotechLeg", "part": "left leg"},
                {"def": "ArchotechLeg", "part": "right leg"},
                "StoneskinGland",
                "Painstopper",
                "Coagulator",
                "PowerClaw"
              ]
            }
          ],
          "lord": "none",
          "drafted": true
        }]
      },
      {
        "faction": "Pirate",
        "side": "east",
        "squads": [{"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"}], "lord": "assault_colony"}]
      }
    ]
  })");
  const ScenarioSpec spec = ScenarioSpec::from_json(doc, *pack);
  CHECK(ScenarioSpec::from_json(spec.to_json(), *pack) == spec);

  BuiltScenario built = make_simulation(pack, spec, 42, data_dir());
  World& world = built.sim->world();
  const Pawn& plain = *as_pawn(*world.find(built.instance.teams[0].squads[0].pawns[0].pawn));
  const Pawn& bionic = *as_pawn(*world.find(built.instance.teams[0].squads[0].pawns[1].pawn));

  const float speed_plain = world.stats->stat_value(plain, pack->get<StatDef>("MoveSpeed"), true);
  const float speed_bionic = world.stats->stat_value(bionic, pack->get<StatDef>("MoveSpeed"), true);
  CHECK(speed_bionic > speed_plain * 1.15f);

  const float armor_plain = world.stats->stat_value(plain, pack->get<StatDef>("ArmorRating_Sharp"), true);
  const float armor_bionic = world.stats->stat_value(bionic, pack->get<StatDef>("ArmorRating_Sharp"), true);
  CHECK(armor_bionic > armor_plain + 0.5f);

  const float melee_plain = world.stats->stat_value(plain, pack->get<StatDef>("MeleeDPS"), true);
  const float melee_bionic = world.stats->stat_value(bionic, pack->get<StatDef>("MeleeDPS"), true);
  CHECK(melee_bionic > melee_plain);

  // PriceUtility.PawnQualityPriceOffset adds the market value of every bionic/implant.
  const float value_plain = pawn_market_value(world, plain);
  const float value_bionic = pawn_market_value(world, bionic);
  CHECK(value_bionic > value_plain + 10000.0f);
}

TEST_CASE("wealth: RimWorld 1.7 WealthWatcher and StorytellerUtility curves scale raid points with colony wealth") {
  const auto pack = scenario_test::vanilla_pack();
  const ScenarioSpec spec = load_scenario_file(data_dir() / "scenarios/raid_endgame_pirates.json", *pack);
  CHECK(ScenarioSpec::from_json(spec.to_json(), *pack) == spec);

  BuiltScenario built = make_simulation(pack, spec, 101, data_dir());
  REQUIRE(built.instance.threat_points.has_value());
  const ThreatPointsBreakdown& tp = *built.instance.threat_points;

  // Small elite colony: exactly 8 colonists, substantial wealth from base +
  // bionics + Cataphract + Charge gear, producing an authentic high-point raid.
  CHECK_EQ(built.instance.teams[0].squads[0].pawns.size(), std::size_t{8});
  CHECK(tp.wealth.buildings > 0.0f);
  CHECK(tp.wealth.items > 0.0f);
  CHECK(tp.wealth.pawns > 100000.0f);
  CHECK(tp.wealth.for_storyteller() > 150000.0f);
  CHECK(tp.total_points >= 4000.0f);
  CHECK(tp.total_points <= 10000.0f);

  // Authentic high-raid-point Pirate raid spawns dozens of raiders and steps cleanly.
  const std::size_t raiders = built.instance.teams[1].squads[0].pawns.size();
  CHECK(raiders >= 25);
  built.sim->run(60);

  // Adding high-value gold stacks on the map increases storyteller wealth and threat points.
  World& world = built.sim->world();
  const ThreatPointsBreakdown before = default_threat_points_now(world, {.threat_scale = 1.0f});
  for (int i = 0; i < 4; ++i) {
    Thing& gold = make_thing(world, &pack->get<ThingDef>("Gold"));
    gold.stack_count = 500;
    spawn(world, gold, built.instance.layout.colony_center + Cell(i, 0));
  }
  const ThreatPointsBreakdown after = default_threat_points_now(world, {.threat_scale = 1.0f});
  CHECK(after.wealth.items > before.wealth.items + 15000.0f);
  CHECK(after.total_points > before.total_points);

  // Extreme difficulty (2.2x) caps cleanly at StorytellerUtility.GlobalPointsMax (10000).
  const ThreatPointsBreakdown capped = default_threat_points_now(world, {.threat_scale = 5.0f});
  CHECK_NEAR(capped.total_points, 10000.0f, 1e-3f);
}

TEST_CASE("wealth: end-game small colony faces wealth-calculated Mechanoid and CE Pirate raids cleanly") {
  const auto vanilla = scenario_test::vanilla_pack();
  const ScenarioSpec mech_spec = load_scenario_file(data_dir() / "scenarios/raid_endgame_mechanoids.json", *vanilla);
  BuiltScenario mech_built = make_simulation(vanilla, mech_spec, 202, data_dir());
  REQUIRE(mech_built.instance.threat_points.has_value());
  CHECK_EQ(mech_built.instance.teams[0].squads[0].pawns.size(), std::size_t{8});
  CHECK(mech_built.instance.threat_points->total_points >= 4000.0f);
  CHECK(mech_built.instance.teams[1].squads[0].pawns.size() >= 15);
  mech_built.sim->run(60);

  const auto ce = scenario_test::ce_pack();
  const ScenarioSpec ce_spec = load_scenario_file(data_dir() / "scenarios/ce_raid_endgame_pirates.json", *ce);
  BuiltScenario ce_built = make_simulation(ce, ce_spec, 303, data_dir());
  REQUIRE(ce_built.instance.threat_points.has_value());
  CHECK_EQ(ce_built.instance.teams[0].squads[0].pawns.size(), std::size_t{8});
  CHECK(ce_built.instance.threat_points->total_points >= 4000.0f);
  CHECK(ce_built.instance.teams[1].squads[0].pawns.size() >= 20);
  ce_built.sim->run(60);
}

TEST_CASE("scenarios: manhunter shelter and CE heavy emplacements load, round-trip, and run cleanly") {
  const auto vanilla = scenario_test::vanilla_pack();
  const ScenarioSpec mh_spec = load_scenario_file(data_dir() / "scenarios/raid_manhunter_shelter.json", *vanilla);
  CHECK(ScenarioSpec::from_json(mh_spec.to_json(), *vanilla) == mh_spec);
  REQUIRE(mh_spec.teams[1].squads[0].manhunter_exit_ticks.has_value());
  CHECK_EQ(*mh_spec.teams[1].squads[0].manhunter_exit_ticks, 7200);
  BuiltScenario mh_built = make_simulation(vanilla, mh_spec, 404, data_dir());
  mh_built.sim->run(120);

  const auto ce = scenario_test::ce_pack();
  const ScenarioSpec ce_mh_spec = load_scenario_file(data_dir() / "scenarios/ce_raid_manhunter_shelter.json", *ce);
  CHECK(ScenarioSpec::from_json(ce_mh_spec.to_json(), *ce) == ce_mh_spec);
  BuiltScenario ce_mh_built = make_simulation(ce, ce_mh_spec, 505, data_dir());
  ce_mh_built.sim->run(120);

  const ScenarioSpec heavy_spec = load_scenario_file(data_dir() / "scenarios/ce_raid_heavy_emplacements.json", *ce);
  CHECK(ScenarioSpec::from_json(heavy_spec.to_json(), *ce) == heavy_spec);
  BuiltScenario heavy_built = make_simulation(ce, heavy_spec, 606, data_dir());
  int heavy_mannables = 0;
  for (const Building* b : heavy_built.sim->world().map().lister_things().mannable_turrets()) {
    if (b->def->def_name == "Turret_KPV" || b->def->def_name == "Turret_AGSThirty" ||
        b->def->def_name == "Turret_Flak") {
      ++heavy_mannables;
    }
  }
  CHECK_EQ(heavy_mannables, 3);
  heavy_built.sim->run(120);
}

}  // namespace
