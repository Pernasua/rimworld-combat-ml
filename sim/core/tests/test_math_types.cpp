#include <cmath>
#include <limits>
#include <set>
#include <utility>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("RoundToInt rounds halves to even like Mathf") {
  CHECK_EQ(mathf::round_to_int(2.5f), 2);
  CHECK_EQ(mathf::round_to_int(3.5f), 4);
  CHECK_EQ(mathf::round_to_int(-2.5f), -2);
  CHECK_EQ(mathf::round_to_int(2.4999998f), 2);
  CHECK_EQ(mathf::floor_to_int(-0.5f), -1);
  CHECK_EQ(mathf::ceil_to_int(-0.5f), 0);
}

TEST_CASE("Waylith Mathf preserves signed zeros, NaNs and Mono integer rounding sentinels") {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  CHECK(std::isnan(mathf::min(nan, 1.0f)));
  CHECK(std::isnan(mathf::min(1.0f, nan)));
  CHECK(std::isnan(mathf::max(nan, 1.0f)));
  CHECK(std::isnan(mathf::max(1.0f, nan)));
  CHECK(std::signbit(mathf::min(0.0f, -0.0f)));
  CHECK(!std::signbit(mathf::max(-0.0f, 0.0f)));
  CHECK_EQ(mathf::round_to_int(nan), std::numeric_limits<int>::min());
  CHECK_EQ(mathf::floor_to_int(2147483648.0f), std::numeric_limits<int>::min());
  CHECK_EQ(mathf::ceil_to_int(-std::numeric_limits<float>::infinity()), std::numeric_limits<int>::min());
  CHECK(mathf::approximately(0.0f, 8.0f * std::numeric_limits<float>::denorm_min()));
  // The float squared lengths are finite, while their product overflows float.
  CHECK_EQ(vector3_angle(Vector3{1e10f, 0.0f, 0.0f}, Vector3{1e10f, 0.0f, 0.0f}), 0.0f);
}

TEST_CASE("Mathf sign, clamp and lerp follow Unity") {
  CHECK_EQ(mathf::sign(0.0f), 1.0f);
  CHECK_EQ(mathf::sign(-0.0f), 1.0f);
  CHECK_EQ(mathf::sign(-3.0f), -1.0f);
  CHECK_EQ(mathf::clamp01(1.5f), 1.0f);
  CHECK_EQ(mathf::clamp(5, 0, 3), 3);
  CHECK_EQ(mathf::lerp(2.0f, 4.0f, 2.0f), 4.0f);
  CHECK_EQ(mathf::lerp(2.0f, 4.0f, -1.0f), 2.0f);
  CHECK_EQ(mathf::lerp_unclamped(2.0f, 4.0f, 2.0f), 6.0f);
  CHECK_EQ(mathf::inverse_lerp(2.0f, 4.0f, 3.0f), 0.5f);
  CHECK_EQ(mathf::inverse_lerp(2.0f, 2.0f, 3.0f), 0.0f);
  CHECK_EQ(genmath::lerp_double(0.0f, 10.0f, 0.0f, 1.0f, 20.0f), 2.0f);
  CHECK_EQ(genmath::lerp_double_clamped(0.0f, 10.0f, 0.0f, 1.0f, 20.0f), 1.0f);
  // A falling input range clamps to [0, 0.5]: x = 0.25 maps halfway.
  CHECK_EQ(genmath::lerp_double_clamped(0.5f, 0.0f, 0.0f, 0.5f, 0.25f), 0.25f);
  CHECK_EQ(genmath::lerp_double_clamped(0.5f, 0.0f, 0.0f, 0.5f, -1.0f), 0.5f);
  CHECK_EQ(genmath::lerp_double_clamped(0.5f, 0.0f, 0.0f, 0.5f, 0.75f), 0.0f);
  CHECK_EQ(genmath::positive_mod(-1.0f, 3.0f), 2.0f);
  CHECK_EQ(genmath::positive_mod(7.0f, 3.0f), 1.0f);
}

