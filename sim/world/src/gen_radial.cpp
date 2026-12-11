#include "rwsim/world/gen_radial.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

#include "rwsim/core/dotnet_sort.hpp"

namespace rwsim::gen_radial {

namespace {

struct Pattern {
  std::array<Cell, kRadialPatternCount> cells{};
  std::array<float, kRadialPatternCount> radii{};
  // GenRadial.LengthSquaredToIndexArray: the first pattern index at each
  // squared length, with gaps filled from the previous occupied length.
  std::array<int, kMaxRadius * kMaxRadius + 1> length_squared_to_index{};
};

// GenRadial.SetupRadialPattern. The list is sorted with the game's comparison:
// squared lengths as floats, -1 below, 1 above, 0 when equal. The GenRadial
// test shows the sort never reaches its depth limit.
Pattern build_pattern() {
  std::vector<Cell> list;
  list.reserve(static_cast<std::size_t>(4 * kMaxRadius * kMaxRadius));
  for (int i = -kMaxRadius; i < kMaxRadius; ++i) {
    for (int j = -kMaxRadius; j < kMaxRadius; ++j) list.emplace_back(i, j);
  }
  dotnet::sort(list, [](Cell a, Cell b) {
    const float la = static_cast<float>(a.length_horizontal_squared());
    const float lb = static_cast<float>(b.length_horizontal_squared());
    if (la < lb) return -1;
    return la != lb ? 1 : 0;
  });
  Pattern p;
  for (int i = 0; i < kRadialPatternCount; ++i) {
    p.cells[static_cast<std::size_t>(i)] = list[static_cast<std::size_t>(i)];
    p.radii[static_cast<std::size_t>(i)] = list[static_cast<std::size_t>(i)].length_horizontal();
  }
  // GenRadial.BuildLengthSquaredIndex.
  p.length_squared_to_index.fill(-1);
  for (int i = 0; i < kRadialPatternCount; ++i) {
    const int length_squared = p.cells[static_cast<std::size_t>(i)].length_horizontal_squared();
    int& slot = p.length_squared_to_index.at(static_cast<std::size_t>(length_squared));
    if (slot == -1) slot = i;
  }
  int last = 0;
  for (int& slot : p.length_squared_to_index) {
    if (slot != -1) {
      last = slot;
    } else {
      slot = last;
    }
  }
  return p;
}

// Built once; immutable afterwards, like the game's static tables.
const Pattern& pattern() {
  static const Pattern p = build_pattern();
  return p;
}

}  // namespace

const std::array<Cell, kRadialPatternCount>& radial_pattern() { return pattern().cells; }
const std::array<float, kRadialPatternCount>& radial_pattern_radii() { return pattern().radii; }
float max_radial_pattern_radius() { return pattern().radii.back(); }

int num_cells_in_radius(float radius) {
  const Pattern& p = pattern();
  if (radius >= max_radial_pattern_radius()) return kRadialPatternCount;
  // The radius widened by float.Epsilon bounds the cells. The floor of its
  // float square, capped at the table's end, gives the first pattern index
  // worth testing; the count ends at the first cell farther out.
  const float bound = radius + std::numeric_limits<float>::denorm_min();
  const int first_length_squared =
      std::min(static_cast<int>(std::floor(static_cast<double>(bound * bound))), kMaxRadius * kMaxRadius);
  const int first = p.length_squared_to_index[static_cast<std::size_t>(first_length_squared)];
  for (int index = first; index < kRadialPatternCount; ++index) {
    if (p.radii[static_cast<std::size_t>(index)] > bound) return index;
  }
  return kRadialPatternCount;
}

float radius_of_num_cells(int num_cells) {
  if (num_cells < 0 || num_cells >= kRadialPatternCount) {
    throw std::out_of_range("GenRadial.RadiusOfNumCells: index outside RadialPatternRadii");
  }
  return pattern().radii[static_cast<std::size_t>(num_cells)];
}

int num_cells_to_fill_for_radius_manual_radial_pattern(int radius) {
  switch (radius) {
    case 0: return 1;
    case 1: return 9;
    case 2: return 21;
    case 3: return 37;
    default: return 0;
  }
}

Cell RadialCells::Iterator::operator*() const {
  return radial_pattern()[static_cast<std::size_t>(index_)] + range_->center_;
}

void RadialCells::Iterator::skip_filtered() {
  // RadialCellsAround yields a cell when its squared length reaches the minimum, so a NaN minimum yields none.
  const auto& cells = radial_pattern();
  while (index_ < range_->end_ &&
         !(static_cast<float>(cells[static_cast<std::size_t>(index_)].length_horizontal_squared()) >=
           range_->min_radius_squared_)) {
    ++index_;
  }
}

RadialCells radial_pattern_in_radius(float radius) {
  return RadialCells(Cell(0, 0), 0, num_cells_in_radius(radius), 0.0f);
}

RadialCells radial_cells_around(Cell center, float radius, bool use_center) {
  return RadialCells(center, use_center ? 0 : 1, num_cells_in_radius(radius), 0.0f);
}

RadialCells radial_cells_around(Cell center, float min_radius, float max_radius) {
  return RadialCells(center, 0, num_cells_in_radius(max_radius), min_radius * min_radius);
}

}  // namespace rwsim::gen_radial
