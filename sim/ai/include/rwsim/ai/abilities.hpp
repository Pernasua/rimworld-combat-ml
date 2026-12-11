#pragma once

// The ai side of abilities (combat/ability.hpp owns the abilities): the cast
// job (Ability.GetJob, JobDriver_CastAbility, and JobDriver_CastAbilityMelee
// for a touch ability), the controller's cast
// (Ability.QueueCastingJob behind combat's legality query), the vanilla AI's
// picks (JobGiver_AIFightEnemy.GetAbilityJob, the Abilities_Escape and
// Abilities_Aggressive subtrees' givers) and the listener steps an ability's
// activation reaches in ai (the mind state, CompAbilityEffect_GiveMentalState).

#include <optional>

#include "rwsim/ai/ai_state.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct Thing;
struct AbilityDef;
struct MentalStateDef;
struct StatDef;
struct JobDef;

// Ability.GetJob: the ability's jobDef (else CastAbilityOnThing) with its verb,
// target A, destination B and the ability.
Job ability_job(World& world, AiContext& ctx, const Pawn& pawn, const AbilityState& ability, LocalTarget target,
                LocalTarget destination);

// The controller's cast of the pawn's ability: combat::cast_refusal (the
// legality query, exactly the player's path), and when it is None,
// Ability.QueueCastingJob: TryTakeOrderedJob(GetJob(target, destination),
// JobTag.Misc). The destination is the second target of a dual-target
// ability (combat::needs_destination) and is ignored otherwise, where the
// game passes none. Returns the refusal; None means the cast job was taken
// (it starts at once, or waits for a busy stance or a stun, as in the game).
combat::CastRefusal queue_casting_job(World& world, AiContext& ctx, Pawn& pawn, int ability_id, LocalTarget target,
                                      LocalTarget destination = LocalTarget::invalid());

// Whether the sim runs a whole cast of the ability: combat's effects_ported,
// and every mental state a GiveMentalState comp starts (stateDef and
// stateDefForMechs) has a modelled class. For any other ability the legality
// query throws when a comp is outside the suite, and the cast throws at its
// verb, its effect, its hediff or its mental state; a controller masks such
// an ability off without asking (a psylink's random psycast and the
// Yttakin's AnimalWarcall are two).
bool ability_cast_ported(const AbilityDef& def);

// JobGiver_AIFightEnemy.GetAbilityJob: the offensive abilities the AI may cast
// at the enemy target or itself (Pawn_AbilityTracker.AICastableAbilities, so
// only AbilityDef.aiCanUse abilities); from a cell the pawn can stand on and
// reserve, the first that can hit the target, else the first area target
// found, else the first that can target its caster.
std::optional<Job> get_ability_job(World& world, AiContext& ctx, Pawn& pawn, Thing& enemy_target);

// Ability.Activate for a hostile ability (ability_hostile_activated):
// Pawn_MindState.lastCombatantTick.
void ai_on_ability_hostile_activated(World& world, AiContext& ctx, Pawn& caster);
// CompAbilityEffect_GiveMentalState.TryGiveMentalState
// (ability_give_mental_state): MentalStateHandler.TryStartMentalState with
// forceWake and causedByPsycast for a psycast; once started, the state
// recovers after the ability's Ability_Duration (for the caster) times the
// target's duration multiplier stat, when positive, and its source faction is
// the caster's.
void ai_on_ability_give_mental_state(World& world, AiContext& ctx, Pawn& target, const MentalStateDef& state,
                                     const AbilityDef& ability, const StatDef* duration_multiplier, Pawn& caster,
                                     bool forced);
// CompAbilityEffect_ForceJob.Apply (ability_force_job): RestUtility.WakeUp
// (no sleep in a fight), Pawn_JobTracker.StopAll, then StartJob(the job def at
// the destination cell with the expiry interval, InterruptForced). Beckon's
// GotoMindControlled is neither casually nor player interruptible.
void ai_on_ability_force_job(World& world, AiContext& ctx, Pawn& target, const JobDef& job, Cell destination,
                             int expiry_interval);
// Combat Extended's knockdown (melee_knockdown): StartJob(CE's WaitKnockdown
// job expiring after the ticks, InterruptForced, busy stances kept).
void ai_on_melee_knockdown(World& world, AiContext& ctx, Pawn& pawn, int expiry_interval);

}  // namespace rwsim