TEST_CASE("Mathf.Abs clears the sign bit like Math.Abs(float)") {
  // Math.Abs(float) is an internal call to fabs: -0 gives +0 and a NaN keeps its payload without the sign.
  CHECK(!std::signbit(mathf::abs(-0.0f)));
  CHECK_EQ(mathf::abs(-2.5f), 2.5f);
  CHECK_EQ(mathf::abs(3.0f), 3.0f);
  const float negative_nan = -std::numeric_limits<float>::quiet_NaN();
  REQUIRE(std::signbit(negative_nan));
  CHECK(std::isnan(mathf::abs(negative_nan)));
  CHECK(!std::signbit(mathf::abs(negative_nan)));
  static_assert(mathf::abs(-1.0f) == 1.0f);
}

TEST_CASE("Ticks convert with GenTicks rounding") {
  CHECK_EQ(ticks::seconds_to_ticks(0.5f), 30);
  CHECK_EQ(ticks::seconds_to_ticks(2.2f), 132);
  CHECK_EQ(ticks::ticks_to_seconds(90), 1.5f);
  CHECK_EQ(ticks::kPerDay, 24 * ticks::kPerHour);
}

TEST_CASE("Vector3Utility.RotatedBy turns a horizontal vector clockwise about up in float quaternion math") {
  // AngleAxis(-90, up) is (0, -sin 45, 0, cos 45) = (0, -0.70710677, 0,
  // 0.70710677) in float: 2 y y rounds to 0.99999994 and 2 w y to
  // -0.99999994, so east (1, 0, 0) turns to (5.96e-8, 0, 0.99999994), north
  // up to float rounding.
  const Vector3 north = rotated_by(Vector3(1.0f, 0.0f, 0.0f), -90.0f);
  CHECK_EQ(north.x, 1.0f - 0.99999994f);
  CHECK_EQ(north.y, 0.0f);
  CHECK_EQ(north.z, 0.99999994f);
  // Rotating forward reproduces Vector3Utility.HorizontalVectorFromAngle: 90
  // degrees is east.
  const Vector3 east = rotated_by(Vector3(0.0f, 0.0f, 1.0f), 90.0f);
  CHECK_EQ(east.x, 0.99999994f);
  CHECK_EQ(east.z, 1.0f - 0.99999994f);
}

TEST_CASE("Vector3 follows Waylith normalization and equality") {
  CHECK_EQ(Vector3(1e-6f, 0.0f, 0.0f).normalized().x, 0.0f);
  const Vector3 v(3.0f, 0.0f, 4.0f);
  CHECK_EQ(v.magnitude(), 5.0f);
  CHECK_EQ(v.normalized().x, 0.6f);
  CHECK(v == Vector3(3.0f, -0.0f, 4.0f));
  CHECK(v != Vector3(3.0f, 0.0f, 4.000001f));
  const float nan = std::numeric_limits<float>::quiet_NaN();
  CHECK(Vector3(nan, 0.0f, 0.0f) == Vector3(-nan, 0.0f, 0.0f));
  CHECK(Vector3(-0.5f, 0.0f, 2.7f).to_cell() == Cell(0, 2));
}

TEST_CASE("Cell arithmetic, adjacency and bounds") {
  const Cell a(2, 3);
  CHECK(a + Cell(1, -1) == Cell(3, 2));
  CHECK_EQ(Cell(3, 4).length_horizontal(), 5.0f);
  CHECK_EQ(Cell(-3, 4).length_manhattan(), 7);
  CHECK(a.adjacent_to_8way_or_inside(Cell(3, 4)));
  CHECK(!a.adjacent_to_cardinal(Cell(3, 4)));
  CHECK(a.adjacent_to_cardinal(Cell(2, 4)));
  CHECK(Cell(0, 0).in_bounds(IntVec2(5, 5)));
  CHECK(!Cell(-1, 0).in_bounds(IntVec2(5, 5)));
  CHECK(!Cell(5, 0).in_bounds(IntVec2(5, 5)));
  CHECK(!Cell::invalid().is_valid());
  CHECK(Cell(1, 0) < Cell(0, 1));
}

