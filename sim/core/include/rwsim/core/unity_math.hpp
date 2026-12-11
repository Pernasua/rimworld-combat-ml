#pragma once

// The Waylith UnityStubs Mathf and Verse GenMath helpers the rules use.
// Mathf uses MathF for most transcendentals and keeps Math.Asin's widening.

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace rwsim::mathf {

inline constexpr float kPi = 3.14159274f;  // MathF.PI and Mathf.PI
inline constexpr float kDeg2Rad = kPi / 180.0f;
inline constexpr float kRad2Deg = 57.29578f;

inline float sqrt(float f) { return std::sqrt(f); }
inline float pow(float f, float p) { return std::pow(f, p); }
inline float exp(float f) { return std::exp(f); }
inline float log(float f) { return std::log(f); }
inline float log10(float f) { return std::log10(f); }
inline float sin(float f) { return std::sin(f); }
inline float cos(float f) { return std::cos(f); }
inline float asin(float f) { return static_cast<float>(std::asin(static_cast<double>(f))); }
inline float acos(float f) { return std::acos(f); }
inline float atan(float f) { return std::atan(f); }
inline float atan2(float y, float x) { return std::atan2(y, x); }
// MathF.Abs clears the sign bit:
// -0 becomes +0 and a NaN keeps its payload with the sign cleared.
inline constexpr float abs(float f) { return std::bit_cast<float>(std::bit_cast<std::uint32_t>(f) & 0x7fffffffu); }
inline constexpr int abs(int v) {
  if (v == std::numeric_limits<int>::min()) throw std::overflow_error("absolute value exceeds Int32");
  return v < 0 ? -v : v;
}

// MathF.Min and Max propagate NaN from either argument and order signed zeros.
inline constexpr bool sign_bit(float f) { return (std::bit_cast<std::uint32_t>(f) & 0x80000000u) != 0; }
inline constexpr float min(float a, float b) {
  if (a == b) return sign_bit(a) ? a : b;
  return a < b || a != a ? a : b;
}
inline constexpr float max(float a, float b) {
  if (a == b) return sign_bit(a) ? b : a;
  return a > b || a != a ? a : b;
}
inline constexpr int min(int a, int b) { return a < b ? a : b; }
inline constexpr int max(int a, int b) { return a > b ? a : b; }

inline constexpr float clamp(float value, float lo, float hi) {
  if (value < lo) {
    value = lo;
  } else if (value > hi) {
    value = hi;
  }
  return value;
}
inline constexpr int clamp(int value, int lo, int hi) {
  if (value < lo) {
    value = lo;
  } else if (value > hi) {
    value = hi;
  }
  return value;
}
inline constexpr float clamp01(float value) {
  if (value < 0.0f) return 0.0f;
  if (value > 1.0f) return 1.0f;
  return value;
}

inline constexpr float lerp(float a, float b, float t) { return a + (b - a) * clamp01(t); }
inline constexpr float lerp_unclamped(float a, float b, float t) { return a + (b - a) * t; }
inline float inverse_lerp(float a, float b, float value) {
  if (a != b) return clamp01((value - a) / (b - a));
  return 0.0f;
}

// MathF.Round uses ties to even. UnityStubs Mathf.MonoToInt keeps the Mono
// sentinel for NaN, infinities and results outside Int32.
inline float round(float f) { return std::nearbyint(f); }
inline int rounded_float_to_int(float f) {
  constexpr float kIntLimit = 2147483648.0f;
  return f >= -kIntLimit && f < kIntLimit ? static_cast<int>(f) : std::numeric_limits<int>::min();
}
inline int round_to_int(float f) { return rounded_float_to_int(round(f)); }
inline int floor_to_int(float f) { return rounded_float_to_int(std::floor(f)); }
inline int ceil_to_int(float f) { return rounded_float_to_int(std::ceil(f)); }
inline float floor(float f) { return std::floor(f); }
inline float repeat(float t, float length) { return t - floor(t / length) * length; }
inline float delta_angle(float current, float target) {
  float delta = repeat(target - current, 360.0f);
  if (delta > 180.0f) delta -= 360.0f;
  return delta;
}
inline float ceil(float f) { return std::ceil(f); }

// Unity's Sign returns 1 for zero.
inline constexpr float sign(float f) { return f >= 0.0f ? 1.0f : -1.0f; }

// Mathf.MoveTowards and Mathf.MoveTowardsAngle.
inline float move_towards(float current, float target, float max_delta) {
  if (abs(target - current) <= max_delta) return target;
  return current + sign(target - current) * max_delta;
}
inline float move_towards_angle(float current, float target, float max_delta) {
  const float delta = delta_angle(current, target);
  if (0.0f - max_delta < delta && delta < max_delta) return target;
  return move_towards(current, current + delta, max_delta);
}

// Mathf.Approximately: a relative tolerance of 1e-6 with a floor of eight
// float denormal epsilons.
inline bool approximately(float a, float b) {
  return abs(b - a) <= max(1e-06f * max(abs(a), abs(b)), std::numeric_limits<float>::denorm_min() * 8.0f);
}

}  // namespace rwsim::mathf

namespace rwsim::genmath {

// GenMath.LerpDouble: unclamped linear remap.
inline float lerp_double(float in_from, float in_to, float out_from, float out_to, float x) {
  const float t = (x - in_from) / (in_to - in_from);
  return out_from + (out_to - out_from) * t;
}

// GenMath.LerpDoubleClamped: x is clamped into the input range first, which
// may run in either direction.
inline float lerp_double_clamped(float in_from, float in_to, float out_from, float out_to, float x) {
  return lerp_double(in_from, in_to, out_from, out_to,
                     mathf::clamp(x, mathf::min(in_from, in_to), mathf::max(in_from, in_to)));
}

// GenMath.PositiveMod(float, float) is (x % m + m) % m with C# remainder
// semantics, which fmod matches.
inline float positive_mod(float x, float m) { return std::fmod(std::fmod(x, m) + m, m); }
// GenMath.PositiveMod(int, int).
inline constexpr int positive_mod(int x, int m) { return (x % m + m) % m; }

}  // namespace rwsim::genmath

namespace rwsim::sysmath {

// System.Math.Round(double, int) of the .NET Framework library the game runs
// on (Math.InternalRound with MidpointRounding.ToEven): below 1e16 the value
// is scaled by the power of ten, rounded half to even and scaled back.
inline double round(double value, int digits) {
  constexpr double kPowers[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15};
  if (digits < 0 || digits > 15) throw std::out_of_range("Math.Round digits must be between 0 and 15");
  if (std::fabs(value) < 1e16) {
    const double power = kPowers[digits];
    value = std::nearbyint(value * power) / power;
  }
  return value;
}

}  // namespace rwsim::sysmath
