#pragma once

// The royal title the pawn generator gives (PawnGenerator.TryGenerateNewPawnInternal,
// after the humanlike block and before the initial hediffs) and what a title
// does to a generated pawn that a fight reads: the title itself in
// Pawn_RoyaltyTracker (Pawn::royal_titles, whose conceited titles'
// disabledWorkTags Pawn.CombinedDisabledWorkTags adds), the psylink of a
// title with a maxPsylinkLevel, and the minimum quality of the pawn's
// generated gear (PostProcessGeneratedGear, pawn_gear.cpp). The favor and the
// permits the game also gives a titled non-player pawn serve a player's
// requests and quests, which no fight has, so neither is drawn
// (docs/ARCHITECTURE.md, Scenario, "Out of scope").

#include <string>
#include <vector>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {
class Rand;
class World;
struct Pawn;
}  // namespace rwsim

namespace rwsim::scenario {

struct PawnGenerationRequest;

// The royal title block of TryGenerateNewPawnInternal, for a pawn with a
// faction unless the request forbids titles or allows a newborn: the
// request's fixed title, else the kind's titleRequired, else on
// Rand.Chance(royalTitleChance) one of titleSelectOne by commonality; raised
// to minTitleRequired. A pawn given a title holds it in the request's faction
// when that faction has royal titles, else in FactionManager.RandomRoyalFaction
// (a random faction of the World with royal titles, neither the player's nor
// hidden, defeated or temporary; std::logic_error when there is none, as the
// game's title for a null faction fails), as Pawn_RoyaltyTracker.SetTitle
// gives it (conceited unless RoyalTitleUtility.ShouldBecomeConceitedOnNewTitle
// says no). A title with maxPsylinkLevel adds a PsychicAmplifier to the brain
// and raises it to that level (health's change_psylink_level and
// set_psylink_level: one random psycast of each level). The abilities a title
// grants (Pawn_RoyaltyTracker.UpdateAvailableAbilities: Speech, from praetor
// up) are deferred and throw std::logic_error.
void generate_royal_title(Rand& rand, World& world, Pawn& pawn, const PawnGenerationRequest& request);

// Pawn_RoyaltyTracker.GetCurrentTitle: the title the pawn holds in the
// faction, null for none.
const RoyalTitleDef* current_title(const Pawn& pawn, FactionId faction);

// PawnGenerator.PostProcessGeneratedGear's royal floor on a generated gear's
// quality: the title the pawn holds in its own faction raises it to the
// title's requiredMinimumApparelQuality (weapons included); a pawn without
// one keeps it.
QualityCategory title_gear_quality(const Pawn& pawn, QualityCategory quality);

// The titles pawn generation can give a pawn of the kind (the request's fixed
// title aside), in titleSelectOne's order, without repeats: titleRequired, or
// each titleSelectOne entry the kind's royalTitleChance can draw, and the
// kind's minTitleRequired when the chance can fail, each raised to
// minTitleRequired. Empty for a kind that holds none.
std::vector<const RoyalTitleDef*> titles_kind_can_hold(const PawnKindDef& kind);

// Why the sim cannot generate a pawn of the kind: a title it can hold grants
// abilities (Pawn_RoyaltyTracker.UpdateAvailableAbilities is deferred). Empty
// when nothing stands in the way.
std::string deferred_title_abilities(const PawnKindDef& kind);

}  // namespace rwsim::scenario
