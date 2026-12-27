// Map creation and the per-cell grids (Verse.Map, ThingGrid, EdificeGrid,
// CoverGrid, TerrainGrid, RoofGrid) on vanilla defs.

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::ids;
using rwsim::world_test::Scene;

TEST_CASE("World creates one map of a positive size, and only with a data pack") {
  Scene scene({12, 9});
  CHECK(scene.map == &scene.world.map());
  CHECK(scene.map->size() == IntVec2(12, 9));
  CHECK(&scene.map->world() == &scene.world);
  CHECK_THROWS_AS(scene.world.create_map({12, 9}), std::logic_error);

  World no_map_yet{world_test::vanilla_pack(), 1};
  CHECK_THROWS_AS(no_map_yet.map(), std::logic_error);
  CHECK_THROWS_AS(no_map_yet.create_map({0, 4}), std::invalid_argument);
  CHECK_THROWS_AS(no_map_yet.map(), std::logic_error);
  World no_pack{nullptr, 1};
  CHECK_THROWS_AS(no_pack.create_map({4, 4}), std::logic_error);
}

TEST_CASE("MapConditions start at the values of a clear day without game conditions") {
  Scene scene;
  const MapConditions& conditions = scene.map->conditions;
  CHECK_EQ(conditions.sky_glow, 1.0f);
  CHECK_EQ(conditions.move_speed_multiplier, 1.0f);
  CHECK_EQ(conditions.weather_accuracy_multiplier, 1.0f);
  CHECK(!conditions.unnatural_darkness);
}

TEST_CASE("TerrainGrid reads Soil until a cell is set, and RoofGrid has no roof until one is set") {
  Scene scene;
  const DataPack& pack = *scene.pack;
  TerrainGrid& terrain = scene.map->terrain_grid();
  const TerrainDef* soil = &pack.get<TerrainDef>("Soil");
  const TerrainDef* concrete = &pack.get<TerrainDef>("Concrete");
  CHECK(terrain.terrain_at(Cell(3, 4)) == soil);
  terrain.set_terrain({3, 4}, concrete);
  CHECK(terrain.terrain_at(Cell(3, 4)) == concrete);
  CHECK(terrain.terrain_at(scene.map->cell_indices().cell_to_index({3, 4})) == concrete);
  CHECK(terrain.terrain_at(Cell(4, 3)) == soil);
  CHECK_THROWS_AS(terrain.set_terrain({3, 4}, nullptr), std::logic_error);
  CHECK_THROWS_AS(terrain.set_terrain({20, 0}, concrete), std::out_of_range);
  // Temporary terrain remains deferred.
  CHECK_THROWS_AS(terrain.set_terrain({1, 1}, &pack.get<TerrainDef>("ShallowFloodwater")), std::logic_error);
  const TerrainDef* bridge = &pack.get<TerrainDef>("Bridge");
  terrain.set_terrain({1, 1}, bridge);
  CHECK(terrain.terrain_at(Cell(1, 1)) == bridge);
  // TerrainGrid.DoTerrainChangedEffects needs the world to destroy a plant.
  terrain.set_terrain({5, 5}, soil);
  Thing& grass = scene.spawn_new("Plant_Grass", {5, 5});
  CHECK_THROWS_AS(terrain.set_terrain({5, 5}, concrete), std::logic_error);
  CHECK(terrain.terrain_at(Cell(5, 5)) == soil);
  terrain.set_terrain({5, 5}, &pack.get<TerrainDef>("InsectSludge"), &scene.world);
  CHECK(grass.destroyed);
  CHECK(terrain.under_terrain_at(Cell(5, 5)) == soil);
  scene.spawn_new("Steel", {6, 5});
  terrain.set_terrain({6, 5}, concrete);
  CHECK(terrain.terrain_at(Cell(6, 5)) == concrete);

  RoofGrid& roofs = scene.map->roof_grid();
  const RoofDef* thin_rock = &pack.get<RoofDef>("RoofRockThin");
  CHECK(roofs.roof_at(Cell(2, 2)) == nullptr);
  CHECK(!roofs.roofed(Cell(2, 2)));
  roofs.set_roof({2, 2}, thin_rock);
  CHECK(roofs.roof_at(Cell(2, 2)) == thin_rock);
  CHECK(roofs.roofed(Cell(2, 2)));
  CHECK(!roofs.roofed(Cell(2, 3)));
  roofs.set_roof({2, 2}, nullptr);
  CHECK(!roofs.roofed(Cell(2, 2)));
}

