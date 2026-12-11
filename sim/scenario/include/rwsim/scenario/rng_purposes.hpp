#pragma once

// The scenario area's random streams (sub purposes of rng_purpose::kScenario).
//
// The pawn generator draws everything it draws itself from the one Rand its
// caller passes, in the game's order inside each ported routine. The game's
// PawnGenerator shares Verse.Rand with world pawns, redressing and the
// cosmetic steps the sim skips, so the sequence of draws is not the game's;
// the distributions are. Health draws on its own per-pawn streams (health's
// rng purposes) when the generator adds, tends or removes hediffs.

#include <cstdint>

#include "rwsim/core/rng.hpp"

namespace rwsim::rng_purpose {

// The stream a caller opens for generate_pawn. Entity: a number the caller
// picks for the pawn it asks for (the arena's slot index, say).
inline constexpr std::uint16_t kPawnGen = kScenario + 0;
// The stream a caller opens for generate_pawn_group. Entity: a number the
// caller picks for the group; the group's pawns draw from the same stream.
inline constexpr std::uint16_t kPawnGroup = kScenario + 1;
// Rand.ChanceSeeded: PushState(seed), one Chance, PopState. The game's draw
// depends only on the seed; the sim's stream is the fight seed with the
// game's seed as the entity and tick 0, so the answer is fixed for a fight
// and varies between fights as the game's thing ids do between games.
inline constexpr std::uint16_t kPawnSeededChance = kScenario + 2;

// The procedural arena (generate_arena_plan, arena.hpp): build_scenario
// opens world.rand(kArena, ThingId{0}) at tick 0 and the generator draws from
// it in its own order.
inline constexpr std::uint16_t kArena = kScenario + 3;
// Side placement (place_teams, placement.hpp): world.rand(kSidePlacement,
// ThingId{0}) at tick 0, one stream for every team placed by side.
inline constexpr std::uint16_t kSidePlacement = kScenario + 4;
// The raid's arrival (arrive_raid, placement.hpp): world.rand(kRaidArrival,
// ThingId{0}) at tick 0. The game draws TryResolveRaidSpawnCenter and Arrive
// from Verse.Rand around the pawn generation, which the sim draws from its own
// streams, so arrival keeps the game's order among its own draws.
inline constexpr std::uint16_t kRaidArrival = kScenario + 5;
// The raid seeds of RaidStrategyWorker.MakeLords (lords.hpp): build_scenario
// opens world.rand(kRaidSeed, ThingId{0}) at tick 0, after Simulation::start,
// and each raid it makes lords for draws one Rand.Int, in the order the lords
// are made. The game draws it from Verse.Rand after the arrival and the raid
// loot; the sim keeps it on its own stream as it keeps the arrival's.
inline constexpr std::uint16_t kRaidSeed = kScenario + 6;
// The id of the fight's first lord (UniqueIDsManager.GetNextLordID): a game
// in progress has made lords before this fight, and a lord's id seeds its
// panic flight fraction and the timers of its stage graph (Lord.SetJob,
// Trigger_FractionPawnsLost). build_scenario opens world.rand(kLordIds,
// ThingId{0}) at tick 0, before the lords, and draws one Range, so those
// values vary between fights as the game's do between raids instead of
// repeating for the n-th lord of every fight.
inline constexpr std::uint16_t kLordIds = kScenario + 7;
inline constexpr std::uint16_t kChaosKits = kScenario + 8;

}  // namespace rwsim::rng_purpose
