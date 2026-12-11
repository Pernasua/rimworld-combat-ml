// The procedural arenas: standable zones, reachability with doors closed,
// mirroring, the raid bases' structures and determinism.

#include <algorithm>
#include <array>
#include <cstdlib>
#include <memory>
#include <string>

#include "arena_fixture.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/thing.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using scenario_test::Scene;

namespace {

constexpr std::array<ArenaGenerator, 8> kGenerators{
    ArenaGenerator::Open,       ArenaGenerator::ScatteredCover, ArenaGenerator::WallsAndDoors,
    ArenaGenerator::Rooms,      ArenaGenerator::Chokepoint,     ArenaGenerator::Trees,
    ArenaGenerator::Killbox,    ArenaGenerator::BunkerBreach};
constexpr std::array<int, 3> kSizes{40, 70, 100};

// The spec's defaults for a generator, as a canonical document would give them.
MapSpec map_spec(ArenaGenerator generator, int size, bool mirror = true) {
  Json json = Json::object();
  json.set("generator", generator_name(generator));
  json.set("size", size);
  if (!is_raid_generator(generator)) json.set("mirror", mirror);
  Json doc = Json::parse(R"({"format": "rwsim-scenario-1", "name": "probe", "teams": [
    {"faction": "PlayerColony", "side": "defender", "squads": [{"pawns": [{"kind": "Colonist"}], "lord": "none"}]},
    {"faction": "Pirate", "side": "east", "squads": [{"pawns": [{"kind": "Pirate"}], "lord": "assault_colony"}]}]})");
  doc.set("map", json);
  if (!is_raid_generator(generator)) doc.find("teams")->as_array()[0].set("side", "west");
  return ScenarioSpec::from_json(doc, *scenario_test::vanilla_pack()).map;
}

struct Built {
  std::unique_ptr<Scene> scene;
  ArenaLayout layout;
};

Built build(const MapSpec& map, std::uint64_t seed) {
  Built built{std::make_unique<Scene>(seed), {}};
  Rand rand = built.scene->world.rand(rng_purpose::kArena, ThingId{0});
  built.layout = generate_arena(built.scene->world, map, scenario_test::owners_of(*built.scene), rand,
                                scenario_test::data_dir());
  return built;
}

std::string label(ArenaGenerator generator, int size) {
  return std::string(generator_name(generator)) + " " + std::to_string(size);
}

// def, stuff and faction of each thing in a cell, in the cell's order.
std::vector<std::string> cell_things(const Map& map, Cell c) {
  std::vector<std::string> out;
  for (const Thing* thing : map.thing_grid().things_list_at(c)) {
    out.push_back(thing->def->def_name + "/" + (thing->stuff != nullptr ? thing->stuff->def_name : "") + "/" +
                  std::to_string(thing->faction));
  }
  return out;
}

}  // namespace

TEST_CASE("arena: every generator at sizes 40, 70 and 100 leaves standable zones reachable with doors closed") {
  for (const ArenaGenerator generator : kGenerators) {
    for (const int size : kSizes) {
      const Built built = build(map_spec(generator, size), 5);
      const Map& map = built.scene->world.map();
      const ArenaLayout& layout = built.layout;
      CHECK(map.size() == IntVec2(size, size));
      // The side zones are whole: six columns of standable cells.
      CHECK_EQ(layout.west_zone.size(), static_cast<std::size_t>(kSideZoneDepth * size));
      CHECK_EQ(layout.east_zone.size(), static_cast<std::size_t>(kSideZoneDepth * size));
      std::vector<Cell> placement = layout.west_zone;
      placement.insert(placement.end(), layout.east_zone.begin(), layout.east_zone.end());
      placement.insert(placement.end(), layout.defender_zone.begin(), layout.defender_zone.end());
      for (const Cell c : placement) CHECK(gen_grid::standable(c, map));
      // Every placement cell reaches every other with the doors closed, for a
      // pawn that passes doors (it opens or bashes them).
      const std::vector<bool> reached = scenario_test::flood(map, {layout.west_zone[0]}, TraverseMode::PassDoors);
      if (!scenario_test::all_reached(map, reached, placement)) test::fail(__FILE__, __LINE__, label(generator, size));
      // The same through world's reachability for the far corners.
      const TraverseParms parms = TraverseParms::for_mode(TraverseMode::PassDoors);
      CHECK(map.reachability().can_reach(layout.west_zone.front(), LocalTarget(layout.east_zone.back()),
                                         PathEndMode::OnCell, parms));
      if (is_raid_generator(generator)) {
        CHECK(!layout.defender_zone.empty());
        CHECK(layout.colony_center.is_valid());
        CHECK(map.reachability().can_reach(layout.east_zone.front(), LocalTarget(layout.defender_zone.back()),
                                           PathEndMode::OnCell, parms));
      } else {
        CHECK(layout.defender_zone.empty());
      }
    }
  }
}

