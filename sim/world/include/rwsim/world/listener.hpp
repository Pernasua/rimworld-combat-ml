#pragma once

// The events the game delivers upward from Thing, Pawn, Pawn_HealthTracker,
// Pawn_PathFollower and Pawn_StanceTracker to jobs, mind state, mental states,
// stances, apparel and lords, and the questions the world area asks about
// state those areas own (a pawn's lord and mind state). The owning area calls
// each one at the point the game does; game installs the implementation that
// forwards to combat, ai and the lords; an area's tests install only what they
// check.

#include <cstdint>

#include "rwsim/core/types.hpp"

namespace rwsim {

class World;
struct Thing;
struct Pawn;
struct Building;
struct Explosion;
enum class DestroyMode;
struct DamageInfo;
struct LocalTarget;
struct ClamorDef;
struct MentalStateDef;
struct HediffStage;
struct AbilityDef;
struct StatDef;
struct JobDef;
struct VerbRef;

// How one melee blow went (Verb_MeleeAttack.TryCastShot's two rolls): the
// non-miss roll failed (Miss), the dodge roll succeeded (Dodge), or neither
// (Hit, and the damage follows).
enum class MeleeBlowResult : std::uint8_t { Hit, Miss, Dodge };

struct WorldListener {
  virtual ~WorldListener() = default;

  // Pawn_HealthTracker.PreApplyDamage, in its order:
  //   for a spawned pawn, mindState.Active = true when its cell is not fogged,
  //   then Lord.Notify_PawnDamaged;
  //   Apparel.CheckPreAbsorbDamage over the worn apparel (a shield belt that
  //   absorbs ends the pass; jobs_damage_taken is still called when
  //   dinfo.CheckForJobOverride);
  //   Pawn_StanceTracker.Notify_DamageTaken and StunHandler.Notify_DamageApplied.
  virtual void lord_pawn_damaged(World&, Pawn&, const DamageInfo&) {}
  virtual bool apparel_pre_absorb_damage(World&, Pawn&, DamageInfo&) { return false; }
  virtual void stun_damage_applied(World&, Pawn&, const DamageInfo&) {}

  // Pawn_JobTracker.Notify_DamageTaken, from PreApplyDamage (absorbed) and
  // from the end of Pawn_HealthTracker.PostApplyDamage.
  virtual void jobs_damage_taken(World&, Pawn&, const DamageInfo&) {}
  // Thing.TakeDamage right after DamageDef.Worker.Apply, where the game tells
  // DamageWatcher.Notify_DamageTaken, for every damage that was not absorbed
  // (any thing, any def): the victim (destroyed already when the damage
  // killed a thing that is not a pawn), the damage and
  // DamageResult.totalDamageDealt. Nothing in the game listens here; the
  // env's reward tap reads it.
  virtual void damage_applied(World&, Thing& victim, const DamageInfo&, float total_damage_dealt) {}
  // Pawn_MindState.Notify_DamageTaken, from Pawn.PostApplyDamage after the
  // health tracker's PostApplyDamage when the pawn is still alive.
  virtual void mind_damage_taken(World&, Pawn&, const DamageInfo&) {}

