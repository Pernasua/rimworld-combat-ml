// GenGrid and GridsUtility (world/gen_grid.hpp) and GenSight.LineOfSight
// between cells (world/gen_sight.hpp) on the vanilla defs, on a 20 x 20 map.

#include <stdexcept>
#include <string_view>
#include <vector>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::Scene;

namespace {

struct GridScene : Scene {
  GridScene() { map->finalize_init(); }
};

// The cells line_of_sight hands its validator, in order, on a line that is
// clear.
std::vector<Cell> cells_checked(const Map& map, Cell start, Cell end, bool skip_first_cell = false,
                                int half_x_offset = 0) {
  std::vector<Cell> checked;
  const auto record = [&checked](Cell c) {
    checked.push_back(c);
    return true;
  };
  CHECK(gen_sight::line_of_sight(start, end, map, skip_first_cell, record, half_x_offset));
  return checked;
}

}  // namespace

TEST_CASE("InBounds with a contraction keeps that many cells off each edge, and a position stays below the size") {
  GridScene s;
  const Map& m = *s.map;
  CHECK(gen_grid::in_bounds(Cell{2, 17}, m, 2));
  CHECK(!gen_grid::in_bounds(Cell{1, 10}, m, 2));
  CHECK(!gen_grid::in_bounds(Cell{10, 18}, m, 2));
  CHECK(gen_grid::in_bounds(Cell{0, 19}, m, 0));
  CHECK(gen_grid::in_bounds(Vector3{0.0f, 5.0f, 19.99f}, m));
  CHECK(!gen_grid::in_bounds(Vector3{20.0f, 0.0f, 3.0f}, m));
  CHECK(!gen_grid::in_bounds(Vector3{3.0f, 0.0f, -0.01f}, m));
}

TEST_CASE("OnEdge is the outer ring, and OnEdge(dir) pairs North with z 0 as the game does") {
  GridScene s;
  const Map& m = *s.map;
  CHECK(gen_grid::on_edge({0, 7}, m));
  CHECK(gen_grid::on_edge({19, 7}, m));
  CHECK(gen_grid::on_edge({7, 0}, m));
  CHECK(gen_grid::on_edge({7, 19}, m));
  CHECK(!gen_grid::on_edge({1, 18}, m));
  CHECK(gen_grid::on_edge({7, 0}, m, Rot4::north()));
  CHECK(!gen_grid::on_edge({7, 19}, m, Rot4::north()));
  CHECK(gen_grid::on_edge({7, 19}, m, Rot4::south()));
  CHECK(gen_grid::on_edge({0, 7}, m, Rot4::west()));
  CHECK(gen_grid::on_edge({19, 7}, m, Rot4::east()));
  CHECK(!gen_grid::on_edge({0, 7}, m, Rot4::east()));
}

TEST_CASE("walkable and standable read the Normal and FenceBlocked grids and the cell's things") {
  GridScene s;
  const Map& m = *s.map;
  s.spawn_new("Fence", {5, 5}, s.colony, "Steel");
  s.spawn_new("Wall", {6, 5}, s.colony, "Steel");
  // A chunk is PassThroughOnly and a Door Standable, both walkable.
  s.spawn_new("ChunkSlagSteel", {7, 5});
  s.spawn_new("Door", {8, 5}, s.colony, "Steel");
  CHECK(gen_grid::walkable_by_normal({5, 5}, m));
  CHECK(!gen_grid::walkable_by_fence_blocked({5, 5}, m));
  CHECK(gen_grid::walkable_by_any({5, 5}, m));
  CHECK(!gen_grid::walkable({5, 5}, m));
  CHECK(!gen_grid::walkable_by_any({6, 5}, m));
  CHECK(!gen_grid::walkable_by_normal({-1, 5}, m));
  CHECK(gen_grid::walkable({7, 5}, m));
  CHECK(!gen_grid::standable({7, 5}, m));
  CHECK(!gen_grid::standable_by_any({7, 5}, m));
  CHECK(gen_grid::standable({8, 5}, m));
  CHECK(gen_grid::standable({9, 5}, m));
  CHECK(!gen_grid::standable_by_any({5, 5}, m));
  CHECK(!gen_grid::standable({6, 5}, m));
  // WalkableBy and StandableBy take the pawn's context: a Muffalo roams, so the
  // fence blocks it.
  const Pawn& colonist = s.make_pawn("Colonist", s.colony);
  const Pawn& muffalo = s.make_pawn("Muffalo", s.colony);
  CHECK(gen_grid::walkable_by({5, 5}, m, &colonist));
  CHECK(!gen_grid::walkable_by({5, 5}, m, &muffalo));
  CHECK(gen_grid::walkable_by({5, 5}, m, nullptr));
  CHECK(gen_grid::standable_by({8, 5}, m, &muffalo));
  CHECK(!gen_grid::standable_by({7, 5}, m, &colonist));
  Pawn& chicken = s.make_pawn("Chicken", s.colony);
  CHECK(!gen_grid::walkable_by({5, 5}, m, &chicken));
  chicken.flight.start();
  CHECK(gen_grid::walkable_by({5, 5}, m, &chicken));
  CHECK(gen_grid::impassable({6, 5}, m));
  CHECK(!gen_grid::impassable({5, 5}, m));
}

