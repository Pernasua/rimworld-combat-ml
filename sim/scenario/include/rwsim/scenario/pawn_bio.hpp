#pragma once

// RimWorld.PawnBioAndNameGenerator: the shuffled backstories of a generated
// humanlike. Names do not exist in the sim; the solid bios are deferred
// (docs/ARCHITECTURE.md "Scenario").

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

class DataPack;
class Rand;
class World;
struct BackstoryCategoryFilter;
struct Pawn;

namespace scenario {

struct PawnGenerationRequest;

// WorkTypeDefsUtility.OverlapsWithOnAnyWorkType: some WorkTypeDef carries a
// tag of each set.
bool overlaps_with_on_any_work_type(const DataPack& pack, WorkTags a, WorkTags b);

// BackstoryCategoryFilter.Matches(BackstoryDef). The game tells a null list
// from an empty one only for categories; the pack has no empty list, so empty
// reads as null.
bool filter_matches(const BackstoryCategoryFilter& filter, const BackstoryDef& backstory);

// The faction whose def TryGenerateNewPawnInternal hands the bio: the
// request's faction, else FactionManager.TryGetRandomNonColonyHumanlikeFaction
// (defeated factions allowed, temporary ones not) over the world's factions,
// else Faction.OfAncients, whose def the pack names Ancients.
const FactionDef* bio_faction_def(Rand& rand, const World& world, const PawnGenerationRequest& request);

// PawnBioAndNameGenerator.GiveAppropriateBioAndNameTo without the name. The
// Rand.Value that sends a quarter of the pawns (and every faction leader) to a
// solid bio is drawn and discarded, since solid bios are deferred, and every
// pawn takes GiveShuffledBioTo.
void give_appropriate_bio(Rand& rand, const World& world, Pawn& pawn, const FactionDef* faction_type,
                          const PawnGenerationRequest& request);

}  // namespace scenario
}  // namespace rwsim
