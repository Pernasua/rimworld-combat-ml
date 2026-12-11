#pragma once

// The job drivers the sim's combat jobs use, registered by their C# class
// name (job_driver.hpp's make_driver): JobDriver_Wait (Wait, Wait_Combat),
// JobDriver_WaitDowned, JobDriver_WaitMaintainPosture,
// JobDriver_Goto (Goto, GotoWander), JobDriver_AttackMelee,
// JobDriver_AttackStatic, JobDriver_Flee, JobDriver_FleeAndCower,
// JobDriver_Ingest for a drug the pawn carries, JobDriver_ExtinguishSelf,
// JobDriver_CastVerbOnce, JobDriver_CastAbility, JobDriver_CastAbilityMelee,
// JobDriver_BeatFire, JobDriver_CarryDownedPawn, JobDriver_GotoMindControlled
// and JobDriver_Vomit, and under Combat Extended JobDriver_WaitKnockdown and
// the ammunition jobs (JobDriver_Reload, JobDriver_EquipFromInventory,
// JobDriver_ReloadTurret). JobDriver_Equip is not reached: no modelled job
// giver picks a weapon up.

#include <memory>
#include <vector>

#include "rwsim/ai/job_driver.hpp"

namespace rwsim {

// Verse.AI.JobDriver_Wait. CheckForAutoAttack (every 4 ticks through
// TargetSearchInterval, on entering the toil and when the stance becomes
// Mobile) melees an adjacent active threat, and from Wait_Combat shoots the
// best target from the current position. An explicit Idle intent
// (DESIGN.md Override 2) suppresses it.
class JobDriver_Wait : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }
  void notify_stance_changed() override;
  // JobDriver_Wait.CheckForAutoAttack.
  void check_for_auto_attack();

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
  // JobDriver_Wait.DecorateWaitToil.
  virtual void decorate_wait_toil(Toil& wait) {}
};

// Verse.AI.JobDriver_WaitDowned: ends once the pawn is up.
class JobDriver_WaitDowned : public JobDriver_Wait {
 public:
  using JobDriver_Wait::JobDriver_Wait;

 protected:
  void decorate_wait_toil(Toil& wait) override;
};

// Verse.AI.JobDriver_WaitMaintainPosture: keeps the posture it starts in.
class JobDriver_WaitMaintainPosture : public JobDriver_Wait {
 public:
  using JobDriver_Wait::JobDriver_Wait;
  void set_initial_posture() override {}
};

// CombatExtended.JobDriver_WaitKnockdown: JobDriver_Wait laid on the ground.
class JobDriver_WaitKnockdown : public JobDriver_Wait {
 public:
  using JobDriver_Wait::JobDriver_Wait;
  void set_initial_posture() override;
};

// RimWorld.JobDriver_LayDown on a rest spot (Combat Extended's ShellShock
// keeps a pawn lying through JobGiver_KeepLyingDown): the walk to the cell,
// then Toils_LayDown.LayDown on the ground (posture LayingOnGroundNormal,
// Pawn_MindState.applyBedThoughtsTick drawn the first time, a job override
// check every 211 hash ticks), never ending by itself. The pawn does not
// fall asleep: RestUtility.CanFallAsleep reads the rest need, which is out of
// scope (the sim has no sleep). Its comfort, rest, bed thoughts and flecks
// are out of scope or drawing. A bed target throws: beds are outside a fight.
class JobDriver_LayDown : public JobDriver {
 public:
  using JobDriver::JobDriver;
  // The rest spot's physical reservation is left out with the others.
  bool try_make_pre_toil_reservations(bool) override { return true; }
  void require_supported() const override;
  void notify_starting() override;
  bool is_continuation(const Job& other) const override;
  bool can_begin_now_while_lying_down() const override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  bool can_move_or_crawl_ = false;
};