TEST_CASE("a cell can be seen over unless its edifice fills it, an open door can, and Filled ignores the door") {
  GridScene s;
  const Map& m = *s.map;
  Building& wall = s.spawn_building("Wall", {5, 5}, s.colony, "Steel");
  // Sandbags (fillPercent 0.55) are Partial; a Door (1.0) is Full.
  s.spawn_new("Sandbags", {6, 5}, nullptr, "Cloth");
  Building& door = s.spawn_building("Door", {7, 5}, s.colony, "Steel");
  CHECK(!gen_grid::can_be_seen_over(wall));
  CHECK(!gen_grid::can_be_seen_over({5, 5}, m));
  CHECK(!gen_grid::can_be_seen_over_fast({5, 5}, m));
  CHECK(gen_grid::can_be_seen_over({6, 5}, m));
  CHECK(!gen_grid::can_be_seen_over({7, 5}, m));
  CHECK(gen_grid::filled({5, 5}, m));
  CHECK(!gen_grid::filled({6, 5}, m));
  CHECK(gen_grid::filled({7, 5}, m));
  door.door->open = true;
  CHECK(gen_grid::can_be_seen_over({7, 5}, m));
  CHECK(gen_grid::filled({7, 5}, m));
  CHECK(gen_grid::can_be_seen_over({8, 5}, m));
  CHECK(!gen_grid::filled({8, 5}, m));
  CHECK(!gen_grid::can_be_seen_over({20, 5}, m));
}

TEST_CASE("the grid lookups return the cell's first match, null for none") {
  GridScene s;
  const Map& m = *s.map;
  Thing& steel = s.spawn_new("Steel", {3, 3});
  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, {3, 3});
  Building& wall = s.spawn_building("Wall", {4, 3}, s.colony, "Steel");
  Building& door = s.spawn_building("Door", {5, 3}, s.colony, "Steel");
  CHECK_EQ(gen_grid::get_thing_list({3, 3}, m).size(), 2u);
  CHECK(gen_grid::get_first_item({3, 3}, m) == &steel);
  CHECK(gen_grid::get_first_pawn({3, 3}, m) == &colonist);
  CHECK(gen_grid::get_first_building({3, 3}, m) == nullptr);
  CHECK(gen_grid::get_first_thing({3, 3}, m, *steel.def) == &steel);
  CHECK(gen_grid::get_first_thing({3, 3}, m, *wall.def) == nullptr);
  CHECK(gen_grid::get_first_building({4, 3}, m) == &wall);
  CHECK(gen_grid::get_first_pawn({4, 3}, m) == nullptr);
  CHECK(gen_grid::get_edifice({4, 3}, m) == &wall);
  CHECK(gen_grid::get_edifice({3, 3}, m) == nullptr);
  CHECK(gen_grid::get_door({5, 3}, m) == &door);
  CHECK(gen_grid::get_door({4, 3}, m) == nullptr);
  CHECK(gen_grid::get_cover({4, 3}, m) == &wall);
  CHECK(gen_grid::get_cover({6, 3}, m) == nullptr);
  CHECK(gen_grid::get_terrain({3, 3}, m).def_name == "Soil");
  CHECK_THROWS_AS(gen_grid::get_thing_list({-1, 3}, m), std::out_of_range);
  CHECK(!gen_grid::roofed({3, 3}, m));
  const RoofDef& roof = s.pack->get<RoofDef>("RoofConstructed");
  s.map->roof_grid().set_roof({3, 3}, &roof);
  CHECK(gen_grid::roofed({3, 3}, m));
  CHECK(gen_grid::get_roof({3, 3}, m) == &roof);
  CHECK(!gen_grid::fogged({3, 3}, m));
  CHECK(!gen_grid::fogged(wall));
}

