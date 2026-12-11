#pragma once

// The player order surface for drafted pawns (the float menu and gizmo
// actions the game gives a player): FloatMenuOptionProvider_DraftedMove,
// FloatMenuUtility's attack actions and Verb.OrderForceTarget, with the cell
// searches they use. Each order returns whether the game would have accepted
// it; an accepted order goes through try_take_ordered_job (job_tracker.hpp).

#include <functional>
#include <optional>

#include "rwsim/ai/ai_state.hpp"
#include "rwsim/combat/combat_state.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct Thing;

// FloatMenuOptionProvider_DraftedMove for one selected pawn: the option exists
// for a drafted player-controlled colonist when CellFinder.StandableCellNear
// finds a cell within 2.9 of the click that is not the pawn's own, and is
// refused when the pawn cannot reach it; taking it runs PawnGotoAction with
// RCellFinder.BestOrderedGotoDestNear.
bool order_goto(World& world, AiContext& ctx, Pawn& pawn, Cell clicked);
// FloatMenuOptionProvider_DraftedMove.PawnCanGoto and PawnGotoAction.
bool pawn_can_goto(const Pawn& pawn, Cell goto_cell);
bool pawn_goto_action(World& world, AiContext& ctx, Pawn& pawn, Cell clicked, Cell goto_cell);
// FloatMenuUtility.GetAttackAction (GetRangedAttackAction for a ranged
// primary, else GetMeleeAttackAction) and taking it: false for each refusal
// (not drafted, not player controlled, out of range, too close, cannot hit,
// no path, incapable of violence, no melee verb, the pawn itself, a member of
// its own home faction).
bool order_attack(World& world, AiContext& ctx, Pawn& pawn, Thing& target);
// Verb.OrderForceTarget for one of the pawn's verbs: AttackMelee for a melee
// verb, else AttackStatic with the verb and endIfCantShootInMelee, refused
// when the target is closer than the verb's minimum range and adjacent. The
// packs' overrides: Verb_Jump's JumpUtility.OrderJump (CastJump to
// RCellFinder.BestOrderedGotoDestNear the target among the valid jump
// targets in range and sight), Verb_LaunchProjectileStatic's
// UseVerbOnThingStatic and its OneUse's UseVerbOnThingStaticReserve; a jump
// ability's Verb_CastAbilityJump orders its jump as Verb_Jump does. Any
// other verb that is not a weapon (UseVerbOnThing, the other abilities,
// whose order is ai/abilities.hpp's queue_casting_job) throws.
bool order_force_target(World& world, AiContext& ctx, Pawn& pawn, VerbRef verb, LocalTarget target);
// The job Verb.OrderForceTarget gives, empty where it refuses.
std::optional<Job> force_target_job(World& world, AiContext& ctx, Pawn& pawn, VerbRef verb, LocalTarget target);

// CellFinder.StandableCellNear: the first standable cell of the radial pattern
// within the radius, invalid when none.
Cell standable_cell_near(const World& world, Cell root, float radius, const std::function<bool(Cell)>& validator = {});
// RCellFinder.BestOrderedGotoDestNear: the root when it is a good destination,
// else the best covered good cell among the first radial cells (at least 8),
// else the pawn's own cell.
Cell best_ordered_goto_dest_near(const World& world, Cell root, const Pawn& searcher,
                                 const std::function<bool(Cell)>& validator = {}, bool reachable = true);
// ForbidUtility.IsForbidden(cell, pawn): the area restriction (areas are out
// of scope) and the squad flag radius, for a pawn that cares about forbidden
// cells (world's cares_about_forbidden). ForbidUtility.IsForbidden(thing,
// pawn) is world's thing_is_forbidden (world/forbiddable.hpp).
bool cell_is_forbidden(const World& world, Cell cell, const Pawn& pawn);

}  // namespace rwsim
