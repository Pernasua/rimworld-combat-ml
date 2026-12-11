// GenAdj footprints and neighbourhood orders, CellIndices.

#include <vector>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/cell_indices.hpp"
#include "rwsim/world/gen_adj.hpp"

using namespace rwsim;

TEST_CASE("OccupiedRect shifts even sides by the rotation offsets of AdjustForRotation") {
  // A 2 wide, 3 tall footprint at (10, 10). North: no offset, x 10..11, z 9..11.
  // East swaps the sides to 3 by 2 and moves an even z side down by one (offset
  // (0, -1)): x 9..11, z 9..10. South keeps 2 by 3 and moves the even x side
  // left (offset (-1, -1), the odd z side ignores it): x 9..10, z 9..11. West
  // swaps to 3 by 2 with offset (-1, 0); only z is even, so nothing moves: x 9..11, z 10..11.
  const IntVec2 size(2, 3);
  const Cell center(10, 10);
  CHECK(gen_adj::occupied_rect(center, Rot4::north(), size) == CellRect::from_limits(10, 9, 11, 11));
  CHECK(gen_adj::occupied_rect(center, Rot4::east(), size) == CellRect::from_limits(9, 9, 11, 10));
  CHECK(gen_adj::occupied_rect(center, Rot4::south(), size) == CellRect::from_limits(9, 9, 10, 11));
  CHECK(gen_adj::occupied_rect(center, Rot4::west(), size) == CellRect::from_limits(9, 10, 11, 11));
  // Odd sides never move: a 3 by 3 footprint is the same rect in every rotation.
  for (int r = 0; r < 4; ++r) {
    CHECK(gen_adj::occupied_rect(center, Rot4(r), IntVec2(3, 3)) == CellRect::centered_on(center, 1));
  }
  // A 1 by 1 footprint skips the adjustment.
  CHECK(gen_adj::occupied_rect(center, Rot4::south(), IntVec2(1, 1)) == CellRect::single_cell(center));
  CHECK(gen_adj::rect_about(center, 2, 2) == CellRect::from_limits(10, 10, 11, 11));
}

TEST_CASE("CellsOccupiedBy walks columns left to right, bottom to top") {
  const std::vector<Cell> cells = gen_adj::cells_occupied_by(Cell(5, 5), Rot4::north(), IntVec2(2, 2));
  const std::vector<Cell> expected{{5, 5}, {5, 6}, {6, 5}, {6, 6}};
  CHECK(cells == expected);
  // The same footprint through CellRect enumerates rows first.
  const std::vector<Cell> rect_cells = gen_adj::occupied_rect(Cell(5, 5), Rot4::north(), IntVec2(2, 2)).cells();
  const std::vector<Cell> expected_rect{{5, 5}, {6, 5}, {5, 6}, {6, 6}};
  CHECK(rect_cells == expected_rect);

  ThingDef def;
  def.size = IntVec2(1, 1);
  Thing thing;
  thing.def = &def;
  thing.position = Cell(3, 4);
  CHECK(gen_adj::cells_occupied_by(thing) == std::vector<Cell>{Cell(3, 4)});
  def.size = IntVec2(2, 1);
  thing.rotation = Rot4::south();
  // South shifts the even x side left: cells 2 and 3 at z 4.
  CHECK(gen_adj::cells_occupied_by(thing) == std::vector<Cell>({Cell(2, 4), Cell(3, 4)}));
  CHECK(gen_adj::occupied_rect(thing) == CellRect::from_limits(2, 4, 3, 4));
}

TEST_CASE("CellsAdjacent8Way rings start at the bottom left corner and run counterclockwise") {
  // Around (5, 5) with +z up: the walk starts at the ring's bottom left corner
  // (4, 4), steps right along z 4, up along x 6, left along z 6 and down along x 4.
  const std::vector<Cell> ring = gen_adj::cells_adjacent_8way(Cell(5, 5), Rot4::north(), IntVec2(1, 1));
  const std::vector<Cell> expected{{4, 4}, {5, 4}, {6, 4}, {6, 5}, {6, 6}, {5, 6}, {4, 6}, {4, 5}};
  CHECK(ring == expected);
  // A 2 by 1 footprint at (5, 5) facing north covers x 5..6: the ring has 10 cells.
  const std::vector<Cell> wide = gen_adj::cells_adjacent_8way(Cell(5, 5), Rot4::north(), IntVec2(2, 1));
  const std::vector<Cell> expected_wide{{4, 4}, {5, 4}, {6, 4}, {7, 4}, {7, 5}, {7, 6}, {6, 6}, {5, 6}, {4, 6}, {4, 5}};
  CHECK(wide == expected_wide);
  // A bare cell target uses the AdjacentCells table instead of the ring walk.
  const std::vector<Cell> table = gen_adj::cells_adjacent_8way(LocalTarget(Cell(5, 5)));
  const std::vector<Cell> expected_table{{5, 6}, {6, 5}, {5, 4}, {4, 5}, {6, 4}, {6, 6}, {4, 6}, {4, 4}};
  CHECK(table == expected_table);
}

