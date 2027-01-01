// rwsim-scenario-1: the library scenarios, the canonical writer and strict
// validation.

#include <stdexcept>
#include <string>

#include "arena_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;

namespace {

Json library_json(std::string_view name) {
  return scenario_test::read_json("data/scenarios/" + std::string(name) + ".json");
}

ScenarioSpec parse(const Json& json) { return ScenarioSpec::from_json(json, *scenario_test::vanilla_pack()); }

// The duel with one edit applied to its JSON.
template <class Edit>
Json duel_with(Edit&& edit) {
  Json json = library_json("duel_pistols");
  edit(json);
  return json;
}

Json& team(Json& json, std::size_t t) { return json.find("teams")->as_array()[t]; }
Json& squad(Json& json, std::size_t t, std::size_t s) { return team(json, t).find("squads")->as_array()[s]; }
Json& first_pawn(Json& json, std::size_t t) { return squad(json, t, 0).find("pawns")->as_array()[0]; }

}  // namespace

TEST_CASE("scenario spec: every library scenario parses and writes back member for member") {
  for (const std::string_view name : kLibraryScenarios) {
    const Json json = library_json(name);
    const ScenarioSpec spec = parse(json);
    CHECK_EQ(spec.name, std::string(name));
    CHECK(spec.to_json() == json);
    CHECK(parse(spec.to_json()) == spec);
  }
}

TEST_CASE("scenario spec: optional combat mods round trip independently") {
  for (const auto options : {R"({"simple_sidearms":true})", R"({"run_and_gun":true})",
                             R"({"simple_sidearms":true,"run_and_gun":true})"}) {
    const Json document = duel_with([&](Json& j) { j.set("options", Json::parse(options)); });
    CHECK(parse(document).to_json() == document);
  }
  const Json off = duel_with([](Json& j) {
    j.set("options", Json::parse(R"({"simple_sidearms":false,"run_and_gun":false})"));
  });
  CHECK(parse(off).to_json() == library_json("duel_pistols"));
}

TEST_CASE("scenario spec: defaults fill what a canonical document leaves out") {
  const ScenarioSpec duel = parse(library_json("duel_pistols"));
  REQUIRE(duel.map.generator.has_value());
  CHECK(*duel.map.generator == ArenaGenerator::Open);
  CHECK(duel.map.mirror);
  CHECK(duel.map.terrain == TerrainSpec{});
  CHECK_EQ(duel.map.terrain.base, "Soil");
  CHECK_EQ(duel.options.timeout_ticks, 10800);
  CHECK_EQ(duel.options.update_rate_ticks, 1);
  CHECK_EQ(duel.options.difficulty, "Rough");
  CHECK_EQ(duel.teams[0].squads[0].control, "vanilla");
  CHECK(duel.teams[0].squads[0].lord == SquadLord::AssaultColony);
  CHECK(!duel.teams[0].squads[0].drafted);
  CHECK(duel.teams[0].squads[0].hostility_response == HostilityResponseMode::Flee);
  CHECK(!duel.teams[1].squads[0].drafted);
  CHECK(!duel.raid.has_value());
  CHECK_EQ(defending_team(duel, *scenario_test::vanilla_pack()), -1);
  CHECK_EQ(raid_team(duel), -1);

  const ScenarioSpec walls = parse(library_json("squad_2v2_walls"));
  CHECK_EQ(walls.map.door_count, 2);
  CHECK(!walls.map.defended);
  CHECK_NEAR(walls.map.cover_density, 0.02f, 0.0f);
  const ScenarioSpec rooms = parse(library_json("squad_4v4_rooms"));
  CHECK_EQ(rooms.map.room_count, 3);
  CHECK_EQ(rooms.map.door_count, 1);

  const ScenarioSpec killbox = parse(library_json("raid_killbox_8v5"));
  CHECK(!killbox.map.mirror);
  REQUIRE(killbox.raid.has_value());
  CHECK(killbox.raid->groups == RaidGroups::Random);
  CHECK(killbox.raid->can_timeout_or_flee);
  CHECK(killbox.raid->edges.empty());
  // Past the raid's give-up timer (LordJob_AssaultColony, at most 38000).
  CHECK_EQ(killbox.options.timeout_ticks, 40000);
  CHECK_EQ(defending_team(killbox, *scenario_test::vanilla_pack()), 0);
  CHECK_EQ(attacking_team(killbox, *scenario_test::vanilla_pack()), 1);
  CHECK_EQ(killbox.teams[0].squads[1].pawns[0].weapon_stuff, "Steel");

  // A raid on a defended walls_and_doors arena: the colonists stand on its
  // defender side.
  const ScenarioSpec raid = parse(library_json("raid_6_vs_4_colonists"));
  CHECK(raid.map.defended);
  CHECK(raid.map.mirror);
  CHECK(raid.teams[0].side == TeamSide::Defender);
  CHECK(has_defender_zone(raid.map));
  CHECK(!has_defender_zone(walls.map));
  CHECK_EQ(defending_team(raid, *scenario_test::vanilla_pack()), 0);
  CHECK_EQ(raid_team(raid), 1);
  CHECK(raid.raid->edges == std::vector<Rot4>{Rot4::east()});
  const ScenarioSpec bunker = parse(library_json("raid_bunker_6v4"));
  CHECK(bunker.raid->groups == RaidGroups::One);
  CHECK_NEAR(bunker.teams[0].squads[0].pawns[0].vip_value, 0.5f, 0.0f);
}

