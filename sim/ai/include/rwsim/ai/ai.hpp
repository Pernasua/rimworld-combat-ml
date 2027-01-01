#pragma once

// Combat AI entry points called by game, scenario and the training adapter:
// the training command (apply_command) and the WorldListener forwarding hooks
// the ai area owns. Every entry point takes the World and the AiContext the
// game owns. The lords (make_lord, lord_tick and the lord jobs), the job
// tracker, think trees, mind state, mental states, drafting and player orders
// have their own headers, which this one includes.

#include <cstdint>
#include <span>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/ai_state.hpp"
#include "rwsim/ai/clamor.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/ai/mental_state.hpp"
#include "rwsim/ai/mind_state.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/think_tree.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {

class World;
struct Pawn;
struct Thing;
struct Building;
struct ClamorDef;
struct ThingDef;

// ---- The training command (DESIGN.md Override 2) -----------------------------

enum class CommandKind : std::uint8_t { Continue, Idle, Move, Attack, UseAbility };

struct Command {
  CommandKind kind = CommandKind::Continue;
  LocalTarget target;
  VerbRef verb;
  bool prevent_friendly_fire = false;
  // UseAbility: the caster's AbilityState::id and, for a dual-target
  // ability, the second target; a worn pack's verb is `verb` (source Apparel)
  // with `target`; a carried combat drug is `drug` (ai/drugs.hpp), which
  // takes no target.
  int ability = -1;
  LocalTarget destination = LocalTarget::invalid();
  const ThingDef* drug = nullptr;
};

// Applies the public training command and returns whether it took effect.
// - Continue leaves the job and the intent untouched.
// - Idle clears the voluntary destination and target: the intent becomes
//   Idle, an aim ends (CancelBusyStanceSoft, where an order may interrupt the
//   job; a cooldown, a burst in progress and projectiles in flight are
//   untouched), and the pawn is ordered to wait on its cell through
//   TryTakeOrderedJob: Wait_Combat when drafted, Wait otherwise. The wait
//   never attacks on its own (JobDriver_Wait.CheckForAutoAttack does nothing
//   while the intent is Idle). Idle again keeps the same wait.
// - Move(cell) is PawnCanGoto and PawnGotoAction to BestOrderedGotoDestNear of
//   the cell; Attack(target, verb) is the job Verb.OrderForceTarget builds,
//   with the command's prevent_friendly_fire, taken as an order. The intent
//   records the command.
// - UseAbility(ability, target, destination) is queue_casting_job
//   (ai/abilities.hpp): the cast is ordered when combat::cast_refusal accepts
//   it. With a pack verb (verb.source Apparel) it is use_pack (ai/packs.hpp)
//   with the target, behind combat::pack_use_refusal; with a drug it is
//   use_drug (ai/drugs.hpp), behind drug_use_refusal. The intent is left as
//   it was: the cast, the pack's use or the dose is one job (or none), after
//   which the pawn returns to its intent.
// A dead, downed or unspawned pawn takes no command but Continue.
bool apply_command(World& world, AiContext& ctx, Pawn& pawn, const Command& command);

// Records the intent an external controller drives through a think tree
// insert (the env's at Humanlike_PostMentalState) without ordering any job:
// the inserted job giver turns it into jobs, JobDriver_Wait.CheckForAutoAttack
// reads an Idle intent as apply_command's, and Native hands the pawn back to
// its own think tree.
void set_intent(Pawn& pawn, const PawnIntent& intent);

// ---- WorldListener forwarding hooks ----------------------------------------
// The game's listener calls each one from the hook of the same name; each
// holds the ai-side statements of the C# call site in its order.