TEST_CASE("TerrainGrid removes layers and a burned bridge restores the impassable terrain") {
  Scene scene;
  TerrainGrid& grid = scene.map->terrain_grid();
  const DataPack& pack = *scene.pack;
  const Cell ship{2, 2};
  const auto* soil = &pack.get<TerrainDef>("Soil");
  const auto* substructure = &pack.get<TerrainDef>("Substructure");
  const auto* tile = &pack.get<TerrainDef>("MetalTile");
  grid.set_terrain(ship, soil);
  grid.set_foundation(ship, substructure);
  grid.set_terrain(ship, tile);
  CHECK(grid.terrain_at(ship) == tile);
  CHECK(grid.under_terrain_at(ship) == soil);
  CHECK(grid.foundation_at(ship) == substructure);
  CHECK(grid.can_remove_top_layer_at(ship));
  CHECK(grid.can_remove_foundation_at(ship));
  grid.remove_top_layer(ship);
  CHECK(grid.terrain_at(ship) == substructure);
  CHECK(grid.under_terrain_at(ship) == nullptr);
  grid.remove_foundation(ship);
  CHECK(grid.terrain_at(ship) == soil);

  const Cell crossing{5, 5};
  const auto* water = &pack.get<TerrainDef>("WaterDeep");
  grid.set_terrain(crossing, water);
  CHECK(!gen_grid::walkable(crossing, *scene.map));
  grid.set_terrain(crossing, &pack.get<TerrainDef>("Bridge"));
  CHECK(gen_grid::walkable(crossing, *scene.map));
  Building& bench = scene.spawn_building("Stool", crossing, scene.colony, "WoodLog");
  grid.notify_terrain_burned(scene.world, crossing);
  CHECK(bench.destroyed);
  CHECK(grid.foundation_at(crossing) == nullptr);
  CHECK(grid.terrain_at(crossing) == water);
  CHECK(!gen_grid::walkable(crossing, *scene.map));
}

TEST_CASE("ThingGrid lists a cell's things in registration order and deregisters the first occurrence") {
  Scene scene;
  const Cell c{4, 4};
  // Neither wipes the other (GenSpawn.SpawningWipes): Steel is no edifice and
  // the colonist is standable.
  Thing& grass = scene.spawn_new("Plant_Grass", c);
  Thing& steel = scene.spawn_new("Steel", c);
  Pawn& colonist = scene.spawn_pawn("Colonist", scene.colony, c);
  const ThingGrid& grid = scene.map->thing_grid();
  CHECK_EQ(ids(grid.things_at(c)), ids({&grass, &steel, &colonist}));
  CHECK(&grid.things_list_at(c) == &grid.things_at(c));
  CHECK(&grid.things_list_at_fast(scene.map->cell_indices().cell_to_index(c)) == &grid.things_at(c));
  CHECK(grid.thing_at(c, ThingCategory::Item) == &steel);
  CHECK(grid.thing_at(c, ThingCategory::Pawn) == &colonist);
  CHECK(grid.thing_at(c, grass.def) == &grass);
  CHECK(!grid.cell_contains(c, ThingCategory::Building));
  CHECK(grid.cell_contains(c, ThingCategory::Plant));

  despawn(scene.world, steel);
  CHECK_EQ(ids(grid.things_at(c)), ids({&grass, &colonist}));
  spawn(scene.world, steel, c);
  CHECK_EQ(ids(grid.things_at(c)), ids({&grass, &colonist, &steel}));

  // ThingGrid.ThingsAt answers nothing outside the map; ThingsListAt is a
  // defect there.
  CHECK(grid.things_at({-1, 0}).empty());
  CHECK(grid.things_at({0, 20}).empty());
  CHECK_THROWS_AS(grid.things_list_at({-1, 0}), std::out_of_range);
}

namespace {

struct RotatedRect {
  Rot4 rot;
  CellRect rect;
};

// Checks that exactly the cells of rect hold the building in the thing,
// edifice and cover grids.
void check_registered_in(const Map& map, const Building& building, const CellRect& rect) {
  int cells = 0;
  for (int z = 0; z < map.size().z; ++z) {
    for (int x = 0; x < map.size().x; ++x) {
      const Cell c{x, z};
      const std::vector<Thing*>& things = map.thing_grid().things_at(c);
      const bool listed = std::ranges::find(things, &building) != things.end();
      CHECK_EQ(listed, rect.contains(c));
      CHECK_EQ(map.edifice_grid()[c] == &building, rect.contains(c));
      CHECK_EQ(map.cover_grid()[c] == &building, rect.contains(c));
      if (listed) ++cells;
    }
  }
  CHECK_EQ(cells, rect.area());
}

void check_rotations(std::string_view def_name, std::string_view stuff, const RotatedRect (&cases)[4]) {
  for (const RotatedRect& expected : cases) {
    Scene scene({12, 12});
    Building& building = scene.spawn_building(def_name, {5, 5}, scene.colony, stuff, expected.rot);
    CHECK(gen_adj::occupied_rect(building) == expected.rect);
    check_registered_in(*scene.map, building, expected.rect);
    CHECK_EQ(scene.map->lister_things().things_of_def(building.def).size(), std::size_t{1});
    despawn(scene.world, building);
    check_registered_in(*scene.map, building, CellRect::empty());
  }
}

}  // namespace