TEST_CASE("Rot4 facing cells, rotation and angles") {
  CHECK(Rot4::north().facing_cell() == Cell(0, 1));
  CHECK(Rot4::west().facing_cell() == Cell(-1, 0));
  CHECK(Rot4::east().opposite() == Rot4::west());
  CHECK(Rot4::east().is_horizontal());
  CHECK(Rot4::south().is_vertical());
  CHECK_EQ(Rot4::south().as_angle(), 180.0f);
  // Rot4.Rotated adds the direction's quarter turns to the byte, modulo 4.
  CHECK(Rot4::west().rotated(RotationDirection::Clockwise) == Rot4::north());
  CHECK(Rot4::north().rotated(RotationDirection::Counterclockwise) == Rot4::west());
  CHECK(Rot4::east().rotated(RotationDirection::Opposite) == Rot4::west());
  CHECK(Rot4(-1) == Rot4::west());
  CHECK(Rot4(6) == Rot4::south());
  // Rot4.RighthandCell: the cell to the right of a pawn facing that way.
  CHECK(Rot4::north().righthand_cell() == Cell(1, 0));
  CHECK(Rot4::west().righthand_cell() == Cell(0, 1));
  // Rot4.FromAngleFlat: 45 degree sectors; 315 and 359 wrap to North, -90 is West.
  CHECK(Rot4::from_angle_flat(44.9f) == Rot4::north());
  CHECK(Rot4::from_angle_flat(45.0f) == Rot4::east());
  CHECK(Rot4::from_angle_flat(180.0f) == Rot4::south());
  CHECK(Rot4::from_angle_flat(314.9f) == Rot4::west());
  CHECK(Rot4::from_angle_flat(315.0f) == Rot4::north());
  CHECK(Rot4::from_angle_flat(-90.0f) == Rot4::west());
  // IntVec3.AngleFlat: clockwise from north, wrapped into [0, 360); the zero vector is 0.
  CHECK_EQ(Cell(0, 0).angle_flat(), 0.0f);
  CHECK_EQ(Cell(0, 5).angle_flat(), 0.0f);
  CHECK_NEAR(Cell(3, 0).angle_flat(), 90.0f, 1e-4f);
  CHECK_NEAR(Cell(0, -2).angle_flat(), 180.0f, 1e-4f);
  CHECK_NEAR(Cell(-4, 0).angle_flat(), 270.0f, 1e-4f);
  CHECK(Rot4::from_angle_flat(Cell(-20, 1).angle_flat()) == Rot4::west());
  CHECK(Rot4::from_cell(Cell(0, -1)) == Rot4::south());
  CHECK(Rot4::from_cell(Cell(0, 0)) == Rot4::north());
  CHECK(Rot4::relative_rotation(Rot4::west(), Rot4::north()) == RotationDirection::Clockwise);
  CHECK(Rot4::relative_rotation(Rot4::north(), Rot4::south()) == RotationDirection::Opposite);
  // IntVec3Utility.RotatedBy: clockwise turns (x, z) into (z, -x).
  CHECK(Cell(1, 2).rotated_by(Rot4::east()) == Cell(2, -1));
  CHECK(Cell(1, 2).rotated_by(Rot4::south()) == Cell(-1, -2));
  CHECK(Cell(1, 2).rotated_by(Rot4::west()) == Cell(-2, 1));
  CHECK(Cell(1, 2).rotated_by(RotationDirection::Counterclockwise) == Cell(-2, 1));
}

