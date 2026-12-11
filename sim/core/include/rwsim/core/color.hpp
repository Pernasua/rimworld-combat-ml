#pragma once

// Verse.ColorInt and UnityEngine.Color32: the integer colours the glow grid
// accumulates. Channel arithmetic is int, projection truncates like the C#.

#include <cstdint>

namespace rwsim {

struct Color32 {
  std::uint8_t r = 0;
  std::uint8_t g = 0;
  std::uint8_t b = 0;
  std::uint8_t a = 0;

  friend constexpr bool operator==(Color32, Color32) = default;
};

struct ColorInt {
  int r = 0;
  int g = 0;
  int b = 0;
  int a = 0;

  constexpr ColorInt() = default;
  constexpr ColorInt(int r_, int g_, int b_, int a_) : r(r_), g(g_), b(b_), a(a_) {}
  // ColorInt(Color32).
  explicit constexpr ColorInt(Color32 c) : r(c.r), g(c.g), b(c.b), a(c.a) {}

  friend constexpr bool operator==(ColorInt, ColorInt) = default;

  // ColorInt.operator*(ColorInt, float): every channel, alpha included, is the
  // truncated product of the channel converted to float.
  friend constexpr ColorInt operator*(ColorInt c, float f) {
    return {static_cast<int>(static_cast<float>(c.r) * f), static_cast<int>(static_cast<float>(c.g) * f),
            static_cast<int>(static_cast<float>(c.b) * f), static_cast<int>(static_cast<float>(c.a) * f)};
  }
  friend constexpr ColorInt operator*(ColorInt c, int n) { return {c.r * n, c.g * n, c.b * n, c.a * n}; }
  friend constexpr ColorInt operator+(ColorInt x, ColorInt y) { return {x.r + y.r, x.g + y.g, x.b + y.b, x.a + y.a}; }
  friend constexpr ColorInt operator-(ColorInt x, ColorInt y) { return {x.r - y.r, x.g - y.g, x.b - y.b, x.a - y.a}; }

  // ColorInt.ClampToNonNegative.
  constexpr void clamp_to_non_negative() {
    if (r < 0) r = 0;
    if (g < 0) g = 0;
    if (b < 0) b = 0;
    if (a < 0) a = 0;
  }

  // ColorInt.ProjectToColor32 (ProjectToColor32Fast is the same arithmetic):
  // alpha saturates at 255; when the largest colour channel exceeds 255 the
  // three are scaled in integer arithmetic so that channel becomes 255.
  constexpr Color32 project_to_color32() const {
    Color32 out;
    out.a = a > 255 ? 255 : static_cast<std::uint8_t>(a);
    int max = r;
    if (g > max) max = g;
    if (b > max) max = b;
    if (max > 255) {
      out.r = static_cast<std::uint8_t>(r * 255 / max);
      out.g = static_cast<std::uint8_t>(g * 255 / max);
      out.b = static_cast<std::uint8_t>(b * 255 / max);
    } else {
      out.r = static_cast<std::uint8_t>(r);
      out.g = static_cast<std::uint8_t>(g);
      out.b = static_cast<std::uint8_t>(b);
    }
    return out;
  }
};

}  // namespace rwsim