  // Pawn_HealthTracker.MakeDowned, everything after healthState = Down, in
  // order: MentalState.RecoverFromState when the mental state recoverFromDowned;
  // mindState.droppedWeapon = null and nextMoveOrderIsCrawlBreak = true; when
  // spawned, DropAndForbidEverything(keepInventoryAndEquipmentIfInBed: true,
  // rememberPrimary: true) and Pawn_StanceTracker.CancelBusyStanceSoft;
  // ClearMind_NewTemp unless DutyActiveWhenDown(onlyInBed: true);
  // Lord.Notify_PawnLost(Incapped); Pawn_DraftController.Drafted = false (its
  // setter also resets fire at will and ends the job); Pawn.Notify_Downed;
  // Lord.Notify_PawnDowned; Pawn_FlightTracker.ForceLand. No supported hediff
  // acts on Hediff.Notify_Downed, so nothing of health's falls in between.
  // dinfo is null when no damage caused it.
  virtual void pawn_downed(World&, Pawn&, const DamageInfo* dinfo) {}
  // Pawn_HealthTracker.MakeUndowned before healthState = Mobile, so the pawn is
  // still downed: Pawn_PathFollower.StopDead and Pawn_JobTracker.CheckForJobOverride.
  virtual void pawn_undowned(World&, Pawn&) {}
  // Pawn_HealthTracker.MakeUndowned after healthState = Mobile:
  // Pawn_GuestTracker.Notify_PawnUndowned and Lord.Notify_PawnUndowned.
  virtual void lord_pawn_undowned(World&, Pawn&) {}
  // Pawn_HealthTracker.PreApplyDamage for a spawned pawn when the damage is
  // external violence for it, after lord_pawn_damaged:
  // GenClamor.DoClamor(pawn, 18, ClamorDefOf.Harm).
  virtual void harm_clamor(World&, Pawn&) {}
  // Pawn_HealthTracker.CheckForStateChange, last step, for a downed pawn that
  // could crawl, no longer can and is not in bed: Pawn_PathFollower.StopDead,
  // Pawn_JobTracker.StopAll and Lord.Notify_PawnDowned.
  virtual void crawl_lost(World&, Pawn&) {}
  // Pawn_HealthTracker.CheckForStateChange for a pawn that stays up but is not
  // capable of Manipulation: EndCurrentJob(InterruptForced) when it carries a
  // thing and has a job, then the primary equipment is destroyed when
  // kindDef.destroyGearOnDrop, moved into the holding container when
  // InContainerEnclosed, dropped at PositionHeld when SpawnedOrAnyParentSpawned,
  // moved to the inventory for a caravan member, else destroyed.
  virtual void manipulation_lost(World&, Pawn&) {}
  // Pawn_HealthTracker.HealthTickInterval for a spawned crawling pawn, before
  // natural healing: EndCurrentJob(InterruptForced) when another pawn holds a
  // respected reservation on it (ReservationManager.IsReservedAndRespected).
  virtual void crawling_pawn_interval(World&, Pawn&) {}
  // HediffSet.AddDirect when the added hediff is a missing part or destroyed
  // its part: Pawn_ApparelTracker.Notify_LostBodyPart. Health calls it only for
  // a tool user, the races that get an apparel tracker
  // (PawnComponentsUtility.CreateInitialComponents).
  virtual void lost_body_part(World&, Pawn&) {}
  // SituationalThoughtHandler.Notify_SituationalThoughtsDirty from health:
  // HediffSet.AddDirect after a hediff that merged with none joins the set
  // (its PostAdd), and Hediff.Severity's setter after
  // Pawn_HealthTracker.Notify_HediffChanged once the stage changed, for a
  // pawn that is not dead. Ai empties the mood's situational cache.
  virtual void situational_thoughts_dirty(World&, Pawn&) {}
  // Hediff.TickInterval when a stage's vomit MTB fires on a spawned, awake
  // flesh pawn, and HediffComp_ReactOnDamage with vomit: starts the Vomit job
  // (Pawn_JobTracker.StartJob(JobMaker.MakeJob(JobDefOf.Vomit), InterruptForced,
  // resumeCurJobAfterwards: true)).
  virtual void vomit(World&, Pawn&) {}
  // Hediff.TickInterval when a stage's mental state giver MTB fires and the
  // pawn was not in a mental state before the givers ran:
  // MentalStateHandler.TryStartMentalState(mentalState) with the hediff as the
  // reason.
  virtual void hediff_mental_state(World&, Pawn&, const MentalStateDef&) {}
  // Hediff.TryDoRandomMentalBreak when the stage's mental break MTB fires on a
  // pawn that is neither downed nor in a mental state: Manhunter for a
  // non-humanlike pawn or a wild man, else a MentalBreakDef picked by weight
  // among those whose worker can start and whose intensity the stage allows.
  virtual void hediff_mental_break(World&, Pawn&, const HediffStage&) {}
  // Pawn.Kill, in order: DoKillSideEffects when the instigator is a pawn
  // (RecordsUtility.Notify_PawnKilled, the killer's
  // Pawn_EquipmentTracker.Notify_KilledPawn and Need_KillThirst). The
  // killer's hediffs' Notify_KilledPawn follows; no supported hediff acts on it.
  virtual void pawn_killed_pawn(World&, Pawn& killer, Pawn& victim, const DamageInfo&) {}
  // HediffComp_DissolveGearOnDeath.Notify_PawnKilled, from Pawn.Kill's
  // PreDeathPawnModifications: Pawn_EquipmentTracker.DestroyAllEquipment and
  // Pawn_ApparelTracker.DestroyAll.
  virtual void dissolve_gear(World&, Pawn&) {}
  // CombatExtended.HediffComp_Prometheum.CompPostTickInterval, once a second
  // for a spawned pawn soaked in prometheum: FireUtility.TryAttachFire of half
  // the severity when no fire burns on the pawn, else the fire grows by as
  // much (to 1.75 at most); then a mechanoid takes Flame_Secondary on a random
  // inside part.
  virtual void prometheum_burn(World&, Pawn&, float severity) {}
  // Pawn.Kill after every hediff's Notify_PawnKilled and before SetDead:
  // Pawn_ApparelTracker, Pawn_RelationsTracker, Pawn_ConnectionsTracker and
  // Pawn_MeleeVerbs Notify_PawnKilled, then DropBeforeDying (a carried pawn
  // is dropped at its carrier's position and becomes spawned).
  virtual void pawn_pre_death(World&, Pawn&, const DamageInfo* dinfo) {}
  // Pawn.Kill after hediffSet.Notify_PawnDied: HomeFaction.Notify_MemberDied
  // and, when the pawn was spawned at pawn_died, the race's
  // DeathActionWorker.PawnDied.
  virtual void pawn_post_death(World&, Pawn&, const DamageInfo* dinfo, bool was_spawned) {}
  // Pawn.Kill after SetDead: Lord.Notify_PawnLost(Killed), DeSpawnOrDeselect,
  // then, when the pawn was spawned at the call, DropAndForbidEverything and
  // GenLeaving.DoLeavingsFor, then Destroy (Thing.Kill) and
  // PawnComponentsUtility.RemoveComponentsOnKilled.
  virtual void pawn_died(World&, Pawn&, const DamageInfo* dinfo) {}
  virtual void pawn_resurrected(World&, Pawn&) {}
  // Thing.DeSpawn, its last step (MapEvents.Notify_ThingDespawned), which
  // Thing.Destroy reaches for a spawned thing: lord, reservation and target
  // cleanup.
  virtual void thing_despawned(World&, Thing&) {}