// CombatExtended.JobDriver_HunkerDown (its target A the pawn itself, failing
// when it despawns): the pawn stops and stands for a delay its move speed
// shortens, 10 + RoundToInt(60 / Max(0.6, MoveSpeed - 1.25)) ticks, then lies
// down (posture LayingOnGroundNormal, set as that toil finishes); then it
// waits 60 ticks at a time while it can react to suppression and hunkers
// (CompSuppressable), and the job ends once it does not. A pawn on this job
// does not shoot: no toil attacks, and the job def is neither player nor
// casually interruptible, so an order waits in the queue.
class JobDriver_HunkerDown : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// Verse.AI.JobDriver_Goto: reserves the destination, walks there, and with
// exitMapOnArrival leaves the map from an edge cell.
class JobDriver_Goto : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  void try_exit_map();
};

// Verse.AI.JobDriver_AttackMelee.
class JobDriver_AttackMelee : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override;
  void notify_pather_failed() override;
  bool is_continuation(const Job& other) const override;
  int num_melee_attacks_made() const { return num_melee_attacks_made_; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  int num_melee_attacks_made_ = 0;
};

// Verse.AI.JobDriver_AttackStatic.
class JobDriver_AttackStatic : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }
  int num_attacks_made() const { return num_attacks_made_; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  bool started_incapacitated_ = false;
  int num_attacks_made_ = 0;
};

// RimWorld.JobDriver_Flee: walk to target A, leaving the map there with
// exitMapOnArrival.
class JobDriver_Flee : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// RimWorld.JobDriver_FleeAndCower: then cower 1200 ticks, ending when a new
// threat should make the pawn flee again.
class JobDriver_FleeAndCower : public JobDriver_Flee {
 public:
  using JobDriver_Flee::JobDriver_Flee;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// RimWorld.JobDriver_Ingest for a combat drug, taken by a tool user from its
// inventory or, once a suspended Ingest dropped the dose, from the ground
// (walked to and picked up): an undrafted pawn first walks to a chew spot
// (Toils_Ingest.CarryIngestibleToChewSpot). A nutrient paste dispenser and a
// pawn that is not a tool user throw from start_job, before anything
// changes; extra ingestibles come only from the food job givers.
class JobDriver_ManTurret final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override;
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

class JobDriver_Ingest : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override;
  void notify_starting() override;
  bool eating_from_inventory() const { return eating_from_inventory_; }
  void require_supported() const override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  std::unique_ptr<Toil> reserve_food();
  std::unique_ptr<Toil> pickup_ingestible();

  bool eating_from_inventory_ = false;
};

// RimWorld.JobDriver_ExtinguishSelf: 150 ticks patting, then the fire on the
// pawn goes out (unless it already has).
class JobDriver_ExtinguishSelf final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// Verse.AI.JobDriver_CastVerbOnce (UseVerbOnThing): walk to a cast position
// for the job's verb (Toils_Combat.GotoCastPosition), then cast it once.
class JobDriver_CastVerbOnce final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// Verse.AI.JobDriver_CastVerbOnceStatic (UseVerbOnThingStatic, the Royalty
// armors' and packs' launches): fails once target A is a thing that is gone,
// stops the pawn where it stands, then casts the job's verb at target A
// (Toils_Combat.CastVerb), ending when the pawn is no longer busy.
class JobDriver_CastVerbOnceStatic : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// Verse.AI.JobDriver_CastVerbOnceStaticReserve (UseVerbOnThingStaticReserve,
// the turret pack): the same, after reserving target A, a physical
// reservation the sim leaves out (Approximations (ai)), so it always holds.
class JobDriver_CastVerbOnceStaticReserve final : public JobDriver_CastVerbOnceStatic {
 public:
  using JobDriver_CastVerbOnceStatic::JobDriver_CastVerbOnceStatic;
};

