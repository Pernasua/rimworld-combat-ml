#include <array>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "rwsim/core/json.hpp"
#include "rwsim/tools/live_replay.hpp"
#include "tools_fixture.hpp"

using namespace rwsim;
using namespace rwsim::tools;
using namespace rwsim::tools_test;

namespace {

Json archive_at(std::string_view ruleset, std::string_view schema, const DataPack& defs) {
  Json archive = Json::parse(R"({
    "header":{"format":"sca-live-combat","version":1,"difficulty":"Rough","updateRate":1},
    "initial":{"tick":620,"map":{"width":12,"height":7,"buildings":[]},"pawns":[{
      "id":9981,"def":"Human","kind":"Colonist","faction":"PlayerColony","factionId":4,"side":0,
      "x":1,"z":3,"facing":1,"ageBiologicalTicks":108000000,"drafted":true,"fireAtWill":false,
      "skills":[{"def":"Shooting","level":12}],"apparel":[],"equipment":[],"inventory":[],
      "hediffs":[],"traits":[],"abilities":[],"genes":[]
    }]},
    "commands":[
      {"tick":621,"sequence":1,"pawnId":9981,"source":"player","kind":"job","phase":"started",
       "job":"Goto","targetX":9,"targetZ":3},
      {"tick":780,"sequence":2,"pawnId":9981,"source":"brain","kind":"observation","phase":"decision"}
    ],
    "observations":[
      {"tick":620,"pawns":[{"id":9981,"x":2}]},
      {"tick":623,"pawns":[{"id":9981,"x":2}]},
      {"tick":780,"pawns":[{"id":9981,"x":2}]}
    ],
    "outcome":{"tick":780}
  })");
  archive.find("header")->set("rimWorldVersion", defs.game_version());
  archive.find("header")->set("ruleset", ruleset);
  archive.find("header")->set("observationSchema", schema);
  Json cells = Json::array();
  for (int i = 0; i < 84; ++i) cells.push_back(Json::parse(R"({"terrain":"Soil","roof":null})"));
  archive.find("initial")->find("map")->set("cells", std::move(cells));
  return archive;
}

std::vector<Json> samples(const Json& archive, std::shared_ptr<const DataPack> defs) {
  std::stringstream output;
  replay_live_fight(archive, std::move(defs), output);
  std::vector<Json> records;
  for (std::string line; std::getline(output, line);) records.push_back(Json::parse(line));
  return records;
}

}  // namespace

TEST_CASE("live fight replay: recorded orders advance a reconstructed pawn at absolute ticks") {
  const auto defs = pack();
  const auto records = samples(archive_at("vanilla", "v4", *defs), defs);
  REQUIRE(records.size() >= 4);
  CHECK_EQ(records[0].at("tick").as_int(), 620);
  CHECK_EQ(records[0].at("pawns").at(0).at("id").as_int(), 9981);
  CHECK_EQ(records[0].at("pawns").at(0).at("x").as_int(), 1);
  CHECK_EQ(records[1].at("pawns").at(0).at("job").as_string(), "Goto");
  CHECK_EQ(records[2].at("tick").as_int(), 780);
  CHECK_EQ(records[2].at("pawns").at(0).at("x").as_int(), 9);
  CHECK_EQ(records[2].at("pawns").at(0).at("z").as_int(), 3);
  CHECK_EQ(records[2].at("decisions").at(0).at("observationSchema").as_string(), "v4");
  CHECK_EQ(records[2].at("decisions").at(0).at("observationChecksum").as_string().size(), 64);
  CHECK_EQ(records[2].at("decisions").at(0).at("observationFingerprint").as_string(),
           "78d0cb6a8a09f778becbf6582ba54cbdb5ed7d9f8334a0ed7cca3635c4d26f58");
  CHECK_EQ(records.back().at("type").as_string(), "coverage");
}

