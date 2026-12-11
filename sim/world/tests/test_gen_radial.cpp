// GenRadial: the radial pattern order, radius counts and the manual pattern.

#include <cstdint>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "rwsim/core/dotnet_sort.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_radial.hpp"

using namespace rwsim;

namespace {

struct Fixture {
  std::vector<Cell> head;
  std::uint64_t hash = 0;
};

Fixture load_fixture() {
  std::ifstream in(test::source_path("sim/world/tests/fixtures/gen_radial_head.txt"));
  REQUIRE(in.is_open());
  Fixture f;
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream fields(line);
    std::string first;
    fields >> first;
    if (first == "fnv1a64") {
      std::string hex;
      fields >> hex;
      f.hash = std::stoull(hex, nullptr, 16);
      continue;
    }
    int z = 0;
    fields >> z;
    f.head.emplace_back(std::stoi(first), z);
  }
  return f;
}

// The hash the fixture's C# program computed over the first 20000 cells.
std::uint64_t fnv1a64(const std::array<Cell, gen_radial::kRadialPatternCount>& cells) {
  std::uint64_t h = 14695981039346656037ull;
  const auto feed = [&h](int v) {
    for (int b = 0; b < 4; ++b) {
      h ^= static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) >> (8 * b));
      h *= 1099511628211ull;
    }
  };
  for (const Cell c : cells) {
    feed(c.x);
    feed(c.z);
  }
  return h;
}

std::vector<Cell> collect(const gen_radial::RadialCells& range) {
  std::vector<Cell> out;
  for (const Cell c : range) out.push_back(c);
  return out;
}

}  // namespace

TEST_CASE("RadialPattern starts at the centre and fills each distance ring before the next") {
  const auto& pattern = gen_radial::radial_pattern();
  const auto& radii = gen_radial::radial_pattern_radii();
  CHECK(pattern[0] == Cell(0, 0));
  // Cells per squared length: 1:4, 2:4, 4:4, 5:8, 8:4, 9:4, 10:8, 13:8, 16:4,
  // 17:8, 18:4, 20:8, 25:12, so the rings occupy these index ranges.
  const std::vector<std::pair<int, int>> rings{{1, 1},   {5, 2},   {9, 4},   {13, 5},  {21, 8},  {25, 9},  {29, 10},
                                               {37, 13}, {45, 16}, {49, 17}, {57, 18}, {61, 20}, {69, 25}, {81, 26}};
  for (std::size_t r = 0; r + 1 < rings.size(); ++r) {
    for (int i = rings[r].first; i < rings[r + 1].first; ++i) {
      CHECK_EQ(pattern[static_cast<std::size_t>(i)].length_horizontal_squared(), rings[r].second);
    }
  }
  for (int i = 1; i < gen_radial::kRadialPatternCount; ++i) {
    CHECK(radii[static_cast<std::size_t>(i - 1)] <= radii[static_cast<std::size_t>(i)]);
  }
  CHECK_EQ(radii[0], 0.0f);
  CHECK_EQ(radii[5], 1.41421354f);
  CHECK(gen_radial::max_radial_pattern_radius() > 79.0f);
  CHECK(gen_radial::max_radial_pattern_radius() < 80.0f);
}

TEST_CASE("RadialPattern tie order matches the .NET sort of the game's list") {
  const Fixture fixture = load_fixture();
  REQUIRE(fixture.head.size() == 600);
  const auto& pattern = gen_radial::radial_pattern();
  for (std::size_t i = 0; i < fixture.head.size(); ++i) {
    CHECK(pattern[i] == fixture.head[i]);
  }
  CHECK_EQ(fnv1a64(pattern), fixture.hash);
  // The first rows as the C# program printed them: the unit ring runs east,
  // north, south, west and the diagonal ring north east, north west, south east, south west.
  CHECK(pattern[1] == Cell(1, 0));
  CHECK(pattern[2] == Cell(0, 1));
  CHECK(pattern[3] == Cell(0, -1));
  CHECK(pattern[4] == Cell(-1, 0));
  CHECK(pattern[5] == Cell(1, 1));
  CHECK(pattern[6] == Cell(-1, 1));
  CHECK(pattern[7] == Cell(1, -1));
  CHECK(pattern[8] == Cell(-1, -1));
  CHECK(pattern[9] == Cell(2, 0));
  CHECK(pattern[10] == Cell(-2, 0));
}

TEST_CASE("RadialPattern order does not depend on the introsort depth limit") {
  // The game sorts the 25600 cells with depth limit 30 (2 * FloorLog2PlusOne).
  // Heapsort never runs: that limit and an unreachable one give the same order.
  const auto build = [](int depth_limit) {
    std::vector<Cell> list;
    for (int i = -gen_radial::kMaxRadius; i < gen_radial::kMaxRadius; ++i) {
      for (int j = -gen_radial::kMaxRadius; j < gen_radial::kMaxRadius; ++j) list.emplace_back(i, j);
    }
    dotnet::introsort(
        list.begin(), list.end(),
        [](Cell a, Cell b) {
          const float la = static_cast<float>(a.length_horizontal_squared());
          const float lb = static_cast<float>(b.length_horizontal_squared());
          if (la < lb) return -1;
          return la != lb ? 1 : 0;
        },
        depth_limit);
    return list;
  };
  CHECK_EQ(dotnet::introsort_depth_limit(25600), 30);
  const std::vector<Cell> game = build(30);
  const std::vector<Cell> unlimited = build(1000000);
  CHECK(game == unlimited);
  const auto& pattern = gen_radial::radial_pattern();
  for (int i = 0; i < gen_radial::kRadialPatternCount; ++i) {
    CHECK(game[static_cast<std::size_t>(i)] == pattern[static_cast<std::size_t>(i)]);
  }
}

