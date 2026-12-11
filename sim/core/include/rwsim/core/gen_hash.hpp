#pragma once

// Verse.Gen hash helpers. HashCombineInt mixes an int with a uint in C#, which
// promotes to long; the low 32 bits equal uint32 wrapping arithmetic with an
// arithmetic shift for seed >> 2, which is what this computes.

#include <cstdint>

#include "rwsim/core/unity_math.hpp"

namespace rwsim::gen {

constexpr int hash_combine_int(int seed, int value) {
  const auto s = static_cast<std::uint32_t>(seed);
  const std::uint32_t mixed =
      static_cast<std::uint32_t>(value) + 2654435769u + (s << 6) + static_cast<std::uint32_t>(seed >> 2);
  return static_cast<int>(s ^ mixed);
}

constexpr int hash_offset(int base) { return hash_combine_int(base, 169495093); }

// Thing.HashOffsetTicks: TicksGame + thingIDNumber.HashOffset(), wrapping.
constexpr int hash_offset_ticks(int ticks_game, int id_number) {
  return static_cast<int>(static_cast<std::uint32_t>(ticks_game) + static_cast<std::uint32_t>(hash_offset(id_number)));
}

// Thing.IsHashIntervalTick(interval). C# % truncates toward zero, as C++ does.
constexpr bool is_hash_interval_tick(int ticks_game, int id_number, int interval) {
  return hash_offset_ticks(ticks_game, id_number) % interval == 0;
}

// Thing.IsHashIntervalTick(interval, delta): Math.Abs(ticks % interval) < delta.
constexpr bool is_hash_interval_tick(int ticks_game, int id_number, int interval, int delta) {
  const int r = hash_offset_ticks(ticks_game, id_number) % interval;
  return (r < 0 ? -r : r) < delta;
}

// Gen.IsNestedHashIntervalTick: the outer interval's hash ticks, every
// round(approxInnerInterval / outerInterval) of them (at least 1).
inline bool is_nested_hash_interval_tick(int ticks_game, int id_number, int outer_interval, int approx_inner_interval) {
  const int every = mathf::max(
      mathf::round_to_int(static_cast<float>(approx_inner_interval) / static_cast<float>(outer_interval)), 1);
  return hash_offset_ticks(ticks_game, id_number) / outer_interval % every == 0;
}

}  // namespace rwsim::gen
