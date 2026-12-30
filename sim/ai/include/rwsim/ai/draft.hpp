#pragma once

// RimWorld.Pawn_DraftController (Drafted and FireAtWill, the state is
// Pawn::drafted and Pawn::fire_at_will) and RimWorld.AutoUndrafter
// (AiState::last_non_waiting_tick).

namespace rwsim {

class World;
struct AiContext;
struct Pawn;

// Whether the pawn has a Pawn_DraftController (player-faction humanlikes).
bool has_draft_controller(const World& world, const Pawn& pawn);
// The Pawn_DraftController.Drafted setter: fire at will resets, the destination
// reservations go when undrafting, the queue clears and a player
// interruptible job ends; drafting stamps the auto undrafter. Priority work,
// caravans, babies, dormancy and mastered animals are outside a fight.
void set_drafted(World& world, AiContext& ctx, Pawn& pawn, bool drafted);
// The Pawn_DraftController.FireAtWill setter: turning it off ends an aim, and
// under the Combat Extended ruleset the listener's ce_hold_fire runs CE's
// postfix.
void set_fire_at_will(World& world, Pawn& pawn, bool fire_at_will);
// Combat Extended's Harmony_Pawn_DraftController_StopAttackJobsOnHoldFire (the
// listener's ce_hold_fire): holding fire ends the pawn's AttackStatic jobs,
// the queued ones (over a copy of the queue) and a current one,
// Incompletable.
void ai_on_ce_hold_fire(World& world, AiContext& ctx, Pawn& pawn);
// Pawn_DraftController.DraftControllerTickInterval: AutoUndrafter's tick.
void draft_controller_tick_interval(World& world, AiContext& ctx, Pawn& pawn, int delta);

}  // namespace rwsim