  // Pawn.Notify_Teleported with endCurrentJob, after the path follower's
  // reset (world/path_follower.hpp notify_teleported):
  // Pawn_JobTracker.EndCurrentJob(InterruptForced, startNewJob: the job did
  // not start this tick) when the pawn has a job.
  virtual void pawn_teleported(World&, Pawn&) {}
  // HediffComp_Invisibility.UpdateTarget, from the comp's PostAdd and
  // PostRemoved: AttackTargetsCache.UpdateTarget for a spawned pawn (the
  // portrait and texture atlas are drawing).
  virtual void invisibility_changed(World&, Pawn&) {}
  // HediffComp_Disorientation.CompPostTickInterval once its MTB fires (on the
  // 60-tick hash interval, for a spawned, awake pawn that is not downed and
  // whose current job is suspendable and not GotoMindControlled): a random
  // standable cell around the pawn within wanderRadius (the centre left out)
  // that it can reach on the cell, and when there is one the
  // GotoMindControlled job to it, expiring after singleWanderDurationTicks,
  // started with InterruptForced and resumeCurJobAfterwards. The thought
  // bubble is drawing.
  virtual void disoriented(World&, Pawn&, float wander_radius, int wander_duration_ticks) {}

  // Pawn_PathFollower rules that need health, combat or job behavior.
  virtual bool pawn_can_crawl(const World&, const Pawn&) const { return false; }
  // PawnUtility.KnownDangerAt, which Pawn_PathFollower asks when it claims a
  // path and in NeedNewPath: the cell's edifice is a Building_Trap the pawn
  // knows of (Building_Trap.KnowsOfTrap, whose lord term is ai's). False by
  // default.
  virtual bool known_danger_at(const World&, Cell, const Pawn&) const { return false; }
  virtual void pather_blocked_by_hostile_pawn(World&, Pawn&, Pawn&) {}
  virtual void pather_blocked_by_building(World&, Pawn&, Thing&) {}
  virtual void pawn_made_movement_clamor(World&, Pawn&) {}