TEST_CASE("Cell distance helpers follow IntVec3") {
  // IntVec3.InHorDistOf squares float differences: (3, 4) is within 5 but not within 4.9.
  CHECK(Cell(3, 4).in_hor_dist_of(Cell(0, 0), 5.0f));
  CHECK(!Cell(3, 4).in_hor_dist_of(Cell(0, 0), 4.9f));
  CHECK(Cell(2, 0).is_cardinal());
  CHECK(!Cell(2, 1).is_cardinal());
  CHECK(Cell(0, 0).adjacent_to_diagonal(Cell(1, -1)));
  CHECK(!Cell(0, 0).adjacent_to_diagonal(Cell(1, 0)));
  CHECK(Cell(0, 0).adjacent_to(Cell(1, 0)));
  CHECK(!Cell(0, 0).adjacent_to_8way(Cell(0, 0)));
  CHECK(Cell(0, 0).adjacent_to_8way(Cell(-1, 1)));
  CHECK(Cell(5, 1).cardinal_to(Cell(5, 9)));
  CHECK(!Cell::invalid().cardinal_to(Cell(-1000, 3)));
  CHECK(Cell(-3, 12).clamp_inside_map(IntVec2(10, 10)) == Cell(0, 9));
  CHECK(Cell(4, 4).distance_to_squared(Cell(1, 0)) == 25);
  CHECK_EQ(Cell(4, 4).distance_to(Cell(1, 0)), 5.0f);
}

TEST_CASE("CellRect enumerates x fastest, then z") {
  std::vector<Cell> seen;
  for (const Cell c : CellRect::from_limits(0, 0, 1, 1)) seen.push_back(c);
  REQUIRE(seen.size() == 4);
  CHECK(seen[0] == Cell(0, 0));
  CHECK(seen[1] == Cell(1, 0));
  CHECK(seen[2] == Cell(0, 1));
  CHECK(seen[3] == Cell(1, 1));
  const CellRect clipped = CellRect::centered_on(Cell(0, 0), 2).clip_inside_map(IntVec2(10, 10));
  CHECK_EQ(clipped.area(), 9);
  CHECK(clipped.contains(Cell(2, 2)));
  CHECK(!clipped.contains(Cell(-1, 0)));
  // An empty rect yields nothing and has zero width, height and area.
  CHECK(CellRect().is_empty());
  CHECK_EQ(CellRect().width(), 0);
  CHECK(CellRect().cells().empty());
  // Clipping (12, 0)-(14, 2) to a 10 by 10 map leaves minX 12 above maxX 9.
  // CellRect.Cells tests x before each row and yields nothing; the enumerator
  // (the range for) wraps x first and tests only z, so it yields one cell per
  // later row.
  const CellRect crossed = CellRect::from_limits(12, 0, 14, 2).clip_inside_map(IntVec2(10, 10));
  CHECK_EQ(crossed.min_x, 12);
  CHECK_EQ(crossed.max_x, 9);
  CHECK(crossed.cells().empty());
  std::vector<Cell> enumerated;
  for (const Cell c : crossed) enumerated.push_back(c);
  const std::vector<Cell> expected_enumerated{{12, 1}, {12, 2}};
  CHECK(enumerated == expected_enumerated);
  const std::vector<Cell> expected_cells{{0, 0}, {1, 0}, {0, 1}, {1, 1}};
  CHECK(CellRect::from_limits(0, 0, 1, 1).cells() == expected_cells);
  // The constructor takes a size: (3, 4, 2, 1) covers x 3..4 at z 4.
  const CellRect sized(3, 4, 2, 1);
  CHECK_EQ(sized.max_x, 4);
  CHECK_EQ(sized.max_z, 4);
  CHECK_EQ(sized.area(), 2);
  CHECK(CellRect::from_limits(Cell(5, 1), Cell(2, 3)) == CellRect::from_limits(2, 1, 5, 3));
  // CenteredOn with an even width puts the centre in the upper half: width 2 at x 5 covers 4..5.
  CHECK(CellRect::centered_on(Cell(5, 5), 2, 3) == CellRect::from_limits(4, 4, 5, 6));
  CHECK(CellRect::single_cell(Cell(7, 8)) == CellRect::from_limits(7, 8, 7, 8));
  // CenterCell rounds toward the upper half as well: 0..3 gives 2.
  CHECK(CellRect::from_limits(0, 0, 3, 3).center_cell() == Cell(2, 2));
  CHECK(CellRect::whole_map(IntVec2(10, 12)) == CellRect::from_limits(0, 0, 9, 11));
}

