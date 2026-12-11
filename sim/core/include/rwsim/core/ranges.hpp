#pragma once

// Verse.FloatRange and Verse.IntRange.

#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"

namespace rwsim {

struct FloatRange {
  float min = 0.0f;
  float max = 0.0f;

  constexpr FloatRange() = default;
  constexpr FloatRange(float min_, float max_) : min(min_), max(max_) {}
  static constexpr FloatRange zero() { return {0.0f, 0.0f}; }
  static constexpr FloatRange one() { return {1.0f, 1.0f}; }
  static constexpr FloatRange zero_to_one() { return {0.0f, 1.0f}; }

  friend constexpr bool operator==(FloatRange, FloatRange) = default;
  constexpr float average() const { return (min + max) / 2.0f; }
  constexpr float span() const { return max - min; }
  constexpr bool includes(float f) const { return f >= min && f <= max; }
  // FloatRange.LerpThroughRange is Mathf.Lerp, which clamps t to [0, 1].
  float lerp_through_range(float t) const { return mathf::lerp(min, max, t); }
  float clamp_to_range(float f) const { return mathf::clamp(f, min, max); }
  // FloatRange.RandomInRange: Rand.Range(min, max).
  float random_in_range(Rand& rand) const { return rand.range(min, max); }
};

struct IntRange {
  int min = 0;
  int max = 0;

  constexpr IntRange() = default;
  constexpr IntRange(int min_, int max_) : min(min_), max(max_) {}
  static constexpr IntRange zero() { return {0, 0}; }
  static constexpr IntRange one() { return {1, 1}; }

  friend constexpr bool operator==(IntRange, IntRange) = default;
  constexpr bool includes(int v) const { return v >= min && v <= max; }
  // IntRange.RandomInRange: Rand.RangeInclusive(min, max).
  int random_in_range(Rand& rand) const { return rand.range_inclusive(min, max); }
};

}  // namespace rwsim