TEST_CASE("CellsAdjacentCardinal skips the corners in the same counterclockwise walk") {
  const std::vector<Cell> single = gen_adj::cells_adjacent_cardinal(Cell(5, 5), Rot4::north(), IntVec2(1, 1));
  const std::vector<Cell> expected{{5, 4}, {6, 5}, {5, 6}, {4, 5}};
  CHECK(single == expected);
  const std::vector<Cell> wide = gen_adj::cells_adjacent_cardinal(Cell(5, 5), Rot4::north(), IntVec2(2, 1));
  const std::vector<Cell> expected_wide{{5, 4}, {6, 4}, {7, 5}, {6, 6}, {5, 6}, {4, 5}};
  CHECK(wide == expected_wide);
}

TEST_CASE("CellsAdjacent8WayAndInside covers the expanded footprint column by column") {
  ThingDef def;
  def.size = IntVec2(1, 1);
  Thing thing;
  thing.def = &def;
  thing.position = Cell(5, 5);
  const std::vector<Cell> cells = gen_adj::cells_adjacent_8way_and_inside(thing);
  REQUIRE(cells.size() == 9);
  CHECK(cells[0] == Cell(4, 4));
  CHECK(cells[1] == Cell(4, 5));
  CHECK(cells[2] == Cell(4, 6));
  CHECK(cells[3] == Cell(5, 4));
  CHECK(cells[8] == Cell(6, 6));
}

TEST_CASE("Adjacency predicates follow GenAdj") {
  ThingDef def;
  def.size = IntVec2(2, 2);
  Thing thing;
  thing.def = &def;
  thing.position = Cell(5, 5);  // north: x 5..6, z 5..6
  CHECK(gen_adj::is_inside(Cell(6, 6), thing));
  CHECK(!gen_adj::is_inside(Cell(7, 6), thing));
  CHECK(gen_adj::adjacent_to_8way_or_inside(Cell(7, 7), thing));
  CHECK(gen_adj::adjacent_to_8way_or_inside(Cell(5, 5), thing));
  CHECK(!gen_adj::adjacent_to_8way_or_inside(Cell(8, 7), thing));
  CHECK(gen_adj::adjacent_to_8way_or_inside(Cell(4, 4), LocalTarget(&thing)));
  CHECK(gen_adj::adjacent_to_8way_or_inside(Cell(4, 4), LocalTarget(Cell(5, 5))));
  CHECK(!gen_adj::adjacent_to_8way_or_inside(Cell(3, 4), LocalTarget(Cell(5, 5))));

  const CellRect a = CellRect::from_limits(0, 0, 1, 1);
  CHECK(gen_adj::adjacent_to_8way_or_inside(a, CellRect::from_limits(2, 2, 2, 2)));
  CHECK(!gen_adj::adjacent_to_8way_or_inside(a, CellRect::from_limits(3, 2, 3, 2)));
  CHECK(!gen_adj::adjacent_to_8way_or_inside(a, CellRect()));
  // Cardinal adjacency rejects the diagonal corner (2, 2) but accepts (2, 1) beside the rect.
  CHECK(!gen_adj::is_adjacent_to_cardinal_or_inside(a, CellRect::from_limits(2, 2, 2, 2)));
  CHECK(gen_adj::is_adjacent_to_cardinal_or_inside(a, CellRect::from_limits(2, 1, 2, 2)));
  // The rect form only walks the ring: a rect inside the first one is not found (the cell form does
  // include the inside).
  CHECK(!gen_adj::is_adjacent_to_cardinal_or_inside(a, CellRect::from_limits(1, 1, 1, 1)));
  CHECK(gen_adj::is_adjacent_to_cardinal_or_inside(a, CellRect::from_limits(1, 1, 2, 1)));
  CHECK(!gen_adj::is_adjacent_to_cardinal_or_inside(Cell(2, 2), a));
  CHECK(gen_adj::is_adjacent_to_cardinal_or_inside(Cell(2, 1), a));
  CHECK(gen_adj::is_adjacent_to_cardinal_or_inside(Cell(0, 0), a));
  CHECK(!gen_adj::is_adjacent_to_cardinal_or_inside(Cell(0, 0), CellRect()));
}

TEST_CASE("CellIndices are row major") {
  const CellIndices indices(IntVec2(10, 12));
  CHECK_EQ(indices.num_grid_cells(), 120);
  CHECK_EQ(indices.cell_to_index(Cell(3, 2)), 23);
  CHECK_EQ(indices.cell_to_index(3, 2), 23);
  CHECK(indices.index_to_cell(23) == Cell(3, 2));
  CHECK(indices.index_to_cell(119) == Cell(9, 11));
  CHECK(indices.contains(119));
  CHECK(!indices.contains(120));
  CHECK(!indices.contains(-1));
}
