#pragma once

// The hemogen gene resource: RimWorld.Gene_Resource with Gene_Hemogen (the
// Hemogenic gene) and the IGeneResourceDrain genes (Gene_Hemogen itself and
// Gene_HemogenDrain), GeneResourceDrainUtility and GeneUtility.OffsetHemogen,
// over GeneRecord's resource fields (world/pawn.hpp). The Biotech gene
// abilities spend it (CompAbilityEffect_HemogenCost, combat/ability.hpp);
// the drain runs on the pawn's TickInterval (Pawn_GeneTracker); an empty
// resource brings the HemogenCraving hediff, whose
// HediffComp_SeverityFromHemogen health runs.

namespace rwsim {

class World;
struct Pawn;
struct GeneDef;
struct GeneRecord;

namespace health {

// Whether the gene's class keeps a resource (a Gene_Resource subclass: only
// Gene_Hemogen in the game).
bool keeps_resource(const GeneDef& def);
// Gene_Resource.PostAdd (Gene_Resource.Reset): a resource gene starts full
// at its InitialResourceMax (1 for Gene_Hemogen) with the target at 0.5;
// another gene keeps no resource. Called when a gene is added to a pawn.
void gene_post_add(GeneRecord& gene);

// Pawn_GeneTracker.GetFirstGeneOfType<Gene_Hemogen>: the first gene of the
// class in GenesListForReading (xenogenes, then endogenes), active or not;
// null without one.
const GeneRecord* hemogen_gene(const Pawn& pawn);
GeneRecord* hemogen_gene(Pawn& pawn);
// Gene_Resource.Value and Max of the pawn's hemogen gene; 0 without one.
float hemogen_value(const Pawn& pawn);
float hemogen_max(const Pawn& pawn);

// GeneUtility.OffsetHemogen: a gain scales by the HemogenGainFactor stat
// (with apply_stat_factor); a pawn with a Gene_HemogenDrain offsets through
// it (GeneResourceDrainUtility.OffsetResource, which adds HemogenCraving when
// the resource falls to 0), otherwise the Gene_Hemogen's value moves
// directly. The value stays within [0, max].
void offset_hemogen(World& world, Pawn& pawn, float offset, bool apply_stat_factor = true);

// Pawn_GeneTracker.GeneTrackerTickInterval for the genes health models: each
// active xenogene, then each active endogene, from the last to the first; a
// Gene_Hemogen or Gene_HemogenDrain that can offset (active, not
// deathresting) loses resourceLossPerDay * delta / 60000 of the hemogen
// (GeneResourceDrainUtility.TickResourceDrainInterval). Gene.TickInterval's
// gene mental breaks (mentalBreakMtbDays) are deferred with the MentalBreaker.
void gene_tracker_tick_interval(World& world, Pawn& pawn, int delta);

}  // namespace health
}  // namespace rwsim