  // Pawn_PathFollower.PatherArrived and PatherFailed:
  // JobDriver.Notify_PatherArrived and Notify_PatherFailed.
  virtual void pather_arrived(World&, Pawn&) {}
  virtual void pather_failed(World&, Pawn&) {}
  // Pawn_StanceTracker.SetStance: JobDriver.Notify_StanceChanged.
  virtual void stance_changed(World&, Pawn&) {}
  // Pawn.HearClamor, once per hearer GenClamor.DoClamor reaches.
  virtual void clamor_heard(World&, Pawn& hearer, Thing& source, const ClamorDef& type) {}
  // Pawn.SpawnSetup after MapPawns.RegisterPawn: Pawn_EquipmentTracker.Notify_PawnSpawned,
  // Pawn_HealthTracker.Notify_Spawned and the mechanitor. The game runs
  // Pawn_RotationTracker.Notify_Spawned and Pawn_PathFollower.ResetToCurrentPosition
  // just before RegisterPawn; neither reads what RegisterPawn changes, so they
  // belong here too.
  virtual void pawn_spawned(World&, Pawn&) {}
  // Pawn.DeSpawn before Thing.DeSpawn: Pawn_JobTracker.StopAll when the pawn has a job.
  virtual void pawn_despawning(World&, Pawn&) {}
  // Pawn.DeSpawn after Thing.DeSpawn and before MapPawns.DeRegisterPawn:
  // Pawn_PathFollower.StopDead, Pawn_MindState.droppedWeapon,
  // Pawn_MeleeVerbs.Notify_PawnDespawned, the mechanitor and
  // Pawn.ClearAllReservations.
  virtual void pawn_despawned(World&, Pawn&) {}
  // Thing.SpawnSetup, its last step (MapEvents.Notify_ThingSpawned), once the
  // map's grids, listers, tick lists and attack targets hold the thing.
  virtual void thing_spawned(World&, Thing&) {}
  // Pawn.CanOpenAnyDoor's lord term: lord?.LordJob.CanOpenAnyDoor(pawn), false
  // in LordJob and true or conditional in LordJob_PrisonBreak,
  // LordJob_SlaveRebellion, LordJob_FormAndSendCaravan and
  // LordJob_TradeWithColony. False for a pawn without a lord.
  virtual bool lord_can_open_any_door(const World&, const Pawn&) const { return false; }
  // PawnUtility.TryGetAvoidGrid's lord term, which the path finder reads for
  // a hostile non-player pawn whose kind does not use the avoid grid: the
  // pawn's lord's current LordToil.useAvoidGrid. False for a pawn without a
  // lord.
  virtual bool lord_toil_uses_avoid_grid(const World&, const Pawn&) const { return false; }
  // Pawn_MindState.WildManEverReachedOutside, which
  // WildManUtility.WildManShouldReachOutsideNow reads for Pawn.CanOpenAnyDoor.
  // Pawn_MindState sets it once a spawned wild man's district touches the map
  // edge.
  virtual bool wild_man_ever_reached_outside(const World&, const Pawn&) const { return false; }
  // ForbidUtility.IsForbidden(IntVec3, Pawn), which
  // GenPath.ResolveClosestTouchPathMode asks of the destination cell: the
  // squad flag radius of a pawn that cares about forbidden cells (area
  // restrictions are player settings, out of scope). False by default.
  virtual bool cell_is_forbidden(const World&, Cell, const Pawn&) const { return false; }

