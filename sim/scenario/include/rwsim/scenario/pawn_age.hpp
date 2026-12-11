#pragma once

// PawnGenerator.GenerateRandomAge and the LifeStageUtility reads it makes.

#include <cstdint>

#include "rwsim/data/common_enums.hpp"

namespace rwsim {

class Rand;
struct RaceProperties;

namespace scenario {

struct PawnGenerationRequest;

// LifeStageUtility.CalculateDevelopmentalStage: the developmental stage of the
// race's last life stage whose minAge is below the age, the first stage at any
// lower age.
DevelopmentalStage developmental_stage_for_age(const RaceProperties& race, float years);

// LifeStageUtility.GetMaxBabyAge: the minAge of the race's first life stage
// that is not a baby stage, 0 when every stage is.
float max_baby_age(const RaceProperties& race);

// Both ages as Pawn_AgeTracker holds them. Pawn keeps only the biological age
// (world/pawn.hpp); nothing in a fight reads the chronological one, so the
// generator returns it for tests and drops it.
struct GeneratedAge {
  std::int64_t biological_ticks = 0;
  std::int64_t chronological_ticks = 0;
};

// PawnGenerator.GenerateRandomAge for request.kind, at game tick ticks_game.
// The biological age is drawn until the kind's generation ages, the request's
// developmental stages and age ranges accept it; after 300 rejections the
// 301st draw stands, as in the game (which logs an error). The chronological
// age adds the years in cryptosleep. GenDate.Year reads GenTicks.TicksAbs,
// which the sim takes as ticks_game (a game that starts in year 5500), so the
// longest sleeps match a game in its first year. The age reversal demand
// (Ideology) the game resets at the end draws its day count, which the sim
// discards.
GeneratedAge generate_random_age(Rand& rand, const PawnGenerationRequest& request, int ticks_game);

}  // namespace scenario
}  // namespace rwsim