// Verse.AI.JobDriver_CastJump (CastJump): the same, after claiming target A's
// cell as the pawn's destination (PawnDestinationReservationManager). The
// jump's take-off ends the job Succeeded (PawnFlyer.MakeFlyer).
class JobDriver_CastJump final : public JobDriver_CastVerbOnceStatic {
 public:
  using JobDriver_CastVerbOnceStatic::JobDriver_CastVerbOnceStatic;
  bool try_make_pre_toil_reservations(bool error_on_failed) override;
};

// Verse.AI.JobDriver_Carried (Carried): a pawn held by something that is
// spawned (a pawn in a PawnFlyer's flight) waits until it is spawned again,
// when the job succeeds.
class JobDriver_Carried final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// Verse.AI.JobDriver_IdleWhileDespawned (IdleWhileDespawned): a pawn off the
// map without a spawned holder idles until it is spawned again, when the job
// succeeds.
class JobDriver_IdleWhileDespawned final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// Verse.AI.JobDriver_CastAbility (the CastAbilityOnThing jobs): fails once
// the job's ability can neither cast nor is casting; stops the pawn, then
// casts the ability's verb at target A with destination B, hitting no other
// pawn (Toils_Combat.CastVerb). A job def that is abilityCasting restarts the
// ability's cooldown when the job ends.
class JobDriver_CastAbility final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }
  // JobDriver_CastAbility.Notify_Starting: the base, then the job's ability's
  // Notify_StartedCasting (its pre-cast actions).
  void notify_starting() override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// Verse.AI.JobDriver_CastAbilityMelee (CastAbilityOnThingMelee, the touch
// abilities' job: Coagulate): fails once target A is gone or the ability can
// neither cast nor is casting; walks to touch target A, failing once the
// ability can no longer apply on it, then casts the ability's verb at A with
// destination B, hitting no other pawn (Toils_Combat.CastVerb). Its toils
// replace JobDriver_CastAbility's, so the job end restarts no cooldown.
// Notify_Starting tells the ability it started casting twice, the base's
// call and its own (a comp's pre-cast actions would join twice; Coagulate's
// comps have none).
class JobDriver_CastAbilityMelee final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }
  void notify_starting() override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// RimWorld.JobDriver_BeatFire (BeatFire): target A a fire. The pawn walks to
// touch it; on the way, a fire on the ground (no parent) in the cell it is
// about to enter or stands in becomes the target and is beaten first. Then
// each tick: back to the walk when the fire is out of touch, else
// Pawn_NativeVerbs.TryBeatFire on it (refused while the pawn is busy, so a
// beat lands each time the BeatFire verb's cooldown ends), the job ending
// Succeeded once the fire is destroyed. The fire's reservation is physical
// (left out, ai Approximations).
class JobDriver_BeatFire final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  // JobDriver_BeatFire.StartBeatingFireIfAnyAt.
  bool start_beating_fire_if_any_at(Cell cell, const Toil* next);
};

