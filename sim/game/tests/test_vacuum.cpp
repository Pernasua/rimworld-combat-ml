#include "game_fixture.hpp"

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/world/vacuum_grid.hpp"

using namespace rwsim;
using namespace rwsim::game_test;

namespace {

Building& build(Fight& fight, std::string_view name, Cell cell, const ThingDef* stuff = nullptr) {
  auto& thing = *as_building(make_thing(fight.world, &fight.def(name), stuff));
  thing.faction = fight.colony->id;
  fight.sim.spawn(thing, cell);
  return thing;
}

void pressure_room(Fight& fight, CellRect rect) {
  const auto* roof = &fight.pack->get<RoofDef>("RoofConstructed");
  for (Cell cell : rect.cells()) {
    fight.map->roof_grid().set_roof(cell, roof);
    if (cell.x == rect.min_x || cell.x == rect.max_x || cell.z == rect.min_z || cell.z == rect.max_z) {
      build(fight, "Wall", cell, &fight.def("Steel"));
    }
  }
}

}  // namespace

TEST_CASE("vacuum: a hull breach vents one compartment while a sealed neighbor stays breathable") {
  Fight fight({25, 17});
  fight.map->enable_vacuum();
  pressure_room(fight, CellRect(4, 5, 11, 7));
  for (int z = 6; z < 11; ++z) {
    if (z != 8) build(fight, "Wall", {9, z}, &fight.def("Steel"));
  }
  Building& airlock = build(fight, "Autodoor", {9, 8}, &fight.def("Steel"));
  fight.sim.start();
  CHECK_EQ(vacuum_at(*fight.map, {6, 8}), 0.0f);
  CHECK_EQ(vacuum_at(*fight.map, {12, 8}), 0.0f);
  REQUIRE(vacuum_at(*fight.map, {3, 8}) == 1.0f);
  Building* hull = fight.map->edifice_grid()[Cell{4, 8}];
  REQUIRE(hull != nullptr);
  destroy(fight.world, *hull);
  fight.sim.run(250);
  CHECK_EQ(vacuum_at(*fight.map, {6, 8}), 1.0f);
  CHECK_EQ(vacuum_at(*fight.map, {12, 8}), 0.0f);
  toggle_hold_open(fight.world, airlock);
  start_manual_open_by(fight.world, airlock);
  fight.sim.run(1000);
  CHECK(vacuum_at(*fight.map, {12, 8}) > kVacuumExposureThreshold);
}

TEST_CASE("vacuum: a complete suit prevents the exposure and burns of an unprotected pawn") {
  Fight fight({25, 17});
  fight.map->enable_vacuum();
  Pawn& bare = fight.spawn_human(fight.colony, {7, 8});
  Pawn& suited = fight.spawn_human(fight.colony, {12, 8});
  bare.drafted = true;
  suited.drafted = true;
  fight.wear(suited, "Apparel_Vacsuit");
  fight.wear(suited, "Apparel_VacsuitHelmet");
  fight.sim.start();
  fight.sim.run(420);
  const auto& exposure = fight.pack->get<HediffDef>("VacuumExposure");
  const auto& burn = fight.pack->get<HediffDef>("VacuumBurn");
  CHECK(health::has_hediff(bare, exposure));
  CHECK(health::has_hediff(bare, burn));
  CHECK(!health::has_hediff(suited, exposure));
  CHECK(!health::has_hediff(suited, burn));
}

TEST_CASE("vacuum: a powered barrier seals without blocking traversal, and a pump restores air after a leak") {
  SimulationSettings settings;
  settings.simulate_power_nets = false;
  Fight fight({25, 17}, 7, settings);
  fight.map->enable_vacuum();
  pressure_room(fight, CellRect(4, 5, 11, 7));
  for (int z = 6; z < 11; ++z) {
    if (z != 8) build(fight, "Wall", {9, z}, &fight.def("Steel"));
  }
  Building& barrier = build(fight, "VacBarrier", {9, 8});
  Building& pump = build(fight, "OxygenPump", {12, 8});
  barrier.power_on = true;
  pump.power_on = false;
  fight.map->roof_grid().set_roof({6, 8}, nullptr);
  fight.sim.start();
  CHECK(free_passage(fight.world, barrier));
  fight.sim.run(250);
  CHECK_EQ(vacuum_at(*fight.map, {6, 8}), 1.0f);
  CHECK_EQ(vacuum_at(*fight.map, {12, 8}), 0.0f);
  barrier.power_on = false;
  fight.sim.run(1000);
  const float leaked = vacuum_at(*fight.map, {12, 8});
  REQUIRE(leaked > kVacuumExposureThreshold);
  barrier.power_on = true;
  fight.sim.run(500);
  CHECK_NEAR(vacuum_at(*fight.map, {12, 8}), leaked, 0.001f);
  pump.power_on = true;
  fight.sim.run(2500);
  CHECK_EQ(vacuum_at(*fight.map, {12, 8}), 0.0f);
}

