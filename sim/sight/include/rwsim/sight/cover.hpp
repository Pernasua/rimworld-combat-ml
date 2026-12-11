#pragma once

// RimWorld.CoverUtility.

#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class Map;
struct Thing;

struct CoverInfo {
  Thing* thing = nullptr;
  float block_chance = 0.0f;
};

float base_block_chance(const Thing& thing);
std::vector<CoverInfo> calculate_cover_giver_set(LocalTarget target, Cell shooter, const Map& map);
float calculate_overall_block_chance(LocalTarget target, Cell shooter, const Map& map);
// CoverUtility.ThingCovered: every cell of the thing's footprint holds another
// thing of full fillage at an altitude at least the thing's.
bool thing_covered(const Thing& thing, const Map& map);
// CoverUtility.TotalSurroundingCoverScore.
float total_surrounding_cover_score(Cell cell, const Map& map);

}  // namespace rwsim