TEST_CASE("arena: a mirrored arena equals its reflection cell for cell") {
  for (const ArenaGenerator generator : kGenerators) {
    if (is_raid_generator(generator)) continue;
    for (const int size : {40, 41, 70, 100}) {
      const Built built = build(map_spec(generator, size), 9);
      CHECK(built.layout.mirrored);
      const Map& map = built.scene->world.map();
      int mismatches = 0;
      for (const Cell c : CellRect::whole_map(map.size()).cells()) {
        const Cell mirror(size - 1 - c.x, c.z);
        if (map.terrain_grid().terrain_at(c) != map.terrain_grid().terrain_at(mirror) ||
            map.roof_grid().roof_at(c) != map.roof_grid().roof_at(mirror) ||
            cell_things(map, c) != cell_things(map, mirror)) {
          ++mismatches;
        }
      }
      if (mismatches != 0) test::fail(__FILE__, __LINE__, label(generator, size) + " is not mirrored");
    }
  }
  // Without mirror the east half is laid out with its own draws.
  const Built unmirrored = build(map_spec(ArenaGenerator::ScatteredCover, 60, false), 9);
  CHECK(!unmirrored.layout.mirrored);
  const Map& map = unmirrored.scene->world.map();
  int differences = 0;
  for (const Cell c : CellRect::whole_map(map.size()).cells()) {
    if (cell_things(map, c) != cell_things(map, Cell(59 - c.x, c.z))) ++differences;
  }
  CHECK(differences > 0);
}

TEST_CASE("arena: a defended walls_and_doors line has sandbagged slits beside its doors and defenders behind them") {
  for (const int size : kSizes) {
    for (const bool mirror : {true, false}) {
      MapSpec spec = map_spec(ArenaGenerator::WallsAndDoors, size, mirror);
      spec.defended = true;
      const Built built = build(spec, 13);
      const Map& map = built.scene->world.map();
      const ArenaLayout& layout = built.layout;
      const std::string name = label(ArenaGenerator::WallsAndDoors, size) + (mirror ? " mirrored" : "");
      CHECK(layout.attacker_edges == std::vector<Rot4>{Rot4::east()});
      REQUIRE(!layout.defender_zone.empty());
      // Every defender cell stands right behind a sandbag of the east line,
      // whose doors are two or three rows away.
      const int line_x = layout.defender_zone.front().x + 1;
      CHECK(line_x > size / 2);
      for (const Cell c : layout.defender_zone) {
        CHECK_EQ(c.x, line_x - 1);
        CHECK(gen_grid::standable(c, map));
        bool sandbag = false;
        for (const Thing* thing : map.thing_grid().things_list_at(Cell(line_x, c.z))) {
          sandbag = sandbag || thing->def->def_name == "Sandbags";
        }
        if (!sandbag) test::fail(__FILE__, __LINE__, name + ": a defender cell is not behind a sandbag");
        int nearest_door = size;
        for (int z = 0; z < size; ++z) {
          const Building* door = map.edifice_grid()[Cell(line_x, z)];
          if (door != nullptr && door->door.has_value()) nearest_door = std::min(nearest_door, std::abs(z - c.z));
        }
        CHECK(nearest_door == 2 || nearest_door == 3);
      }
      CHECK(layout.colony_center.x == line_x - 1);
      // The line is whole: wall, door or sandbag in every row.
      for (int z = 0; z < size; ++z) {
        if (map.thing_grid().things_list_at(Cell(line_x, z)).empty()) {
          test::fail(__FILE__, __LINE__, name + ": the line has a gap");
        }
      }
      // The raid reaches the defenders from the east edge through the slits,
      // even with the doors closed to it.
      const std::vector<Cell> edges = scenario_test::edge_cells(map, layout.attacker_edges);
      CHECK(scenario_test::all_reached(map, scenario_test::flood(map, edges, TraverseMode::NoPassClosedDoors),
                                       layout.defender_zone));
    }
  }
  // Without defended the arena is the skirmish one: no defender zone.
  CHECK(build(map_spec(ArenaGenerator::WallsAndDoors, 60), 13).layout.defender_zone.empty());
}

