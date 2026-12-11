// CellFinder and RCellFinder searches, and Reachability.CanReachColony.

#include <set>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/world/cell_finder.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using world_test::Scene;

namespace {

Rand stream(const World& world, std::uint16_t sub) { return world.rand(rng_purpose::kWorld + 0x40, ThingId{0}, sub); }

// A closed room of granite walls from (min_x, min_z) to (max_x, max_z) with a
// door at door_cell, owned by the faction.
void build_room(Scene& s, Cell min, Cell max, Cell door_cell, const Faction* faction) {
  for (int x = min.x; x <= max.x; ++x) {
    for (int z = min.z; z <= max.z; ++z) {
      const Cell c(x, z);
      if (x != min.x && x != max.x && z != min.z && z != max.z) continue;
      if (c == door_cell) {
        s.spawn_building("Door", c, faction, "Steel");
      } else {
        s.spawn_building("Wall", c, faction, "BlocksGranite");
      }
    }
  }
}

}  // namespace

TEST_CASE("CellFinder.RandomEdgeCell lands on the edge with three draws") {
  Scene s({20, 30});
  std::set<Cell> seen;
  for (std::uint16_t sub = 0; sub < 400; ++sub) {
    Rand rand = stream(s.world, sub);
    const Cell c = cell_finder::random_edge_cell(*s.map, rand);
    CHECK(gen_grid::on_edge(c, *s.map));
    CHECK(c.in_bounds(s.map->size()));
    // Value for the axis, Value for the side, Range for the position.
    CHECK_EQ(rand.draws(), 3u);
    seen.insert(c);
  }
  // 96 edge cells; 400 draws reach most of them.
  CHECK(seen.size() > 80u);
}

TEST_CASE("CellFinder.TryFindRandomEdgeCellWith tries 100 random cells, then a shuffled scan") {
  Scene s({100, 100});
  // A validator only one cell passes is met by a random try with chance 1/400
  // each, so mostly the scan finds it: 1 road chance draw, 100 tries of 3
  // draws, then 395 shuffle draws for the 396 edge cells (CellRect.EdgeCells).
  int found_by_scan = 0;
  for (std::uint16_t sub = 0; sub < 20; ++sub) {
    Rand rand = stream(s.world, sub);
    int calls = 0;
    const auto result = cell_finder::try_find_random_edge_cell_with(
        *s.map, cell_finder::kEdgeRoadChanceHostile,
        [&](Cell c) {
          ++calls;
          return c == Cell(99, 40);
        },
        rand);
    REQUIRE(result.has_value());
    CHECK(*result == Cell(99, 40));
    if (calls > 100) {
      ++found_by_scan;
      CHECK_EQ(rand.draws(), 1u + 300u + 395u);
    }
  }
  CHECK(found_by_scan > 10);
  // No cell passes: every draw is made and the search fails.
  Rand rand = stream(s.world, 99);
  CHECK(!cell_finder::try_find_random_edge_cell_with(*s.map, 0.0f, [](Cell) { return false; }, rand).has_value());
  CHECK_EQ(rand.draws(), 300u + 395u);
}

TEST_CASE("CellFinder.RandomClosewalkCellNear stays within the radius and behind closed doors") {
  Scene s({30, 30});
  // A 7 x 7 room (interior 5 x 5) with a closed door: a search from inside
  // never leaves the room, since NoPassClosedDoors does not enter the door's
  // portal region. The section lines x = 12 and z = 12 cut the interior into
  // four regions: 12..15 x 12..15 (16 cells), the column x = 11 above z = 11
  // and the row z = 11 right of x = 11 (4 cells each), and (11, 11).
  build_room(s, Cell(10, 10), Cell(16, 16), Cell(16, 13), s.colony);
  for (std::uint16_t sub = 0; sub < 50; ++sub) {
    Rand rand = stream(s.world, sub);
    const Cell c = cell_finder::random_closewalk_cell_near(*s.map, Cell(13, 13), 8, rand);
    CHECK(c.x >= 11 && c.x <= 15 && c.z >= 11 && c.z <= 15);
    CHECK(gen_grid::standable(c, *s.map));
    // TryFindRandomReachableNearbyCell: one RandomElementByWeight draw among
    // the four regions, then Region.RandomCell draws Range for x unless the
    // region is one column wide and Range for z unless it is one row high
    // (Rand.RangeInclusive draws nothing when max <= min); each region fills
    // its extentsClose, so the first cell is in it, standable and within 8.
    const unsigned expected = 1u + (c.x >= 12 ? 1u : 0u) + (c.z >= 12 ? 1u : 0u);
    CHECK_EQ(rand.draws(), expected);
  }
  // Outside, every result is standable, within the radius and outside the room.
  for (std::uint16_t sub = 0; sub < 50; ++sub) {
    Rand rand = stream(s.world, sub);
    const Cell c = cell_finder::random_closewalk_cell_near(*s.map, Cell(5, 5), 4, rand);
    CHECK((c - Cell(5, 5)).length_horizontal_squared() <= 16);
    CHECK(gen_grid::standable(c, *s.map));
  }
  // The extra validator filters the candidates.
  Rand rand = stream(s.world, 7);
  CHECK(cell_finder::random_closewalk_cell_near(*s.map, Cell(13, 13), 8, rand, [](Cell c) { return c.x == 11; }).x ==
        11);
  // A root that is not standable gives way to the first standable cell around
  // its first non-standable thing (GenAdj.CellsAdjacent8Way's ring starts at
  // the bottom-left corner): the wall at (10, 10) searches from (9, 9),
  // outside the closed room.
  for (std::uint16_t sub = 0; sub < 20; ++sub) {
    Rand wall_rand = stream(s.world, sub);
    const Cell c = cell_finder::random_closewalk_cell_near(*s.map, Cell(10, 10), 8, wall_rand);
    CHECK((c - Cell(9, 9)).length_horizontal_squared() <= 64);
    CHECK(!(c.x >= 10 && c.x <= 16 && c.z >= 10 && c.z <= 16));
    CHECK(gen_grid::standable(c, *s.map));
  }
  // A root on a wall enclosed by walls has no standable cell around it and no
  // region: the root itself, without a draw.
  Scene w({20, 20});
  for (int x = 4; x <= 6; ++x) {
    for (int z = 4; z <= 6; ++z) w.spawn_building("Wall", Cell(x, z), nullptr, "BlocksGranite");
  }
  Rand sealed_rand = stream(w.world, 8);
  CHECK(cell_finder::random_closewalk_cell_near(*w.map, Cell(5, 5), 8, sealed_rand) == Cell(5, 5));
  CHECK_EQ(sealed_rand.draws(), 0u);
}