  // Pawn.Notify_UsedVerb after its attack sound chance, from
  // Verb.TryCastNextBurstShot once a pawn's shot or blow went off:
  // Pawn.UpdatePyroVerbThought (ai's mood).
  virtual void pawn_used_verb(World&, Pawn&, const VerbRef&, const LocalTarget& target) {}
  // Combat's notifications to the mind state and the lords, at the C# call
  // sites. Pawn_MindState.Notify_EngagedTarget (lastEngageTargetTick), from
  // Stance_Warmup.StanceTick while the pawn aims at its enemyTarget and from
  // Verb.TryCastNextBurstShot after a shot at it.
  virtual void engaged_target(World&, Pawn&) {}
  // Verb.TryCastNextBurstShot after a shot or blow went off, in order:
  // Pawn_MindState.Notify_AttackedTarget (lastAttackTargetTick,
  // lastAttackedTarget), then MentalState.Notify_AttackedTarget.
  virtual void attacked_target(World&, Pawn&, const LocalTarget&) {}
  // Verb_MeleeAttack.TryCastShot before the hit roll, for a live target pawn:
  // the target's Pawn_MindState.meleeThreat becomes the attacker and
  // lastMeleeThreatHarmTick the current tick.
  virtual void melee_threat(World&, Pawn& target, Pawn& attacker) {}
  // Simple Sidearms can redirect a defender's remaining fire order after a swing.
  virtual void melee_sidearm_drawn(World&, Pawn&, Pawn&) {}
  // Verb_MeleeAttack.TryCastShot where it makes its BattleLogEntry_MeleeCombat
  // (the battle log is out of scope): after the rolls, for a hit before
  // ApplyMeleeDamageToTarget, for a miss or a dodge in place of the damage.
  virtual void melee_blow(World&, Pawn& attacker, Thing& target, MeleeBlowResult result) {}
  // Verb_ShootBeam.TryCastShot once a shot went off and TryGetHitCell gave
  // its cell, before HitCell applies it: the verb's target, the shot line's
  // source and the cell hit (Cell::invalid() when TryGetHitCell found none).
  // A beam's burst launches no projectile; its motes and effecters are drawing.
  virtual void beam_shot(World&, Thing& caster, const LocalTarget& target, Cell source, Cell hit) {}
  // Projectile.Impact, first step: GenClamor.DoClamor(projectile, 12,
  // ClamorDefOf.Impact) from the projectile's cell, before it is destroyed.
  virtual void impact_clamor(World&, Thing& projectile) {}
  // Building.PreApplyDamage, first step for a spawned building of a faction
  // other than the player's: Lord.Notify_BuildingDamaged for each lord of
  // the building's faction.
  virtual void lord_building_damaged(World&, Building&, const DamageInfo&) {}

  // ThingWithComps.DeSpawn after its base and CompGlower.PostDeSpawn: the
  // other comps' PostDeSpawn, of which combat's CompExplosive stops a burning
  // wick (combat::notify_comps_post_despawn).
  virtual void thing_comps_post_despawn(World&, Thing&, DestroyMode) {}
  // ThingWithComps.Destroy after Thing.Destroy (the thing is destroyed and
  // off the map, a non-pawn's stack count 0), before Pawn.Destroy's gear:
  // each comp's PostDestroy (CompExplosive detonating, CompAttachBase
  // destroying the fires on a pawn), then AttachableThing.Destroy detaching a
  // fire from its pawn (combat::notify_comps_post_destroy).
  virtual void thing_comps_post_destroy(World&, Thing&, DestroyMode) {}
  // GenExplosion.NotifyNearbyPawnsOfDangerousExplosive, once per pawn it
  // reaches (the instigator first, then the pawns near the exploder):
  // Pawn_MindState.Notify_DangerousExploderAboutToExplode, which records
  // knownExploder and checks for a job override for an undrafted humanlike.
  // Combat calls it when a fused projectile lands (Projectile_Explosive.Impact)
  // and when a CompExplosive wick starts (CompExplosive.StartWick).
  virtual void dangerous_exploder_about_to_explode(World&, Pawn&, Thing& exploder) {}
  // Explosion.StartExplosion's region traversal: Pawn.Notify_Explosion, which
  // calls Pawn_MindState.Notify_Explosion (a factionless animal flees a big
  // enough blast nearby).
  virtual void explosion_notified(World&, Pawn&, const Explosion&) {}
  // Explosion.AffectCell past its bounds and exclusion test: the explosion
  // affects the cell now (its things take the damage, its fires may start).
  virtual void explosion_cell_affected(World&, Explosion&, Cell) {}
  // Pawn_JobTracker.StopAll: FireUtility.TryAttachFire on a pawn, after the
  // fire spawns on it, and Combat Extended's CompInventory weapon switches
  // that stop the jobs (SwitchToNextViableWeapon, TrySwitchToWeapon).
  virtual void jobs_stop_all(World&, Pawn&) {}