TEST_CASE("arena: the generators place what their parameters ask for") {
  // walls_and_doors: a wall line per half with door_count steel doors each, at most.
  const Built walls = build(map_spec(ArenaGenerator::WallsAndDoors, 50), 3);
  CHECK_EQ(scenario_test::things_of(walls.scene->world, "Door").size(), 4u);
  // rooms: room_count rooms per half, each roofed with at least one door.
  const Built rooms = build(map_spec(ArenaGenerator::Rooms, 60), 3);
  CHECK_EQ(scenario_test::things_of(rooms.scene->world, "Door").size(), 4u);
  int roofed = 0;
  for (const Cell c : CellRect::whole_map(IntVec2(60, 60)).cells()) {
    roofed += gen_grid::roofed(c, rooms.scene->world.map());
  }
  CHECK(roofed >= 4 * 9);
  // chokepoint: the middle wall leaves one three-cell gap.
  const Built choke = build(map_spec(ArenaGenerator::Chokepoint, 41), 3);
  int gap = 0;
  for (int z = 0; z < 41; ++z) gap += gen_grid::get_edifice(Cell(20, z), choke.scene->world.map()) == nullptr;
  CHECK_EQ(gap, 3);
  // trees: oaks only in the field, none in the side zones.
  const Built trees = build(map_spec(ArenaGenerator::Trees, 40), 3);
  const std::vector<Thing*> oaks = scenario_test::things_of(trees.scene->world, "Plant_TreeOak");
  CHECK(oaks.size() > 20u);
  for (const Thing* oak : oaks) {
    CHECK(oak->position.x >= kSideZoneDepth + 1 && oak->position.x <= 40 - kSideZoneDepth - 2);
  }
  // scattered_cover: chunks are nobody's, sandbags and walls the defender's.
  const Built cover = build(map_spec(ArenaGenerator::ScatteredCover, 40), 3);
  const std::vector<Thing*> chunks = scenario_test::things_of(cover.scene->world, "ChunkGranite");
  const std::vector<Thing*> bags = scenario_test::things_of(cover.scene->world, "Sandbags");
  CHECK(!chunks.empty());
  CHECK(!bags.empty());
  for (const Thing* chunk : chunks) CHECK_EQ(chunk->faction, kNoFaction);
  for (const Thing* bag : bags) CHECK_EQ(bag->faction, cover.scene->colony->id);
}

