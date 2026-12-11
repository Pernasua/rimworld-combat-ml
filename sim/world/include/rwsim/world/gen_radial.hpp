#pragma once

// Verse.GenRadial: the offsets around a cell ordered by distance. The game
// builds RadialPattern once with List<IntVec3>.Sort on LengthHorizontalSquared,
// a comparison with many ties, so the order inside each distance ring is the
// one .NET's unstable introsort leaves (rwsim/core/dotnet_sort.hpp); every
// radial search in the game walks that order.

#include <array>
#include <cstddef>

#include "rwsim/core/types.hpp"

namespace rwsim::gen_radial {

// GenRadial.RadialPatternCount and MAX_RADIUS.
inline constexpr int kRadialPatternCount = 20000;
inline constexpr int kMaxRadius = 80;

// GenRadial.ManualRadialPattern: the 49 offsets of the 7x7 square around the centre, hand ordered.
inline constexpr std::array<Cell, 49> kManualRadialPattern{{
    {0, 0},   {0, -1},  {1, 0},   {0, 1},   {-1, 0},  {1, -1},  {1, 1},   {-1, 1},  {-1, -1}, {2, 0},
    {-2, 0},  {0, 2},   {0, -2},  {2, 1},   {2, -1},  {-2, 1},  {-2, -1}, {-1, 2},  {1, 2},   {-1, -2},
    {1, -2},  {2, 2},   {-2, -2}, {2, -2},  {-2, 2},  {3, 0},   {0, 3},   {-3, 0},  {0, -3},  {3, 1},
    {-3, -1}, {1, 3},   {-1, -3}, {-3, 1},  {3, -1},  {-1, 3},  {1, -3},  {3, 2},   {-3, -2}, {2, 3},
    {-2, -3}, {-3, 2},  {3, -2},  {-2, 3},  {2, -3},  {3, 3},   {3, -3},  {-3, 3},  {-3, -3},
}};

// GenRadial.RadialPattern and RadialPatternRadii.
const std::array<Cell, kRadialPatternCount>& radial_pattern();
const std::array<float, kRadialPatternCount>& radial_pattern_radii();
// GenRadial.MaxRadialPatternRadius: the radius of the last pattern cell.
float max_radial_pattern_radius();
// GenRadial.NumCellsInRadius: how many pattern cells lie within the radius
// (the whole pattern when the radius reaches MaxRadialPatternRadius, which the game logs as an error).
int num_cells_in_radius(float radius);
// GenRadial.RadiusOfNumCells: the radius of the pattern cell at that index.
float radius_of_num_cells(int num_cells);
// GenRadial.NumCellsToFillForRadius_ManualRadialPattern: 1, 9, 21, 37 for radii
// 0 to 3 (the game logs other radii as an error and returns 0).
int num_cells_to_fill_for_radius_manual_radial_pattern(int radius);

// RadialPattern[i] + center for i in [first, end), keeping only offsets whose
// squared length (as float) is at least min_radius_squared.
class RadialCells {
 public:
  struct Sentinel {};
  class Iterator {
   public:
    using difference_type = std::ptrdiff_t;
    using value_type = Cell;

    Iterator(const RadialCells& range, int index) : range_(&range), index_(index) { skip_filtered(); }
    Cell operator*() const;
    Iterator& operator++() {
      ++index_;
      skip_filtered();
      return *this;
    }
    void operator++(int) { ++*this; }
    friend bool operator==(const Iterator& it, Sentinel) { return it.index_ >= it.range_->end_; }

   private:
    void skip_filtered();
    const RadialCells* range_;
    int index_;
  };

  RadialCells(Cell center, int first, int end, float min_radius_squared)
      : center_(center), first_(first), end_(end), min_radius_squared_(min_radius_squared) {}
  Iterator begin() const { return Iterator(*this, first_); }
  Sentinel end() const { return {}; }
  Cell center() const { return center_; }
  // The pattern indices covered before filtering.
  int first_index() const { return first_; }
  int end_index() const { return end_; }

 private:
  Cell center_;
  int first_;
  int end_;
  float min_radius_squared_;
};

// GenRadial.RadialPatternInRadius: the offsets themselves.
RadialCells radial_pattern_in_radius(float radius);
// GenRadial.RadialCellsAround(center, radius, useCenter).
RadialCells radial_cells_around(Cell center, float radius, bool use_center);
// GenRadial.RadialCellsAround(center, minRadius, maxRadius): cells at least minRadius away.
RadialCells radial_cells_around(Cell center, float min_radius, float max_radius);

}  // namespace rwsim::gen_radial