TEST_CASE("CellRect edge and neighbour orders follow the game's enumerators") {
  const CellRect rect = CellRect::from_limits(1, 1, 3, 2);
  // EdgeCells: bottom row left to right, right column up, top row right to left, left column down.
  const std::vector<Cell> edge = rect.edge_cells();
  const std::vector<Cell> expected_edge{{1, 1}, {2, 1}, {3, 1}, {3, 2}, {2, 2}, {1, 2}};
  CHECK(edge == expected_edge);
  CHECK_EQ(rect.edge_cells_count(), 6);
  CHECK_EQ(CellRect::single_cell(Cell(0, 0)).edge_cells_count(), 1);
  CHECK_EQ(CellRect::from_limits(0, 0, 3, 3).edge_cells_count(), 12);
  // A one row rect walks back along the same row, repeating two cells as the game does.
  const std::vector<Cell> row_edge = CellRect::from_limits(0, 0, 2, 0).edge_cells();
  const std::vector<Cell> expected_row{{0, 0}, {1, 0}, {2, 0}, {1, 0}, {0, 0}};
  CHECK(row_edge == expected_row);
  // AdjacentCellsCardinal: below and above each column, then left and right of each row.
  const std::vector<Cell> cardinal = rect.adjacent_cells_cardinal();
  const std::vector<Cell> expected_cardinal{{1, 0}, {1, 3}, {2, 0}, {2, 3}, {3, 0},
                                            {3, 3}, {0, 1}, {4, 1}, {0, 2}, {4, 2}};
  CHECK(cardinal == expected_cardinal);
  // AdjacentCells appends the four diagonal corners: bottom left, bottom right, top left, top right.
  const std::vector<Cell> all = rect.adjacent_cells();
  REQUIRE(all.size() == 14);
  CHECK(all[10] == Cell(0, 0));
  CHECK(all[11] == Cell(4, 0));
  CHECK(all[12] == Cell(0, 3));
  CHECK(all[13] == Cell(4, 3));
  // Corners: bottom left, top left, top right, bottom right; a column has two.
  const std::vector<Cell> corners = rect.corners();
  const std::vector<Cell> expected_corners{{1, 1}, {1, 2}, {3, 2}, {3, 1}};
  CHECK(corners == expected_corners);
  const std::vector<Cell> column_corners = CellRect::from_limits(5, 0, 5, 4).corners();
  const std::vector<Cell> expected_column{{5, 0}, {5, 4}};
  CHECK(column_corners == expected_column);
  CHECK(rect.get_corner(Rot4::north()) == Cell(3, 2));
  CHECK(rect.get_corner(Rot4::north(), false) == Cell(1, 2));
  CHECK(rect.get_corner(Rot4::south()) == Cell(1, 1));
}

