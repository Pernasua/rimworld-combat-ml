// The rwsim-map-1 loader: strict validation, the dihedral transforms and the
// sample fixture under data/maps.

#include <algorithm>
#include <set>
#include <stdexcept>

#include "arena_fixture.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/thing.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using scenario_test::Scene;

namespace {

Json fixture_json() { return scenario_test::read_json("data/maps/sample_base.json"); }

MapPlan fixture_plan() { return map_plan_from_json(fixture_json(), *scenario_test::vanilla_pack()); }

// The fixture with one thing appended.
Json with_thing(Json thing) {
  Json json = fixture_json();
  json.find("things")->push_back(std::move(thing));
  return json;
}

Json thing(std::string_view def, int x, int z, std::string_view stuff = {}) {
  Json out = Json::object();
  out.set("def", def);
  if (!stuff.empty()) out.set("stuff", stuff);
  out.set("x", x);
  out.set("z", z);
  out.set("faction", "neutral");
  return out;
}

std::set<Cell> cells_of(CellRect rect) {
  const std::vector<Cell> cells = rect.cells();
  return {cells.begin(), cells.end()};
}

}  // namespace

TEST_CASE("map file: the sample base loads with its things, terrain, roofs and zones") {
  const MapPlan plan = fixture_plan();
  CHECK_EQ(plan.name, "sample_base");
  CHECK(plan.size == IntVec2(30, 24));
  CHECK_EQ(plan.things.size(), 53u);
  CHECK_EQ(plan.terrain_at(Cell(3, 3))->def_name, "Gravel");
  CHECK_EQ(plan.terrain_at(Cell(0, 0))->def_name, "Soil");
  CHECK_EQ(plan.roof_at(Cell(12, 9))->def_name, "RoofConstructed");
  CHECK(plan.roof_at(Cell(5, 5)) == nullptr);
  REQUIRE(plan.zones.defender_cells.has_value());
  CHECK_EQ(plan.zones.defender_cells->size(), 6u);
  REQUIRE(plan.zones.attacker_edges.has_value());
  CHECK(*plan.zones.attacker_edges == std::vector<Rot4>({Rot4::west(), Rot4::north()}));
  CHECK(plan.zones.colony_center == Cell(14, 10));
  // The battery faces east, so its 1 x 2 footprint lies along x.
  const auto battery =
      std::ranges::find_if(plan.things, [](const PlannedThing& t) { return t.def->def_name == "Battery"; });
  REQUIRE(battery != plan.things.end());
  CHECK(occupied_rect(*battery) == CellRect(14, 13, 2, 1));
  // The writer and reader agree.
  CHECK(map_plan_from_json(map_plan_to_json(plan), *scenario_test::vanilla_pack()) == plan);
}