TEST_CASE("scenario spec: every optional field parses and writes back") {
  const Json json = Json::parse(R"({
    "format": "rwsim-scenario-1",
    "name": "everything",
    "map": {"generator": "trees", "size": 55, "tree_density": 0.2, "mirror": false,
            "terrain": {"base": "Gravel", "patches": [{"def": "Mud", "share": 0.1}]}},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "MeleeWeapon_Knife", "weapon_stuff": "Plasteel",
                    "vip_value": 2.5}],
         "lord": "defend_point", "control": "policy", "drafted": true, "hostility_response": "attack"}]},
      {"faction": "Pirate", "side": "edge", "squads": [
        {"points": 350.5, "lord": "assault_colony", "control": "bot:rush"},
        {"points": 120.25, "lord": "assault_colony"}]},
      {"faction": "OutlanderCivil", "side": "east", "squads": [{"pawns": [{"kind": "Town_Guard"}],
                                                                 "lord": "exit_map_best"}]},
      {"faction": "TribeRough", "side": "east", "squads": [
        {"pawns": [{"kind": "Tribal_Warrior"}], "lord": "stage_then_attack", "stage_cell": {"x": 50, "z": 10}}]}],
    "raid": {"groups": "one", "can_timeout_or_flee": false, "points": 470.75, "edges": ["north", "east"]},
    "options": {"seed": 1234567, "timeout_ticks": 600, "update_rate_ticks": 15, "difficulty": "Hard",
                "threat_scale": 1.5}
  })");
  const ScenarioSpec spec = parse(json);
  CHECK(spec.to_json() == json);
  CHECK(*spec.map.generator == ArenaGenerator::Trees);
  CHECK(!spec.map.mirror);
  CHECK_EQ(spec.map.terrain.base, "Gravel");
  CHECK(*spec.teams[1].squads[0].points == 350.5f);
  CHECK(*spec.teams[3].squads[0].stage_cell == Cell(50, 10));
  CHECK_EQ(spec.teams[1].squads[0].control, "bot:rush");
  CHECK(spec.teams[0].squads[0].lord == SquadLord::DefendPoint);
  CHECK(spec.teams[0].squads[0].hostility_response == HostilityResponseMode::Attack);
  CHECK(spec.teams[1].squads[0].hostility_response == HostilityResponseMode::Flee);
  CHECK(spec.teams[2].squads[0].lord == SquadLord::ExitMapBest);
  CHECK(spec.raid->groups == RaidGroups::One);
  CHECK(!spec.raid->can_timeout_or_flee);
  CHECK(spec.raid->edges == std::vector<Rot4>({Rot4::north(), Rot4::east()}));
  CHECK_EQ(spec.options.seed, 1234567u);
  CHECK_EQ(spec.options.update_rate_ticks, 15);
  CHECK_EQ(defending_team(spec, *scenario_test::vanilla_pack()), 0);
  CHECK_EQ(attacking_team(spec, *scenario_test::vanilla_pack()), 1);
  // A map file source.
  const Json file = Json::parse(R"({"format": "rwsim-scenario-1", "name": "file",
    "map": {"map_file": "maps/sample_base.json", "dihedral_transform": 6},
    "teams": [{"faction": "PlayerColony", "side": "defender",
               "squads": [{"pawns": [{"kind": "Colonist"}], "lord": "none"}]},
              {"faction": "Pirate", "side": "edge",
               "squads": [{"pawns": [{"kind": "Pirate"}], "lord": "assault_colony"}]}],
    "raid": {}})");
  const ScenarioSpec from_file = parse(file);
  CHECK(from_file.to_json() == file);
  CHECK(!from_file.map.generator.has_value());
  CHECK_EQ(from_file.map.dihedral_transform, 6);
}