TEST_CASE("CellRect geometry queries follow Verse.CellRect") {
  const CellRect rect = CellRect::from_limits(2, 2, 5, 4);
  CHECK(rect.is_on_edge(Cell(2, 3)));
  CHECK(!rect.is_on_edge(Cell(3, 3)));
  CHECK(!rect.is_on_edge(Cell(1, 3)));
  CHECK(rect.is_on_edge(Cell(5, 3), Rot4::east()));
  CHECK(!rect.is_on_edge(Cell(5, 3), Rot4::west()));
  // Edge width 1 leaves the interior 3..4 x 3..3 off the edge.
  CHECK(rect.is_on_edge(Cell(2, 2), 1));
  CHECK(!rect.is_on_edge(Cell(3, 3), 1));
  CHECK(rect.is_on_edge(Cell(3, 3), 2));
  CHECK(!rect.is_on_edge(Cell(9, 9), 1));
  CHECK(rect.is_corner(Cell(5, 2)));
  CHECK(!rect.is_corner(Cell(3, 2)));
  CHECK(rect.overlaps(CellRect::from_limits(5, 4, 8, 8)));
  CHECK(!rect.overlaps(CellRect::from_limits(6, 4, 8, 8)));
  CHECK(!rect.overlaps(CellRect()));
  CHECK(rect.fully_contained_within(CellRect::from_limits(0, 0, 9, 9)));
  CHECK(!rect.fully_contained_within(CellRect::from_limits(3, 0, 9, 9)));
  CHECK(rect.expanded_by(1) == CellRect::from_limits(1, 1, 6, 5));
  CHECK(rect.contracted_by(1) == CellRect::from_limits(3, 3, 4, 3));
  CHECK(rect.expanded_by(2, 0) == CellRect::from_limits(0, 2, 7, 4));
  CHECK(rect.moved_by(Cell(-2, 1)) == CellRect::from_limits(0, 3, 3, 5));
  CHECK(rect.encapsulate(Cell(8, 0)) == CellRect::from_limits(2, 0, 8, 4));
  CHECK(rect.encapsulate(CellRect::from_limits(0, 3, 3, 9)) == CellRect::from_limits(0, 2, 5, 9));
  CHECK(rect.clip_inside_rect(CellRect::from_limits(3, 0, 4, 3)) == CellRect::from_limits(3, 2, 4, 3));
  // ClipInsideMap clamps each limit alone: a rect past the map edge keeps maxX below minX.
  const CellRect outside = CellRect::from_limits(12, 0, 14, 0).clip_inside_map(IntVec2(10, 10));
  CHECK_EQ(outside.min_x, 12);
  CHECK_EQ(outside.max_x, 9);
  CHECK(outside.is_empty());
  CHECK(rect.in_bounds(IntVec2(6, 5)));
  CHECK(!rect.in_bounds(IntVec2(5, 5)));
  CHECK_EQ(rect.index_of(Cell(3, 3)), 5);
  // ClosestCellTo clamps to the nearest edge or corner; the squared distance is an integer.
  CHECK(rect.closest_cell_to(Cell(0, 9)) == Cell(2, 4));
  CHECK(rect.closest_cell_to(Cell(3, -4)) == Cell(3, 2));
  CHECK(rect.closest_cell_to(Cell(3, 3)) == Cell(3, 3));
  CHECK_EQ(rect.closest_dist_squared_to(Cell(0, 9)), 29.0f);
  CHECK_EQ(rect.closest_dist_squared_to(Cell(8, 3)), 9.0f);
  CHECK_EQ(rect.closest_dist_squared_to(Cell(4, 3)), 0.0f);
  CHECK_EQ(rect.closest_distance_to(Cell(8, 3)), 3.0f);
}

TEST_CASE("GenAdj tables hold each neighbour once") {
  const auto unique_count = [](const auto& table) {
    std::set<std::pair<int, int>> cells;
    for (const Cell c : table) cells.insert({c.x, c.z});
    return cells.size();
  };
  CHECK_EQ(unique_count(gen_adj::kAdjacentCells), 8);
  CHECK_EQ(unique_count(gen_adj::kAdjacentCellsAndInside), 9);
  CHECK_EQ(unique_count(gen_adj::kAdjacentCellsAround), 8);
  CHECK_EQ(unique_count(gen_adj::kAdjacentCellsAroundBottom), 9);
  // AdjacentCellsAround walks the ring, so neighbours in the table touch.
  for (std::size_t i = 0; i + 1 < gen_adj::kAdjacentCellsAround.size(); ++i) {
    CHECK(gen_adj::kAdjacentCellsAround[i].adjacent_to_8way_or_inside(gen_adj::kAdjacentCellsAround[i + 1]));
  }
}

TEST_CASE("FloatRange.LerpThroughRange clamps like Mathf.Lerp") {
  const FloatRange range(0.5f, 1.0f);
  CHECK_EQ(range.lerp_through_range(0.5f), 0.75f);
  CHECK_EQ(range.lerp_through_range(1.5f), 1.0f);
  CHECK_EQ(range.lerp_through_range(-1.0f), 0.5f);
}