TEST_CASE("map file: the sample base materializes with factions, state and zones") {
  Scene s;
  const MapPlan plan = fixture_plan();
  const ArenaLayout layout = materialize_map(s.world, plan, scenario_test::owners_of(s));
  const Map& map = s.world.map();
  CHECK(map.size() == IntVec2(30, 24));
  CHECK_EQ(layout.things.size(), plan.things.size());
  CHECK_EQ(gen_grid::get_terrain(Cell(4, 4), map).def_name, "Gravel");
  CHECK(gen_grid::roofed(Cell(15, 12), map));
  // The front door is the colony's and closed, the back door held open.
  const Building* front = gen_grid::get_door(Cell(10, 10), map);
  const Building* back = gen_grid::get_door(Cell(19, 10), map);
  REQUIRE(front != nullptr);
  REQUIRE(back != nullptr);
  CHECK_EQ(front->faction, s.colony->id);
  CHECK(!front->door->hold_open);
  CHECK(back->door->hold_open);
  CHECK_EQ(back->stuff->def_name, "WoodLog");
  // hp_ratio 0.5 on a granite wall: Thing.MaxHitPoints is the stat rounded.
  const Building* damaged = gen_grid::get_edifice(Cell(10, 13), map);
  const Building* whole = gen_grid::get_edifice(Cell(10, 12), map);
  REQUIRE(damaged != nullptr);
  CHECK_EQ(damaged->hit_points, mathf::round_to_int(static_cast<float>(whole->hit_points) * 0.5f));
  CHECK(std::ranges::any_of(scenario_test::things_of(s.world, "PowerConduit"),
                            [](const Thing* thing) { return thing->spawned && thing->position == Cell(10, 13); }));
  // The turret: the colony's, powered, its barrel half full (fuelCapacity times 0.5).
  const std::vector<Thing*> turrets = scenario_test::things_of(s.world, "Turret_MiniTurret");
  REQUIRE(turrets.size() == 1u);
  const Building& turret = *as_building(*turrets[0]);
  CHECK_EQ(turret.faction, s.colony->id);
  CHECK(turret.power_on == std::optional<bool>(true));
  CHECK_NEAR(*turret.fuel, turret.def->comp_properties<CompProperties_Refuelable>()->fuel_capacity * 0.5f, 1e-4f);
  // The attacker's barricade belongs to the pirates, the oak to nobody.
  CHECK_EQ(scenario_test::things_of(s.world, "Barricade")[0]->faction, s.pirates->id);
  CHECK_EQ(scenario_test::things_of(s.world, "Plant_TreeOak")[0]->faction, kNoFaction);
  // Tagged things and zones.
  CHECK_EQ(layout.tagged_things.size(), 2u);
  CHECK_EQ(layout.defender_zone.size(), 6u);
  CHECK(layout.colony_center == Cell(14, 10));
  CHECK(layout.attacker_edges == std::vector<Rot4>({Rot4::west(), Rot4::north()}));
  for (const Cell c : layout.defender_zone) CHECK(gen_grid::standable(c, map));
  // The defenders are reached from the attacker edges through the doors only.
  const std::vector<Cell> edges = scenario_test::edge_cells(map, layout.attacker_edges);
  CHECK(scenario_test::all_reached(map, scenario_test::flood(map, edges, TraverseMode::PassDoors),
                                   layout.defender_zone));
  CHECK(!scenario_test::all_reached(map, scenario_test::flood(map, edges, TraverseMode::NoPassClosedDoors),
                                    layout.defender_zone));
}

TEST_CASE("map file: an open door spawns fully open, and held open it gives free passage") {
  Scene s;
  MapPlan plan = fixture_plan();
  // The fixture's two doors open: the front door closes on a friendly touch,
  // the back door is held open.
  for (PlannedThing& thing : plan.things) {
    if (thing.def->is_door()) thing.open = true;
  }
  CHECK(map_plan_from_json(map_plan_to_json(plan), *scenario_test::vanilla_pack()) == plan);
  const ArenaLayout layout = materialize_map(s.world, plan, scenario_test::owners_of(s));
  const Map& map = s.world.map();
  for (const Cell c : {Cell(10, 10), Cell(19, 10)}) {
    const Building& door = *gen_grid::get_door(c, map);
    // Building_Door.ExposeData: a door loaded open has ticksSinceOpen at
    // TicksToOpenNow, so it is fully open.
    CHECK(door.door->open);
    CHECK_EQ(door.door->ticks_since_open, ticks_to_open_now(s.world, door));
    CHECK_EQ(ticks_till_fully_opened(s.world, door), 0);
    CHECK(free_passage(s.world, door));
  }
  // Held open, the back door never closes: a pawn that cannot open doors
  // walks in through it.
  const Building& back = *gen_grid::get_door(Cell(19, 10), map);
  CHECK(!will_close_soon(s.world, back));
  const std::vector<Cell> edges = scenario_test::edge_cells(map, layout.attacker_edges);
  CHECK(scenario_test::all_reached(map, scenario_test::flood(map, edges, TraverseMode::NoPassClosedDoors),
                                   layout.defender_zone));
}

