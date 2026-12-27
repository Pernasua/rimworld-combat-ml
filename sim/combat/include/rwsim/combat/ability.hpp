#pragma once

// Abilities: RimWorld.Pawn_AbilityTracker, Ability and Psycast, their verb
// (Verb_CastAbility, Verb_CastPsycast) and the effect comps
// (CompAbilityEffect and its subclasses), over CombatState::abilities.
//
// An ability's verb is an ordinary combat verb (VerbSource::Ability), so its
// warmup, stances, interruption and cast run through the shared cast
// lifecycle (combat.hpp's start_attack, the pawn's stance tick), and its
// TryCastShot is activate(). The psychic entropy and psyfocus a psycast
// spends are health's (health/psychic_entropy.hpp). The ai area owns the
// casting job (JobDriver_CastAbility), the controller's cast command and the
// vanilla AI's ability picks; they call the functions here.
//
// Every legality question a controller asks goes through cast_refusal, which
// is exactly the sequence of checks the player's cast path runs (the
// command's disabled check, the targeter, Ability.QueueCastingJob, then the
// casting job's first checks), so an action mask built from it and the
// execution never disagree.
//
// The effect comps the sim runs are Stun, GiveHediff, GiveMentalState (through
// the listener's ability_give_mental_state, which ai answers), Teleport (with
// WithDest's Caster, RandomInRange and Selected destinations), ForceJob
// (through the listener's ability_force_job), Wallraise, Smokepop, Spawn,
// FireSpew, the Biotech gene abilities' LaunchProjectile (PiercingSpine),
// SprayLiquid (AcidSpray, FoamSpray), FireBurst, HemogenCost (with health's
// hemogen, health/hemogen.hpp) and Coagulate (health's tending), the Anomaly
// burners' Burner and the presentation-only FleckOnTarget and
// EffecterOnTarget, with the AbilityComp CompAbility_RequiresCapacity, which
// only disables the gizmo; the other comp of the combat suite (Flashstorm)
// answers the targeting questions it can (Valid, CanApplyOn, AICanTargetNow)
// and throws std::logic_error naming itself when its effect would run; a comp
// of any class outside the suite throws when any of its members would run.
// Biotech's Longjump casts through Verb_CastAbilityJump, whose activation
// ends in a jump (pawn_flyer.hpp), and Coagulate through
// Verb_CastAbilityTouch, whose casting job (ai's JobDriver_CastAbilityMelee)
// walks to touch the target first.

#include <optional>
#include <string_view>
#include <vector>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct Thing;
struct Pawn;
struct AbilityDef;

