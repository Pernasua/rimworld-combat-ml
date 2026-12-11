#pragma once

// Geometry types with the game's semantics: IntVec3 (as Cell, since y is always
// 0 on a map), Unity's Vector3, Rot4, CellRect and the GenAdj direction tables.
// Integer math follows the C# members named in the comments; float results are
// computed the way the game computes them (GenMath.Sqrt is (float)Math.Sqrt).

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "rwsim/core/unity_math.hpp"

namespace rwsim {

struct Cell;
struct CellRect;
struct Rot4;

// Verse.RotationDirection: the amount Rot4.Rotated adds, in quarter turns.
enum class RotationDirection : std::uint8_t { None = 0, Clockwise = 1, Opposite = 2, Counterclockwise = 3 };

// UnityStubs Vector3. Components and dot products use float arithmetic.
struct Vector3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;

  constexpr Vector3() = default;
  constexpr Vector3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

  friend constexpr Vector3 operator+(Vector3 a, Vector3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
  friend constexpr Vector3 operator-(Vector3 a, Vector3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
  friend constexpr Vector3 operator-(Vector3 a) { return {-a.x, -a.y, -a.z}; }
  friend constexpr Vector3 operator*(Vector3 a, float d) { return {a.x * d, a.y * d, a.z * d}; }
  friend constexpr Vector3 operator*(float d, Vector3 a) { return {a.x * d, a.y * d, a.z * d}; }
  friend constexpr Vector3 operator/(Vector3 a, float d) { return {a.x / d, a.y / d, a.z / d}; }

  constexpr float sqr_magnitude() const { return x * x + y * y + z * z; }
  float magnitude() const { return static_cast<float>(std::sqrt(static_cast<double>(sqr_magnitude()))); }
  // UnityStubs Vector3.Equals delegates to Single.Equals for each component.
  friend bool operator==(Vector3 a, Vector3 b) {
    const auto equal = [](float lhs, float rhs) {
      return lhs == rhs || (std::isnan(lhs) && std::isnan(rhs));
    };
    return equal(a.x, b.x) && equal(a.y, b.y) && equal(a.z, b.z);
  }
  // Unity Vector3.Normalize: zero below a magnitude of 1e-5.
  Vector3 normalized() const {
    const float m = magnitude();
    if (m > 1e-05f) return *this / m;
    return {};
  }
  // Verse extensions.
  float magnitude_horizontal() const { return mathf::sqrt(x * x + z * z); }
  constexpr float magnitude_horizontal_squared() const { return x * x + z * z; }
  constexpr Vector3 y_to_0() const { return {x, 0.0f, z}; }
  // new IntVec3(Vector3) truncates toward zero.
  constexpr Cell to_cell() const;
};

// UnityEngine.Vector3.Dot, Angle (degrees, 0 when either vector is near zero)
// and SignedAngle about an axis, as Unity's managed code computes them.
constexpr float dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float vector3_angle(Vector3 from, Vector3 to) {
  const double denominator = std::sqrt(static_cast<double>(from.sqr_magnitude()) * to.sqr_magnitude());
  if (denominator < 1e-15) return 0.0f;
  const double cosine = std::clamp(static_cast<double>(dot(from, to)) / denominator, -1.0, 1.0);
  return static_cast<float>(std::acos(cosine) * 57.2957795);
}
inline float vector3_signed_angle(Vector3 from, Vector3 to, Vector3 axis) {
  const float angle = vector3_angle(from, to);
  const float cross_x = from.y * to.z - from.z * to.y;
  const float cross_y = from.z * to.x - from.x * to.z;
  const float cross_z = from.x * to.y - from.y * to.x;
  return angle * mathf::sign(axis.x * cross_x + axis.y * cross_y + axis.z * cross_z);
}

// Vector3Utility.RotatedBy: Quaternion.AngleAxis(angle, Vector3.up) * v,
// with Unity's float Quaternion * Vector3 product written out for the
// rotation (0, sin(half), 0, cos(half)). Unity's AngleAxis is native code; the
// half angle's sine and cosine are the double functions rounded to float.
inline Vector3 rotated_by(Vector3 v, float angle) {
  const float half = angle * mathf::kDeg2Rad * 0.5f;
  const float qx = 0.0f;
  const float qy = mathf::sin(half);
  const float qz = 0.0f;
  const float qw = mathf::cos(half);
  const float x2 = qx * 2.0f;
  const float y2 = qy * 2.0f;
  const float z2 = qz * 2.0f;
  const float xx = qx * x2;
  const float yy = qy * y2;
  const float zz = qz * z2;
  const float xy = qx * y2;
  const float xz = qx * z2;
  const float yz = qy * z2;
  const float wx = qw * x2;
  const float wy = qw * y2;
  const float wz = qw * z2;
  return {(1.0f - (yy + zz)) * v.x + (xy - wz) * v.y + (xz + wy) * v.z,
          (xy + wz) * v.x + (1.0f - (xx + zz)) * v.y + (yz - wx) * v.z,
          (xz - wy) * v.x + (yz + wx) * v.y + (1.0f - (xx + yy)) * v.z};
}

// Unity Vector2, in float as in C#.
struct Vector2 {
  float x = 0.0f;
  float y = 0.0f;

  constexpr Vector2() = default;
  constexpr Vector2(float x_, float y_) : x(x_), y(y_) {}

  friend constexpr Vector2 operator+(Vector2 a, Vector2 b) { return {a.x + b.x, a.y + b.y}; }
  friend constexpr Vector2 operator-(Vector2 a, Vector2 b) { return {a.x - b.x, a.y - b.y}; }
  friend constexpr Vector2 operator-(Vector2 a) { return {-a.x, -a.y}; }
  friend constexpr Vector2 operator*(Vector2 a, float d) { return {a.x * d, a.y * d}; }
  friend constexpr Vector2 operator*(float d, Vector2 a) { return {a.x * d, a.y * d}; }
  friend constexpr Vector2 operator/(Vector2 a, float d) { return {a.x / d, a.y / d}; }

  constexpr float sqr_magnitude() const { return x * x + y * y; }
  float magnitude() const { return mathf::sqrt(x * x + y * y); }
  // Unity Vector2.Normalize: zero below a magnitude of 1e-5.
  Vector2 normalized() const {
    const float m = magnitude();
    if (m > 1e-05f) return *this / m;
    return {};
  }
  // Vector2.LerpUnclamped.
  static constexpr Vector2 lerp_unclamped(Vector2 a, Vector2 b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
  }
  // Vector2Utility.ToVector3: (x, 0, y).
  constexpr Vector3 to_vector3() const { return {x, 0.0f, y}; }
  // Vector2Utility.RotatedBy: counter-clockwise by the angle in degrees
  // (Mathf.Sin and Mathf.Cos of degrees * (MathF.PI / 180)).
  Vector2 rotated_by(float degrees) const {
    const float s = mathf::sin(degrees * (mathf::kPi / 180.0f));
    const float c = mathf::cos(degrees * (mathf::kPi / 180.0f));
    return {c * x - s * y, s * x + c * y};
  }
};

struct IntVec2 {
  int x = 0;
  int z = 0;
  constexpr IntVec2() = default;
  constexpr IntVec2(int x_, int z_) : x(x_), z(z_) {}
  friend constexpr bool operator==(IntVec2, IntVec2) = default;
  // IntVec2.ToIntVec3.
  constexpr Cell to_cell() const;
};

// IntVec3 with y dropped. The invalid sentinel mirrors IntVec3.Invalid.
struct Cell {
  int x = 0;
  int z = 0;

  constexpr Cell() = default;
  constexpr Cell(int x_, int z_) : x(x_), z(z_) {}

  static constexpr Cell invalid() { return {-1000, -1000}; }
  constexpr bool is_valid() const { return !(x == -1000 && z == -1000); }

  friend constexpr bool operator==(Cell, Cell) = default;
  // Row-major order (z, then x) for deterministic ordered containers.
  friend constexpr bool operator<(Cell a, Cell b) { return a.z != b.z ? a.z < b.z : a.x < b.x; }
  friend constexpr Cell operator+(Cell a, Cell b) { return {a.x + b.x, a.z + b.z}; }
  friend constexpr Cell operator-(Cell a, Cell b) { return {a.x - b.x, a.z - b.z}; }
  friend constexpr Cell operator-(Cell a) { return {-a.x, -a.z}; }
  friend constexpr Cell operator*(Cell a, int k) { return {a.x * k, a.z * k}; }
  friend constexpr Cell operator*(int k, Cell a) { return {a.x * k, a.z * k}; }
  friend constexpr Cell operator/(Cell a, int k) { return {a.x / k, a.z / k}; }

  constexpr IntVec2 to_intvec2() const { return {x, z}; }
  constexpr int length_horizontal_squared() const { return x * x + z * z; }
  // IntVec3.LengthHorizontal: GenMath.Sqrt of the squared length taken as a float.
  float length_horizontal() const { return mathf::sqrt(static_cast<float>(x * x + z * z)); }
  constexpr int length_manhattan() const { return (x < 0 ? -x : x) + (z < 0 ? -z : z); }
  // IntVec3.IsCardinal: on an axis through the origin.
  constexpr bool is_cardinal() const { return x == 0 || z == 0; }
  // IntVec3.AngleFlat: Quaternion.LookRotation(v).eulerAngles.y, the clockwise
  // angle from north (+z) in [0, 360); 0 for the zero vector.
  float angle_flat() const {
    if (x == 0 && z == 0) return 0.0f;
    float angle = mathf::atan2(static_cast<float>(x), static_cast<float>(z)) * mathf::kRad2Deg;
    if (angle < 0.0f) angle += 360.0f;
    return angle;
  }
  float distance_to(Cell o) const { return (*this - o).length_horizontal(); }
  constexpr int distance_to_squared(Cell o) const { return (*this - o).length_horizontal_squared(); }
  // IntVec3.InHorDistOf: the integer differences become floats before squaring.
  bool in_hor_dist_of(Cell other, float max_dist) const {
    const float dx = static_cast<float>(x - other.x);
    const float dz = static_cast<float>(z - other.z);
    return dx * dx + dz * dz <= max_dist * max_dist;
  }

  constexpr Vector3 to_vector3() const { return {static_cast<float>(x), 0.0f, static_cast<float>(z)}; }
  constexpr Vector3 to_vector3_shifted() const {
    return {static_cast<float>(x) + 0.5f, 0.0f, static_cast<float>(z) + 0.5f};
  }

  // IntVec3.AdjacentToCardinal: false for the invalid cell.
  constexpr bool adjacent_to_cardinal(Cell o) const {
    if (!is_valid()) return false;
    return (o.z == z && (o.x == x + 1 || o.x == x - 1)) || (o.x == x && (o.z == z + 1 || o.z == z - 1));
  }
  // IntVec3.AdjacentToDiagonal.
  constexpr bool adjacent_to_diagonal(Cell o) const {
    if (!is_valid()) return false;
    return mathf::abs(x - o.x) == 1 && mathf::abs(z - o.z) == 1;
  }
  // IntVec3.AdjacentTo: diagonal or cardinal neighbour.
  constexpr bool adjacent_to(Cell o) const { return adjacent_to_diagonal(o) || adjacent_to_cardinal(o); }
  // IntVec3.CardinalTo: on the same row or column, both cells valid.
  constexpr bool cardinal_to(Cell o) const { return is_valid() && o.is_valid() && (o.z == z || o.x == x); }
  // GenAdj.AdjacentTo8Way: one of the eight neighbours, never the cell itself.
  constexpr bool adjacent_to_8way(Cell o) const {
    const int dx = x - o.x;
    const int dz = z - o.z;
    if (dx == 0 && dz == 0) return false;
    return dx >= -1 && dx <= 1 && dz >= -1 && dz <= 1;
  }
  // GenAdj.AdjacentTo8WayOrInside.
  constexpr bool adjacent_to_8way_or_inside(Cell o) const {
    const int dx = x - o.x;
    const int dz = z - o.z;
    return dx >= -1 && dx <= 1 && dz >= -1 && dz <= 1;
  }
  // GenGrid.InBounds: an unsigned compare against the map size.
  constexpr bool in_bounds(IntVec2 size) const {
    return static_cast<unsigned>(x) < static_cast<unsigned>(size.x) &&
           static_cast<unsigned>(z) < static_cast<unsigned>(size.z);
  }
  // IntVec3.ClampInsideRect and ClampInsideMap.
  constexpr Cell clamp_inside_rect(CellRect rect) const;
  constexpr Cell clamp_inside_map(IntVec2 size) const;
  // IntVec3Utility.RotatedBy: a quarter turn clockwise maps (x, z) to (z, -x).
  constexpr Cell rotated_by(Rot4 rot) const;
  constexpr Cell rotated_by(RotationDirection dir) const;
};

constexpr Cell Vector3::to_cell() const { return {static_cast<int>(x), static_cast<int>(z)}; }
constexpr Cell IntVec2::to_cell() const { return {x, z}; }

// IntVec3.ToString without the y coordinate, for error messages: "(x, z)".
inline std::string to_string(Cell c) { return "(" + std::to_string(c.x) + ", " + std::to_string(c.z) + ")"; }

// Rot4: 0 North, 1 East, 2 South, 3 West.
struct Rot4 {
  std::uint8_t value = 0;

  constexpr Rot4() = default;
  // new Rot4(int): GenMath.PositiveMod(newRot, 4), the low two bits of a two's complement int.
  constexpr explicit Rot4(int v) : value(static_cast<std::uint8_t>(v & 3)) {}
  static constexpr Rot4 north() { return Rot4(0); }
  static constexpr Rot4 east() { return Rot4(1); }
  static constexpr Rot4 south() { return Rot4(2); }
  static constexpr Rot4 west() { return Rot4(3); }

  friend constexpr bool operator==(Rot4, Rot4) = default;
  constexpr int as_int() const { return value; }
  constexpr bool is_horizontal() const { return value == 1 || value == 3; }
  constexpr bool is_vertical() const { return value == 0 || value == 2; }
  constexpr Rot4 opposite() const { return Rot4(value + 2); }
  // Rot4.Rotated: Rot4.Rotate adds the direction's quarter turns.
  constexpr Rot4 rotated(RotationDirection dir) const { return Rot4(value + static_cast<int>(dir)); }
  constexpr float as_angle() const { return static_cast<float>(value) * 90.0f; }
  // Rot4.FacingCell (also Rot4.AsIntVec3).
  constexpr Cell facing_cell() const {
    switch (value) {
      case 0: return {0, 1};
      case 1: return {1, 0};
      case 2: return {0, -1};
      default: return {-1, 0};
    }
  }
  // Rot4.RighthandCell.
  constexpr Cell righthand_cell() const {
    switch (value) {
      case 0: return {1, 0};
      case 1: return {0, -1};
      case 2: return {-1, 0};
      default: return {0, 1};
    }
  }
  // Rot4.FromAngleFlat: 45 degree sectors around each facing, the angle wrapped into [0, 360).
  static Rot4 from_angle_flat(float angle) {
    angle = genmath::positive_mod(angle, 360.0f);
    if (angle < 45.0f) return north();
    if (angle < 135.0f) return east();
    if (angle < 225.0f) return south();
    if (angle < 315.0f) return west();
    return north();
  }
  // Rot4.FromIntVec3: the facing of a unit offset; anything else is North (the game logs an error).
  static constexpr Rot4 from_cell(Cell offset) {
    if (offset.x == 1) return east();
    if (offset.x == -1) return west();
    if (offset.z == 1) return north();
    if (offset.z == -1) return south();
    return north();
  }
  // Rot4.GetRelativeRotation: the turns from one facing to the other.
  static constexpr RotationDirection relative_rotation(Rot4 from, Rot4 to) {
    return static_cast<RotationDirection>((to.value - from.value) & 3);
  }
};

constexpr Cell Cell::rotated_by(Rot4 rot) const {
  switch (rot.value) {
    case 1: return {z, -x};
    case 2: return {-x, -z};
    case 3: return {-z, x};
    default: return *this;
  }
}
constexpr Cell Cell::rotated_by(RotationDirection dir) const { return rotated_by(Rot4(static_cast<int>(dir))); }

// Inclusive cell rectangle (Verse.CellRect). The default is CellRect.Empty.
struct CellRect {
  int min_x = 0;
  int min_z = 0;
  int max_x = -1;
  int max_z = -1;

  constexpr CellRect() = default;
  // new CellRect(minX, minZ, width, height).
  constexpr CellRect(int min_x_, int min_z_, int width, int height)
      : min_x(min_x_), min_z(min_z_), max_x(min_x_ + width - 1), max_z(min_z_ + height - 1) {}

  static constexpr CellRect empty() { return {}; }
  // CellRect.FromLimits orders each axis with Mathf.Min and Mathf.Max.
  static constexpr CellRect from_limits(int min_x, int min_z, int max_x, int max_z) {
    CellRect r;
    r.min_x = mathf::min(min_x, max_x);
    r.min_z = mathf::min(min_z, max_z);
    r.max_x = mathf::max(max_x, min_x);
    r.max_z = mathf::max(max_z, min_z);
    return r;
  }
  static constexpr CellRect from_limits(Cell first, Cell second) {
    return from_limits(first.x, first.z, second.x, second.z);
  }
  // CellRect.CenteredOn(center, radius).
  static constexpr CellRect centered_on(Cell c, int radius) {
    CellRect r;
    r.min_x = c.x - radius;
    r.max_x = c.x + radius;
    r.min_z = c.z - radius;
    r.max_z = c.z + radius;
    return r;
  }
  // CellRect.CenteredOn(center, width, height): the centre lands on the upper half of an even side.
  static constexpr CellRect centered_on(Cell c, int width, int height) {
    return CellRect(c.x - width / 2, c.z - height / 2, width, height);
  }
  static constexpr CellRect centered_on(Cell c, IntVec2 size) { return centered_on(c, size.x, size.z); }
  // CellRect.SingleCell.
  static constexpr CellRect single_cell(Cell c) { return CellRect(c.x, c.z, 1, 1); }
  // CellRect.WholeMap.
  static constexpr CellRect whole_map(IntVec2 size) { return CellRect(0, 0, size.x, size.z); }

  friend constexpr bool operator==(CellRect, CellRect) = default;

  // CellRect.Width and Height are zero once the limits cross.
  constexpr int width() const { return min_x > max_x ? 0 : max_x - min_x + 1; }
  constexpr int height() const { return min_z > max_z ? 0 : max_z - min_z + 1; }
  constexpr IntVec2 size() const { return {width(), height()}; }
  constexpr int area() const { return width() * height(); }
  constexpr bool is_empty() const { return width() <= 0 || height() <= 0; }
  constexpr Cell min() const { return {min_x, min_z}; }
  constexpr Cell max() const { return {max_x, max_z}; }
  // CellRect.CenterCell.
  constexpr Cell center_cell() const { return {min_x + width() / 2, min_z + height() / 2}; }
  constexpr bool contains(Cell c) const { return c.x >= min_x && c.x <= max_x && c.z >= min_z && c.z <= max_z; }
  // CellRect.InBounds(map).
  constexpr bool in_bounds(IntVec2 map_size) const {
    return min_x >= 0 && min_z >= 0 && max_x < map_size.x && max_z < map_size.z;
  }
  // CellRect.Overlaps: empty rects overlap nothing.
  constexpr bool overlaps(CellRect o) const {
    if (is_empty() || o.is_empty()) return false;
    return min_x <= o.max_x && max_x >= o.min_x && max_z >= o.min_z && min_z <= o.max_z;
  }
  // CellRect.FullyContainedWithin.
  constexpr bool fully_contained_within(CellRect within) const { return clip_inside_rect(within) == *this; }
  // CellRect.IsOnEdge(c).
  constexpr bool is_on_edge(Cell c) const {
    const bool in_z = c.z >= min_z && c.z <= max_z;
    const bool in_x = c.x >= min_x && c.x <= max_x;
    return ((c.x == min_x || c.x == max_x) && in_z) || ((c.z == min_z || c.z == max_z) && in_x);
  }
  // CellRect.IsOnEdge(c, rot): on the edge facing that way.
  constexpr bool is_on_edge(Cell c, Rot4 rot) const {
    if (rot == Rot4::west()) return c.x == min_x && c.z >= min_z && c.z <= max_z;
    if (rot == Rot4::east()) return c.x == max_x && c.z >= min_z && c.z <= max_z;
    if (rot == Rot4::south()) return c.z == min_z && c.x >= min_x && c.x <= max_x;
    return c.z == max_z && c.x >= min_x && c.x <= max_x;
  }
  // CellRect.IsOnEdge(c, edgeWidth): inside the rect but not in its interior.
  constexpr bool is_on_edge(Cell c, int edge_width) const {
    if (!contains(c)) return false;
    const bool interior = c.x >= min_x + edge_width && c.z >= min_z + edge_width &&
                          c.x < max_x + 1 - edge_width && c.z < max_z + 1 - edge_width;
    return !interior;
  }
  // CellRect.IsCorner.
  constexpr bool is_corner(Cell c) const {
    return (c.x == min_x || c.x == max_x) && (c.z == min_z || c.z == max_z);
  }
  // CellRect.GetCorner: the corner on the right (clockwise) or left of the given edge.
  constexpr Cell get_corner(Rot4 rot, bool clockwise = true) const {
    switch (rot.value) {
      case 0: return {clockwise ? max_x : min_x, max_z};
      case 1: return {clockwise ? max_x : min_x, min_z};
      case 2: return {clockwise ? min_x : max_x, min_z};
      default: return {clockwise ? min_x : max_x, max_z};
    }
  }
  // CellRect.ClipInsideMap: each limit clamped on its own, so a rect outside the map can end up with crossed limits.
  constexpr CellRect clip_inside_map(IntVec2 map_size) const {
    CellRect r = *this;
    if (r.min_x < 0) r.min_x = 0;
    if (r.min_z < 0) r.min_z = 0;
    if (r.max_x > map_size.x - 1) r.max_x = map_size.x - 1;
    if (r.max_z > map_size.z - 1) r.max_z = map_size.z - 1;
    return r;
  }
  // CellRect.ClipInsideRect.
  constexpr CellRect clip_inside_rect(CellRect other) const {
    CellRect r = *this;
    if (r.min_x < other.min_x) r.min_x = other.min_x;
    if (r.max_x > other.max_x) r.max_x = other.max_x;
    if (r.min_z < other.min_z) r.min_z = other.min_z;
    if (r.max_z > other.max_z) r.max_z = other.max_z;
    return r;
  }
  // CellRect.ClosestCellTo.
  constexpr Cell closest_cell_to(Cell c) const {
    if (contains(c)) return c;
    if (c.x < min_x) {
      if (c.z < min_z) return {min_x, min_z};
      if (c.z > max_z) return {min_x, max_z};
      return {min_x, c.z};
    }
    if (c.x > max_x) {
      if (c.z < min_z) return {max_x, min_z};
      if (c.z > max_z) return {max_x, max_z};
      return {max_x, c.z};
    }
    if (c.z < min_z) return {c.x, min_z};
    return {c.x, max_z};
  }
  // CellRect.ClosestDistSquaredTo: an integer distance returned as float.
  constexpr float closest_dist_squared_to(Cell c) const {
    if (contains(c)) return 0.0f;
    return static_cast<float>((c - closest_cell_to(c)).length_horizontal_squared());
  }
  // CellRect.ClosestDistanceTo.
  float closest_distance_to(Cell c) const { return closest_cell_to(c).distance_to(c); }
  // CellRect.ExpandedBy and ContractedBy.
  constexpr CellRect expanded_by(int x, int z) const {
    CellRect r = *this;
    r.min_x -= x;
    r.min_z -= z;
    r.max_x += x;
    r.max_z += z;
    return r;
  }
  constexpr CellRect expanded_by(int dist) const { return expanded_by(dist, dist); }
  constexpr CellRect expanded_by(Cell offset) const { return expanded_by(offset.x, offset.z); }
  constexpr CellRect contracted_by(int x, int z) const { return expanded_by(-x, -z); }
  constexpr CellRect contracted_by(int dist) const { return expanded_by(-dist, -dist); }
  // CellRect.MovedBy.
  constexpr CellRect moved_by(Cell offset) const {
    CellRect r = *this;
    r.min_x += offset.x;
    r.min_z += offset.z;
    r.max_x += offset.x;
    r.max_z += offset.z;
    return r;
  }
  constexpr CellRect moved_by(int x, int z) const { return moved_by(Cell(x, z)); }
  // CellRect.Encapsulate returns the enlarged rect.
  constexpr CellRect encapsulate(CellRect other) const {
    CellRect r = *this;
    r.min_x = mathf::min(min_x, other.min_x);
    r.min_z = mathf::min(min_z, other.min_z);
    r.max_x = mathf::max(max_x, other.max_x);
    r.max_z = mathf::max(max_z, other.max_z);
    return r;
  }
  constexpr CellRect encapsulate(Cell point) const {
    CellRect r = *this;
    r.min_x = mathf::min(min_x, point.x);
    r.min_z = mathf::min(min_z, point.z);
    r.max_x = mathf::max(max_x, point.x);
    r.max_z = mathf::max(max_z, point.z);
    return r;
  }
  // CellRect.IndexOf: row-major inside the rect.
  constexpr int index_of(Cell c) const { return c.x - min_x + (c.z - min_z) * width(); }
  // CellRect.EdgeCellsCount.
  constexpr int edge_cells_count() const {
    const int a = area();
    if (a == 0) return 0;
    if (a == 1) return 1;
    return width() * 2 + (height() - 2) * 2;
  }

  // CellRect.Enumerator: x advances first and wraps to the next row. The row
  // test runs after the wrap, so a rect whose maxX is below minX still yields
  // one cell per remaining row, exactly as the game's enumerator does.
  struct Sentinel {};
  class Iterator {
   public:
    using difference_type = std::ptrdiff_t;
    using value_type = Cell;

    constexpr explicit Iterator(const CellRect& rect)
        : min_x_(rect.min_x), max_x_(rect.max_x), max_z_(rect.max_z), x_(rect.min_x - 1), z_(rect.min_z) {
      move_next();
    }
    constexpr Cell operator*() const { return {x_, z_}; }
    constexpr Iterator& operator++() {
      move_next();
      return *this;
    }
    constexpr void operator++(int) { move_next(); }
    friend constexpr bool operator==(const Iterator& it, Sentinel) { return it.z_ > it.max_z_; }

   private:
    constexpr void move_next() {
      ++x_;
      if (x_ > max_x_) {
        x_ = min_x_;
        ++z_;
      }
    }
    int min_x_;
    int max_x_;
    int max_z_;
    int x_;
    int z_;
  };
  constexpr Iterator begin() const { return Iterator(*this); }
  constexpr Sentinel end() const { return {}; }
  // CellRect.Cells: an x loop inside a z loop, so unlike the enumerator a rect
  // whose maxX is below minX yields nothing.
  std::vector<Cell> cells() const {
    std::vector<Cell> out;
    out.reserve(static_cast<std::size_t>(area()));
    for (int cz = min_z; cz <= max_z; ++cz) {
      for (int cx = min_x; cx <= max_x; ++cx) out.emplace_back(cx, cz);
    }
    return out;
  }

  // CellRect.Corners: bottom left, top left, top right, bottom right, skipping the ones a thin rect lacks.
  std::vector<Cell> corners() const {
    std::vector<Cell> out;
    if (is_empty()) return out;
    out.emplace_back(min_x, min_z);
    if (height() > 1) {
      out.emplace_back(min_x, max_z);
      if (width() > 1) out.emplace_back(max_x, max_z);
    }
    if (width() > 1) out.emplace_back(max_x, min_z);
    return out;
  }

  // CellRect.EdgeCells: the bottom row left to right, the right column upward,
  // the top row right to left, the left column downward. A one-row or
  // one-column rect repeats cells, as the game's enumerator does.
  std::vector<Cell> edge_cells() const {
    std::vector<Cell> out;
    if (is_empty()) return out;
    int x = min_x;
    int z = min_z;
    for (; x <= max_x; ++x) out.emplace_back(x, z);
    --x;
    for (++z; z <= max_z; ++z) out.emplace_back(x, z);
    --z;
    for (--x; x >= min_x; --x) out.emplace_back(x, z);
    ++x;
    for (--z; z > min_z; --z) out.emplace_back(x, z);
    return out;
  }

  // CellRect.AdjacentCellsCardinal: below and above each column, then left and right of each row.
  std::vector<Cell> adjacent_cells_cardinal() const {
    std::vector<Cell> out;
    if (is_empty()) return out;
    for (int x = min_x; x <= max_x; ++x) {
      out.emplace_back(x, min_z - 1);
      out.emplace_back(x, max_z + 1);
    }
    for (int z = min_z; z <= max_z; ++z) {
      out.emplace_back(min_x - 1, z);
      out.emplace_back(max_x + 1, z);
    }
    return out;
  }
  // CellRect.AdjacentCells: the cardinal ring, then the four diagonal corners.
  std::vector<Cell> adjacent_cells() const {
    std::vector<Cell> out = adjacent_cells_cardinal();
    if (is_empty()) return out;
    out.emplace_back(min_x - 1, min_z - 1);
    out.emplace_back(max_x + 1, min_z - 1);
    out.emplace_back(min_x - 1, max_z + 1);
    out.emplace_back(max_x + 1, max_z + 1);
    return out;
  }
};

constexpr Cell Cell::clamp_inside_rect(CellRect rect) const {
  return {mathf::clamp(x, rect.min_x, rect.max_x), mathf::clamp(z, rect.min_z, rect.max_z)};
}
constexpr Cell Cell::clamp_inside_map(IntVec2 size) const { return clamp_inside_rect(CellRect::whole_map(size)); }

// GenAdj tables, in the game's order.
namespace gen_adj {
inline constexpr std::array<Cell, 4> kCardinalDirections{{{0, 1}, {1, 0}, {0, -1}, {-1, 0}}};
inline constexpr std::array<Cell, 5> kCardinalDirectionsAndInside{{{0, 1}, {1, 0}, {0, -1}, {-1, 0}, {0, 0}}};
inline constexpr std::array<Cell, 4> kCardinalDirectionsAround{{{0, -1}, {-1, 0}, {0, 1}, {1, 0}}};
inline constexpr std::array<Cell, 4> kDiagonalDirections{{{-1, -1}, {-1, 1}, {1, 1}, {1, -1}}};
inline constexpr std::array<Cell, 4> kDiagonalDirectionsAround{{{-1, -1}, {-1, 1}, {1, 1}, {1, -1}}};
inline constexpr std::array<Cell, 8> kAdjacentCells{
    {{0, 1}, {1, 0}, {0, -1}, {-1, 0}, {1, -1}, {1, 1}, {-1, 1}, {-1, -1}}};
inline constexpr std::array<Cell, 9> kAdjacentCellsAndInside{
    {{0, 1}, {1, 0}, {0, -1}, {-1, 0}, {1, -1}, {1, 1}, {-1, 1}, {-1, -1}, {0, 0}}};
inline constexpr std::array<Cell, 8> kAdjacentCellsAround{
    {{0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}, {-1, -1}, {-1, 0}, {-1, 1}}};
inline constexpr std::array<Cell, 9> kAdjacentCellsAroundBottom{
    {{0, -1}, {-1, -1}, {-1, 0}, {-1, 1}, {0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, 0}}};
}  // namespace gen_adj

}  // namespace rwsim

template <>
struct std::hash<rwsim::Cell> {
  std::size_t operator()(rwsim::Cell c) const noexcept {
    return std::hash<std::uint64_t>{}((static_cast<std::uint64_t>(static_cast<std::uint32_t>(c.x)) << 32) |
                                      static_cast<std::uint32_t>(c.z));
  }
};
