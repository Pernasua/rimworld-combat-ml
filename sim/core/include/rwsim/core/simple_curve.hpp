#pragma once

// Verse.SimpleCurve. Curves loaded from XML keep the order they were written in,
// exactly like the game (only SetPoints and Add sort), so evaluation of an
// unsorted curve matches the game too.

#include <string_view>
#include <vector>

namespace rwsim {

struct CurvePoint {
  float x = 0.0f;
  float y = 0.0f;
  friend constexpr bool operator==(CurvePoint, CurvePoint) = default;
};

class SimpleCurve {
 public:
  SimpleCurve() = default;
  // Keeps the given order, as XML loading does.
  explicit SimpleCurve(std::vector<CurvePoint> points) : points_(std::move(points)) {}
  // Sorts by x like SimpleCurve.SetPoints (a stable sort; ties keep input order).
  static SimpleCurve sorted(std::vector<CurvePoint> points);

  // Parses one XML point: "(x, y)" or "x,y", as CurvePoint.FromString does.
  static bool parse_point(std::string_view text, CurvePoint& out);

  float evaluate(float x) const;

  bool empty() const { return points_.empty(); }
  const std::vector<CurvePoint>& points() const { return points_; }

 private:
  std::vector<CurvePoint> points_;
};

}  // namespace rwsim