TEST_CASE("arena: the killbox has its funnel, firing line, turrets, power and weak flank") {
  for (const int size : kSizes) {
    const Built built = build(map_spec(ArenaGenerator::Killbox, size), 21);
    World& world = built.scene->world;
    const Map& map = world.map();
    const ArenaLayout& layout = built.layout;
    const FactionId defender = built.scene->colony->id;
    // The funnel: a corridor of standable cells walled on both sides, ending
    // in the one-cell gap that is the melee-block choke.
    REQUIRE(layout.features.funnel.size() >= 6u);
    REQUIRE(layout.features.chokes.size() == 1u);
    CHECK(layout.features.funnel.back() == layout.features.chokes[0]);
    for (const Cell c : layout.features.funnel) {
      CHECK(gen_grid::standable(c, map));
      CHECK(gen_grid::impassable(c + Cell(0, 1), map));
      CHECK(gen_grid::impassable(c + Cell(0, -1), map));
    }
    // With every door closed the funnel is the only way in: the attacker
    // edges reach the defenders without passing a door, and walling the
    // choke cuts them off.
    const std::vector<Cell> edges = scenario_test::edge_cells(map, layout.attacker_edges);
    CHECK(scenario_test::all_reached(map, scenario_test::flood(map, edges, TraverseMode::NoPassClosedDoors),
                                     layout.defender_zone));
    // The firing line: standable cells behind sandbags or barricades.
    REQUIRE(!layout.features.firing_line.empty());
    int sandbags = 0;
    for (const Cell c : layout.features.firing_line) {
      CHECK(gen_grid::standable(c, map));
      const Building* cover = gen_grid::get_first_building(c + Cell(-1, 0), map);
      REQUIRE(cover != nullptr);
      CHECK(cover->def->def_name == "Sandbags" || cover->def->def_name == "Barricade");
      sandbags += cover->def->def_name == "Sandbags";
    }
    CHECK(sandbags > 0);
    // Turrets of the defender, powered and fuelled.
    const std::vector<Thing*> turrets = scenario_test::things_of(world, "Turret_MiniTurret");
    CHECK(turrets.size() >= 2u);
    for (const Thing* turret : turrets) {
      const Building& b = *as_building(*turret);
      CHECK_EQ(b.faction, defender);
      CHECK(b.power_on == std::optional<bool>(true));
      CHECK(*b.fuel > 0.0f);
    }
    // Every door is the defender's; the walls too.
    for (const Thing* door : scenario_test::things_of(world, "Door")) CHECK_EQ(door->faction, defender);
    for (const Thing* wall : scenario_test::things_of(world, "Wall")) CHECK_EQ(wall->faction, defender);
    // Power and flammable structures inside the base, under the roof.
    const std::vector<Thing*> generators = scenario_test::things_of(world, "ChemfuelPoweredGenerator");
    REQUIRE(generators.size() == 1u);
    CHECK(has_power_trader(*generators[0]->def));
    CHECK(gen_grid::roofed(generators[0]->position, map));
    CHECK(scenario_test::things_of(world, "Battery").size() == 2u);
    CHECK(generators[0]->def->stat_base("Flammability", 0.0f) > 0.0f);
    int wooden = 0;
    for (const Thing* wall : scenario_test::things_of(world, "Wall")) wooden += wall->stuff->def_name == "WoodLog";
    CHECK(wooden >= 5);
    CHECK(layout.tagged_things.size() == 3u);
    // The weak flank: wooden walls with fewer hit points than granite ones,
    // and a wooden back door.
    REQUIRE(layout.features.breach_points.size() == 6u);
    const Building* granite = gen_grid::get_edifice(layout.features.funnel.back() + Cell(0, 1), map);
    int weak_walls = 0;
    int back_doors = 0;
    for (const Cell c : layout.features.breach_points) {
      const Building* b = gen_grid::get_edifice(c, map);
      REQUIRE(b != nullptr);
      CHECK_EQ(b->stuff->def_name, "WoodLog");
      if (b->def->def_name == "Wall") {
        ++weak_walls;
        CHECK(b->hit_points < granite->hit_points);
      } else {
        ++back_doors;
        CHECK(b->def->is_door());
      }
    }
    CHECK_EQ(weak_walls, 5);
    CHECK_EQ(back_doors, 1);
  }
}

TEST_CASE("arena: walling the killbox choke closes the base to a pawn that does not open doors") {
  const Built built = build(map_spec(ArenaGenerator::Killbox, 40), 21);
  World& world = built.scene->world;
  Thing& plug = make_thing(world, &world.pack().get<ThingDef>("Wall"), &world.pack().get<ThingDef>("BlocksGranite"));
  spawn(world, plug, built.layout.features.chokes[0]);
  const std::vector<Cell> edges = scenario_test::edge_cells(world.map(), built.layout.attacker_edges);
  const std::vector<bool> reached = scenario_test::flood(world.map(), edges, TraverseMode::NoPassClosedDoors);
  for (const Cell c : built.layout.defender_zone) {
    CHECK(!reached[static_cast<std::size_t>(world.map().cell_indices().cell_to_index(c))]);
  }
  // Through the doors (bashed or opened) the base stays open.
  CHECK(scenario_test::all_reached(world.map(), scenario_test::flood(world.map(), edges, TraverseMode::PassDoors),
                                   built.layout.defender_zone));
}