// RimWorld.JobDriver_CarryDownedPawn (CarryDownedPawnDrafted, the drafted
// Carry order): target A the downed pawn. Fails once A is destroyed or is a
// pawn in an aggressive mental state hostile to the carrier; walks to A
// (ClosestTouch: onto its cell when the cell is walkable and cheap), failing
// once A is despawned or no longer downed, then picks it up the tick it
// arrives (Toils_Haul.StartCarryThing: the pawn despawns into the carrier's
// hands). The job def keeps the carried pawn after the job
// (carryThingAfterJob). The takee's reservation and the physical interaction
// check are physical reservations (ai, Approximations); a takee the pickup
// would make the player's guest
// (CheckMakeTakeeGuest: Pawn_GuestTracker.SetGuestStatus) throws, guests being
// outside the sim.
class JobDriver_CarryDownedPawn final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// RimWorld.JobDriver_Ignite: walk to touch the target, failing once it burns
// (and, with ensureReachable, once it cannot be reached on a 300-tick hash
// check), then Pawn_NativeVerbs.TryStartIgnite on it; the job ends once the
// aim and the cooldown are over.
class JobDriver_Ignite final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// Verse.AI.JobDriver_GotoMindControlled (GotoMindControlled: Beckon's forced
// walk and a disoriented pawn's wander): JobDriver_Goto's destination claim,
// a walk onto target A, then a wait of the job def's waitAfterArriving
// ticks; the job's expiry ends it.
class JobDriver_GotoMindControlled final : public JobDriver_Goto {
 public:
  using JobDriver_Goto::JobDriver_Goto;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// RimWorld.JobDriver_Vomit: the pawn keeps its posture, stops and vomits for
// Rand.Range(300, 900) ticks onto a standable cell next to it or its own
// (up to twelve tries of GenAdj.AdjacentCellsAndInside). The vomit filth
// (FilthMaker.TryMakeFilth every 150 hash ticks, which draws nothing on a
// cell without filth), the food need, the tale, the effecter and the sound are
// not modelled.
class JobDriver_Vomit final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override { return true; }
  void set_initial_posture() override {}

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  int ticks_left_ = 0;
};

// ---- Combat Extended's ammunition jobs (ce_reload.cpp) ------------------------------

// CombatExtended.JobDriver_Reload (CE_JobDefOf.ReloadWeapon): target A the
// pawn, B its equipped or carried gun. The pawn stops and waits the gun's
// reload time (reloadTime, or the gun's ReloadTime stat when its primary verb
// uses equipment stat values, in ticks rounded, times the gun's
// CE_RangedWeapon_ReloadFactor over the pawn's ReloadSpeed, rounded up), then
// loads (CompAmmoUser.LoadAmmo, filling the magazine stack by stack); a gun
// that reloads one round at a time waits again while it has room and a round.
// The job fails when the gun leaves the pawn's equipment or inventory, the
// primary changes, the rounds run out, the pawn despawns or (unless
// berserk) goes into a mental state. Casing drops and the progress bar are
// drawing. Vanilla's RimWorld.JobDriver_Reload (CompApparelReloadable) shares
// the class name and is not ported.
class JobDriver_Reload final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  bool has_no_gun_or_ammo() const;
  void do_reload();

  // The gun whose CompAmmoUser the driver caches (compReloader).
  Thing* gun_ = nullptr;
  Thing* init_equipment_ = nullptr;
  Thing* init_ammo_ = nullptr;
  bool reloading_inventory_ = false;
  bool reloading_equipment_ = false;
};

// CombatExtended.JobDriver_EquipFromInventory (EquipFromInventory): target A a
// weapon in the pawn's inventory. After a 5-tick wait (failing once the
// weapon leaves the inventory) CompInventory.TrySwitchToWeapon equips it
// without stopping the job, which then succeeds when the pawn has it
// equipped and is incompletable otherwise.
class JobDriver_EquipFromInventory final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// CombatExtended.JobDriver_ReloadTurret (ReloadTurret): target A a
// Building_TurretGunCE, B a stack of rounds on the map (none for a gun that
// uses no ammunition). The pawn walks to the rounds, picks job.count of them
// up (Toils_Haul.StartCarryThing), walks onto the turret's interaction cell,
// marks the turret reloading and unloads other rounds, waits the gun's
// ReloadTime (in ticks) over its ReloadSpeed, rounded up, then loads what it
// carries (CompAmmoUser.LoadAmmo). Its reservations are physical ones, which
// the sim leaves out (docs/ARCHITECTURE.md, ai Approximations); forbidding
// is not modelled.
class JobDriver_ReloadTurret final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override;
  void require_supported() const override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// ---- Combat Extended's tactical jobs (ce_tactics.cpp) ------------------------------------

