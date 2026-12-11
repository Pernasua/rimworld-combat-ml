#include <limits>

#include "rwsim/core/parse.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("SimpleCurve clamps outside its points and lerps inside") {
  const SimpleCurve curve({{0.0f, 0.0f}, {10.0f, 1.0f}, {20.0f, 3.0f}});
  CHECK_EQ(curve.evaluate(-5.0f), 0.0f);
  CHECK_EQ(curve.evaluate(25.0f), 3.0f);
  CHECK_EQ(curve.evaluate(5.0f), 0.5f);
  CHECK_EQ(curve.evaluate(15.0f), 2.0f);
  CHECK_EQ(curve.evaluate(10.0f), 1.0f);
  CHECK_EQ(SimpleCurve().evaluate(1.0f), 0.0f);
}

TEST_CASE("SimpleCurve keeps XML order unless sorted") {
  // Unsorted, the last point bounds the curve exactly as in the game.
  const SimpleCurve unsorted({{0.0f, 0.0f}, {10.0f, 1.0f}, {5.0f, 2.0f}});
  CHECK_EQ(unsorted.evaluate(7.0f), 2.0f);
  const SimpleCurve sorted = SimpleCurve::sorted({{0.0f, 0.0f}, {10.0f, 1.0f}, {5.0f, 2.0f}});
  CHECK_EQ(sorted.points()[1].x, 5.0f);
  CHECK_EQ(sorted.evaluate(7.5f), 1.5f);
}

TEST_CASE("Numbers parse through double like float.Parse") {
  float f = 0.0f;
  CHECK(parse::to_float("0.1", f));
  CHECK_EQ(f, static_cast<float>(0.1));
  CHECK(parse::to_float(" +2.5 ", f));
  CHECK_EQ(f, 2.5f);
  CHECK(parse::to_float("1e3", f));
  CHECK_EQ(f, 1000.0f);
  CHECK(!parse::to_float("1.5f", f));
  CHECK(!parse::to_float("", f));
  int i = 0;
  CHECK(parse::to_int("-42", i));
  CHECK_EQ(i, -42);
  CHECK(!parse::to_int("3000000000", i));
  CHECK(!parse::to_int("1.0", i));
  bool b = false;
  CHECK(parse::to_bool("True", b));
  CHECK(b);
  CHECK(!parse::to_bool("yes", b));
}

TEST_CASE("Ranges and tuples parse like ParseHelper") {
  float lo = 0.0f;
  float hi = 0.0f;
  CHECK(parse::float_range("-0.4~0.7", lo, hi));
  CHECK_EQ(lo, -0.4f);
  CHECK_EQ(hi, 0.7f);
  CHECK(parse::float_range("3", lo, hi));
  CHECK_EQ(lo, 3.0f);
  CHECK_EQ(hi, 3.0f);
  int a = 0;
  int b = 0;
  CHECK(parse::int_range("-3~4", a, b));
  CHECK_EQ(a, -3);
  CHECK_EQ(b, 4);
  // IntRange.FromString: an empty side is open.
  CHECK(parse::int_range("~4", a, b));
  CHECK_EQ(a, std::numeric_limits<int>::min());
  CHECK_EQ(b, 4);
  CHECK(parse::int_range("2~", a, b));
  CHECK_EQ(a, 2);
  CHECK_EQ(b, std::numeric_limits<int>::max());
  // FloatRange.FromString has no open sides.
  CHECK(!parse::float_range("~1", lo, hi));
  float xy[2];
  CHECK(parse::float_tuple("(1, 2.5)", xy, 2));
  CHECK_EQ(xy[1], 2.5f);
  CHECK(!parse::float_tuple("(1, 2, 3)", xy, 2));
  CHECK(!parse::float_tuple("(1)", xy, 2));
  CurvePoint p;
  CHECK(SimpleCurve::parse_point("(0.25, -1)", p));
  CHECK(p == (CurvePoint{0.25f, -1.0f}));
}
