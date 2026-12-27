#pragma once

#include "rwsim/core/rng.hpp"

namespace rwsim::rng_purpose {
// A pawn's ai stream for one tick, keyed by the pawn (pawn_rand in pawn_util.hpp).
inline constexpr std::uint16_t kAiPawn = kAi + 0;
// A lord's stream for one tick, keyed by the lord's loadID (lord_rand in
// lord.hpp). Lord.SetJob's graph draws use the game's own generator reseeded
// with loadID * 193 instead (SeededRand), as the game does.
inline constexpr std::uint16_t kAiLord = kAi + 1;
// CompSpawnLarva.PostDestroy generates a larva and chooses where it lands.
inline constexpr std::uint16_t kAiHatch = kAi + 2;
}  // namespace rwsim::rng_purpose