  // The pawn's gear trackers. ThingOwner.NotifyRemoved of a pawn's equipment
  // tracker, from world's holdings (ThingOwner.Remove: the thing spawning on
  // the map, by_spawn, destroyed, or moved to another holder) once the thing
  // left the list: Pawn_EquipmentTracker.Notify_EquipmentRemoved (combat's
  // notify_equipment_removed: ThingWithComps.Notify_Unequipped and its comps,
  // the verbs' Verb.Notify_EquipmentLost).
  virtual void equipment_removed(World&, Pawn&, Thing& equipment, bool by_spawn) {}
  // Verb.Notify_EquipmentLost of a verb whose caster is a spawned pawn, after
  // the cancel of its warmup: Pawn_JobTracker.EndCurrentJob(Incompletable)
  // when the pawn's current job is AttackStatic.
  virtual void equipment_verb_lost(World&, Pawn&) {}
  // Pawn_EquipmentTracker.AddEquipment once a primary joined the equipment:
  // Pawn_MindState.droppedWeapon = null.
  virtual void primary_equipped(World&, Pawn&) {}

  // Abilities. Pawn_AbilityTracker.GainAbility, which health's
  // Hediff_Psylink.TryGiveAbilityOfLevel calls for the psycast it picked
  // (combat owns the tracker).
  virtual void gain_ability(World&, Pawn&, const AbilityDef&) {}
  // Ability.Activate once the activation holds (a psycast's neural heat
  // fitted) and PreActivate ran, before the effects: every activation, for
  // observers (the env's replay records it as an ability use).
  virtual void ability_activated(World&, Pawn& caster, const AbilityDef&, const LocalTarget& target,
                                 const LocalTarget& destination) {}
  // Ability.Activate for a hostile ability (AbilityDef.hostile), after
  // PreActivate: Pawn_MindState.lastCombatantTick = TicksGame.
  virtual void ability_hostile_activated(World&, Pawn& caster) {}
  // CompAbilityEffect.Apply for a comp with a clamorType:
  // GenClamor.DoClamor(caster, cell, clamorRadius, clamorType).
  virtual void ability_clamor(World&, Pawn& caster, Cell cell, float radius, const ClamorDef& type) {}
  // CompAbilityEffect_GiveMentalState.Apply for a target pawn not in a mental
  // state: TryGiveMentalState (MentalStateHandler.TryStartMentalState with
  // forceWake and the ability's IsPsycast; when it starts, the state's
  // forceRecoverAfterTicks from the ability's Ability_Duration for the caster
  // times the target's duration multiplier stat when positive, and its
  // sourceFaction the caster's), then RestUtility.WakeUp (no sleep in a
  // fight). The effecters are drawing.
  virtual void ability_give_mental_state(World&, Pawn& target, const MentalStateDef&, const AbilityDef&,
                                         const StatDef* duration_multiplier, Pawn& caster, bool forced) {}
  // CompAbilityEffect_ForceJob.Apply for a target pawn, once combat made the
  // job's numbers: RestUtility.WakeUp (no sleep in a fight),
  // Pawn_JobTracker.StopAll, then StartJob of the comp's job def at the
  // destination cell with the expiry interval, InterruptForced. The thought
  // bubble mote is drawing.
  virtual void ability_force_job(World&, Pawn& target, const JobDef&, Cell destination, int expiry_interval) {}

