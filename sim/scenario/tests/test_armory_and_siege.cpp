// The large-map armory and siege scenarios: the suit-up armories' outfit
// stands and loose gear on both rulesets, and a siege's crew squads, which
// start at the raid's own emplacements and man them under
// LordJob_ManTurrets.

#include <algorithm>
#include <stdexcept>
#include <string>

#include "ce_scenario_fixture.hpp"
#include "rwsim/ai/ai.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

std::vector<const Building*> outfit_stands(const World& world) {
  std::vector<const Building*> out;
  for (const Thing* thing : world.map().lister_things().things_in_group(ThingRequestGroup::BuildingArtificial)) {
    const Building* building = as_building(*thing);
    if (building != nullptr && building->outfit_stand.has_value()) out.push_back(building);
  }
  return out;
}

std::vector<std::string> held_defs(const Building& stand) {
  std::vector<std::string> out;
  for (const Thing* held : stand.outfit_stand->held) out.push_back(held->def->def_name);
  return out;
}

int lying(const World& world, std::string_view def) {
  int count = 0;
  for (const auto& thing : world.things()) count += thing->spawned && thing->def->def_name == def ? 1 : 0;
  return count;
}

constexpr std::string_view kSiegeTemplate = R"({
  "format": "rwsim-scenario-1", "name": "siege", "map": MAP,
  "teams": [
    {"faction": "PlayerColony", "side": "defender", "squads": [
      {"pawns": [{"kind": "Colonist", "weapon": "Gun_Revolver"}], "lord": "none", "drafted": true}]},
    {"faction": "Pirate", "side": "edge", "squads": SQUADS}],
  "raid": {}
})";

std::string siege_json(std::string_view map, std::string_view squads) {
  std::string json(kSiegeTemplate);
  json.replace(json.find("MAP"), 3, map);
  json.replace(json.find("SQUADS"), 6, squads);
  return json;
}

}  // namespace

TEST_CASE("armory: the suit-up keep stocks three outfit stands and the loose kit on both rulesets") {
  for (const bool ce : {false, true}) {
    const std::string name = ce ? "ce_raid_armory_suitup" : "raid_armory_suitup";
    const std::shared_ptr<const DataPack> pack = ce ? ce_pack() : vanilla_pack();
    const ScenarioSpec spec = load_scenario_file(test::source_path("data/scenarios/" + name + ".json"), *pack);
    BuiltScenario built = make_simulation(pack, spec, 3, data_dir());
    const World& world = built.sim->world();
    const std::vector<const Building*> stands = outfit_stands(world);
    REQUIRE(stands.size() == 3u);
    CHECK((held_defs(*stands[0]) ==
           std::vector<std::string>{"Apparel_ArmorRecon", "Apparel_ArmorHelmetRecon", "Gun_ChargeRifle"}));
    CHECK((held_defs(*stands[1]) ==
           std::vector<std::string>{"Apparel_FlakVest", "Apparel_SimpleHelmet", "Gun_ChainShotgun"}));
    CHECK((held_defs(*stands[2]) ==
           std::vector<std::string>{"Apparel_FlakVest", "Apparel_ShieldBelt", "MeleeWeapon_Mace"}));
    CHECK((stands[2]->outfit_stand->allowed_categories == std::vector<std::string>{"Weapons", "ApparelUtility"}));
    for (const Building* stand : stands) {
      CHECK_EQ(stand->faction, built.instance.teams[0].faction);
      // A held thing is not on the map.
      for (const Thing* held : stand->outfit_stand->held) CHECK(!held->spawned);
    }
    for (const std::string_view def : {"Apparel_ArmorRecon", "Apparel_FlakVest", "Apparel_SimpleHelmet",
                                       "Apparel_PowerArmorHelmet", "Apparel_ShieldBelt", "Apparel_SmokepopBelt",
                                       "Apparel_PackJump", "MeleeWeapon_Mace", "Gun_AssaultRifle", "Gun_ChainShotgun",
                                       "Weapon_GrenadeMolotov"}) {
      CHECK_EQ(lying(world, def), 1);
    }
    CHECK_EQ(lying(world, "Weapon_GrenadeEMP"), 2);
    // The flak vests are steel under Combat Extended.
    for (const auto& thing : world.things()) {
      if (thing->def->def_name == "Apparel_FlakVest") CHECK_EQ(thing->stuff != nullptr, ce);
    }
  }
}