TEST_CASE("map file: a plan without zones derives them from the defender's buildings") {
  Scene s;
  MapPlan plan = fixture_plan();
  plan.zones = MapZones{};
  const ArenaLayout layout = materialize_map(s.world, plan, scenario_test::owners_of(s));
  // Every edge, the centre of the rect around the defender's buildings (the
  // storehouse from (7, 6) to (19, 15) with the sandbags and turret), and its
  // standable cells the edges reach.
  CHECK_EQ(layout.attacker_edges.size(), 4u);
  CHECK(layout.colony_center == CellRect::from_limits(7, 6, 19, 15).center_cell());
  CHECK(!layout.defender_zone.empty());
  for (const Cell c : layout.defender_zone) {
    CHECK(CellRect::from_limits(7, 6, 19, 15).contains(c));
    CHECK(gen_grid::standable(c, s.world.map()));
  }
  CHECK(std::ranges::find(layout.defender_zone, Cell(12, 9)) != layout.defender_zone.end());
}

TEST_CASE("map file: validation rejects unknown names, bad stuff, overlaps and misplaced state") {
  const DataPack& pack = *scenario_test::vanilla_pack();
  CHECK(map_plan_from_json(fixture_json(), pack).things.size() == 53u);
  // Unknown names and keys.
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("NoSuchWall", 1, 1)), pack), std::invalid_argument);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("Wall", 1, 1, "NoSuchStuff")), pack), std::invalid_argument);
  Json extra_key = fixture_json();
  extra_key.set("weather", "rain");
  CHECK_THROWS_AS(map_plan_from_json(extra_key, pack), std::invalid_argument);
  Json bad_thing_key = thing("Wall", 1, 1, "BlocksGranite");
  bad_thing_key.set("stack", 3);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(bad_thing_key), pack), std::invalid_argument);
  Json bad_faction = thing("Wall", 1, 1, "BlocksGranite");
  bad_faction.set("faction", "pirates");
  CHECK_THROWS_AS(map_plan_from_json(with_thing(bad_faction), pack), std::invalid_argument);
  // Stuff: a wall needs one of its categories, sandbags take fabric, a
  // generator takes none.
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("Wall", 1, 1)), pack), std::invalid_argument);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("Wall", 1, 1, "Cloth")), pack), std::invalid_argument);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("Sandbags", 1, 1, "BlocksGranite")), pack),
                  std::invalid_argument);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("ChemfuelPoweredGenerator", 1, 1, "Steel")), pack),
                  std::invalid_argument);
  // Overlaps: a second thing on a wall, a 2 x 2 generator over a wall corner;
  // out of bounds: a generator whose footprint passes the east edge.
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("Wall", 10, 6, "BlocksGranite")), pack), std::invalid_argument);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("ChemfuelPoweredGenerator", 9, 5)), pack),
                  std::invalid_argument);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("ChemfuelPoweredGenerator", 29, 1)), pack),
                  std::invalid_argument);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("Wall", 30, 1, "BlocksGranite")), pack), std::invalid_argument);
  // State on a def that has none of it, and a wall turned east.
  Json powered_wall = thing("Wall", 1, 1, "BlocksGranite");
  powered_wall.set("power_on", true);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(powered_wall), pack), std::invalid_argument);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("HiddenConduit", 10, 13)), pack), std::invalid_argument);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("PowerConduit", 16, 8)), pack), std::invalid_argument);
  Json fuelled_wall = thing("Wall", 1, 1, "BlocksGranite");
  fuelled_wall.set("fuel_ratio", 0.5);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(fuelled_wall), pack), std::invalid_argument);
  Json held_wall = thing("Wall", 1, 1, "BlocksGranite");
  held_wall.set("hold_open", true);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(held_wall), pack), std::invalid_argument);
  Json open_wall = thing("Wall", 1, 1, "BlocksGranite");
  open_wall.set("open", true);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(open_wall), pack), std::invalid_argument);
  Json broken = thing("Wall", 1, 1, "BlocksGranite");
  broken.set("hp_ratio", 1.5);
  CHECK_THROWS_AS(map_plan_from_json(with_thing(broken), pack), std::invalid_argument);
  Json turned = thing("Wall", 1, 1, "BlocksGranite");
  turned.set("rot", "east");
  CHECK_THROWS_AS(map_plan_from_json(with_thing(turned), pack), std::invalid_argument);
  // A pawn does not belong to a map.
  CHECK_THROWS_AS(map_plan_from_json(with_thing(thing("Human", 1, 1)), pack), std::invalid_argument);
  // Terrain and zones.
  Json twice = fixture_json();
  Json gravel = Json::object();
  gravel.set("x", 3);
  gravel.set("z", 3);
  gravel.set("def", "Sand");
  twice.find("terrain")->push_back(gravel);
  CHECK_THROWS_AS(map_plan_from_json(twice, pack), std::invalid_argument);
  Json off_map = fixture_json();
  off_map.find("zones")->set("colony_center", Json::parse(R"({"x": 40, "z": 1})"));
  CHECK_THROWS_AS(map_plan_from_json(off_map, pack), std::invalid_argument);
  Json format = fixture_json();
  format.set("format", "rwsim-map-2");
  CHECK_THROWS_AS(map_plan_from_json(format, pack), std::invalid_argument);
}