  // PawnFlyer.MakeFlyer (combat's jumps), the job steps before the pawn
  // despawns into the flyer: a current CastJump job ends Succeeded (which
  // may start the next job) and any other is suspended (InterruptForced);
  // then Pawn_JobTracker.CaptureAndClearJobQueue, the captured jobs kept for
  // the landing (the game keeps them on the flyer, the sim on the pawn).
  virtual void pawn_flyer_take_off(World&, Pawn&) {}
  // PawnFlyer.RespawnPawn once the pawn spawned on its landing cell: a pawn
  // with a draft controller (the player's humanlikes) is drafted as it was at
  // the take-off, and its fire at will set back (Pawn.DeSpawn dropped the
  // controller, so it lands undrafted); then Pawn_JobTracker.RestoreCapturedJobs
  // with the captured queue and CheckForJobOverride(0, ignoreQueue: false).
  virtual void pawn_flyer_landed(World&, Pawn&, bool was_drafted, bool could_fire_at_will) {}
  // CompDevourer.StartDigesting starts a DevourerDigest job after taking its victim off the map.
  virtual void devourer_swallowed(World&, Pawn& devourer, Pawn& victim) {}
  // CompDevourer.DropPawn restores the victim's draft state once it returns to the map.
  virtual void devourer_dropped(World&, Pawn& victim, bool was_drafted) {}

  // CombatExtended.Verb_MeleeAttackCE.ApplyMeleeDamageToTarget: an animal's
  // critical knocked the pawn down. After combat set its Stance_Cooldown,
  // Pawn_JobTracker.StartJob of CE's WaitKnockdown job (JobDriver_WaitKnockdown,
  // laid on the ground) expiring after the ticks, InterruptForced, without
  // cancelling busy stances.
  virtual void melee_knockdown(World&, Pawn&, int expiry_interval) {}

