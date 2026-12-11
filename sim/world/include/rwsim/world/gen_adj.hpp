#pragma once

// Verse.GenAdj: footprints and neighbourhoods of things, with the game's cell
// orders. The direction tables live in rwsim/core/types.hpp.

#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/target.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim::gen_adj {

struct Footprint {
  Cell center;
  IntVec2 size;
};

// GenAdj.AdjustForRotation with the North reference: a horizontal rotation
// swaps the sides, and an even side shifts the centre one cell so the
// footprint stays on the same cells the building was placed over.
constexpr Footprint adjust_for_rotation(Cell center, IntVec2 size, Rot4 rot) {
  if (size.x == 1 && size.z == 1) return {center, size};
  if (rot.is_horizontal()) size = {size.z, size.x};
  Cell offset{0, 0};
  switch (rot.as_int()) {
    case 1: offset = {0, -1}; break;
    case 2: offset = {-1, -1}; break;
    case 3: offset = {-1, 0}; break;
    default: break;
  }
  if (size.x % 2 == 0) center.x += offset.x;
  if (size.z % 2 == 0) center.z += offset.z;
  return {center, size};
}

// GenAdj.OccupiedRect.
constexpr CellRect occupied_rect(Cell center, Rot4 rot, IntVec2 size) {
  const Footprint f = adjust_for_rotation(center, size, rot);
  return CellRect(f.center.x - (f.size.x - 1) / 2, f.center.z - (f.size.z - 1) / 2, f.size.x, f.size.z);
}
constexpr CellRect occupied_rect(Cell center, Rot4 rot, int width, int height) {
  return occupied_rect(center, rot, IntVec2(width, height));
}
inline CellRect occupied_rect(const Thing& t) { return occupied_rect(t.position, t.rotation, t.def->size); }
// GenAdj.RectAbout.
constexpr CellRect rect_about(Cell center, IntVec2 size, Rot4 rot = Rot4::north()) {
  return occupied_rect(center, rot, size);
}
constexpr CellRect rect_about(Cell center, int width, int height, Rot4 rot = Rot4::north()) {
  return occupied_rect(center, rot, IntVec2(width, height));
}

// GenAdj.CellsOccupiedBy: columns left to right, each column bottom to top
// (the opposite nesting from CellRect's enumerator).
inline std::vector<Cell> cells_occupied_by(Cell center, Rot4 rot, IntVec2 size) {
  const Footprint f = adjust_for_rotation(center, size, rot);
  const int min_x = f.center.x - (f.size.x - 1) / 2;
  const int min_z = f.center.z - (f.size.z - 1) / 2;
  const int max_x = min_x + f.size.x - 1;
  const int max_z = min_z + f.size.z - 1;
  std::vector<Cell> out;
  out.reserve(static_cast<std::size_t>(f.size.x) * static_cast<std::size_t>(f.size.z));
  for (int x = min_x; x <= max_x; ++x) {
    for (int z = min_z; z <= max_z; ++z) out.emplace_back(x, z);
  }
  return out;
}
inline std::vector<Cell> cells_occupied_by(const Thing& t) {
  if (t.def->size.x == 1 && t.def->size.z == 1) return {t.position};
  return cells_occupied_by(t.position, t.rotation, t.def->size);
}

// GenAdj.CellsAdjacent8Way: the ring around the footprint, starting at the
// bottom left corner and walking right, up, left, down.
inline std::vector<Cell> cells_adjacent_8way(Cell center, Rot4 rot, IntVec2 size) {
  const Footprint f = adjust_for_rotation(center, size, rot);
  const int min_x = f.center.x - (f.size.x - 1) / 2 - 1;
  const int max_x = min_x + f.size.x + 1;
  const int min_z = f.center.z - (f.size.z - 1) / 2 - 1;
  const int max_z = min_z + f.size.z + 1;
  std::vector<Cell> out;
  out.reserve(static_cast<std::size_t>(2 * (f.size.x + f.size.z) + 4));
  Cell cur(min_x - 1, min_z);
  do {
    ++cur.x;
    out.push_back(cur);
  } while (cur.x < max_x);
  do {
    ++cur.z;
    out.push_back(cur);
  } while (cur.z < max_z);
  do {
    --cur.x;
    out.push_back(cur);
  } while (cur.x > min_x);
  do {
    --cur.z;
    out.push_back(cur);
  } while (cur.z > min_z + 1);
  return out;
}
inline std::vector<Cell> cells_adjacent_8way(const Thing& t) {
  return cells_adjacent_8way(t.position, t.rotation, t.def->size);
}
// GenAdj.CellsAdjacent8Way(TargetInfo): a bare cell uses the AdjacentCells table order instead of the ring walk.
inline std::vector<Cell> cells_adjacent_8way(const LocalTarget& target) {
  if (target.has_thing()) return cells_adjacent_8way(*target.thing);
  std::vector<Cell> out;
  out.reserve(kAdjacentCells.size());
  for (const Cell offset : kAdjacentCells) out.push_back(target.cell + offset);
  return out;
}