TEST_CASE("map file: the dihedral transforms map cells, sizes and rotations") {
  const IntVec2 size(30, 24);
  // Transform 1, a quarter turn clockwise: (x, z) to (z, 29 - x) on a 24 x 30 map.
  CHECK(transformed_size(size, 1) == IntVec2(24, 30));
  CHECK(transform_cell(Cell(0, 0), size, 1) == Cell(0, 29));
  CHECK(transform_cell(Cell(29, 23), size, 1) == Cell(23, 0));
  // Transform 2 is a half turn, transform 4 the mirror.
  CHECK(transform_cell(Cell(3, 5), size, 2) == Cell(26, 18));
  CHECK(transform_cell(Cell(3, 5), size, 4) == Cell(26, 5));
  // Mirror then a quarter turn: (3, 5) to (26, 5) to (5, 3).
  CHECK(transform_cell(Cell(3, 5), size, 5) == Cell(5, 3));
  // Facings: a quarter turn adds one, the mirror swaps east and west.
  CHECK(transform_rot(Rot4::north(), 1) == Rot4::east());
  CHECK(transform_rot(Rot4::east(), 4) == Rot4::west());
  CHECK(transform_rot(Rot4::north(), 4) == Rot4::north());
  CHECK(transform_rot(Rot4::east(), 5) == Rot4::north());
  // Inverses, checked on every cell of the map.
  for (int t = 0; t < kDihedralTransforms; ++t) {
    const int inverse = inverse_dihedral_transform(t);
    const IntVec2 turned = transformed_size(size, t);
    std::set<Cell> images;
    for (const Cell c : CellRect::whole_map(size).cells()) {
      const Cell image = transform_cell(c, size, t);
      CHECK(image.in_bounds(turned));
      images.insert(image);
      CHECK(transform_cell(image, turned, inverse) == c);
    }
    CHECK_EQ(images.size(), static_cast<std::size_t>(size.x * size.z));
    for (int r = 0; r < 4; ++r) {
      CHECK(transform_rot(transform_rot(Rot4(r), t), inverse) == Rot4(r));
      // A map edge turns with the facing that names it.
      for (const Cell c : CellRect::whole_map(size).edge_cells()) {
        CHECK_EQ(on_map_edge(transform_cell(c, size, t), turned, transform_rot(Rot4(r), t)),
                 on_map_edge(c, size, Rot4(r)));
      }
    }
  }
  CHECK_THROWS_AS(transform_cell(Cell(0, 0), size, 8), std::invalid_argument);
}