TEST_CASE("a cell holds one item unless its edifice is a storage building with more room") {
  GridScene s;
  const Map& m = *s.map;
  s.spawn_new("Steel", {3, 3});
  s.spawn_pawn("Colonist", s.colony, {3, 3});
  CHECK_EQ(gen_grid::get_item_count({3, 3}, m), 1);
  CHECK_EQ(gen_grid::get_max_items_allowed_in_cell({3, 3}, m), 1);
  // A Shelf (maxItemsInCell 3, from ShelfBase; size 2 x 1) facing north at (6, 3)
  // covers (6, 3) and (7, 3).
  s.spawn_new("Shelf", {6, 3}, s.colony, "Steel");
  CHECK_EQ(gen_grid::get_max_items_allowed_in_cell({6, 3}, m), 3);
  CHECK_EQ(gen_grid::get_max_items_allowed_in_cell({7, 3}, m), 3);
  CHECK_EQ(gen_grid::get_item_count({7, 3}, m), 0);
  s.spawn_new("Steel", {7, 3});
  s.spawn_new("Steel", {7, 3});
  CHECK_EQ(gen_grid::get_item_count({7, 3}, m), 2);
}

TEST_CASE("line of sight walks the cells before the end and stops at one that cannot be seen over") {
  GridScene s;
  const Map& m = *s.map;
  // (0, 0) to (1, 1): dx and dz are 4 after scaling, so the error starts at
  // 2 - 2 = 0 and the tie steps x (start is left of end): (0, 0), then (1, 0);
  // the end cell is not checked. Back from (1, 1) the tie steps z, so the line
  // passes (1, 0) as well.
  CHECK(cells_checked(m, {0, 0}, {1, 1}) == (std::vector<Cell>{{0, 0}, {1, 0}}));
  CHECK(cells_checked(m, {1, 1}, {0, 0}) == (std::vector<Cell>{{1, 1}, {1, 0}}));
  // A half x offset of -1 scales dx to 4 - 2 = 2: the error starts at
  // 1 - 2 = -1, so the line steps z first.
  CHECK(cells_checked(m, {0, 0}, {1, 1}, false, -1) == (std::vector<Cell>{{0, 0}, {0, 1}}));
  CHECK(cells_checked(m, {0, 0}, {3, 0}, true) == (std::vector<Cell>{{1, 0}, {2, 0}}));
  CHECK(cells_checked(m, {4, 4}, {4, 4}).empty());

  s.spawn_new("Wall", {1, 0}, s.colony, "Steel");
  CHECK(!gen_sight::line_of_sight({0, 0}, {1, 1}, m));
  CHECK(!gen_sight::line_of_sight({1, 1}, {0, 0}, m));
  CHECK(gen_sight::line_of_sight({0, 0}, {1, 1}, m, false, {}, -1));
  // A wall at either end does not block: the end is never checked, and the
  // start is skipped when asked.
  CHECK(gen_sight::line_of_sight({0, 0}, {1, 0}, m));
  CHECK(!gen_sight::line_of_sight({1, 0}, {3, 0}, m));
  CHECK(gen_sight::line_of_sight({1, 0}, {3, 0}, m, true));
  CHECK(!gen_sight::line_of_sight({4, 4}, {8, 4}, m, false, [](Cell c) { return c.x != 6; }));
  CHECK(!gen_sight::line_of_sight({-1, 4}, {8, 4}, m));
  CHECK(!gen_sight::line_of_sight({4, 4}, {20, 4}, m));
}