TEST_CASE("scenario spec: unknown keys, unknown names and inconsistent fields throw") {
  const auto rejects = [](const Json& json) { CHECK_THROWS_AS(parse(json), std::invalid_argument); };
  CHECK(parse(library_json("duel_pistols")).teams.size() == 2u);
  // Unknown keys at each level.
  rejects(duel_with([](Json& j) { j.set("weather", "rain"); }));
  rejects(duel_with([](Json& j) { j.find("map")->set("walls", 3); }));
  rejects(duel_with([](Json& j) { team(j, 0).set("color", "red"); }));
  rejects(duel_with([](Json& j) { squad(j, 0, 0).set("formation", "line"); }));
  rejects(duel_with([](Json& j) { first_pawn(j, 0).set("armor", "Apparel_FlakVest"); }));
  rejects(duel_with([](Json& j) { j.set("options", Json::parse(R"({"speed": 3})")); }));
  rejects(duel_with([](Json& j) { j.set("options", Json::parse(R"({"simple_sidearms":"true"})")); }));
  rejects(duel_with([](Json& j) { j.set("options", Json::parse(R"({"run_and_gun":1})")); }));
  rejects(duel_with([](Json& j) { j.set("format", "rwsim-scenario-2"); }));
  // Unknown def names.
  rejects(duel_with([](Json& j) { team(j, 1).set("faction", "Pirates"); }));
  rejects(duel_with([](Json& j) { first_pawn(j, 0).set("kind", "Colonists"); }));
  rejects(duel_with([](Json& j) { first_pawn(j, 0).set("weapon", "Gun_Raygun"); }));
  rejects(duel_with([](Json& j) { j.set("options", Json::parse(R"({"difficulty": "Nightmare"})")); }));
  rejects(duel_with([](Json& j) {
    j.find("map")->set("terrain", Json::parse(R"({"patches": [{"def": "Lava", "share": 0.1}]})"));
  }));
  // Weapons: not a weapon, stuff missing, stuff given to a weapon without stuff.
  rejects(duel_with([](Json& j) { first_pawn(j, 0).set("weapon", "Steel"); }));
  rejects(duel_with([](Json& j) { first_pawn(j, 0).set("weapon", "MeleeWeapon_Knife"); }));
  rejects(duel_with([](Json& j) {
    first_pawn(j, 0).set("weapon", "MeleeWeapon_Knife");
    first_pawn(j, 0).set("weapon_stuff", "WoodLog");
  }));
  rejects(duel_with([](Json& j) { first_pawn(j, 0).set("weapon_stuff", "Steel"); }));
  // Map parameters.
  rejects(duel_with([](Json& j) { j.find("map")->set("size", 39); }));
  rejects(duel_with([](Json& j) { j.find("map")->set("size", 101); }));
  rejects(duel_with([](Json& j) { j.find("map")->set("generator", "maze"); }));
  rejects(duel_with([](Json& j) { j.find("map")->set("cover_density", 0.1); }));
  rejects(duel_with([](Json& j) { j.find("map")->set("dihedral_transform", 1); }));
  rejects(duel_with([](Json& j) { j.find("map")->set("map_file", "maps/sample_base.json"); }));
  rejects(duel_with([](Json& j) {
    j.find("map")->set("generator", "rooms");
    j.find("map")->set("room_count", max_room_count(40) + 1);
  }));
  rejects(duel_with([](Json& j) { j.find("map")->set("generator", "killbox"); }));
  // Squads, lords, control and drafting.
  rejects(duel_with([](Json& j) { squad(j, 1, 0).set("points", 200.5); }));
  rejects(duel_with([](Json& j) { squad(j, 1, 0).set("stage_cell", Json::parse(R"({"x": 1, "z": 1})")); }));
  rejects(duel_with([](Json& j) { squad(j, 1, 0).set("lord", "stage_then_attack"); }));
  rejects(duel_with([](Json& j) {
    squad(j, 1, 0).set("lord", "stage_then_attack");
    squad(j, 1, 0).set("stage_cell", Json::parse(R"({"x": 40, "z": 1})"));
  }));
  rejects(duel_with([](Json& j) { squad(j, 1, 0).set("lord", "siege"); }));
  rejects(duel_with([](Json& j) { squad(j, 1, 0).set("control", "bot:"); }));
  rejects(duel_with([](Json& j) { squad(j, 1, 0).set("control", "human"); }));
  rejects(duel_with([](Json& j) { squad(j, 1, 0).set("drafted", true); }));
  rejects(duel_with([](Json& j) { squad(j, 1, 0).set("hostility_response", "attack"); }));
  rejects(duel_with([](Json& j) { squad(j, 0, 0).set("hostility_response", "fight"); }));
  rejects(duel_with([](Json& j) { squad(j, 1, 0).set("pawns", Json::array()); }));
  rejects(duel_with([](Json& j) { first_pawn(j, 0).set("vip_value", -1.0); }));
  // Teams and sides.
  rejects(duel_with([](Json& j) { j.find("teams")->as_array().pop_back(); }));
  rejects(duel_with([](Json& j) { team(j, 0).set("side", "defender"); }));
  // defended is walls_and_doors' alone, and its defender side needs it.
  rejects(duel_with([](Json& j) { j.find("map")->set("defended", true); }));
  rejects(duel_with([](Json& j) {
    j.find("map")->set("generator", "walls_and_doors");
    team(j, 0).set("side", "defender");
  }));
  CHECK(parse(duel_with([](Json& j) {
          j.find("map")->set("generator", "walls_and_doors");
          j.find("map")->set("defended", true);
          team(j, 0).set("side", "defender");
        })).map.defended);
  rejects(duel_with([](Json& j) { team(j, 1).set("side", "edge"); }));
  rejects(duel_with([](Json& j) { j.set("raid", Json::object()); }));
  rejects(duel_with([](Json& j) {
    team(j, 1).set("side", "edge");
    j.set("raid", Json::object());
    squad(j, 1, 0).set("lord", "defend_point");
  }));
  rejects(duel_with([](Json& j) {
    Json squads = team(j, 0).at("squads");
    for (int i = 0; i < 4; ++i) squads.push_back(squads.at(0));
    team(j, 0).set("squads", squads);
  }));
  rejects(duel_with([](Json& j) { j.set("options", Json::parse(R"({"update_rate_ticks": 16})")); }));
  rejects(duel_with([](Json& j) { j.set("options", Json::parse(R"({"seed": -1})")); }));
  // RaidStrategyWorker_StageThenAttack keeps LordJob_StageThenAttack's canTimeoutFlee.
  rejects(duel_with([](Json& j) {
    team(j, 1).set("side", "edge");
    j.set("raid", Json::parse(R"({"can_timeout_or_flee": false})"));
    squad(j, 1, 0).set("lord", "stage_then_attack");
    squad(j, 1, 0).set("stage_cell", Json::parse(R"({"x": 30, "z": 20})"));
  }));
  // A raid base needs a defender team.
  Json killbox = library_json("raid_killbox_8v5");
  killbox.find("map")->set("mirror", true);
  rejects(killbox);
  Json undefended = library_json("raid_killbox_8v5");
  team(undefended, 0).set("side", "west");
  rejects(undefended);
}

TEST_CASE("scenario spec: a scenario file that does not parse names its path") {
  const std::filesystem::path missing = test::source_path("data/scenarios/no_such_scenario.json");
  CHECK_THROWS(load_scenario_file(missing, *scenario_test::vanilla_pack()));
  const ScenarioSpec spec = load_scenario_file(test::source_path("data/scenarios/duel_cover.json"),
                                               *scenario_test::vanilla_pack());
  CHECK(*spec.map.generator == ArenaGenerator::ScatteredCover);
}