TEST_CASE("map file: the sample base under all eight transforms keeps its footprints, and the inverse restores it") {
  const MapPlan plan = fixture_plan();
  for (int t = 0; t < kDihedralTransforms; ++t) {
    const MapPlan turned = transform_map_plan(plan, t);
    validate_map_plan(turned);
    CHECK(turned.size == transformed_size(plan.size, t));
    REQUIRE(turned.things.size() == plan.things.size());
    for (std::size_t i = 0; i < plan.things.size(); ++i) {
      const PlannedThing& before = plan.things[i];
      const PlannedThing& after = turned.things[i];
      std::set<Cell> expected;
      for (const Cell c : occupied_rect(before).cells()) expected.insert(transform_cell(c, plan.size, t));
      CHECK(cells_of(occupied_rect(after)) == expected);
      // A rotatable def turns with the map; walls, doors and the generator
      // cannot rotate and keep facing north.
      const Rot4 rotation = before.def->rotatable ? transform_rot(before.rotation, t) : before.def->default_placing_rot;
      CHECK(after.rotation == rotation);
    }
    for (std::size_t i = 0; i < plan.zones.defender_cells->size(); ++i) {
      CHECK((*turned.zones.defender_cells)[i] == transform_cell((*plan.zones.defender_cells)[i], plan.size, t));
    }
    CHECK(transform_map_plan(turned, inverse_dihedral_transform(t)) == plan);

    // Each transform builds in the world, every thing on its cells.
    Scene s;
    const ArenaLayout layout = materialize_map(s.world, turned, scenario_test::owners_of(s));
    for (std::size_t i = 0; i < turned.things.size(); ++i) {
      const Thing& spawned = *s.world.find(layout.things[i]);
      CHECK(gen_adj::occupied_rect(spawned) == occupied_rect(turned.things[i]));
    }
    CHECK_EQ(layout.defender_zone.size(), 6u);
    CHECK(layout.colony_center == transform_cell(Cell(14, 10), plan.size, t));
    // The battery faces east on the original map; under the quarter turn it
    // lies along z.
    if (t == 1) {
      const auto battery = std::ranges::find_if(turned.things, [](const PlannedThing& p) {
        return p.def->def_name == "Battery";
      });
      CHECK(battery->rotation == Rot4::south());
      CHECK(occupied_rect(*battery).size() == IntVec2(1, 2));
    }
  }
}

TEST_CASE("map file: a scenario's map_file resolves under data and builds transformed") {
  CHECK(resolve_map_path("maps/sample_base.json", "/repo/data") ==
        std::filesystem::path("/repo/data/maps/sample_base.json"));
  CHECK(resolve_map_path("/abs/x.json", "/repo/data") == std::filesystem::path("/abs/x.json"));
  Scene s;
  MapSpec map;
  map.map_file = "maps/sample_base.json";
  map.dihedral_transform = 3;
  Rand rand = s.world.rand(rng_purpose::kArena, ThingId{0});
  const ArenaLayout layout =
      generate_arena(s.world, map, scenario_test::owners_of(s), rand, scenario_test::data_dir());
  CHECK(s.world.map().size() == IntVec2(24, 30));
  CHECK(!layout.mirrored);
  CHECK_EQ(rand.draws(), 0u);
  // West and north turn three quarters clockwise to south and west.
  CHECK(layout.attacker_edges == std::vector<Rot4>({Rot4::south(), Rot4::west()}));
}

