#pragma once

// Verse.PawnGenerator.GeneratePawn for a new pawn. World pawns, the pawn pool
// and redressing do not exist in the sim, so every request takes
// GenerateNewPawnInternal's path: up to 120 tries of TryGenerateNewPawnInternal,
// each on a fresh pawn thing, the validators ignored from the 100th try on.
// The game's draw sequence is not the sim's: it shares Verse.Rand with world
// pawns and with steps the sim skips (needs, names, head and body type, hair,
// colours, relations, royal titles); within each ported routine the draws
// follow the game's order, including the draws it discards
// (docs/ARCHITECTURE.md "Scenario").

#include <stdexcept>
#include <string>

#include "rwsim/scenario/pawn_request.hpp"

namespace rwsim {

class Rand;
class World;

namespace scenario {

// GenerateNewPawnInternal's failure after 120 tries, where the game logs an
// error and returns null. what() is the game's message with the last try's
// error, naming the request by its kind where the game prints every field;
// last_error() is that error alone ("Generated dead pawn." and the like).
class PawnGenerationError : public std::runtime_error {
 public:
  PawnGenerationError(const std::string& last_error, const PawnGenerationRequest& request);
  const std::string& last_error() const { return last_error_; }

 private:
  std::string last_error_;
};

// PawnGenerator.GeneratePawn(request): an unspawned pawn made through world's
// thing creation (the arena places it), built in TryGenerateNewPawnInternal's
// order:
//   - the race thing, the kind and the request's faction;
//   - the gender: the request's fixed gender, else the kind's, else for a
//     race with genders its forced gender or a Rand.Value < 0.5 male;
//   - GenerateRandomAge (pawn_age.hpp), then the needs' initial levels;
//   - for a humanlike: the bio's faction, GetXenotypeForGeneratedPawn and,
//     for a factionless request that drew Baseliner with no forced xenotype,
//     AdjustXenotypeForFactionlessPawn, then the bio, GenerateTraits,
//     GenerateGenes and GenerateSkills;
//   - the royal title (pawn_royalty.hpp), GenerateInitialHediffs, then
//     Pawn.Kill when the request forces death, then the kind's abilities;
//   - the validations, each of which discards the pawn and tries again: dead
//     or destroyed unless allowed or forced, downed unless allowed or death
//     is forced, incapable of violence when the request needs violence (the
//     story's Violent tag, or a tool user that is not a mechanoid and lacks
//     Manipulation; never for an alwaysViolent race), a kind skill totally
//     disabled, a disabled kind requiredWorkTag, HasCorrectMinBestSkillLevel,
//     HasCorrectMinTotalSkillLevels, then the pre-gear validator;
//   - GenerateGearFor: starting apparel, fixed and optional inventory, food
//     when allowed, combat-enhancing drugs, and a weapon unless disabled by the
//     request; then the post-gear validator;
//   - Faction.Notify_PawnJoined's check and ApplyMiscDamage (pawn_hediffs.hpp).
// Then GeneratePawn rechecks the health state of a pawn with hediffs that
// may not be dead, as the game does.
//
// Rand: the caller's stream (rng_purposes.hpp kPawnGen); health draws from
// its own per-pawn streams.
//
// The needs tracker holds the mood need (ai/needs.hpp) at the level
// Need.SetInitialLevel gives it.
//
// Steps the sim leaves out: the other needs, names, the head, body type,
// hair, beard, tattoos and favourite colour (cosmetic), relations, guest
// status, ideoligions, scenario parts and mutants (docs/ARCHITECTURE.md
// "Scenario").
//
// Throws std::invalid_argument for a request validate_request rejects,
// std::logic_error for a mutant kind (MutantUtility.SetFreshPawnAsMutant is
// deferred) and for the game's error paths (a humanlike pawn of a faction
// that is not humanlike; a pawn GeneratePawn finds dead after all), and
// PawnGenerationError after 120 failed tries, at once for a creepjoiner kind,
// which the game refuses without the request's IsCreepJoiner (deferred).
Pawn& generate_pawn(World& world, const PawnGenerationRequest& request, Rand& rand);

}  // namespace scenario
}  // namespace rwsim