TEST_CASE("NumCellsInRadius counts the pattern cells within the radius") {
  // Radius 0 keeps the centre only (float.Epsilon squared underflows to 0, the
  // scan starts at index 0 and radius 1 at index 1 exceeds it). Radius 1 adds
  // the four unit cells, radius 1.5 the four diagonals, 2 the distance 2 cells
  // and 3 everything up to squared length 9 (29 cells). Radius 2.9 stops before
  // the distance 3 cells (25).
  CHECK_EQ(gen_radial::num_cells_in_radius(0.0f), 1);
  CHECK_EQ(gen_radial::num_cells_in_radius(1.0f), 5);
  CHECK_EQ(gen_radial::num_cells_in_radius(1.5f), 9);
  CHECK_EQ(gen_radial::num_cells_in_radius(2.0f), 13);
  CHECK_EQ(gen_radial::num_cells_in_radius(2.9f), 25);
  CHECK_EQ(gen_radial::num_cells_in_radius(3.0f), 29);
  CHECK_EQ(gen_radial::num_cells_in_radius(4.0f), 49);
  CHECK_EQ(gen_radial::num_cells_in_radius(gen_radial::max_radial_pattern_radius()), gen_radial::kRadialPatternCount);
  CHECK_EQ(gen_radial::num_cells_in_radius(1000.0f), gen_radial::kRadialPatternCount);
  CHECK_EQ(gen_radial::radius_of_num_cells(1), 1.0f);
  CHECK_EQ(gen_radial::radius_of_num_cells(5), 1.41421354f);
  CHECK_EQ(gen_radial::radius_of_num_cells(9), 2.0f);
  CHECK_THROWS(gen_radial::radius_of_num_cells(gen_radial::kRadialPatternCount));
}

TEST_CASE("RadialCellsAround offsets the pattern and honours the centre and inner radius") {
  const auto& pattern = gen_radial::radial_pattern();
  const Cell center(50, 60);
  const std::vector<Cell> with_center = collect(gen_radial::radial_cells_around(center, 1.0f, true));
  REQUIRE(with_center.size() == 5);
  CHECK(with_center[0] == center);
  CHECK(with_center[1] == Cell(51, 60));
  CHECK(with_center[4] == Cell(49, 60));
  const std::vector<Cell> without_center = collect(gen_radial::radial_cells_around(center, 1.0f, false));
  REQUIRE(without_center.size() == 4);
  CHECK(without_center[0] == Cell(51, 60));
  // Min radius 1.5 keeps squared lengths of at least 2.25: the four distance 2 cells within radius 2.
  const std::vector<Cell> ring = collect(gen_radial::radial_cells_around(center, 1.5f, 2.0f));
  REQUIRE(ring.size() == 4);
  for (std::size_t i = 0; i < ring.size(); ++i) CHECK(ring[i] == pattern[9 + i] + center);
  // A zero min radius includes the centre.
  const std::vector<Cell> all = collect(gen_radial::radial_cells_around(center, 0.0f, 1.0f));
  REQUIRE(all.size() == 5);
  CHECK(all[0] == center);
  // The game yields a cell when its squared length is at least the minimum's square; with a NaN minimum no
  // comparison holds, so nothing is yielded.
  CHECK(collect(gen_radial::radial_cells_around(center, std::numeric_limits<float>::quiet_NaN(), 1.0f)).empty());
  const std::vector<Cell> offsets = collect(gen_radial::radial_pattern_in_radius(1.0f));
  REQUIRE(offsets.size() == 5);
  CHECK(offsets[0] == Cell(0, 0));
}

TEST_CASE("ManualRadialPattern lists the 49 cells of the 7x7 square in the game's order") {
  const auto& manual = gen_radial::kManualRadialPattern;
  CHECK(manual[0] == Cell(0, 0));
  CHECK(manual[1] == Cell(0, -1));
  CHECK(manual[8] == Cell(-1, -1));
  CHECK(manual[25] == Cell(3, 0));
  CHECK(manual[48] == Cell(-3, -3));
  // The fill counts cut the list where a squared length ends: 9 cells up to
  // length 2, 21 up to 5, 37 up to 10.
  const auto max_length_squared = [&](int count) {
    int m = 0;
    for (int i = 0; i < count; ++i) m = mathf::max(m, manual[static_cast<std::size_t>(i)].length_horizontal_squared());
    return m;
  };
  CHECK_EQ(gen_radial::num_cells_to_fill_for_radius_manual_radial_pattern(0), 1);
  CHECK_EQ(gen_radial::num_cells_to_fill_for_radius_manual_radial_pattern(1), 9);
  CHECK_EQ(gen_radial::num_cells_to_fill_for_radius_manual_radial_pattern(2), 21);
  CHECK_EQ(gen_radial::num_cells_to_fill_for_radius_manual_radial_pattern(3), 37);
  CHECK_EQ(gen_radial::num_cells_to_fill_for_radius_manual_radial_pattern(4), 0);
  CHECK_EQ(max_length_squared(9), 2);
  CHECK_EQ(max_length_squared(21), 5);
  CHECK_EQ(max_length_squared(37), 10);
  CHECK_EQ(manual[37].length_horizontal_squared(), 13);
  CHECK_EQ(manual[21].length_horizontal_squared(), 8);
  CHECK_EQ(manual[9].length_horizontal_squared(), 4);
  // Every cell with both coordinates within 3 appears exactly once.
  std::vector<int> seen(49, 0);
  for (const Cell c : manual) {
    REQUIRE(mathf::abs(c.x) <= 3 && mathf::abs(c.z) <= 3);
    ++seen[static_cast<std::size_t>((c.x + 3) * 7 + (c.z + 3))];
  }
  for (const int n : seen) CHECK_EQ(n, 1);
}