// CombatExtended.AI.IJobDriver_Tactical: the tactical drivers, which make no
// reservations and count their attacks (numAttacksMade). A pawn on one skips
// CompTacticalManager's cast checks, takes no help request and keeps its
// one-use weapon's switch (ai/ce_tactics.hpp).
class IJobDriver_Tactical : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }
  int num_attacks_made = 0;
};

// CombatExtended.AI.JobDriver_AttackOpportunistic (OpportunisticAttack):
// target A a carried weapon (a flare gun, a grenade, a launcher), B the
// attack's target, C an optional round. The pawn puts its primary into its
// inventory and equips one of target A's stack; a single weapon whose
// CompAmmoUser uses rounds and has an empty magazine (or a round to load)
// reloads first (Toils_CombatCE.ReloadEquipedWeapon); then it attacks target
// B where it stands until it made job.maxNumStaticAttacks attacks and is no
// longer busy (Toils_CombatCE.AttackStatic, every tick). Whatever ends the
// job, the old primary is equipped again. The job fails once target A is
// destroyed or gone.
class JobDriver_AttackOpportunistic final : public IJobDriver_Tactical {
 public:
  using IJobDriver_Tactical::IJobDriver_Tactical;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  std::unique_ptr<Toil> reload_equipped_weapon();
  std::vector<std::unique_ptr<Toil>> attack_static();

  Thing* old_weapon_ = nullptr;
  Thing* job_weapon_ = nullptr;
  Thing* job_ammo_ = nullptr;
  bool started_incapacitated_ = false;
  Thing* reload_gun_ = nullptr;
  int reload_start_tick_ = 0;
  int reloading_ticks_ = 0;
};

// CombatExtended.JobDriver_SetUpBipod (JobDef_SetUpBipod): target A the gun.
// The pawn waits ticksToSetUp over half its ShootingAccuracyPawn (clamped to
// [1, ticksToSetUp * 3], read when the job starts), then the bipod is set up
// (BipodComp.SetUpEnd). Its reservation of the gun is a physical one, left
// out; the progress bar and the sound are drawing and sound.
class JobDriver_SetUpBipod final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// Verse.AI.JobDriver_TakeInventory (TakeInventory): a walk to touch target A
// (failing once it is despawned or forbidden to the pawn), then
// Toils_Haul.TakeToInventory of job.count of it (a stack no longer spawned or
// empty ends the job Incompletable). Combat Extended's tactical
// AI, inventory givers and pick-up order start it, so it is registered under
// that ruleset only: the vanilla order to pick a thing up into the inventory
// takes no weapon on the player's home map (PawnUtility.CanPickUp), and no
// modelled vanilla giver makes the job.
class JobDriver_TakeInventory final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  // pawn.Reserve of the stack: a physical reservation, left out.
  bool try_make_pre_toil_reservations(bool) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// Verse.AI.JobDriver_Equip (Equip): Pawn_MindState.droppedWeapon is
// cleared, a walk to touch the weapon (failing once it is forbidden to the
// pawn, unless the job ignores forbidding), then one of its stack is equipped
// at once (Pawn_EquipmentTracker.MakeRoomFor drops the primary first,
// unforbidden, then AddEquipment). It fails once the weapon is destroyed or
// burns where it lies. A weapon an outfit stand holds (which
// JobGiver_PickUpOpportunisticWeapon finds for a pawn that is no colonist)
// makes the stand target B (Notify_Starting): the walk is to touch the stand,
// failing once it is despawned or forbidden, and the job errs unless the
// weapon is still the stand's held weapon, which RemoveHeldWeapon takes off
// it. The drafted Equip order, JobGiver_PickupDroppedWeapon,
// JobGiver_PickUpOpportunisticWeapon and Combat Extended's givers start it.
class JobDriver_Equip final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  // EquipmentUtility.AlreadyBondedToWeapon is false (no bond is kept) and the
  // reservation is a physical one, left out.
  bool try_make_pre_toil_reservations(bool) override { return true; }
  void notify_starting() override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  // TargetIsOnOutfitStand.
  bool target_is_on_outfit_stand() const;
};