TEST_CASE("live fight replay: hediff aging follows captured pawn interval and phase") {
  const auto defs = pack();
  auto archive = archive_at("vanilla", "v4", *defs);
  auto& pawn = archive.find("initial")->find("pawns")->as_array().front();
  pawn.set("id", 740);
  pawn.set("updateRate", 3);
  pawn.set("tickDelta", 1);
  pawn.set("hediffs", Json::parse(R"([{"def":"Bite","partIndex":0,"severity":2,"ageTicks":5}])"));
  archive.set("commands", Json::parse(R"([{
    "tick":623,"sequence":1,"pawnId":740,"source":"game","timing":"between_ticks","kind":"updateRate","value":1
  }])"));
  archive.set("observations", Json::parse(R"([{"tick":621},{"tick":622},{"tick":623}])"));
  archive.find("outcome")->set("tick", 623);
  const auto records = samples(archive, defs);

  // Verse.Thing.DoTick. Pawn 740 is on the period-three hash tick at 622. Its one
  // pending tick at capture is consumed there with ticks 621 and 622. The camera
  // change makes the next interval take place on tick 623 itself.
  REQUIRE(records.size() == 5);
  const std::array expected_ages{5, 5, 8, 9};
  for (std::size_t index = 0; index < expected_ages.size(); ++index) {
    CHECK_EQ(records.at(index).at("pawns").at(0).at("hediffs").at(0).at("ageTicks").as_int(), expected_ages[index]);
  }
}

TEST_CASE("live fight replay: refuses a pack from a different game version") {
  const auto defs = pack();
  Json archive = archive_at("vanilla", "v4", *defs);
  archive.find("header")->set("rimWorldVersion", "0.0.0");
  CHECK_THROWS_AS(samples(archive, defs), std::invalid_argument);
}

TEST_CASE("live fight replay: restores Combat Extended ammunition and builds the CE observation") {
  const std::array<std::string, 1> overlays{"mods/combat_extended.json"};
  const auto defs = DataPack::load_set(data_dir() / "packs/vanilla.json", overlays);
  Json archive = archive_at("combat_extended", "v4_ce", *defs);
  auto& pawn = archive.find("initial")->find("pawns")->as_array().at(0);
  pawn.set("equipment", Json::parse(R"([{"id":773,"def":"Gun_AssaultRifle","quality":"Normal","hp":100}])"));
  pawn.set("ce", Json::parse(R"({
    "ammo":"Ammo_556x45mmNATO_FMJ","selectedAmmo":"Ammo_556x45mmNATO_AP","magazine":4,
    "suppression":20,"ticksUntilDecay":300,"aimMode":"Snapshot"
  })"));
  const auto records = samples(archive, defs);
  REQUIRE(records.size() >= 4);
  const auto& ce = records[0].at("pawns").at(0).at("ce");
  CHECK_EQ(ce.at("magazine").as_int(), 4);
  CHECK_EQ(ce.at("ammo").as_string(), "Ammo_556x45mmNATO_FMJ");
  CHECK_EQ(ce.at("selectedAmmo").as_string(), "Ammo_556x45mmNATO_AP");
  CHECK_EQ(ce.at("aimMode").as_string(), "Snapshot");
  CHECK_EQ(ce.at("suppression").as_float(), 20.0f);
  CHECK_EQ(records[2].at("decisions").at(0).at("observationSchema").as_string(), "v4_ce");
  CHECK_EQ(records[2].at("decisions").at(0).at("observationChecksum").as_string().size(), 64);
}

TEST_CASE("live fight replay: observes each recorded power schema") {
  const std::array<std::string, 1> overlays{"mods/combat_extended.json"};
  const auto ce = DataPack::load_set(data_dir() / "packs/vanilla.json", overlays);
  for (const auto& defs : {pack(), ce}) {
    const bool extended = defs->ruleset() == Ruleset::CombatExtended;
    const std::string_view ruleset = extended ? "combat_extended" : "vanilla";
    const std::string_view name = extended ? "v4_ce_power" : "v4_power";
    const auto records = samples(archive_at(ruleset, name, *defs), defs);
    const Json& frame = records.at(2).at("decisions").at(0);
    CHECK_EQ(frame.at("observationSchema").as_string(), name);
    CHECK_EQ(frame.at("observationChecksum").as_string().size(), 64);
  }
}

