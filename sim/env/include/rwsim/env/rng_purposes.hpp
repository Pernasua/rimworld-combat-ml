#pragma once

// The env area's random streams (sub purposes of rng_purpose::kEnv). None of
// them is a game draw: they belong to the training interface, so a fight's
// game draws are the same whatever the env draws.

#include <cstdint>

#include "rwsim/core/rng.hpp"

namespace rwsim::rng_purpose {

// The turn order of a team's pawns that decide on the same tick (a
// Fisher-Yates shuffle, decision.hpp). Entity ThingId{0}, sub the team index.
inline constexpr std::uint16_t kEnvTurnOrder = kEnv + 0;
// Execution noise: whether a decision's action is replaced by a uniformly
// random legal one (Rand.Chance), and which (one Range draw). Entity: the
// deciding pawn (decision.hpp).
inline constexpr std::uint16_t kEnvExecutionNoise = kEnv + 1;
// The random reachable candidate cells (candidates.hpp). Entity: the deciding
// pawn; one stream per decision tick, drawn in candidate generation order.
inline constexpr std::uint16_t kEnvRandomCandidates = kEnv + 2;

}  // namespace rwsim::rng_purpose