TEST_CASE("Reachability.CanReachColony follows colonists, colony buildings and the biggest edge district") {
  Scene s({30, 30});
  // A colonist inside a closed room it owns reaches the outside through its
  // own door (Pawn.CanReach by pawn).
  build_room(s, Cell(10, 10), Cell(16, 16), Cell(16, 13), s.colony);
  s.spawn_pawn("Colonist", s.colony, Cell(13, 13));
  const Reachability& reach = s.map->reachability();
  CHECK(reach.can_reach_colony(Cell(0, 0)));
  CHECK(!reach.can_reach_colony(Cell(10, 10)));  // a wall is not walkable
  // A sealed pocket on the edge: walls around (0, 0) to (2, 2).
  for (const Cell c : {Cell(3, 0), Cell(3, 1), Cell(3, 2), Cell(3, 3), Cell(0, 3), Cell(1, 3), Cell(2, 3)}) {
    s.spawn_building("Wall", c, nullptr, "BlocksGranite");
  }
  CHECK(!reach.can_reach_colony(Cell(0, 0)));
  // With no colonist pawn the colony buildings decide: the room's walls are
  // touched from outside through PassDoors.
  Scene t({30, 30});
  build_room(t, Cell(10, 10), Cell(16, 16), Cell(16, 13), t.colony);
  CHECK(t.map->reachability().can_reach_colony(Cell(29, 29)));
  // With neither, the biggest district on the map edge decides: the open
  // ground reaches it, a sealed pocket does not.
  Scene u({30, 30});
  for (const Cell c : {Cell(3, 0), Cell(3, 1), Cell(3, 2), Cell(3, 3), Cell(0, 3), Cell(1, 3), Cell(2, 3)}) {
    u.spawn_building("Wall", c, nullptr, "BlocksGranite");
  }
  CHECK(u.map->reachability().can_reach_biggest_map_edge_district(Cell(20, 20)));
  CHECK(!u.map->reachability().can_reach_biggest_map_edge_district(Cell(1, 1)));
  CHECK(u.map->reachability().can_reach_colony(Cell(29, 0)));
  CHECK(!u.map->reachability().can_reach_colony(Cell(0, 0)));
}

TEST_CASE("RCellFinder.TryFindRandomPawnEntryCell takes standable, unroofed edge cells that reach the colony") {
  Scene s({20, 20});
  s.spawn_pawn("Colonist", s.colony, Cell(10, 10));
  // Roof the west and south edges and fill the east edge with sandbags (not
  // standable): only the north row can take the raid.
  const RoofDef* roof = &s.pack->get<RoofDef>("RoofConstructed");
  for (int i = 0; i < 20; ++i) {
    s.map->roof_grid().set_roof(Cell(0, i), roof);
    s.map->roof_grid().set_roof(Cell(i, 0), roof);
    s.spawn_building("Sandbags", Cell(19, i), nullptr, "Cloth");
  }
  for (std::uint16_t sub = 0; sub < 30; ++sub) {
    Rand rand = stream(s.world, sub);
    const auto cell = r_cell_finder::try_find_random_pawn_entry_cell(*s.map, cell_finder::kEdgeRoadChanceHostile, rand);
    REQUIRE(cell.has_value());
    CHECK_EQ(cell->z, 19);
    CHECK(cell->x >= 1 && cell->x <= 18);
  }
  // The extra validator narrows further.
  Rand rand = stream(s.world, 77);
  const auto cell = r_cell_finder::try_find_random_pawn_entry_cell(*s.map, 0.0f, rand,
                                                                   [](Cell c) { return c.x == 5; });
  REQUIRE(cell.has_value());
  CHECK(*cell == Cell(5, 19));
}