TEST_CASE("siege: a raid's man_turrets crews start at its own mortars and man them while the raid walks in") {
  const ScenarioSpec spec = library_spec("raid_enemy_siege_mortars");
  BuiltScenario built = build(spec, 2);
  game::Simulation& sim = *built.sim;
  const ScenarioInstance& instance = built.instance;
  const SquadInstance& crew = instance.teams[1].squads[2];
  REQUIRE(crew.pawns.size() == 2u);
  std::vector<const Building*> mortars;
  for (const Thing* thing : sim.world().map().lister_things().things_in_group(ThingRequestGroup::BuildingArtificial)) {
    const Building* building = as_building(*thing);
    if (building != nullptr && building->mannable.has_value() && building->faction == instance.teams[1].faction) {
      mortars.push_back(building);
    }
  }
  REQUIRE(mortars.size() == 2u);
  // Each crew pawn stands at its mortar's seat, round robin in ListerThings
  // order; the raiders arrived at the edge.
  for (std::size_t p = 0; p < crew.pawns.size(); ++p) {
    CHECK(crew.pawns[p].start.cell == interaction_cell(*mortars[p]));
  }
  REQUIRE(instance.raid.has_value());
  CHECK_EQ(instance.raid->cells.size(), 7u);
  const Lord* crew_lord = find_lord(sim.ai(), crew.pawns[0].lord);
  REQUIRE(crew_lord != nullptr);
  CHECK_EQ(crew_lord->job().class_name(), std::string("LordJob_ManTurrets"));
  CHECK_EQ(crew.lords.size(), 1u);
  for (int i = 0; i < 300; ++i) sim.tick();
  for (const PawnInstance& member : crew.pawns) {
    const Pawn& pawn = pawn_of(sim, member.pawn);
    REQUIRE(pawn.ai.cur_job.has_value());
    CHECK_EQ(pawn.ai.cur_job->def->def_name, std::string("ManTurret"));
  }
  for (const SquadInstance& raid_squad : {instance.teams[1].squads[0], instance.teams[1].squads[1]}) {
    for (const PawnInstance& member : raid_squad.pawns) {
      const Lord* lord = find_lord(sim.ai(), member.lord);
      REQUIRE(lord != nullptr);
      CHECK_EQ(lord->job().class_name(), std::string("LordJob_StageThenAttack"));
    }
  }
}

TEST_CASE("siege: a crew squad needs a map file, the raid's emplacements and a raid squad before it") {
  const std::string crew = R"({"pawns": [{"kind": "Mercenary_Gunner"}], "lord": "man_turrets"})";
  const std::string raid = R"({"pawns": [{"kind": "Mercenary_Gunner"}], "lord": "assault_colony"})";
  const std::string siege_map = R"({"map_file": "maps/large/eval/siege_camp_240.json"})";
  CHECK_THROWS_AS(ScenarioSpec::from_json(Json::parse(siege_json(siege_map, "[" + crew + ", " + raid + "]")),
                                          *vanilla_pack()),
                  std::invalid_argument);
  CHECK_THROWS_AS(ScenarioSpec::from_json(
                      Json::parse(siege_json(R"({"generator": "killbox", "size": 60})", "[" + raid + ", " + crew + "]")),
                      *vanilla_pack()),
                  std::invalid_argument);
  // A map whose raid owns no emplacement refuses the crew at the build.
  const ScenarioSpec keep = ScenarioSpec::from_json(
      Json::parse(siege_json(R"({"map_file": "maps/large/eval/granite_keep_220.json"})", "[" + raid + ", " + crew + "]")),
      *vanilla_pack());
  CHECK_THROWS_AS(build(keep, 1), std::invalid_argument);
  const ScenarioSpec siege = ScenarioSpec::from_json(Json::parse(siege_json(siege_map, "[" + raid + ", " + crew + "]")),
                                                     *vanilla_pack());
  CHECK(siege.teams[1].squads[1].lord == SquadLord::ManTurrets);
}