// GenAdj.CellsAdjacentCardinal: the ring without its corners, bottom edge
// left to right, right edge upward, top edge right to left, left edge downward.
inline std::vector<Cell> cells_adjacent_cardinal(Cell center, Rot4 rot, IntVec2 size) {
  const Footprint f = adjust_for_rotation(center, size, rot);
  const int min_x = f.center.x - (f.size.x - 1) / 2 - 1;
  const int max_x = min_x + f.size.x + 1;
  const int min_z = f.center.z - (f.size.z - 1) / 2 - 1;
  const int max_z = min_z + f.size.z + 1;
  std::vector<Cell> out;
  out.reserve(static_cast<std::size_t>(2 * (f.size.x + f.size.z)));
  Cell cur(min_x, min_z);
  do {
    ++cur.x;
    out.push_back(cur);
  } while (cur.x < max_x - 1);
  ++cur.x;
  do {
    ++cur.z;
    out.push_back(cur);
  } while (cur.z < max_z - 1);
  ++cur.z;
  do {
    --cur.x;
    out.push_back(cur);
  } while (cur.x > min_x + 1);
  --cur.x;
  do {
    --cur.z;
    out.push_back(cur);
  } while (cur.z > min_z + 1);
  return out;
}
inline std::vector<Cell> cells_adjacent_cardinal(const Thing& t) {
  return cells_adjacent_cardinal(t.position, t.rotation, t.def->size);
}

// GenAdj.CellsAdjacent8WayAndInside: the footprint expanded by one, columns
// left to right and each column bottom to top.
inline std::vector<Cell> cells_adjacent_8way_and_inside(const Thing& t) {
  const Footprint f = adjust_for_rotation(t.position, t.def->size, t.rotation);
  const int min_x = f.center.x - (f.size.x - 1) / 2 - 1;
  const int min_z = f.center.z - (f.size.z - 1) / 2 - 1;
  const int max_x = min_x + f.size.x + 1;
  const int max_z = min_z + f.size.z + 1;
  std::vector<Cell> out;
  out.reserve(static_cast<std::size_t>(f.size.x + 2) * static_cast<std::size_t>(f.size.z + 2));
  for (int x = min_x; x <= max_x; ++x) {
    for (int z = min_z; z <= max_z; ++z) out.emplace_back(x, z);
  }
  return out;
}

// GenAdj.IsInside.
constexpr bool is_inside(Cell root, Cell center, Rot4 rot, IntVec2 size) {
  const Footprint f = adjust_for_rotation(center, size, rot);
  const int min_x = f.center.x - (f.size.x - 1) / 2;
  const int min_z = f.center.z - (f.size.z - 1) / 2;
  const int max_x = min_x + f.size.x - 1;
  const int max_z = min_z + f.size.z - 1;
  return root.x >= min_x && root.x <= max_x && root.z >= min_z && root.z <= max_z;
}
inline bool is_inside(Cell root, const Thing& t) { return is_inside(root, t.position, t.rotation, t.def->size); }

// GenAdj.AdjacentTo8WayOrInside for footprints, things, rects and targets.
constexpr bool adjacent_to_8way_or_inside(Cell root, Cell center, Rot4 rot, IntVec2 size) {
  const Footprint f = adjust_for_rotation(center, size, rot);
  const int min_x = f.center.x - (f.size.x - 1) / 2 - 1;
  const int min_z = f.center.z - (f.size.z - 1) / 2 - 1;
  const int max_x = min_x + f.size.x + 1;
  const int max_z = min_z + f.size.z + 1;
  return root.x >= min_x && root.x <= max_x && root.z >= min_z && root.z <= max_z;
}
inline bool adjacent_to_8way_or_inside(Cell root, const Thing& t) {
  return adjacent_to_8way_or_inside(root, t.position, t.rotation, t.def->size);
}
constexpr bool adjacent_to_8way_or_inside(CellRect rect1, CellRect rect2) {
  if (rect1.is_empty() || rect2.is_empty()) return false;
  return rect1.expanded_by(1).overlaps(rect2);
}
inline bool adjacent_to_8way_or_inside(const Thing& a, const Thing& b) {
  return adjacent_to_8way_or_inside(occupied_rect(a), occupied_rect(b));
}
inline bool adjacent_to_8way_or_inside(Cell root, const LocalTarget& other) {
  if (other.has_thing()) return adjacent_to_8way_or_inside(root, *other.thing);
  return root.adjacent_to_8way_or_inside(other.cell);
}

// GenAdj.IsAdjacentToCardinalOrInside(cell, rect): inside the rect expanded by one, corners excluded.
constexpr bool is_adjacent_to_cardinal_or_inside(Cell me, CellRect other) {
  if (other.is_empty()) return false;
  const CellRect expanded = other.expanded_by(1);
  return expanded.contains(me) && !expanded.is_corner(me);
}
// GenAdj.IsAdjacentToCardinalOrInside(rect, rect): walks the edge of the first
// rect expanded by one and asks whether the second contains a non-corner cell.
constexpr bool is_adjacent_to_cardinal_or_inside(CellRect rect1, CellRect rect2) {
  if (rect1.is_empty() || rect2.is_empty()) return false;
  const CellRect e = rect1.expanded_by(1);
  const auto hit = [&](int x, int z) {
    return rect2.contains(Cell(x, z)) && (x != e.min_x || z != e.min_z) && (x != e.min_x || z != e.max_z) &&
           (x != e.max_x || z != e.min_z) && (x != e.max_x || z != e.max_z);
  };
  int x = e.min_x;
  int z = e.min_z;
  for (; x <= e.max_x; ++x) {
    if (hit(x, z)) return true;
  }
  --x;
  for (++z; z <= e.max_z; ++z) {
    if (hit(x, z)) return true;
  }
  --z;
  for (--x; x >= e.min_x; --x) {
    if (hit(x, z)) return true;
  }
  ++x;
  for (--z; z > e.min_z; --z) {
    if (hit(x, z)) return true;
  }
  return false;
}
inline bool is_adjacent_to_cardinal_or_inside(const Thing& a, const Thing& b) {
  return is_adjacent_to_cardinal_or_inside(occupied_rect(a), occupied_rect(b));
}

}  // namespace rwsim::gen_adj