TEST_CASE("live fight replay: an unknown observation schema leaves physical replay available") {
  const auto defs = pack();
  auto archive = archive_at("vanilla", "future-schema", *defs);
  const auto records = samples(archive, defs);
  REQUIRE(records.size() >= 4);
  CHECK_EQ(records[2].at("pawns").at(0).at("x").as_int(), 9);
  CHECK_EQ(records[2].at("decisions").size(), 0u);
  CHECK_EQ(records.back().at("issues").at(0).at("field").as_string(), "observationChecksum");
}

TEST_CASE("live fight replay: restores a closed door and existing wounds before stepping") {
  const auto defs = pack();
  Json archive = archive_at("vanilla", "v4", *defs);
  auto& initial = *archive.find("initial");
  initial.find("map")->set("buildings", Json::parse(R"([{
    "id":8371,"def":"Door","stuff":"Steel","x":4,"z":3,"rotation":0,"hp":190,"open":false
  }])"));
  initial.find("pawns")->as_array().at(0).set("hediffs", Json::parse(R"([{
    "def":"Cut","partIndex":0,"severity":5,"ageTicks":10,"permanent":false
  }])"));
  const auto records = samples(archive, defs);
  const Json& door = records.at(0).at("buildings").at(0);
  CHECK_EQ(door.at("id").as_int(), 8371);
  CHECK_EQ(door.at("hp").as_int(), 190);
  CHECK(!door.at("open").as_bool());
  const Json& pawn = records.at(0).at("pawns").at(0);
  CHECK(pawn.at("pain").as_float() > 0.0f);
  CHECK(pawn.at("hp").as_float() < 1.0f);
  CHECK_EQ(pawn.at("hediffs").at(0).at("ageTicks").as_int(), 10);

  initial.find("pawns")->as_array().at(0).set("hediffs", Json::parse(R"([{
    "def":"Cut","partIndex":0,"severity":5,"ageTicks":10,"permanent":true,"painCategory":0
  }])"));
  const auto scar_records = samples(archive, defs);
  const Json& scarred = scar_records.at(0).at("pawns").at(0);
  CHECK_EQ(scarred.at("pain").as_float(), 0.0f);
  CHECK_EQ(scarred.at("hp").as_float(), 1.0f);
}

TEST_CASE("live fight replay: a recorded power transition lets a turret fire") {
  const auto defs = pack();
  auto archive = archive_at("vanilla", "v4", *defs);
  auto& map = *archive.find("initial")->find("map");
  map.set("factions", Json::parse(R"([
    {"id":4,"def":"PlayerColony","isPlayer":true,"hostileTo":[5]},
    {"id":5,"def":"Pirate","hostileTo":[4]}
  ])"));
  map.set("buildings", Json::parse(R"([{
    "id":513,"def":"Turret_MiniTurret","factionId":5,"stuff":"Steel","x":9,"z":3,"powerOn":false,"fuel":60
  }])"));
  archive.set("commands", Json::parse(R"([
    {"tick":680,"sequence":1,"kind":"buildingPower","source":"game","timing":"between_ticks",
     "actorId":513,"powerOn":true}
  ])"));
  Json readings = Json::array();
  for (int tick = 621; tick <= 750; ++tick) {
    Json reading = Json::object();
    reading.set("tick", tick);
    readings.push_back(std::move(reading));
  }
  archive.set("observations", std::move(readings));
  archive.find("outcome")->set("tick", 750);
  const auto records = samples(archive, defs);
  bool launched_when_powered = false;
  for (const auto& record : records) {
    if (record.at("type").as_string() != "sample") continue;
    const bool powered = record.at("tick").as_int() >= 680;
    CHECK_EQ(record.at("buildings").at(0).at("powerOn").as_bool(), powered);
    for (const auto& projectile : record.at("projectiles").as_array()) {
      if (projectile.at("launcherId").as_int() != 513) continue;
      CHECK(powered);
      launched_when_powered = true;
    }
  }
  CHECK(launched_when_powered);
}

