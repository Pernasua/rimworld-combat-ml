#pragma once

// The skill steps of the pawn generator (Verse.PawnGenerator.GenerateSkills,
// FinalLevelOfSkill, HasCorrectMinBestSkillLevel and
// HasCorrectMinTotalSkillLevels). Draw parity with the game's whole
// PawnGenerator is not a goal; within each routine the draws follow the game's
// order, including the draws it discards.

namespace rwsim {

class DataPack;
class Rand;
struct Pawn;
struct PawnKindDef;
struct SkillDef;

namespace scenario {

struct PawnGenerationRequest;

// PawnGenerator.FinalLevelOfSkill: 0 for a request that allows newborns;
// otherwise a base level (RangeInclusive(0, 4) for a skill usually defined in
// backstories, else Rand.ByCurve(LevelRandomCurve)), plus each backstory skill
// gain times Range(1, 1.4), plus the first matching skill gain of each
// unsuppressed trait, scaled by Range(1, AgeSkillMaxFactorCurve(age)) and
// AgeSkillFactor(age), mapped through LevelFinalAdjustmentCurve, plus the
// kind's extraSkillLevels when positive, redrawn from the kind's skill range
// when outside it, rounded and clamped to 0..20.
int final_level_of_skill(Rand& rand, const DataPack& pack, const Pawn& pawn, const SkillDef& skill,
                         const PawnGenerationRequest& request);

// PawnGenerator.GenerateSkills: every SkillDef's level in database order, then
// a budget of 5 + Clamp(Gaussian, -4, 4) passions split into majors (1.5 each,
// on a coin flip while 1.5 remains) and minors (1 each). Traits' forced
// passions come first, forced even past the budget; an adult then hands the
// rest out by level (GetLevel without aptitudes) from the highest, skipping
// totally disabled skills, trait conflictingPassions and active DropAll
// passion genes, majors before minors. A pawn under 13 instead gets 0 to 3
// incremented passions at each growth birthday (GrowthUtility.GrowthMomentAges
// up to its age) on a random skill ChoiceLetter_GrowthMoment.PassionOptions
// allows, then the learning-level draw of Pawn_AgeTracker.TrySimulateGrowthPoints
// (the growth points are child development, out of scope). The pawn must hold
// a SkillRecord for every SkillDef.
void generate_skills(Rand& rand, const DataPack& pack, Pawn& pawn, const PawnGenerationRequest& request);

// PawnGenerator.HasCorrectMinBestSkillLevel and HasCorrectMinTotalSkillLevels:
// the pawn's best skill level and its level total (SkillRecord.Level, with
// aptitudes) reach the kind's minBestSkillLevel and minTotalSkillLevels; a
// minimum of 0 or less always passes.
bool has_correct_min_best_skill_level(const DataPack& pack, const Pawn& pawn, const PawnKindDef& kind);
bool has_correct_min_total_skill_levels(const DataPack& pack, const Pawn& pawn, const PawnKindDef& kind);

}  // namespace scenario
}  // namespace rwsim