TEST_CASE("vacuum: destroying a gravship foundation leaves open space and exposes the compartment") {
  Fight fight({25, 17});
  fight.map->enable_vacuum();
  pressure_room(fight, CellRect(4, 5, 8, 7));
  const Cell breach{7, 8};
  auto& terrain = fight.map->terrain_grid();
  terrain.set_terrain(breach, &fight.pack->get<TerrainDef>("Space"));
  terrain.set_foundation(breach, &fight.pack->get<TerrainDef>("Substructure"));
  terrain.set_terrain(breach, &fight.pack->get<TerrainDef>("SterileTile"));
  fight.sim.start();
  CHECK_EQ(vacuum_at(*fight.map, {8, 8}), 0.0f);
  terrain.notify_foundation_destroyed(fight.world, breach);
  fight.sim.run(250);
  CHECK_EQ(terrain.terrain_at(breach)->def_name, "Space");
  CHECK_EQ(vacuum_at(*fight.map, {8, 8}), 1.0f);
}

TEST_CASE("vacuum: losing the live power source vents life support and hurts only unprotected crew") {
  Fight fight({25, 17});
  fight.map->enable_vacuum();
  pressure_room(fight, CellRect(8, 5, 6, 6));
  destroy(fight.world, *fight.map->edifice_grid()[Cell{13, 8}]);
  Building& barrier = build(fight, "VacBarrier", {13, 8});
  Building& pump = build(fight, "OxygenPump", {10, 7});
  Building& generator = build(fight, "WoodFiredGenerator", {16, 8});
  generator.fuel = 40.0f;
  barrier.power_on = true;
  pump.power_on = true;
  for (int x = 10; x <= 16; ++x) build(fight, "PowerConduit", {x, 8});

  Pawn& bare = fight.spawn_human(fight.colony, {9, 8});
  Pawn& suited = fight.spawn_human(fight.colony, {11, 8});
  auto& mech = *as_pawn(make_thing(fight.world, &fight.def("Mech_Militor")));
  mech.kind_def = &fight.pack->get<PawnKindDef>("Mech_Militor");
  mech.faction = fight.colony->id;
  fight.sim.spawn(mech, {12, 8});
  bare.drafted = true;
  suited.drafted = true;
  fight.wear(suited, "Apparel_Vacsuit");
  fight.wear(suited, "Apparel_VacsuitHelmet");
  fight.sim.start();
  fight.sim.run(300);
  REQUIRE(barrier.power_on.value_or(false));
  REQUIRE(pump.power_on.value_or(false));
  CHECK_EQ(vacuum_at(*fight.map, bare.position), 0.0f);

  destroy(fight.world, generator);
  fight.sim.run(500);
  CHECK(!barrier.power_on.value_or(false));
  CHECK(!pump.power_on.value_or(false));
  REQUIRE(vacuum_at(*fight.map, bare.position) > kVacuumExposureThreshold);
  fight.sim.run(400);
  const auto& exposure = fight.pack->get<HediffDef>("VacuumExposure");
  const auto& burn = fight.pack->get<HediffDef>("VacuumBurn");
  CHECK(health::has_hediff(bare, exposure));
  CHECK(health::has_hediff(bare, burn));
  for (const Pawn* pawn : {&suited, &mech}) {
    CHECK(!health::has_hediff(*pawn, exposure));
    CHECK(!health::has_hediff(*pawn, burn));
  }
}