// Pawn_HealthTracker.PreApplyDamage: Lord.Notify_PawnDamaged (lord_pawn_damaged).
void ai_on_pawn_damaged(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo);
// Pawn_JobTracker.Notify_DamageTaken (jobs_damage_taken).
void ai_on_jobs_damage_taken(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo);
// Pawn_MindState.Notify_DamageTaken (mind_damage_taken).
void ai_on_mind_damage_taken(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo);
// Pawn_HealthTracker.MakeDowned's ai steps (pawn_downed) before the drops of
// Pawn.DropAndForbidEverything: the mental state recovery, then
// Pawn_MindState.droppedWeapon = null and nextMoveOrderIsCrawlBreak = true.
void ai_on_pawn_downed_before_drop(World& world, AiContext& ctx, Pawn& pawn);
// DropAllEquipment's rememberPrimary (MakeDowned's drop): the primary it
// dropped becomes Pawn_MindState.droppedWeapon.
void remember_dropped_weapon(Pawn& pawn, Thing* weapon);
// Pawn_HealthTracker.MakeDowned's ai steps after the drops and the aim's
// cancel: ClearMind_NewTemp, Lord.Notify_PawnLost(Incapped), the undraft,
// Lord.Notify_PawnDowned.
void ai_on_pawn_downed(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo* dinfo);
// Pawn_HealthTracker.MakeUndowned (pawn_undowned): Pawn_JobTracker.CheckForJobOverride.
void ai_on_pawn_undowned(World& world, AiContext& ctx, Pawn& pawn);
// Pawn_HealthTracker.MakeUndowned after the state changes (lord_pawn_undowned):
// Lord.Notify_PawnUndowned.
void ai_on_lord_pawn_undowned(World& world, AiContext& ctx, Pawn& pawn);
// Building.PreApplyDamage (lord_building_damaged): Lord.Notify_BuildingDamaged
// for each lord of the building's faction.
void ai_on_lord_building_damaged(World& world, AiContext& ctx, Building& building, const DamageInfo& dinfo);
// Pawn.Kill (pawn_died): Lord.Notify_PawnLost(Killed).
void ai_on_pawn_died(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo* dinfo);
// Pawn.DeSpawn's first step (pawn_despawning): Pawn_JobTracker.StopAll when
// the pawn has a job.
void ai_on_pawn_despawning(World& world, AiContext& ctx, Pawn& pawn);
// Pawn.DeSpawn after Thing.DeSpawn (pawn_despawned):
// Pawn_MindState.droppedWeapon = null.
void ai_on_pawn_despawned(World& world, AiContext& ctx, Pawn& pawn);
// Verb.Notify_EquipmentLost of a spawned pawn caster's verb
// (equipment_verb_lost): Pawn_JobTracker.EndCurrentJob(Incompletable) when
// the current job is AttackStatic.
void ai_on_equipment_verb_lost(World& world, AiContext& ctx, Pawn& pawn);
// Pawn_EquipmentTracker.AddEquipment of a primary (primary_equipped):
// Pawn_MindState.droppedWeapon = null.
void ai_on_primary_equipped(World& world, AiContext& ctx, Pawn& pawn);
// MapEvents.Notify_ThingDespawned (thing_despawned): the lord's loss for a pawn.
void ai_on_thing_despawned(World& world, AiContext& ctx, Thing& thing);
// CompDevourer.DropPawn (devourer_dropped): restores draft controller state.
void ai_on_devourer_dropped(World& world, AiContext& ctx, Pawn& victim, bool was_drafted);
// Pawn_PathFollower.PatherArrived and PatherFailed: the current driver's
// Notify_PatherArrived and Notify_PatherFailed.
void ai_on_pather_arrived(World& world, AiContext& ctx, Pawn& pawn);
void ai_on_pather_failed(World& world, AiContext& ctx, Pawn& pawn);
// Pawn_PathFollower.PatherTick 322-338: a hostile pawn blocks the path for
// 180 ticks.
void ai_on_pather_blocked_by_hostile_pawn(World& world, AiContext& ctx, Pawn& pawn, Pawn& blocker);
// Pawn_PathFollower.MakeBashBlockerJob: a building blocks the path.
void ai_on_pather_blocked_by_building(World& world, AiContext& ctx, Pawn& pawn, Thing& building);
// Pawn_StanceTracker.SetStance: the current driver's Notify_StanceChanged.
void ai_on_stance_changed(World& world, AiContext& ctx, Pawn& pawn);
// Pawn.HearClamor: the job and mind effects of a clamor.
void ai_on_clamor_heard(World& world, AiContext& ctx, Pawn& hearer, Thing& source, const ClamorDef& type);
// Pawn_MindState.Notify_EngagedTarget (engaged_target).
void ai_on_engaged_target(World& world, AiContext& ctx, Pawn& pawn);
// Pawn_MindState.Notify_AttackedTarget then MentalState.Notify_AttackedTarget
// (attacked_target).
void ai_on_attacked_target(World& world, AiContext& ctx, Pawn& pawn, const LocalTarget& target);
// Verb_MeleeAttack.TryCastShot's meleeThreat and lastMeleeThreatHarmTick on
// the target (melee_threat).
void ai_on_melee_threat(World& world, AiContext& ctx, Pawn& target, Pawn& attacker);
void ai_on_melee_sidearm_drawn(World& world, AiContext& ctx, Pawn& target, Pawn& attacker);
// GenExplosion.NotifyNearbyPawnsOfDangerousExplosive
// (dangerous_exploder_about_to_explode): Pawn_MindState.Notify_DangerousExploderAboutToExplode.
void ai_on_dangerous_exploder_about_to_explode(World& world, AiContext& ctx, Pawn& pawn, Thing& exploder);
// Pawn_JobTracker.StopAll (jobs_stop_all): FireUtility.TryAttachFire on a
// pawn, and Combat Extended's CompInventory weapon switches.
void ai_on_jobs_stop_all(World& world, AiContext& ctx, Pawn& pawn);
// Pawn.Notify_Teleported (pawn_teleported): EndCurrentJob(InterruptForced,
// startNewJob: the job did not start this tick) when the pawn has a job.
void ai_on_pawn_teleported(World& world, AiContext& ctx, Pawn& pawn);
// Hediff.TickInterval's vomit and HediffComp_ReactOnDamage's (vomit):
// StartJob(Vomit, InterruptForced, resumeCurJobAfterwards).
void ai_on_vomit(World& world, AiContext& ctx, Pawn& pawn);
// HediffComp_Disorientation.CompPostTickInterval once its MTB fired
// (disoriented): a random standable cell of GenRadial.RadialCellsAround the
// pawn within the radius (the centre left out) that the pawn can reach on the
// cell with Danger.Unspecified (RandomElementWithFallback on the pawn's ai
// stream), and when there is one StartJob(GotoMindControlled to it, expiring
// after the duration, InterruptForced, resumeCurJobAfterwards).
void ai_on_disoriented(World& world, AiContext& ctx, Pawn& pawn, float wander_radius, int wander_duration_ticks);
// LordJob.CanOpenAnyDoor (lord_can_open_any_door).
bool ai_lord_can_open_any_door(const World& world, const AiContext& ctx, const Pawn& pawn);
// PawnUtility.TryGetAvoidGrid's lord term (lord_toil_uses_avoid_grid): the
// pawn's lord's current toil has useAvoidGrid.
bool ai_lord_toil_uses_avoid_grid(const World& world, const AiContext& ctx, const Pawn& pawn);

}  // namespace rwsim