TEST_CASE("a 2x4 building registers in every cell of its rotated rect") {
  // GenAdj.OccupiedRect for Table2x4c, size (2, 4), at (5, 5). AdjustForRotation
  // swaps the size for East and West, then steps the center back one cell on
  // each even axis: z for East, x and z for South, x for West. The rect starts
  // at center - (size - 1) / 2:
  //   North: size (2, 4), center (5, 5): x 5..6, z 4..7
  //   East:  size (4, 2), center (5, 4): x 4..7, z 4..5
  //   South: size (2, 4), center (4, 4): x 4..5, z 3..6
  //   West:  size (4, 2), center (4, 5): x 3..6, z 5..6
  const RotatedRect cases[4] = {
      {Rot4::north(), CellRect::from_limits(5, 4, 6, 7)},
      {Rot4::east(), CellRect::from_limits(4, 4, 7, 5)},
      {Rot4::south(), CellRect::from_limits(4, 3, 5, 6)},
      {Rot4::west(), CellRect::from_limits(3, 5, 6, 6)},
  };
  check_rotations("Table2x4c", "WoodLog", cases);
}

TEST_CASE("a 2x2 building registers in every cell of its rotated rect") {
  // ShipChunk, size (2, 2), at (5, 5): the same steps with both axes even:
  //   North: center (5, 5): x 5..6, z 5..6
  //   East:  center (5, 4): x 5..6, z 4..5
  //   South: center (4, 4): x 4..5, z 4..5
  //   West:  center (4, 5): x 4..5, z 5..6
  const RotatedRect cases[4] = {
      {Rot4::north(), CellRect::from_limits(5, 5, 6, 6)},
      {Rot4::east(), CellRect::from_limits(5, 4, 6, 5)},
      {Rot4::south(), CellRect::from_limits(4, 4, 5, 5)},
      {Rot4::west(), CellRect::from_limits(4, 5, 5, 6)},
  };
  check_rotations("ShipChunk", "", cases);
}

TEST_CASE("CoverGrid keeps the spawned thing with the highest fill percent, the first one on a tie") {
  Scene scene;
  const Cell c{6, 6};
  const CoverGrid& cover = scene.map->cover_grid();
  CHECK(cover[c] == nullptr);
  // CoverGrid.RecalculateCell takes a thing only when its fillPercent beats
  // the best so far, starting from 0.001.
  Thing& chunk = scene.spawn_new("ChunkGranite", c);  // 0.50
  CHECK(cover[c] == &chunk);
  Thing& sandbags = scene.spawn_new("Sandbags", c, nullptr, "Cloth");  // 0.55 > 0.50
  CHECK(cover[c] == &sandbags);
  despawn(scene.world, sandbags);
  CHECK(cover[c] == &chunk);
  Thing& barrier = scene.spawn_new("AncientConcreteBarrier", c);  // 0.50, not above 0.50
  CHECK(cover[c] == &chunk);
  despawn(scene.world, chunk);
  CHECK(cover[c] == &barrier);
  // A colonist's fillPercent is 0 (FillCategory.None): CoverGrid.Register
  // skips it.
  scene.spawn_pawn("Colonist", scene.colony, c);
  CHECK(cover[c] == &barrier);
  CHECK(cover[Cell(6, 7)] == nullptr);
}

TEST_CASE("EdificeGrid holds the edifice of each cell until it despawns") {
  Scene scene;
  Building& wall = scene.spawn_building("Wall", {2, 2}, scene.colony, "Steel");
  const EdificeGrid& edifices = scene.map->edifice_grid();
  CHECK(edifices[Cell(2, 2)] == &wall);
  CHECK(edifices[Cell(2, 3)] == nullptr);
  // Steel is an item, so it never enters the edifice grid.
  scene.spawn_new("Steel", {2, 3});
  CHECK(edifices[Cell(2, 3)] == nullptr);
  despawn(scene.world, wall);
  CHECK(edifices[Cell(2, 2)] == nullptr);
}