TEST_CASE("vacuum: an exposed and undrafted pawn seeks a breathable room") {
  Fight fight({32, 21});
  fight.map->enable_vacuum();
  pressure_room(fight, CellRect(12, 7, 8, 7));
  destroy(fight.world, *fight.map->edifice_grid()[Cell{12, 10}]);
  build(fight, "Door", {12, 10}, &fight.def("Steel"));
  Pawn& pawn = fight.spawn_human(fight.colony, {9, 10});
  fight.sim.start();
  health::adjust_severity(fight.world, pawn, fight.pack->get<HediffDef>("VacuumExposure"), 0.25f);
  bool sought_oxygen = false;
  for (int i = 0; i < 250 && !sought_oxygen; ++i) {
    fight.sim.tick();
    sought_oxygen = pawn.ai.cur_job && pawn.ai.cur_job->def == &fight.job("GotoOxygenatedArea");
  }
  REQUIRE(sought_oxygen);
  CHECK(vacuum_at(*fight.map, pawn.ai.cur_job->target_a.cell_of()) < kVacuumExposureThreshold);
}

TEST_CASE("vacuum: custom humanlikes use body tags and combine innate, gene and hediff resistance") {
  Json document = Json::parse(io::read_file(test::source_path("data/packs/vanilla.json")));
  Json& defs = *document.find("defs");
  Json alien = *std::ranges::find_if(defs.at("ThingDef").as_array(), [](const Json& entry) {
    return entry.at("defName").as_string() == "Human";
  });
  alien.set("defName", "FixtureAlien");
  alien.find("race")->set("body", "FixtureQuadruped");
  alien.find("race")->set("baseBodySize", "2.3");
  alien.find("statBases")->set("VacuumResistance", "0.2");
  defs.find("ThingDef")->push_back(alien);
  alien.set("defName", "FixtureAndroid");
  alien.find("race")->set("fleshType", "FixtureSynthetic");
  defs.find("ThingDef")->push_back(std::move(alien));
  defs.find("FleshTypeDef")->push_back(Json::parse(R"({"defName":"FixtureSynthetic","isOrganic":"False"})"));
  defs.find("BodyPartDef")->push_back(Json::parse(R"({"defName":"FixtureCranium","tags":["ConsciousnessSource"]})"));
  defs.find("BodyPartDef")->push_back(Json::parse(R"({"defName":"FixtureLeg","tags":["MovingLimbCore"]})"));
  defs.find("BodyDef")->push_back(Json::parse(R"({"defName":"FixtureQuadruped","corePart":{"def":"Torso","parts":[
    {"def":"FixtureCranium","coverage":"0.2"},{"def":"FixtureLeg","coverage":"0.1"},{"def":"FixtureLeg","coverage":"0.1"},
    {"def":"FixtureLeg","coverage":"0.1"},{"def":"FixtureLeg","coverage":"0.1"}]}})"));
  defs.find("HediffDef")->push_back(Json::parse(R"({"defName":"FixturePressureTreatment",
    "hediffClass":"HediffWithComps","stages":[{"statOffsets":{"VacuumResistance":"0.11"}}]})"));
  Fight fight(DataPack::load(document), {20, 18}, 7);
  const auto spawn_race = [&](const char* race, Cell position) -> Pawn& {
    Pawn& pawn = *as_pawn(make_thing(fight.world, &fight.def(race)));
    pawn.kind_def = &fight.pack->get<PawnKindDef>("Colonist");
    pawn.faction = fight.colony->id;
    pawn.age_biological_ticks = 25LL * ticks::kPerYear;
    fight.sim.spawn(pawn, position);
    return pawn;
  };
  Pawn& pawn = spawn_race("FixtureAlien", {5, 6});
  Pawn& android = spawn_race("FixtureAndroid", {7, 6});
  fight.sim.start();
  CHECK(health::has_head(pawn));
  CHECK_NEAR(health::capacity_level(fight.world, pawn, fight.pack->get<PawnCapacityDef>("Moving")), 1.0f, 0.001f);
  CHECK_NEAR(vacuum_resistance(pawn), 0.2f, 0.001f);
  CHECK_EQ(vacuum_resistance(android), 1.0f);
  CHECK_EQ(fight.world.stats->stat_value(android, fight.pack->get<StatDef>("VacuumResistance"), true), 1.0f);
  CHECK(!harmed_by_vacuum(android));

  pawn.genes.push_back(GeneRecord{.def = &fight.pack->get<GeneDef>("VacuumResistance_Partial")});
  health::adjust_severity(fight.world, pawn, fight.pack->get<HediffDef>("FixturePressureTreatment"), 1.0f);
  CHECK_NEAR(vacuum_resistance(pawn), 0.76f, 0.001f);
  CHECK(harmed_by_vacuum(pawn));
  CHECK(!concerned_by_vacuum(pawn));
  fight.wear(pawn, "Apparel_VacsuitHelmet");
  CHECK(!harmed_by_vacuum(pawn));
}
