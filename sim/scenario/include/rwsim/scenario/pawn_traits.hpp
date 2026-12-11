#pragma once

// The trait steps of PawnGenerator for a humanlike pawn being generated:
// GenerateTraits, GenerateTraitsFor, RandomTraitDegree and
// TryGenerateSexualityTraitFor, with Biotech active. The pawn has no
// relations yet (PawnGenerator.GeneratePawnRelations runs after these steps),
// so the love partner tests that force or forbid Gay are false and draw
// nothing.

#include <optional>
#include <vector>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

class Rand;
class World;

namespace scenario {

class TraitsAndGenes;
struct PawnGenerationRequest;

// A trait GenerateTraitsFor picked, before the pawn gains it.
struct NewTrait {
  const TraitDef* def = nullptr;
  int degree = 0;
};

// TraitDef.GetGenderSpecificCommonality.
float gender_specific_commonality(const TraitDef& def, Gender gender);

// PawnGenerator.RandomTraitDegree: the only degree without a draw, else one
// weighted by TraitDegreeData.commonality.
int random_trait_degree(Rand& rand, const TraitDef& def);

// MentalBreaker.BreakThresholdMinor while the pawn is generated. The
// MentalBreakThreshold stat is cacheable and the property reads it with
// cacheStaleAfterTicks 5, so StatWorker.GetValue computes it at the first read
// and returns that value for every later read in the generation tick, whatever
// traits the pawn gains in between. One memo per generated pawn.
using BreakThresholdMemo = std::optional<float>;

// PawnGenerator.GenerateTraitsFor: up to trait_count new traits for the pawn,
// each drawn by gender commonality over every TraitDef and kept only when the
// pawn, the request (when given), the backstories, the kind and the mental
// break guard allow it, with at most trait_count + 499 draws.
std::vector<NewTrait> generate_traits_for(Rand& rand, const World& world, const TraitsAndGenes& story, int trait_count,
                                          const PawnGenerationRequest* request, bool growth_moment_trait,
                                          BreakThresholdMemo& break_threshold_minor);

// PawnGenerator.TryGenerateSexualityTraitFor: unless the pawn is Gay,
// Bisexual or Asexual, one weighted pick between no trait (the summed
// commonality of every other TraitDef the pawn lacks) and the three.
void try_generate_sexuality_trait(Rand& rand, const World& world, TraitsAndGenes& story, bool allow_gay);

// PawnGenerator.GenerateTraits: the kind's, the request's and the
// backstories' forced traits, one random trait at each growth moment age the
// pawn has passed until it has min(3, RangeInclusive(1, 3)) traits (bounded by
// the request's MinimumAgeTraits and MaximumAgeTraits), then the sexuality
// trait from age 13. Nothing for a request that allows newborns.
void generate_traits(Rand& rand, const World& world, TraitsAndGenes& story, const PawnGenerationRequest& request);

}  // namespace scenario
}  // namespace rwsim