TEST_CASE("arena: the bunker has held-open defender doors at room corners, cover inside, exposed power and turrets") {
  for (const int size : kSizes) {
    const Built built = build(map_spec(ArenaGenerator::BunkerBreach, size), 13);
    World& world = built.scene->world;
    const Map& map = world.map();
    const ArenaLayout& layout = built.layout;
    const FactionId defender = built.scene->colony->id;
    const std::vector<Thing*> doors = scenario_test::things_of(world, "Door");
    // Two or three rooms by two: (columns - 1) * 2 + columns inner doors and two outside.
    CHECK((doors.size() == 6u || doors.size() == 9u));
    for (const Thing* door : doors) CHECK_EQ(door->faction, defender);
    CHECK_EQ(layout.features.breach_points.size(), 2u);
    for (const Cell c : layout.features.breach_points) CHECK_EQ(gen_grid::get_door(c, map)->stuff->def_name, "Steel");
    // Every door sits at a room corner: one of its neighbours along the wall
    // is a corner or junction, a wall cell with a wall across.
    const auto is_wall = [&](Cell c) { return gen_grid::get_edifice(c, map) != nullptr; };
    for (const Cell c : layout.features.chokes) {
      REQUIRE(gen_grid::get_door(c, map) != nullptr);
      const bool vertical = is_wall(c + Cell(0, 1)) && is_wall(c + Cell(0, -1));
      const Cell along = vertical ? Cell(0, 1) : Cell(1, 0);
      const Cell across = vertical ? Cell(1, 0) : Cell(0, 1);
      bool corner = false;
      for (const Cell n : {c + along, c - along}) {
        corner = corner || (is_wall(n) && (is_wall(n + across) || is_wall(n - across)));
      }
      CHECK(corner);
    }
    // Every door stands open and held open, as colonists leave the doors of
    // a base they move through: a pawn that cannot open the defender's doors
    // walks into every room (free passage), and the fight reaches inside.
    for (const Thing* door : doors) {
      CHECK(as_building(*door)->door->open);
      CHECK(as_building(*door)->door->hold_open);
      CHECK(free_passage(world, *as_building(*door)));
    }
    const std::vector<Cell> edges = scenario_test::edge_cells(map, layout.attacker_edges);
    const std::vector<bool> open = scenario_test::flood(map, edges, TraverseMode::NoPassClosedDoors);
    CHECK(scenario_test::all_reached(map, open, layout.defender_zone));
    // Rooms are roofed; sandbags inside, the defender's.
    for (const Cell c : layout.defender_zone) CHECK(gen_grid::roofed(c, map));
    const std::vector<Thing*> sandbags = scenario_test::things_of(world, "Sandbags");
    CHECK(sandbags.size() >= 8u);
    for (const Thing* bag : sandbags) CHECK(gen_grid::roofed(bag->position, map));
    // Power and turrets outside, under open sky, the defender's.
    for (const std::string_view name : {"ChemfuelPoweredGenerator", "Battery", "Turret_MiniTurret"}) {
      const std::vector<Thing*> things = scenario_test::things_of(world, name);
      CHECK(!things.empty());
      for (const Thing* thing : things) {
        CHECK(!gen_grid::roofed(thing->position, map));
        CHECK_EQ(thing->faction, defender);
      }
    }
    const Cell beside_turret = scenario_test::things_of(world, "Turret_MiniTurret")[0]->position + Cell(1, 0);
    CHECK(open[static_cast<std::size_t>(map.cell_indices().cell_to_index(beside_turret))]);
  }
}

TEST_CASE("arena: the same spec and seed build the same map, another seed another") {
  for (const ArenaGenerator generator : kGenerators) {
    const MapSpec map = map_spec(generator, 60);
    const auto plan_for = [&](std::uint64_t seed) {
      const Scene scene(seed);
      Rand rand = scene.world.rand(rng_purpose::kArena, ThingId{0});
      return generate_arena_plan(*scenario_test::vanilla_pack(), map, rand);
    };
    CHECK(plan_for(1) == plan_for(1));
    if (plan_for(1) == plan_for(2)) {
      test::fail(__FILE__, __LINE__, std::string(generator_name(generator)) + " ignores the seed");
    }
    // The built worlds agree thing for thing.
    const Built a = build(map, 4);
    const Built b = build(map, 4);
    REQUIRE(a.scene->world.things().size() == b.scene->world.things().size());
    for (std::size_t i = 0; i < a.scene->world.things().size(); ++i) {
      const Thing& x = *a.scene->world.things()[i];
      const Thing& y = *b.scene->world.things()[i];
      CHECK(x.def == y.def && x.stuff == y.stuff && x.position == y.position && x.rotation == y.rotation &&
            x.hit_points == y.hit_points && x.faction == y.faction);
    }
  }
}

TEST_CASE("arena: a generated plan writes to rwsim-map-1 and reads back") {
  const Scene scene(8);
  Rand rand = scene.world.rand(rng_purpose::kArena, ThingId{0});
  MapPlan plan = generate_arena_plan(*scenario_test::vanilla_pack(), map_spec(ArenaGenerator::Killbox, 50), rand);
  const MapPlan read = map_plan_from_json(map_plan_to_json(plan), *scenario_test::vanilla_pack());
  CHECK(!plan.features.funnel.empty());
  plan.features = ArenaFeatures{};
  CHECK(read == plan);
}
