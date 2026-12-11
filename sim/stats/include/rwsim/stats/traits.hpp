#pragma once

// RimWorld.Trait's stat reads, shared by the stat workers and pawn generation
// (PawnGenerator.GenerateTraitsFor's mental break guard).

#include "rwsim/data/def_fwd.hpp"

namespace rwsim {
struct TraitRecord;
}

namespace rwsim::stats {

// Trait.OffsetOfStat: the sum of every offset the trait's degree gives the
// stat (unlike the StatUtility lookups, repeated entries all count), 0 while
// the trait is suppressed.
float trait_offset_of_stat(const TraitRecord& trait, const StatDef& stat);

// Trait.MultiplierOfStat: the product of the degree's factors for the stat,
// 1 while the trait is suppressed.
float trait_multiplier_of_stat(const TraitRecord& trait, const StatDef& stat);

}  // namespace rwsim::stats
