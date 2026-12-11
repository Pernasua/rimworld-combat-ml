// The blueprint converter's sample: data/maps/samples/imported_prefab_base.json,
// written by tools/maps/import_blueprint.py from the PrefabDef in
// tools/maps/testdata/prefab_outpost.xml with the default 12-cell margin. The
// C++ loader is the canonical check of rwsim-map-1, so the converted map must
// load, survive every dihedral transform and build a World.

#include <algorithm>
#include <set>
#include <string_view>

#include "arena_fixture.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/thing.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using scenario_test::Scene;

namespace {

MapPlan imported_plan() {
  return load_map_file(test::source_path("data/maps/samples/imported_prefab_base.json"),
                       *scenario_test::vanilla_pack());
}

const PlannedThing& first_of(const MapPlan& plan, std::string_view def_name) {
  const auto it = std::ranges::find_if(plan.things, [&](const PlannedThing& t) { return t.def->def_name == def_name; });
  REQUIRE(it != plan.things.end());
  return *it;
}

std::size_t count_of(const MapPlan& plan, std::string_view def_name) {
  return static_cast<std::size_t>(
      std::ranges::count_if(plan.things, [&](const PlannedThing& t) { return t.def->def_name == def_name; }));
}

std::set<Cell> cells_of(CellRect rect) {
  const std::vector<Cell> cells = rect.cells();
  return {cells.begin(), cells.end()};
}

}  // namespace

TEST_CASE("imported map: the converted prefab outpost loads with the converter's placements") {
  const MapPlan plan = imported_plan();
  // The 18 x 14 prefab with 12 cells of margin on each side.
  CHECK(plan.size == IntVec2(42, 38));
  CHECK_EQ(plan.things.size(), 85u);
  CHECK_EQ(count_of(plan, "PowerConduit"), 9u);
  CHECK_EQ(count_of(plan, "Wall"), 59u);
  CHECK_EQ(count_of(plan, "Sandbags"), 7u);
  CHECK(plan.zones == MapZones{});
  // The west door at prefab (0, 6), moved by the margin.
  const PlannedThing& door = first_of(plan, "Door");
  CHECK(door.position == Cell(12, 18));
  CHECK_EQ(door.stuff->def_name, "Steel");
  CHECK(door.owner == MapOwner::Defender);
  // The battery turned clockwise lies along x; the generator cannot rotate and faces north.
  CHECK(occupied_rect(first_of(plan, "Battery")) == CellRect(23, 23, 2, 1));
  CHECK(occupied_rect(first_of(plan, "ChemfuelPoweredGenerator")) == CellRect(26, 22, 2, 2));
  CHECK_EQ(first_of(plan, "Battery").value_tag, "high_value");
  // The rotated power block: its generator lands on prefab cells (12..13, 5..6) and its
  // battery, turned to face south, on (11, 5..6).
  const auto block_generator = std::ranges::find_if(plan.things, [](const PlannedThing& t) {
    return t.def->def_name == "ChemfuelPoweredGenerator" && t.position == Cell(24, 17);
  });
  REQUIRE(block_generator != plan.things.end());
  CHECK(occupied_rect(*block_generator) == CellRect(24, 17, 2, 2));
  // The barricade's hp 150 of a granite barricade's 510 (300 times granite's 1.7).
  const PlannedThing& barricade = first_of(plan, "Barricade");
  REQUIRE(barricade.hp_ratio.has_value());
  CHECK_EQ(mathf::round_to_int(510.0f * *barricade.hp_ratio), 150);
  CHECK(first_of(plan, "Plant_TreeOak").owner == MapOwner::Neutral);
  CHECK(first_of(plan, "Chemfuel").owner == MapOwner::Neutral);
  CHECK_EQ(plan.terrain_at(Cell(13, 13))->def_name, "Concrete");
  CHECK_EQ(plan.terrain_at(Cell(13, 17))->def_name, "Gravel");
  CHECK_EQ(plan.terrain_at(Cell(0, 0))->def_name, "Soil");
}

TEST_CASE("imported map: the converted outpost survives all eight transforms and builds a World") {
  const MapPlan plan = imported_plan();
  for (int t = 0; t < kDihedralTransforms; ++t) {
    const MapPlan turned = transform_map_plan(plan, t);
    validate_map_plan(turned);
    CHECK(turned.size == transformed_size(plan.size, t));
    REQUIRE(turned.things.size() == plan.things.size());
    for (std::size_t i = 0; i < plan.things.size(); ++i) {
      std::set<Cell> expected;
      for (const Cell c : occupied_rect(plan.things[i]).cells()) expected.insert(transform_cell(c, plan.size, t));
      CHECK(cells_of(occupied_rect(turned.things[i])) == expected);
    }
    CHECK(transform_map_plan(turned, inverse_dihedral_transform(t)) == plan);

    Scene s;
    const ArenaLayout layout = materialize_map(s.world, turned, scenario_test::owners_of(s));
    REQUIRE(layout.things.size() == turned.things.size());
    for (std::size_t i = 0; i < turned.things.size(); ++i) {
      const Thing& spawned = *s.world.find(layout.things[i]);
      CHECK(gen_adj::occupied_rect(spawned) == occupied_rect(turned.things[i]));
    }
    // The high_value tags of the two generators and the two batteries.
    CHECK_EQ(layout.tagged_things.size(), 4u);
    // The derived defender zone is inside the walls: the raid reaches it through the door
    // and not past it.
    REQUIRE(!layout.defender_zone.empty());
    CHECK_EQ(layout.attacker_edges.size(), 4u);
    const Map& map = s.world.map();
    const std::vector<Cell> edges = scenario_test::edge_cells(map, layout.attacker_edges);
    CHECK(scenario_test::all_reached(map, scenario_test::flood(map, edges, TraverseMode::PassDoors),
                                     layout.defender_zone));
    const std::vector<Cell> inside = {transform_cell(Cell(20, 20), plan.size, t)};
    CHECK(std::ranges::find(layout.defender_zone, inside[0]) != layout.defender_zone.end());
    CHECK(!scenario_test::all_reached(map, scenario_test::flood(map, edges, TraverseMode::NoPassClosedDoors),
                                      inside));
  }
}