// RimWorld.JobDriver_DropEquipment (DropEquipment): the pawn stops, waits 30
// ticks, then drops target A from its equipment, forbidden
// (Pawn_EquipmentTracker.TryDropEquipment), the job Incompletable when it
// does not hold it (the game's error) or no cell took it.
class JobDriver_DropEquipment final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

// RimWorld.JobDriver_RemoveApparel (RemoveApparel): the pawn waits the
// apparel's EquipDelay in ticks ((int)(EquipDelay * 60), read when the job
// starts), then drops it near its position, forbidden
// (Pawn_ApparelTracker.TryDrop); target A becomes the dropped apparel. The
// job is Incompletable once the pawn no longer wears it or no cell took it.
// JobGiver_PickUpOpportunisticWeapon's shield belt removal starts it; the
// haul after the drop (Job.haulDroppedApparel, the gear tab's drop and haul)
// is the player's storage work, outside a fight.
class JobDriver_RemoveApparel final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }
  void notify_starting() override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  int duration_ = 0;
};

// RimWorld.JobDriver_TendPatient (TendPatient, the field tend's order, and
// Combat Extended's TendSelf, CompTend's self tend without medicine): target A
// the patient, B the medicine (none for a tend without), C the pawn whose
// inventory holds it. With medicine, CollectMedicineToils fetch it (from the
// doctor's inventory straight to the patient; a stack on the ground through
// ReserveMedicine, a walk, PickupMedicine and CheckForGetOpportunityDuplicate;
// another pawn's inventory through a walk, 25 ticks and
// Toils_Haul.TakeFromOtherInventory), then the doctor walks to the patient
// (OnCell for itself, ClosestTouch for another), carries from its inventory
// the medicine every treatment needs (Toils_Tend.PickupMedicine), waits
// (int)(600 / MedicalTendSpeed) ticks (Toils_General.Wait; WaitWith for a
// drafted tend of another pawn, which makes the patient wait with it and
// fails once the doctor cannot touch it), tends (Toils_Tend.FinalizeTend:
// TendUtility.DoTend), looks for more medicine when its stack is used up
// (FindMoreMedicineToil) and goes round again while the patient needs
// tending. The order's player side (ai/tend.hpp) reads the selfTend and
// medical care rules for a doctor of the player's faction or a player-forced
// job; the game's AI ends when nothing is tendable and thinks again when
// external violence hits a pawn tending itself. The physical reservations
// are left out, as are the medicine skill's experience, the healing cross
// fleck (shown on the map a player looks at), facing, the progress bar and
// the sound.
class JobDriver_TendPatient final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }
  void notify_starting() override;
  void notify_damage_taken(const DamageInfo& dinfo) override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  bool uses_medicine_ = false;
  PathEndMode path_end_mode_ = PathEndMode::None;
};

// CombatExtended.JobDriver_Stabilize (Stabilize): target A the patient, B the
// medicine. The doctor fetches the medicine (CE's CollectMedicineToils: its
// own inventory or hands, the patient's inventory, or a stack on the ground),
// walks to the patient's interaction cell, carries one dose (CE's
// PickupMedicine), then waits (int)(60 / MedicalTendSpeed) ticks beside the
// patient (WaitWith, the patient waiting with it) and stabilizes the most
// bleeding wound that can be (HediffComp_Stabilize.Stabilize), round after
// round, until the patient has none left: the job ends Incompletable, and the
// finish action uses one dose (after its filth draws: the sim makes no
// filth). The physical reservations, the medicine skill's experience, the
// progress bar, the sound and the lesson are left out.
class JobDriver_Stabilize final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  bool did_stabilize_ = false;
};

// JobDriver_Ingest.EatingFromInventory of the pawn's current driver.
bool ingesting_from_inventory(const Pawn& pawn);

}  // namespace rwsim
