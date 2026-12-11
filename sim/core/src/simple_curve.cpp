#include "rwsim/core/simple_curve.hpp"

#include <algorithm>

#include "rwsim/core/parse.hpp"
#include "rwsim/core/unity_math.hpp"

namespace rwsim {

SimpleCurve SimpleCurve::sorted(std::vector<CurvePoint> points) {
  std::stable_sort(points.begin(), points.end(), [](CurvePoint a, CurvePoint b) { return a.x < b.x; });
  return SimpleCurve(std::move(points));
}

bool SimpleCurve::parse_point(std::string_view text, CurvePoint& out) {
  float values[2];
  if (!parse::float_tuple(text, values, 2)) return false;
  out = {values[0], values[1]};
  return true;
}

float SimpleCurve::evaluate(float x) const {
  if (points_.empty()) return 0.0f;
  if (x <= points_.front().x) return points_.front().y;
  if (x >= points_.back().x) return points_.back().y;
  std::size_t i = 1;
  while (i < points_.size() && !(x <= points_[i].x)) ++i;
  const CurvePoint p1 = points_[i - 1];
  const CurvePoint p2 = points_[i];
  const float t = (x - p1.x) / (p2.x - p1.x);
  return mathf::lerp(p1.y, p2.y, t);
}

}  // namespace rwsim
