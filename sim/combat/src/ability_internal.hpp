#pragma once

// Ability internals shared by ability.cpp (the tracker, Ability and Psycast,
// the legality query), ability_effects.cpp (the effect comps) and the verb
// sources (an ability's verb resolves and casts through them).

#include <optional>

#include "internal.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/data/ability_defs.hpp"

namespace rwsim::combat::detail {

// The ability a verb ref names (VerbSource::Ability), or null.
AbilityState* ability_of_verb(Pawn& pawn, VerbRef ref);
const AbilityState* ability_of_verb(const Pawn& pawn, VerbRef ref);
// The ability's VerbTracker.PrimaryVerb as a verb definition: the def's verb
// properties, no tool or equipment.
VerbDefinition ability_verb_definition(const Pawn& pawn, const AbilityState& ability);
// Verb_CastAbility.TryCastShot: ability.Activate(currentTarget,
// currentDestination).
bool try_cast_shot_ability(World& world, Pawn& caster, VerbRef ref);
// Whether a verb class is one whose cast the sim runs: Verb_CastAbility,
// Verb_CastPsycast, Verb_CastAbilityJump and Verb_CastAbilityTouch. The other
// ability verbs (Verb_AbilityShoot and the Anomaly ones) are deferred.
bool supported_ability_verb_class(const VerbProperties& properties);
// Verb_CastAbilityTouch (Biotech's Coagulate, Bloodfeed and
// ReimplantXenogerm): its ValidateTarget asks only IsApplicableTo and the
// effect comps' Valid, and its job walks to touch the target
// (JobDriver_CastAbilityMelee) before the cast.
bool is_touch_ability_verb(const VerbProperties& properties);
// Verb_CastAbilityJump (Biotech's Longjump, the mechs' jumps): its target
// rules are JumpUtility's and its cast ends in JumpUtility.DoJump.
bool is_jump_ability_verb(const VerbProperties& properties);
// Verb_CastAbility.TryStartCastOn's additions around Verb.TryStartCastOn: the
// cast with no warmup stamps Ability.lastCastTick before WarmupComplete, and
// a started cast with stunTargetWhileCasting stuns a target pawn other than
// the caster for the warmup (no pawn sleeps in a fight, so the wake-up does
// nothing).
void ability_cast_starting_without_warmup(World& world, Pawn& caster, VerbRef ref);
void ability_cast_started(World& world, Pawn& caster, VerbRef ref, LocalTarget target);
// Stance_Warmup's constructor keeps the target's shield showing for a verb
// that is not an ability's, or an ability that is hostile.
bool warmup_keeps_target_shield_displayed(const Pawn& caster, VerbRef ref);

// ---- The comps (ability_effects.cpp) ---------------------------------------------

// Whether the comp is a CompAbilityEffect, one of Ability.EffectComps (the
// comps Valid, CanApplyOn, AICanTargetNow, Apply and the pre-cast actions run
// over). CompAbility_RequiresCapacity is an AbilityComp that only disables
// the gizmo.
bool in_effect_comps(const AbilityCompProperties& props);

// Throws std::logic_error for a comp class outside the suite
// (AbilityCompClass::Other): nothing of it may run.
void require_modelled_comp(const AbilityDef& def, const AbilityCompProperties& props);
// AbilityComp.CanCast and GizmoDisabled: true and false, except for
// CompAbilityEffect_HemogenCost.GizmoDisabled (no hemogen gene, or less
// hemogen than the cost with the queued abilities' costs),
// CompAbility_RequiresCapacity.GizmoDisabled (a caster not capable of the
// capacity) and the vanilla comps outside the suite that override them, which
// throw.
bool comp_can_cast(const AbilityCompProperties& props);
bool comp_gizmo_disabled(const World& world, const Pawn& caster, const AbilityCompProperties& props);
// The ticksAwayFromCast of the comp's GetPreCastActions whose action the sim
// runs (CompAbilityEffect_Burner's, 5), or none; every other suite comp's
// pre-cast action only draws.
std::optional<int> effect_pre_cast_ticks(const AbilityCompProperties& props);
// The comp's pre-cast action on the verb's current target and destination.
void effect_pre_cast(World& world, Pawn& caster, const AbilityState& ability, const AbilityCompProperties& props,
                     LocalTarget target, LocalTarget dest);
// CompAbilityEffect.CanApplyOn(target, dest), Valid(target, false) and
// AICanTargetNow with the subclass overrides; a comp outside
// Ability.EffectComps answers true.
bool effect_can_apply_on(World& world, Pawn& caster, const AbilityState& ability, const AbilityCompProperties& props,
                         LocalTarget target, LocalTarget dest);
bool effect_valid(World& world, Pawn& caster, const AbilityState& ability, const AbilityCompProperties& props,
                  LocalTarget target);
bool effect_ai_can_target_now(World& world, Pawn& caster, const AbilityState& ability,
                              const AbilityCompProperties& props, LocalTarget target);
// CompAbilityEffect.Apply and PostApplied with the subclass overrides, nothing
// for a comp outside Ability.EffectComps; rand is the caster's ability stream
// (the duration override draw, Coagulate's tend qualities).
void effect_apply(World& world, Pawn& caster, AbilityState& ability, const AbilityCompProperties& props,
                  LocalTarget target, LocalTarget dest, Rand& rand);
// Whether effect_apply runs the comp (rather than throwing), the hediff a
// GiveHediff comp gives included.
bool effect_ported(const AbilityCompProperties& props);
// The ability's CompAbilityEffect_WithDest whose destination is Selected
// (Verb_CastAbility.DestinationSelector), or null.
const CompProperties_EffectWithDest* selected_destination_comp(const AbilityDef& def);
// CompAbilityEffect_WithDest.CanHitTarget with selectedTarget = target, and
// CompAbilityEffect_Teleport's override (CanPlaceSelectedTargetAt first).
bool destination_can_hit(World& world, Pawn& caster, const CompProperties_EffectWithDest& props, LocalTarget target,
                         LocalTarget destination);

}  // namespace rwsim::combat::detail
