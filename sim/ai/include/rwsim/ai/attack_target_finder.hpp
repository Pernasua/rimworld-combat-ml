#pragma once

// Verse.AI.AttackTargetFinder for a pawn searcher: BestAttackTarget (the
// shooting branch and the target validator are combat's, shared with turrets,
// combat/attack_target_finder.hpp; the melee branch is here) and
// BestShootTargetFromCurrentPosition.

#include "rwsim/combat/attack_target_finder.hpp"

namespace rwsim {

class World;
struct Pawn;
struct Thing;

// The shared parts keep the names ai's callers use.
using combat::any_flag;
using combat::AttackTargetSearch;
using combat::can_see;
using combat::is_auto_targetable;
using combat::TargetScanFlags;

// AttackTargetFinder.BestAttackTarget for a pawn: combat's shooting branch
// for a pawn whose current effective verb is ranged (or with onlyRanged) and
// that is not in an aggro mental state, else the melee branch: within the
// duty radius of a pawn with a duty and no mental state, the closest
// reachable target of the 40 regions nearest (GenClosest.ClosestThingReachable,
// Touch, the pawn's traverse parameters with the bash flags), replaced by
// FindBestReachableMeleeTarget's flood fill result when the pawn collides
// with pawns and that one is within 50 cells of the same distance. Draws
// from the pawn's stream. Throws std::logic_error for a pawn with no verb.
Thing* best_attack_target(World& world, Pawn& searcher, const AttackTargetSearch& search);
// AttackTargetFinder.BestShootTargetFromCurrentPosition: BestAttackTarget
// within the current verb's minRange and EffectiveRange, never closer than
// its effective minimum range.
Thing* best_shoot_target_from_current_position(World& world, Pawn& searcher, TargetScanFlags flags,
                                               const std::function<bool(const Thing&)>& validator = {},
                                               float min_distance = 0.0f, float max_distance = 9999.0f);

}  // namespace rwsim