TEST_CASE("live fight replay: recorded sunlight reaches the first path step before a job replacement") {
  const auto defs = pack();
  auto archive = archive_at("vanilla", "v4", *defs);
  archive.find("header")->set("map", Json::parse(R"({"skyGlow":0})"));
  auto& cells = archive.find("initial")->find("map")->find("cells")->as_array();
  // Daylight lets an adult with MoveSpeed 4.6 cross the concrete in 14 ticks.
  cells[3 * 12 + 1].set("terrain", "Concrete");
  cells[4 * 12 + 1].set("terrain", "Concrete");
  auto& pawns = archive.find("initial")->find("pawns")->as_array();
  pawns[0].set("fireAtWill", true);
  pawns[0].set("equipment", Json::parse(R"([{"id":65,"def":"Gun_BoltActionRifle"}])"));
  pawns.push_back(Json::parse(R"({
    "id":550,"def":"Human","kind":"Mercenary_Gunner","faction":"Pirate","factionId":5,"side":1,
    "x":9,"z":3,"ageBiologicalTicks":108000000,
    "equipment":[{"id":551,"def":"Gun_BoltActionRifle"}]
  })"));
  archive.set("commands", Json::parse(R"([
    {"tick":621,"sequence":1,"kind":"job","phase":"started","timing":"pawn_tick","source":"vanilla",
     "pawnId":9981,"job":"Goto","targetX":1,"targetZ":4},
    {"tick":622,"sequence":2,"kind":"mapConditions","timing":"between_ticks","source":"game",
     "skyGlow":1,"weatherMoveSpeedMultiplier":1,"weatherAccuracyMultiplier":1},
    {"tick":636,"sequence":3,"kind":"job","phase":"started","timing":"pawn_tick","source":"vanilla",
     "pawnId":9981,"job":"Wait_Combat","expiryInterval":100,
     "pawnX":1,"pawnZ":4,"nextX":1,"nextZ":4,"pathMoving":false,"pathPending":false}
  ])"));
  archive.set("observations", Json::parse(R"([{"tick":623},{"tick":624},{"tick":635},{"tick":636},{"tick":637}])"));
  archive.find("outcome")->set("tick", 637);
  const auto records = samples(archive, defs);
  REQUIRE(records.size() == 7);
  const auto pawn_at = [&](std::size_t index) -> const Json& { return records.at(index).at("pawns").at(0); };
  CHECK_EQ(pawn_at(3).at("z").as_int(), 3);
  CHECK_EQ(pawn_at(4).at("z").as_int(), 4);
  CHECK_EQ(pawn_at(4).at("job").as_string(), "Wait_Combat");
  // The 102-tick bolt-action warmup starts from Wait's init toil on arrival,
  // then the pawn's stance ticks once during this same Pawn.Tick.
  CHECK_EQ(pawn_at(4).at("stanceTicks").as_int(), 101);
  // Path pickup faces north before crossing. The post-tick visual update
  // applies each turn after that tick's sampled state.
  CHECK_EQ(pawn_at(1).at("facing").as_int(), Rot4::east().as_int());
  CHECK_EQ(pawn_at(2).at("facing").as_int(), Rot4::north().as_int());
  CHECK_EQ(pawn_at(4).at("facing").as_int(), Rot4::north().as_int());
  CHECK_EQ(pawn_at(5).at("facing").as_int(), Rot4::east().as_int());
}

