#pragma once

// The initial hediffs of the pawn generator (Verse.PawnGenerator.GenerateInitialHediffs),
// with the old age injuries and birthday hediffs of
// RimWorld.AgeInjuryUtility.GenerateRandomOldAgeInjuries and the implants of
// RimWorld.PawnTechHediffsGenerator.GenerateTechHediffsFor. Draw parity with
// the game's whole PawnGenerator is not a goal; within each routine the draws
// follow the game's order, including the draws it discards. The hediff
// operations themselves (HediffMaker.MakeHediff, AddHediff, the givers'
// TryApply, TendUtility.DoTend) run in health and draw from its own streams,
// where the game draws them from the one global Rand.

namespace rwsim {

class Rand;
class World;
struct Pawn;
struct PawnKindDef;

namespace scenario {

struct PawnGenerationRequest;

// PawnGenerator.GenerateInitialHediffs: up to 81 attempts at a pawn that is
// not downed. Each attempt, unless the request allows newborns, adds the old
// age injuries (trying not to kill unless the request allows or forces
// death) and the tech hediffs; then the kind's missingParts, each on its
// chance, on a random outside part of its def that the generator may injure;
// then for a living humanlike pawn of 20 or more whose adulthood is not
// tribal, a 0.005 chance of Sterilized and, failing that, 0.005 of
// ImplantedIUD for a female or Vasectomy for a male (a male only when the
// difficulty allows children); then the kind's startingHediffs. An attempt
// that leaves the pawn downed, when the request allows neither downed nor
// dead pawns, resets the pawn's health and tries again; after the 81st the
// pawn keeps its reset health. A living pawn of a faction other than the
// player's is then tended until nothing needs tending, and the health state
// is rechecked. Addictions, pregnancy (AllowPregnant, which the request does
// not carry and the game defaults off) and the ideoligion's scars and
// blindness are deferred (docs/ARCHITECTURE.md "Scenario"). The fertility
// step reads world.difficulty, which must be set; std::logic_error otherwise.
void generate_initial_hediffs(Rand& rand, World& world, Pawn& pawn, const PawnGenerationRequest& request);

// AgeInjuryUtility.GenerateRandomOldAgeInjuries: unless the kind disallows
// them, one Chance(0.15) (0.03 for a race that is not humanlike) per
// lifeExpectancy / 8 years of age below min(age, 1.5 lifeExpectancy) counts
// the injuries; a humanlike pawn may lose parts on a chance of the
// AmputationChanceFromAgeCurve. Each injury takes an outside part the
// generator may injure, by coverage, and a damage type (frostbite on a
// frostbite-vulnerable part of a tool user); an amputable part goes missing
// on a 0.3 chance (a humanlike pawn's leg then gets a peg leg on a 0.5
// chance), and otherwise a part that can scar gets a permanent injury of
// severity 2 to 6. Then, for each birthday below the pawn's age, each
// birthday giver of the race fires on its ageFractionChanceCurve (Carcinoma's
// age fraction times CancerRate) and simulates the severity it would have
// gained since (HediffGiver_Birthday.TryApplyAndSimulateSeverityChange),
// until the pawn dies. With try_not_to_kill, a missing part or injury that
// would kill is skipped and a birthday hediff stops short of its first
// life-threatening stage.
void generate_random_old_age_injuries(Rand& rand, World& world, Pawn& pawn, bool try_not_to_kill);

// PawnTechHediffsGenerator.GenerateTechHediffsFor: a budget drawn from the
// kind's techHediffsMoney pays for its techHediffsRequired, each installed;
// then, when the kind has techHediffsTags and a positive techHediffsChance,
// each of the remaining techHediffsMaxAmount slots on that chance installs a
// tech hediff not yet given whose tags meet the kind's, within the budget
// and not violent for a pawn incapable of violence, picked by market value.
// A part is installed by a random recipe of the race that takes it
// (Recipe_InstallArtificialBodyPart, Recipe_InstallImplant or
// Recipe_InstallNaturalBodyPart, as they apply during generation, on a
// random part they allow), else by its CompProperties_UseEffectInstallImplant
// on a random part of the comp's def. Other recipe workers throw
// std::logic_error.
void generate_tech_hediffs_for(Rand& rand, World& world, Pawn& pawn);

// PawnGenerator.ApplyMiscDamage, the generator's last step: for each of the
// kind's existingDamage, on its chance when it has one, each body part group
// (null for any part) gives the first part that is not missing and can scar
// the damage's hediff, made permanent (with the pain category that draws)
// and then painless. A hediff without HediffComp_GetsPermanent, where the
// game would dereference a null comp, throws std::logic_error.
void apply_misc_damage(Rand& rand, World& world, Pawn& pawn, const PawnKindDef& kind);

}  // namespace scenario
}  // namespace rwsim