namespace combat {

// ---- Pawn_AbilityTracker -----------------------------------------------------

// AbilityUtility.MakeAbility, Ability.Initialize and
// Pawn_AbilityTracker.GainAbility: a pawn that has no ability of the def
// gains one (charges full when the def has charges). Gaining and removing
// move the pawn's AbilityState values: a pointer or reference to one is good
// until the next gain or removal, an AbilityState::id for the ability's life.
void gain_ability(Pawn& pawn, const AbilityDef& def);
// Pawn_AbilityTracker.RemoveAbility.
void remove_ability(Pawn& pawn, const AbilityDef& def);
// Pawn_AbilityTracker.GetAbility(def) of the pawn's own abilities.
AbilityState* get_ability(Pawn& pawn, const AbilityDef& def);
const AbilityState* get_ability(const Pawn& pawn, const AbilityDef& def);
// The ability with the id, or null.
AbilityState* find_ability(Pawn& pawn, int ability_id);
const AbilityState* find_ability(const Pawn& pawn, int ability_id);
// Pawn_AbilityTracker.AllAbilitiesForReading: the pawn's own abilities, then
// the ability of its primary's CompEquippableAbility (the Anomaly hellcat
// rifle's and incinerator's burners), sorted by category displayOrder,
// displayOrder, then level with .NET's unstable List.Sort, the order the game
// lists, ticks and picks them in. The abilities a hediff's def, worn apparel,
// a mutant, a royal title or an ideoligion role would add are deferred:
// throws std::logic_error for a pawn with a hediff or worn apparel whose def
// lists abilities (no generated pawn of a fight has one), and for a primary
// whose ability never joined the pawn (notify_equipped).
std::vector<AbilityState*> all_abilities_for_reading(Pawn& pawn);
std::vector<const AbilityState*> all_abilities_for_reading(const Pawn& pawn);
// The steps of Pawn_EquipmentTracker.Notify_EquipmentAdded a weapon new to
// any pawn needs (the scenario's generation, tests): its verbs take the pawn
// as their caster (Thing::verb_caster), and CompEquippableAbility.Notify_Equipped
// gives the ability its CompEquippableAbility holds (Thing::equippable_ability)
// to the pawn, with the pawn's next ability id. A weapon that changes hands
// in a fight goes through combat/equipment.hpp's notify_equipment_added,
// which also resets the verbs (Verb.Notify_PickedUp).
void notify_equipped(Pawn& pawn, Thing& equipment);
// Pawn_AbilityTracker.AICastableAbilities: the abilities whose
// ai_IsOffensive matches and that AICanTargetNow the target or the caster.
std::vector<AbilityState*> ai_castable_abilities(World& world, Pawn& pawn, LocalTarget target, bool offensive);
// Pawn_AbilityTracker.AbilitiesTick, from Pawn.Tick after
// Pawn_EquipmentTracker.EquipmentTrackerTick, whether or not the pawn is
// spawned: each ability's AbilityTick (its verb's VerbsTick, the warmup check
// that interrupts a cast whose target the ability can no longer apply on,
// the cooldown, and lastCastTick when a cast ends).
void abilities_tick(World& world, Pawn& pawn);

// ---- Ability -----------------------------------------------------------------

// The ability's verb (Ability.verb).
VerbRef ability_verb_ref(const Pawn& pawn, const AbilityState& ability);
// Ability.CooldownTicksRemaining, HasCooldown, OnCooldown, UsesCharges,
// CanCooldown and Casting.
int cooldown_ticks_remaining(const World& world, const AbilityState& ability);
bool has_cooldown(const AbilityState& ability);
bool on_cooldown(const AbilityState& ability);
bool uses_charges(const AbilityState& ability);
bool can_cooldown(const Pawn& pawn, const AbilityState& ability);
bool casting(const Pawn& pawn, const AbilityState& ability);
// Ability.CanCast with Psycast's override (the psylink level, the neural
// heat limit, the psyfocus cost).
bool can_cast(const World& world, const Pawn& pawn, const AbilityState& ability);
// Ability.CanQueueCast: CanCast, and no job of the pawn already uses the
// verb (a charged ability may queue as many as its charges).
bool can_queue_cast(const World& world, const Pawn& pawn, const AbilityState& ability);
// Ability.CanApplyOn(LocalTargetInfo).
bool can_apply_on(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target);
// JobGiver_AIAbilityFight.CanTarget applies the verb's target parameters even beyond cast range.
bool can_target_with_ability(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target,
                             bool require_ready);
// Ability.AICanTargetNow and AIGetAOETarget.
bool ai_can_target_now(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target);
LocalTarget ai_get_aoe_target(World& world, Pawn& pawn, const AbilityState& ability);
// Ability.GetAffectedTargets: the things the effect reaches in the effect
// radius (GenRadial.RadialDistinctThingsAround with ValidAOEAffectedTarget),
// else the target.
std::vector<LocalTarget> affected_targets(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target);
// Ability.FinalPsyfocusCost: AbilityDef.PsyfocusCost (only the Word of
// Serenity's comp overrides it, which throws).
float final_psyfocus_cost(const AbilityState& ability, LocalTarget target);
// Verb.EffectiveRange of the ability's verb (VerbProperties.AdjustedRange).
float effective_range(World& world, const Pawn& pawn, const AbilityState& ability);
// The ability's warmup in ticks if it started now: Verb.WarmupTime times the
// caster's AimingDelayFactor (Verb.TryStartCastOn); 0 casts at once.
int warmup_ticks(World& world, const Pawn& pawn, const AbilityState& ability);
// AbilityDef.EffectDuration(pawn): the Ability_Duration stat of the def for
// the caster, in seconds.
float effect_duration_seconds(const World& world, const Pawn& caster, const AbilityDef& def);
// Ability.StartCooldown.
void start_cooldown(const World& world, AbilityState& ability, int ticks);
// Ability.Notify_StartedCasting, from JobDriver_CastAbility.Notify_Starting:
// each effect comp's pre-cast actions join the ability's list (only the
// burner's spray is a rule; the others draw), to run in its warmup.
void ability_started_casting(Pawn& pawn, int ability_id);
// Ability.Activate with Psycast's override, run by the verb's TryCastShot:
// a psycast first adds its neural heat (refused when it would overflow) and
// spends its psyfocus; then PreActivate (charges, the cooldown drawn from
// cooldownTicksRange), lastCombatantTick for a hostile ability, and the
// effect comps applied in comp order to each affected target (a psychic
// psycast skips a target with no psychic sensitivity, and mechanoids when a
// comp is not applicable to mechs), then each comp's PostApplied.
bool activate(World& world, Pawn& pawn, AbilityState& ability, LocalTarget target, LocalTarget destination);
// Whether combat runs the ability's cast: its verb is Verb_CastAbility,
// Verb_CastPsycast, Verb_CastAbilityJump or Verb_CastAbilityTouch, every
// comp is ported (Stun, GiveHediff, GiveMentalState, Teleport, ForceJob,
// Wallraise, Smokepop, Spawn, FireSpew, LaunchProjectile and SprayLiquid with
// a ported projectile, FireBurst, HemogenCost, Burner, Coagulate,
// FleckOnTarget, EffecterOnTarget, RequiresCapacity) and the hediffs
// GiveHediff gives are inside health's model. The mental state a
// GiveMentalState comp starts is ai's: ai's ability_cast_ported is the whole
// answer a controller asks.
bool effects_ported(const AbilityDef& def);

// ---- Targeting and legality ----------------------------------------------------

// Why a cast is refused, in the order the player's cast path checks.
enum class CastRefusal : std::uint8_t {
  None,
  // The caster is dead, downed, not spawned, or has no such ability.
  CasterUnable,
  // Command_Psycast.DisabledCheck and Psycast.GizmoDisabled: psychically
  // deaf caster, psylink level below the ability's, psyfocus below the cost
  // (with queued psycasts), psyfocus band too low for the level, neural heat
  // over the limit (with queued psycasts).
  PsychicallyDeaf,
  PsylinkLevelTooLow,
  NotEnoughPsyfocus,
  PsyfocusBandTooLow,
  NeuralHeatLimit,
  // Ability.GizmoDisabled: on cooldown, out of charges, a comp's disabled
  // reason (HemogenCost's hemogen, RequiresCapacity's capacity),
  // Ability.CanCast, a baby, downed (CasterUnable comes first),
  // deathresting, incapable of violence, already queued.
  OnCooldown,
  NoCharges,
  CompDisabled,
  CannotCast,
  Deathresting,
  IncapableOfViolence,
  AlreadyQueued,
  // The targeter: a thing the verb's TargetingParameters reject, the caster
  // itself when it cannot target itself, a psychologically invisible pawn of
  // another faction (GenUI.TargetsAt), or no target at all.
  InvalidTarget,
  // Verb_CastAbility.ValidateTarget: out of the verb's range, or in range
  // with no line of fire (CanHitTarget); then IsApplicableTo (a psycast on a
  // psychically deaf target) and each effect comp's Valid (Coagulate's: a
  // target pawn with no wound tendable now). Verb_CastAbilityTouch asks only
  // the comps' Valid.
  OutOfRange,
  NoLineOfSight,
  NotApplicable,
  CompInvalidTarget,
  // Verb_CastPsycast.ValidateTarget: a boss for a comp that cannot target
  // bosses.
  BossImmune,
  // Ability.QueueCastingJob: Ability.CanApplyOn.
  CannotApplyOn,
  // The destination of a dual-target ability (CompAbilityEffect_WithDest
  // with destination Selected): missing, or refused by its ValidateTarget.
  InvalidDestination,
  // Verb_CastAbilityJump.ValidateTarget: JumpUtility.ValidJumpTarget refuses
  // the cell (impassable, not walkable by the caster, a closed door).
  InvalidJumpTarget,
};
std::string_view cast_refusal_name(CastRefusal refusal);

// Whether the ability's verb is a Verb_CastAbilityJump (Longjump): its target
// rules are JumpUtility's, the player's order is JumpUtility.OrderJump (a
// CastJump job to a valid jump target near the cell) and the cast ends in
// do_jump (combat/pawn_flyer.hpp) once the ability activated.
bool jump_ability(const AbilityState& ability);
// Verb_CastAbilityJump.ValidateTarget with showMessages off, for a jump
// ability at a cell: CanHitTarget (JumpUtility.CanHitTargetFrom from the
// caster's cell) and JumpUtility.ValidJumpTarget;
// ReloadableUtility.CanUseConsideringQueuedJobs passes without an
// EquipmentSource. The vanilla AI's JobGiver_AIJumpEscapeEnemies asks it of
// each cell it weighs.
bool jump_target_valid(World& world, Pawn& pawn, const AbilityState& ability, Cell cell);

// Whether an ability takes a second target the caster chooses
// (Verb_CastAbility.DestinationSelector: a CompAbilityEffect_WithDest with
// destination Selected, as Skip has).
bool needs_destination(const AbilityState& ability);

// The legality query: what the player's cast path checks, in its order,
// for the ability with the id cast at the target (and, for a dual-target
// ability, the destination; ignored otherwise). None means the cast command
// is accepted and its job starts. A cast ordered while the caster is
// stunned or busy is accepted: the job waits for the stance, as in the game.
CastRefusal cast_refusal(World& world, Pawn& pawn, int ability_id, LocalTarget target,
                         LocalTarget destination = LocalTarget::invalid());

// Verb_CastAbility.ValidateTarget with Verb_CastPsycast's and
// Verb_CastAbilityTouch's overrides (showMessages off).
CastRefusal validate_target(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target);
// The WithDest comp's ValidateTarget (its CanHitTarget, with Teleport's
// CanPlaceSelectedTargetAt) for the destination with the first target
// selected.
bool destination_valid(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target,
                       LocalTarget destination);

}  // namespace combat
}  // namespace rwsim