TEST_CASE("live fight replay: export_scenario_blueprint builds deterministic map and pawns") {
  const auto defs = pack();
  const auto scenario_path = data_dir() / "scenarios/duel_cover.json";
  const Json bp_a = export_scenario_blueprint(scenario_path, 1, defs, data_dir());
  const Json bp_b = export_scenario_blueprint(scenario_path, 1, defs, data_dir());
  CHECK_EQ(bp_a.dump(), bp_b.dump());
  CHECK_EQ(bp_a.at("name").as_string(), "duel_cover");
  CHECK_EQ(bp_a.at("seed").as_int(), 1);
  CHECK_EQ(bp_a.at("pawns").as_array().size(), 2u);
  CHECK(bp_a.at("map").at("width").as_int() > 0);
  CHECK(bp_a.at("map").at("factions").as_array().size() >= 2u);
}

TEST_CASE("live fight replay: lock_stochastic emits shotChecks and dump_decisions writes observations") {
  const auto defs = pack();
  auto archive = archive_at("vanilla", "v4_power", *defs);
  auto& pawns = archive.find("initial")->find("pawns")->as_array();
  pawns[0].set("fireAtWill", true);
  pawns[0].set("equipment", Json::parse(R"([{"id":65,"def":"Gun_AssaultRifle"}])"));
  pawns.push_back(Json::parse(R"({
    "id":550,"def":"Human","kind":"Mercenary_Gunner","faction":"Pirate","factionId":5,"side":1,
    "x":9,"z":3,"ageBiologicalTicks":108000000,"drafted":false,"fireAtWill":false,
    "skills":[{"def":"Shooting","level":6}],"apparel":[],"equipment":[],"inventory":[],
    "hediffs":[],"traits":[],"abilities":[],"genes":[]
  })"));
  archive.find("initial")->find("map")->set("factions", Json::parse(R"([
    {"id":4,"def":"PlayerColony","isPlayer":true,"hostileTo":[5]},
    {"id":5,"def":"Pirate","hostileTo":[4]}
  ])"));
  archive.set("commands", Json::parse(R"([
    {"tick":621,"sequence":1,"pawnId":9981,"source":"brain","kind":"observation","phase":"decision",
     "timing":"after_pawns","action":{"kind":"continue","argument":-1,"target":-1,"destination":-1}},
    {"tick":621,"sequence":2,"pawnId":9981,"source":"player","kind":"job","phase":"started",
     "timing":"after_pawns","job":"AttackStatic","targetId":550,"targetX":9,"targetZ":3}
  ])"));
  archive.set("observations", Json::parse(R"([{"tick":621},{"tick":622}])"));
  archive.find("outcome")->set("tick", 622);

  const auto dump_path = std::filesystem::temp_directory_path() / "rwsim_test_live_replay_decs.jsonl";
  std::filesystem::remove(dump_path);
  std::stringstream output;
  LiveReplayOptions opts;
  opts.lock_stochastic = true;
  opts.dump_decisions_path = dump_path;
  replay_live_fight(archive, defs, output, opts);

  std::vector<Json> records;
  for (std::string line; std::getline(output, line);) records.push_back(Json::parse(line));
  REQUIRE(records.size() >= 3);
  CHECK(records.back().at("stochasticLocked").as_bool());

  std::ifstream dumped(dump_path);
  std::string line;
  REQUIRE(static_cast<bool>(std::getline(dumped, line)));
  const Json dec = Json::parse(line);
  CHECK_EQ(dec.at("tick").as_int(), 621);
  CHECK_EQ(dec.at("pawnId").as_int(), 9981);
  CHECK_EQ(dec.at("observationSchema").as_string(), "v4_power");
  CHECK(!dec.at("featuresB64").as_string().empty());
  CHECK(!dec.at("actionMaskB64").as_string().empty());
  std::filesystem::remove(dump_path);
}