  // CombatExtended.CompSuppressable.AddSuppression once the pawn is
  // suppressed and its current job is not RunForCover: the reaction job
  // (ai's), SuppressionUtility.GetRunForCoverJob, else HunkerDown while the
  // pawn hunkers, started InterruptForced after the destination claim unless
  // the current job has its def. Returns whether a job started; when none did
  // combat sets the pawn crouch-walking.
  virtual bool suppression_reaction(World&, Pawn&) { return false; }
  // CompSuppressable.CompTickInterval: the mental break of a pawn hunkered
  // too long (MentalStateHandler.TryStartMentalState of the picked state).
  virtual void suppression_mental_break(World&, Pawn&, const MentalStateDef&) {}
  // CompSuppressable.CanReactToSuppression, which combat answers: not downed,
  // in no mental state, and not busy with a melee verb. StatWorker_MoveSpeed's
  // crouch walking factor (stats) asks it.
  virtual bool can_react_to_suppression(const World&, const Pawn&) const { return false; }
  // CompSuppressable.IsHunkering's repair of a pawn hunkering without
  // suppression in a HunkerDown job: Job.Clear of its current job (ai's
  // clear_current_job).
  virtual void ce_clear_current_job(Pawn&) {}
  // Combat Extended's ammunition (combat/ce_ammo.hpp), whose comps start jobs
  // the ai performs. CompAmmoUser.TryStartReload: Pawn_JobTracker.StartJob of
  // a ReloadWeapon job on the weapon (target A the pawn, B the weapon),
  // playerForced, InterruptForced, resuming the current job afterwards unless
  // it is a reload, cancelling busy stances.
  virtual void ce_start_reload_job(World&, Pawn&, Thing& weapon) {}
  // CompAmmoUser.DoOutOfAmmoAction and CompInventory.SwitchToNextViableWeapon
  // without stopping the jobs: StartJob of an EquipFromInventory job on the
  // carried weapon, InterruptForced, resuming the current job afterwards.
  virtual void ce_start_equip_from_inventory_job(World&, Pawn&, Thing& weapon) {}
  // CompInventory.SwitchToNextViableWeapon putting the primary away:
  // Pawn_JobTracker.SuspendCurrentJob(InterruptForced) of a pawn with a job.
  virtual void ce_suspend_current_job(World&, Pawn&) {}
  // ThingOwner.NotifyRemoved for a thing that left a pawn's equipment,
  // apparel, inventory or carry tracker through world's holdings (a destroyed
  // or spawned thing), under the Combat Extended ruleset: CE's
  // Harmony_ThingOwner_NotifyRemoved_Patch runs CompInventory.UpdateInventory.
  virtual void ce_pawn_holdings_changed(World&, Pawn&) {}
  // ThingOwner.NotifyRemoved of an apparel a pawn wore, removed through
  // world's holdings (destroyed or spawned), under the Combat Extended
  // ruleset: Pawn_ApparelTracker.Notify_ApparelRemoved, whose CE postfix
  // (Harmony_ApparelTracker) removes the apparel's ApparelHediffExtension
  // hediff.
  virtual void ce_apparel_removed(World&, Pawn&, Thing& apparel) {}
  // ThingWithComps.SpawnSetup after its base, for comps whose PostSpawnSetup
  // reaches combat or health under any ruleset (CompDisruptorFlare).
  virtual void thing_post_spawn_setup(World&, Thing&) {}
  // CompMechPowerCell.KillPowerProcessor when a pawn's battery runs dry with
  // killWhenDepleted set: removes BloodPumpingSource parts and kills the pawn.
  virtual void mech_power_cell_kill(World&, Pawn&) {}
  // A spawning thing under the Combat Extended ruleset, after its comps'
  // PostSpawnSetup: CompInventory.PostSpawnSetup (UpdateInventory) of a pawn
  // with the comp, and Building_TurretGunCE.SpawnSetup's steps after its base
  // (the TurretTracker, an enemy turret's first magazine). Neither reads or
  // writes what the rest of SpawnSetup does, so the order between them
  // reaches no result.
  virtual void ce_thing_spawn_setup(World&, Thing&) {}
  // Combat Extended's tactical AI (CombatExtended.CompTacticalManager and its
  // ICompTactics, ai/ce_tactics.hpp). Harmony_Verb_TryStartCastOn.CheckReload
  // for a Verb_ShootCE (or a subclass) of a pawn with the manager, in
  // Verb.TryStartCastOn before CausesTimeSlowdown:
  // CompTacticalManager.TryStartCastChecks, whether the cast goes on. Its
  // comps may change the weapon's modes, start a reload or another job and
  // switch weapons first.
  virtual bool ce_try_start_cast_checks(World&, Pawn&, const VerbRef& verb, const LocalTarget& cast_target,
                                        const LocalTarget& destination) {
    return true;
  }
  // BulletCE.NotifyImpact: CompTacticalManager.Notify_BulletImpactNearby of
  // each pawn in the nine cells around the impact (the hit pawn too).
  virtual void ce_bullet_impact_nearby(World&, Pawn&) {}
  // BipodComp.SetUpStart: Pawn_JobTracker.StopAll, then StartJob of a
  // JobDef_SetUpBipod job on the weapon (new Job(): load id 0),
  // InterruptForced.
  virtual void ce_start_set_up_bipod_job(World&, Pawn&, Thing& weapon) {}
  // CompAmmoUser.TryPickupAmmo's jobs once it found rounds: with fetch, a
  // TakeInventory job of count of them, StartJob(InterruptForced, without
  // resuming the current job); then the gun's reload job
  // (CompAmmoUser.TryMakeReloadJob) first in the queue; then, for a drafted
  // holder, EndCurrentJob(InterruptForced).
  virtual void ce_pickup_ammo_jobs(World&, Pawn& holder, Thing* fetch, int count, Thing& weapon) {}
  // SuppressionUtility.TryRequestHelp: StartJob of the helper's
  // OpportunisticAttack job with the weapon at the target, maxNumStaticAttacks
  // 1, InterruptForced.
  virtual void ce_start_opportunistic_attack_job(World&, Pawn& helper, Thing& weapon, const LocalTarget& target) {}
  // Whether a controller outside the game's AI drives the pawn now: a think
  // tree insert with ThinkTreeInsert::drives_pawns takes it (ai's
  // ThinkTrees::externally_driven; the env's external control). Combat
  // Extended's AI leaves such a pawn to its controller as it leaves the
  // player's: SuppressionUtility's help requests neither come from it nor
  // reach it.
  virtual bool externally_driven(World&, Pawn&) { return false; }
  // Pawn_DraftController.FireAtWill set to false under the Combat Extended
  // ruleset: Harmony_Pawn_DraftController_StopAttackJobsOnHoldFire.
  virtual void ce_hold_fire(World&, Pawn&) {}
  // Smoke.ApplyHediffs for a humanlike (mutants are not modelled):
  // CompTacticalManager.GetTacticalComp<CompGasMask>().Notify_ShouldEquipGasMask
  // of a pawn with the manager.
  virtual void ce_notify_should_equip_gas_mask(World&, Pawn&, bool long_offset) {}
};

}  // namespace rwsim
