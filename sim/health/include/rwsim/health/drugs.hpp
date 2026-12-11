#pragma once

namespace rwsim {
class World;
struct Pawn;
struct Thing;
struct ChemicalDef;
}

namespace rwsim::health {

// AddictionUtility.ModifyChemicalEffectForToleranceAndBodySize.
float chemical_effect(const Pawn& pawn, const ChemicalDef* chemical, float effect,
                      bool apply_gene_tolerance_factor, bool divide_by_body_size = true);

// One dose at the end of the combat drug job: Thing.Ingested, CompDrug and
// the supported ingestion outcomes. The job owns ingestion time. Throws for
// destroyed/empty items or effects outside the supported combat drug family.
// Needs, mood and psyfocus are outside this simulator phase.
void ingest_combat_drug(World& world, Pawn& pawn, Thing& drug);

// The ticks left on the pawn's drug highs: for each Hediff_High (go-juice's
// and yayo's) with a HediffComp_SeverityPerDay, the ticks from now to the
// 200-tick hash interval update (HediffComp_SeverityModifierBase, at an update
// rate of one tick) that brings its severity to 0 and ends it, the most over
// the highs; 0 without one. Throws std::logic_error for a high whose severity
// does not fall.
int drug_buff_ticks_left(const World& world, const Pawn& pawn);

}  // namespace rwsim::health