TEST_CASE("map file: layered terrain and foundations round-trip and move together under all transforms") {
  Scene s;
  const auto& pack = *s.pack;
  const MapPlan plan = map_plan_from_json(Json::parse(R"({
    "format": "rwsim-map-1", "name": "Ship", "source": "test", "width": 10, "height": 12,
    "terrain": [{"x": 3, "z": 4, "def": "MetalTile"}, {"x": 7, "z": 3, "def": "WaterDeep"}],
    "foundations": [{"x": 3, "z": 4, "def": "Substructure"}, {"x": 7, "z": 3, "def": "Bridge"}]
  })"), pack);
  CHECK(map_plan_from_json(map_plan_to_json(plan), pack) == plan);
  for (int transform = 0; transform < kDihedralTransforms; ++transform) {
    const MapPlan moved = transform_map_plan(plan, transform);
    const Cell cell = transform_cell({3, 4}, plan.size, transform);
    CHECK_EQ(moved.terrain_at(cell)->def_name, "MetalTile");
    REQUIRE(moved.foundation_at(cell) != nullptr);
    CHECK_EQ(moved.foundation_at(cell)->def_name, "Substructure");
  }
  materialize_map(s.world, plan, scenario_test::owners_of(s));
  auto& grid = s.world.map().terrain_grid();
  CHECK_EQ(grid.terrain_at(Cell{3, 4})->def_name, "MetalTile");
  CHECK_EQ(grid.foundation_at(Cell{3, 4})->def_name, "Substructure");
  CHECK_EQ(grid.terrain_at(Cell{7, 3})->def_name, "Bridge");
  grid.remove_foundation({7, 3});
  CHECK_EQ(grid.terrain_at(Cell{7, 3})->def_name, "WaterDeep");
}

TEST_CASE("map file: orbital maps preserve their vacuum flag through placement and transforms") {
  Scene scene;
  Json data = fixture_json();
  data.set("in_vacuum", true);
  const MapPlan plan = map_plan_from_json(data, scene.world.pack());
  const MapPlan rotated = transform_map_plan(plan, 1);
  CHECK(map_plan_to_json(rotated).at("in_vacuum").as_bool());
  CHECK(map_plan_from_json(map_plan_to_json(rotated), scene.world.pack()) == rotated);
  materialize_map(scene.world, rotated, scenario_test::owners_of(scene));
  CHECK(scene.world.map().vacuum() != nullptr);
}

TEST_CASE("map file: materialize_map powers on validly connected buildings at tick 0") {
  Scene scene;
  scene.world.simulate_power_nets = true;
  Json data = Json::object();
  data.set("format", std::string(kMapFormat));
  data.set("name", "power_start_check");
  data.set("source", "test fixture");
  data.set("width", 40);
  data.set("height", 20);
  data.set("default_terrain", "Soil");
  data.set("terrain", Json::array());
  data.set("roofs", Json::array());
  Json things = Json::array();

  Json gen = thing("ChemfuelPoweredGenerator", 5, 10);
  gen.set("faction", "defender");
  gen.set("fuel_ratio", 1.0);
  things.push_back(std::move(gen));
  for (int x = 7; x <= 13; ++x) {
    Json wire = thing("PowerConduit", x, 10);
    wire.set("faction", "defender");
    things.push_back(std::move(wire));
  }
  Json connected_lamp = thing("StandingLamp", 13, 11);
  connected_lamp.set("faction", "defender");
  things.push_back(std::move(connected_lamp));

  Json explicit_off_lamp = thing("StandingLamp", 12, 11);
  explicit_off_lamp.set("faction", "defender");
  explicit_off_lamp.set("power_on", false);
  things.push_back(std::move(explicit_off_lamp));

  Json over_budget_sun = thing("SunLamp", 10, 12);
  over_budget_sun.set("faction", "defender");
  things.push_back(std::move(over_budget_sun));

  Json isolated_lamp = thing("StandingLamp", 32, 10);
  isolated_lamp.set("faction", "defender");
  things.push_back(std::move(isolated_lamp));

  data.set("things", std::move(things));
  const MapPlan plan = map_plan_from_json(data, scene.world.pack());
  materialize_map(scene.world, plan, scenario_test::owners_of(scene));

  const auto building_at = [&](Cell c) -> const Building& {
    for (const Thing* t : scene.world.map().lister_things().all_things()) {
      if (const Building* b = as_building(*t); b != nullptr && b->position == c) return *b;
    }
    throw std::runtime_error("missing building");
  };
  CHECK(building_at({5, 10}).power_on.value_or(false));
  CHECK(building_at({13, 11}).power_on.value_or(false));
  CHECK(!building_at({12, 11}).power_on.value_or(false));
  CHECK(!building_at({10, 12}).power_on.value_or(false));
  CHECK(!building_at({32, 10}).power_on.value_or(false));
}
