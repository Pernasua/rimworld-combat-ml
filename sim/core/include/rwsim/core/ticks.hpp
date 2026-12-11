#pragma once

#include "rwsim/core/unity_math.hpp"

namespace rwsim::ticks {

inline constexpr int kPerSecond = 60;
inline constexpr int kPerHour = 2500;
inline constexpr int kPerDay = 60000;
inline constexpr int kPerQuadrum = 900000;
inline constexpr int kPerYear = 3600000;
// GenTicks.TickRareInterval and TickLongInterval.
inline constexpr int kRareInterval = 250;
inline constexpr int kLongInterval = 2000;

// GenTicks.SecondsToTicks: Mathf.RoundToInt(60f * seconds).
inline int seconds_to_ticks(float seconds) { return mathf::round_to_int(60.0f * seconds); }
// GenTicks.TicksToSeconds: (float)ticks / 60f.
inline float ticks_to_seconds(int ticks) { return static_cast<float>(ticks) / 60.0f; }

}  // namespace rwsim::ticks
