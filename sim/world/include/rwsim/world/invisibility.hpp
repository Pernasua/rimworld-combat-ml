#pragma once

// Psychological invisibility: RimWorld.InvisibilityUtility and the read-only
// members of Verse.HediffComp_Invisibility (PsychicInvisibility, the
// Invisibility psycast's hediff). The comp's state is health's (the hediff
// record's lastDisrupted and wasForcedVisibleLastTick, HealthState's
// InvisibilityTicks for the mind state's visibility ticks); health ticks it
// and world, combat and ai read it through these functions, as the game's
// callers of Pawn.IsPsychologicallyInvisible do:
//   - Pawn.ThreatDisabled (world/hostility.hpp): an invisible pawn is no
//     threat, so target searches with NeedThreat skip it and a fight job's
//     enemy target is lost;
//   - GenHostility.HostileTo(Thing, Thing): a turret and an invisible pawn
//     are not hostile to each other, so no turret targets it;
//   - Verb.CanHitTargetFrom: no verb of a caster hostile to an invisible
//     pawn can hit it (ranged, melee and ability verbs);
//   - GenUI.TargetsAt: the player's targeter offers an invisible pawn only to
//     a caster of its own faction;
//   - the vanilla AI's checks (JobGiver_AIFightEnemy, JobDriver_AttackStatic,
//     Toils_Combat.FollowAndMeleeAttack, JobDriver_Wait.CheckForAutoAttack,
//     JobGiver_ReactToCloseMeleeThreat, JobGiver_Berserk.IsGoodTarget,
//     PawnUtility.ShouldCollideWithPawns and EnemiesAreNearby).

namespace rwsim {

class World;
struct Thing;
struct Pawn;
struct HediffRecord;
struct HediffCompProperties_Invisibility;

// The hediff's HediffComp_Invisibility properties (HediffWithComps.TryGetComp),
// or null.
const HediffCompProperties_Invisibility* invisibility_props(const HediffRecord& hediff);

// HediffComp_Invisibility.ForcedVisible: the pawn is downed, was disrupted
// within recoverFromDisruptedTicks, is stunned and not the player's, burns,
// has DisruptorFlash (when the comp is affected by the disruptor) or
// CoveredInFirefoam, or is carried. The holding platform is Anomaly's.
bool invisibility_forced_visible(const World& world, const Pawn& pawn, const HediffRecord& hediff,
                                 const HediffCompProperties_Invisibility& props);
// HediffComp_Invisibility.ShouldBeVisible: lastBecameVisibleTick at or after
// lastBecameInvisibleTick.
bool invisibility_should_be_visible(const Pawn& pawn);
// HediffComp_Invisibility.FadePct: the fade out after becoming invisible,
// else the fade in, over fadeDurationTicks. With a fade of 0 ticks (the
// psycast's) the division gives NaN on the tick of the change and infinity
// after it, so the fade is never above 0 while the pawn should be invisible.
float invisibility_fade_pct(const World& world, const Pawn& pawn, const HediffCompProperties_Invisibility& props);
// HediffComp_Invisibility.PsychologicallyVisible: forced visible, or a fade
// above 0.
bool psychologically_visible(const World& world, const Pawn& pawn, const HediffRecord& hediff,
                             const HediffCompProperties_Invisibility& props);

// InvisibilityUtility.IsPsychologicallyInvisible: a hediff with a
// HediffComp_Invisibility that is not PsychologicallyVisible.
bool is_psychologically_invisible(const World& world, const Pawn& pawn);

// The observation rule for a controller: whether the pawn's invisibility
// hides it from the observer, which is when the pawn is psychologically
// invisible and the observer is hostile to it (Verb.CanHitTargetFrom's test,
// which makes every attack on it illegal). A pawn the observer is not hostile
// to stays known, with its invisibility (an ally sees its teammate's
// shimmer). The player's targeter is stricter: GenUI.TargetsAt offers an
// invisible pawn only to a caster of the pawn's own faction
// (invisible_untargetable_by).
bool hidden_by_invisibility(const World& world, const Thing& observer, const Pawn& pawn);
// GenUI.TargetsAt's filter: the targeter does not offer a psychologically
// invisible pawn to a caster of another faction.
bool invisible_untargetable_by(const World& world, const Thing& caster, const Pawn& pawn);

}  // namespace rwsim
