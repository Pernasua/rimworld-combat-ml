#pragma once

namespace rwsim {

class DataPack;
class Rand;
class World;
struct BodyDef;
struct Pawn;
struct ThingDef;

namespace scenario {

struct PawnGenerationRequest;

namespace detail {

void generate_gear(World& world, Pawn& pawn, const PawnGenerationRequest& request, Rand& rand);
void replace_mech_weapon(World& world, Pawn& pawn, Rand& rand);

// Harmony_PawnGenerator_GenerateGearFor, Combat Extended's postfix of
// PawnGenerator.GenerateGearFor: a pawn whose primary is two-handed (not
// tagged CE_OneHandedWeapon) loses its worn shields (Apparel_Shield), last
// first. generate_gear runs it under the Combat Extended ruleset, and so does
// a listed pawn's loadout after its gear overrides (loadout.hpp).
void remove_shields_from_two_handed_pawn(World& world, Pawn& pawn);

// Whether the body has a part in one of the apparel's groups
// (ApparelUtility.HasPartsToWear with no part missing).
bool body_has_parts_to_wear(const BodyDef& body, const ThingDef& apparel);
// ThingMaker.MakeThing of the apparel, then Pawn_ApparelTracker.Wear with
// dropReplacedApparel for a pawn off the map: a pawn missing every part the
// apparel covers does not wear it (the made thing is destroyed); otherwise
// the worn apparel it cannot be worn with comes off, last first (removed from
// a pawn with no map, it is held nowhere, so it is destroyed), and the
// apparel is worn last. Returns whether the pawn wears it.
bool wear(World& world, Pawn& pawn, const ThingDef& apparel, const ThingDef* stuff);

}  // namespace detail
}  // namespace scenario
}  // namespace rwsim
