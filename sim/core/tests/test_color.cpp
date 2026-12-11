// Verse.ColorInt arithmetic and projection against the C# struct (Verse/ColorInt.cs).

#include "rwsim/core/color.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("ColorInt operators work on all four channels") {
  const ColorInt x(1, 2, 3, 4);
  const ColorInt y(10, 20, 30, 40);
  CHECK(x + y == ColorInt(11, 22, 33, 44));
  CHECK(x - y == ColorInt(-9, -18, -27, -36));
  CHECK(ColorInt(1, -2, 3, 4) * 3 == ColorInt(3, -6, 9, 12));
  // The float product truncates toward zero: 7 * 0.5 = 3.5 -> 3 and -7 * 0.5 = -3.5 -> -3.
  CHECK(ColorInt(7, -7, 2, 1) * 0.5f == ColorInt(3, -3, 1, 0));
}

TEST_CASE("ColorInt.ClampToNonNegative raises negative channels to zero") {
  ColorInt color(-5, 3, -1, -7);
  color.clamp_to_non_negative();
  CHECK(color == ColorInt(0, 3, 0, 0));
}

TEST_CASE("ColorInt.ProjectToColor32 saturates alpha and scales the colour by its largest channel") {
  // Within range the channels copy over.
  CHECK(ColorInt(10, 20, 30, 40).project_to_color32() == (Color32{10, 20, 30, 40}));
  // Alpha 300 saturates at 255. The largest channel 510 scales the others by 255 / 510 in integer arithmetic:
  // 510 * 255 / 510 = 255, 255 * 255 / 510 = 127 (65025 / 510 = 127.5 truncated) and 0.
  CHECK(ColorInt(510, 255, 0, 300).project_to_color32() == (Color32{255, 127, 0, 255}));
  // The largest channel is found among r, g and b only; alpha never scales them.
  CHECK(ColorInt(100, 400, 200, 1000).project_to_color32() == (Color32{63, 255, 127, 255}));
}
