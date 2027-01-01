#pragma once

// Combat state: the pawn's verbs (Verse.Verb, VerbTracker), abilities
// (RimWorld.Pawn_AbilityTracker, Ability, Psycast), stances
// (Verse.Pawn_StanceTracker, Stance_Busy, Stance_Warmup, RimWorld.StunHandler,
// StaggerHandler), melee verb selection (RimWorld.Pawn_MeleeVerbs), the worn
// shield (RimWorld.CompShield) and the attached fires (Verse.CompAttachBase);
// a building's StunHandler (RimWorld.CompStunnable); a thing's projectile
// shield (RimWorld.CompProjectileInterceptor); a turret's attack state
// (RimWorld.Building_TurretGun); a projectile's flight (Verse.Projectile); an
// explosion (Verse.Explosion); a fire (RimWorld.Fire); a thing's
// RimWorld.CompExplosive; and the per-thing count of combat random streams.
// Plain data composed into Pawn, Building, Projectile, Explosion, Fire, Thing
// and World by world/pawn.hpp, world/thing.hpp and world/world.hpp; the combat
// area owns the rules and may add fields here.

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "rwsim/core/dotnet_hash_set.hpp"
#include "rwsim/core/ranges.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/ids.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

struct Pawn;

// Where a verb comes from: the pawn's own VerbTracker (Pawn.verbTracker: the
// race's verbs and tools), a weapon's CompEquippable, an apparel's verb comp,
// a HediffComp_VerbGiver, Pawn_MeleeVerbs_TerrainSource, the pawn's
// Pawn_NativeVerbs (its BeatFire and Ignite verbs, VerbDefsHardcodedNative),
// or an Ability's VerbTracker (its one Verb_CastAbility).
enum class VerbSource : std::uint8_t { Native, Equipment, Apparel, Hediff, Terrain, NativeVerbs, Ability };

// A stable handle to one verb, equivalent to Verb.loadID: the thing that owns
// the VerbTracker, where it comes from, and the index within that source's
// verb list (for a hediff the hediff's load id as well, for an ability its
// AbilityState::id, the owner being the pawn).
struct VerbRef {
  ThingId owner = kNoThing;
  VerbSource source = VerbSource::Native;
  int index = -1;
  int hediff_load_id = -1;
  int ability_id = -1;

  bool is_valid() const { return index >= 0; }
  friend bool operator==(const VerbRef&, const VerbRef&) = default;
};

// Verse.VerbState.
enum class VerbState : std::uint8_t { Idle, Bursting };

// CombatExtended.Verb_LaunchProjectileCE's runtime fields with
// Verb_ShootCE's _isAiming, on the instance of a verb whose class derives
// from Verb_LaunchProjectileCE (combat/ce_shooting.hpp owns the rules). The
// last shoot line is CE's ShootLine? (lastShootLine) as its two cells and a
// flag. lastExactPos is left out: only CE's CIWS verbs read it.
struct CeVerbState {
  float estimated_targ_dist = -1.0f;
  int num_shots_fired = 0;
  Vector2 new_target_loc;
  Vector2 source_loc;
  float shot_angle = 0.0f;
  float shot_rotation = 0.0f;
  float distance = 10.0f;
  int multi_barrel_index = 0;
  // Verb_LaunchProjectileCE.shotSpeed, which the ShotSpeed getter writes for a
  // weapon with CompCharges and keeps when no charge reaches (-1 before any).
  mutable float shot_speed = -1.0f;
  float rotation_degrees = 0.0f;
  float angle_radians = 0.0f;
  bool shooting_at_downed = false;
  LocalTarget last_target;
  Cell last_target_pos = Cell::invalid();
  float last_shot_angle = 0.0f;
  float last_shot_rotation = 0.0f;
  float last_recoil_deg = 0.0f;
  std::optional<float> stored_shot_reduction;
  bool has_last_shoot_line = false;
  Cell last_shoot_line_source = Cell::invalid();
  Cell last_shoot_line_dest = Cell::invalid();
  bool repeating = false;
  bool do_retarget = true;
  bool did_retarget = false;
  // Verb_ShootCE._isAiming: the second, aimed warmup of an aimed shot runs.
  bool is_aiming = false;
};

// One Verse.Verb's state. The properties come from the owner's def
// (VerbProperties, Tool, ManeuverDef); only runtime fields live here.
struct VerbInstance {
  VerbRef ref;
  // Index into the owner def's verbs (VerbTracker.verbs order) and tools.
  int verb_props_index = -1;
  int tool_index = -1;
  const ManeuverDef* maneuver = nullptr;
  VerbState state = VerbState::Idle;
  bool is_melee_attack = false;
  LocalTarget current_target;
  LocalTarget current_destination;
  int burst_shots_left = 0;
  int ticks_to_next_burst_shot = 0;
  int last_shot_tick = -999999;
  bool surprise_attack = false;
  bool can_hit_non_target_pawns_now = true;
  bool prevent_friendly_fire = false;
  bool non_interrupting_self_cast = false;
  // Verb_LaunchProjectile.forcedMissTargetEvenDispersalCache, popped from the back.
  std::vector<Cell> forced_miss_even_dispersal_cache;
  // Verb.castCompleteCallback is set: Building_TurretGun.UpdateGunVerbs sets
  // its BurstComplete on every verb of a turret's gun, and Verb.Reset clears it.
  bool cast_complete_callback = false;
  // Verb_ShootBeam.path, pathCells, hitCells (the hash sets as insertion-ordered
  // lists; the game only asks them Contains and Count), ticksToNextPathStep
  // and initialTargetPosition.
  std::vector<Vector3> beam_path;
  std::vector<Cell> beam_path_cells;
  std::vector<Cell> beam_hit_cells;
  int ticks_to_next_path_step = 0;
  Vector3 beam_initial_target_position;
  // Verb_ArcSprayIncinerator.sprayer: the IncineratorSpray its last warmup
  // spawned, null before the first.
  Thing* sprayer = nullptr;
  // Combat Extended's fields of a Verb_LaunchProjectileCE, made with the
  // instance of such a verb.
  std::optional<CeVerbState> ce;
};

// One of Ability.preCastActions whose action the sim runs (the burner's
// flame spray, CompAbilityEffect_Burner): the comp's index in the def's comps
// and PreCastAction.ticksAwayFromCast. The pre-cast actions that only draw
// (effecters, flecks) are left out.
struct AbilityPreCast {
  int comp_index = -1;
  int ticks_away_from_cast = 0;
};

// One RimWorld.Ability (with Psycast's members) as the pawn's
// Pawn_AbilityTracker holds it, or as a weapon's CompEquippableAbility holds
// it (Thing::equippable_ability).
struct AbilityState {
  // Ability.Id: UniqueIDsManager.GetNextAbilityID in the game, numbered per
  // pawn here (AbilityTrackerState::next_ability_id, which also numbers a
  // weapon's ability when the pawn equips it); it only names the ability
  // within its pawn (verb refs, Job.ability).
  int id = -1;
  const AbilityDef* def = nullptr;
  bool in_cooldown = false;
  int cooldown_duration = 0;
  int cooldown_end_tick = 0;
  bool was_casting_on_prev_tick = false;
  int charges = 0;
  int max_charges = 0;
  // CompAbilityEffect_ResurrectMech spends a variable charge cost per target.
  int resurrection_charges = 0;
  int last_cast_tick = -99999;
  // verbTracker.PrimaryVerb: the ability's one verb (Verb_CastAbility or a
  // subclass), whose ref is {pawn, Ability, 0, -1, id}.
  VerbInstance verb;
  // Ability.preCastActions, added when a casting job starts
  // (Notify_StartedCasting) and run from the last to the first as the warmup
  // closes in.
  std::vector<AbilityPreCast> pre_cast_actions;
};

// RimWorld.Pawn_AbilityTracker.abilities: the pawn's own abilities in the
// order it gained them (from its kind, genes, traits and psylink).
struct AbilityTrackerState {
  std::vector<AbilityState> abilities;
  int next_ability_id = 0;
};

// Stance_Mobile, Stance_Warmup or Stance_Cooldown.
enum class StanceKind : std::uint8_t { Mobile, Warmup, Cooldown };

// Pawn_StanceTracker.curStance with Stance_Busy's and Stance_Warmup's fields.
struct Stance {
  StanceKind kind = StanceKind::Mobile;
  int ticks_left = 0;
  int started_tick = 0;
  VerbRef verb;
  LocalTarget focus;
  bool never_aim_weapon = false;
  float pie_size_factor = 1.0f;
  // Stance_Warmup.targetStartedDowned.
  bool target_started_downed = false;

  // Stance.StanceBusy: any stance but Stance_Mobile.
  bool busy() const { return kind != StanceKind::Mobile; }
};

// RimWorld.StunHandler: Pawn_StanceTracker.stunner of a pawn
// (CombatState::stunner) and CompStunnable.StunHandler of a building
// (Building::stunner).
struct StunHandlerState {
  // StunHandler.stunTicksLeft, stunFromEMP, adaptationTicksLeft (by DamageDef,
  // in insertion order), disableRotation.
  int stun_ticks_left = 0;
  bool stun_from_emp = false;
  // StunHandler.empEffecter != null: the effecter exists from the first tick
  // of an EMP stun, and stunFromEMP clears only when it is cleaned up.
  bool emp_effecter = false;
  std::vector<std::pair<const DamageDef*, int>> adaptation_ticks_left;
  bool disable_rotation = false;

  // GameComponent_Anomaly.Hypnotize is independent of physical and EMP stuns.
  int hypnosis_ticks_left = 0;
  bool stunned() const { return stun_ticks_left > 0 || hypnosis_ticks_left > 0; }
};

// RimWorld.CompShield, kept on the wearer so a shield's energy and reset
// timer live with the pawn whose damage they absorb. The apparel thing holds
// the def.
struct ShieldState {
  ThingId apparel = kNoThing;
  float energy = 0.0f;
  int ticks_to_reset = -1;
  int last_keep_display_tick = -9999;
  int last_absorb_damage_tick = -9999;
};

// The fight-start convention of Combat Extended's comps (docs/ARCHITECTURE.md,
// "The fight-start tick"): the sim's clock starts at 0, while a fight in the
// game starts at a TicksGame far past CE's cooldowns. A cooldown field CE
// starts at -1 and reads without a -1 guard (TicksGame - field < cooldown)
// would keep its comp quiet for the cooldown's first ticks, so the sim starts
// it at this tick instead, long ago, as -1 is in a game that has been
// running. A field CE reads as "never" while it is -1 stays -1.
inline constexpr int kCeLongAgoTick = -1000000;

// CombatExtended.CompSuppressable's fields, on a pawn whose def has
// CompProperties_Suppressable (the CE pack gives it to Human): world's
// make_thing makes them under the Combat Extended ruleset, combat owns the
// rules (combat/ce_suppression.hpp) and ai's suppression reactions read them.
struct CompSuppressableState {
  // lastHelpRequestAt (long ago at the fight's start, kCeLongAgoTick),
  // suppressorLoc (default(IntVec3): the cell (0, 0), not Invalid),
  // locSuppressionAmount, currentSuppression, isSuppressed, ticksUntilDecay,
  // ticksHunkered and isCrouchWalking.
  int last_help_request_at = kCeLongAgoTick;
  Cell suppressor_loc;
  float loc_suppression_amount = 0.0f;
  float current_suppression = 0.0f;
  bool is_suppressed = false;
  int ticks_until_decay = 0;
  int ticks_hunkered = 0;
  bool is_crouch_walking = false;
  // BreakThresholdMajorCached's breakThresholdMajorCached and
  // breakThresholdMajorTickCheck: MentalBreaker.BreakThresholdMajor read at
  // most once per 30 ticks.
  float break_threshold_major_cached = 0.0f;
  int break_threshold_major_tick_check = 0;
  // CurrentMoodCached's currentMoodCached and currentMoodTickCheck: the
  // mood's level (Need_Mood.CurLevel, 0.5 for a pawn without a mood need)
  // read at most once per 30 ticks.
  float current_mood_cached = 0.0f;
  int current_mood_tick_check = 0;
};

// The state of the comps Combat Extended (CE 1.6.7.4.0) gives a pawn at
// startup, which only its rules read.
struct CePawnState {
  // CombatExtended.Comp_BurnDamageCalc.deflectedSharp (BurnCompAdder gives
  // every race the comp): whether armor deflected the pawn's last sharp hit,
  // which halves the next heat hit (ArmorUtilityCE.GetAmbientPostArmorDamage).
  bool deflected_sharp = false;
  // CombatExtended.CompMeleeTargettingGizmo (MeleeTargettingAdd gives every
  // humanlike race one): heightInt, which only the player sets, and
  // targetBodyPart, unset until a skilled attacker's finalHeight writes it
  // (the C# field starts at BodyPartDefOf.Torso).
  BodyPartHeight melee_height = BodyPartHeight::Undefined;
  std::optional<const BodyPartDef*> melee_target_body_part;
  // CombatExtended.CompInventory.currentWeightCached and currentBulkCached,
  // on a pawn whose def has CompProperties_Inventory: what UpdateInventory
  // last summed (combat/ce_ammo.hpp), which the stats of the load read.
  float inventory_weight = 0.0f;
  float inventory_bulk = 0.0f;
  // CombatExtended.CompSuppressable, present for a pawn whose def has the
  // comp (CE's aim reads its isSuppressed: Verb_ShootCE.ShouldAim and
  // SwayAmplitude).
  std::optional<CompSuppressableState> suppressable;
};

// The mounted gun's own timing (RimWorld.CompTurretGun), independent of pawn stances.
struct MountedTurretState {
  Thing* gun = nullptr;
  LocalTarget target;
  int burst_warmup_ticks_left = 0;
  int burst_cooldown_ticks_left = 0;
};

// SimpleSidearms.CompSidearmMemory identifies the drafted gizmo choice by
// weapon and material, so drawing the next item of a stack keeps the choice.
struct SidearmSelection {
  const ThingDef* weapon = nullptr;
  const ThingDef* stuff = nullptr;
};

struct CombatState {
  SidearmSelection drafted_sidearm;
  // Only true while swapping the old gun into inventory. Its lost-verb
  // notification cancels aim but keeps the order to fire at the target.
  bool drawing_ranged_sidearm = false;

  // Pawn_StanceTracker.curStance and lastTickFullBodyBusy. stance_serial
  // counts Pawn_StanceTracker.SetStance calls, standing in for the identity
  // of the stance object (Stance_Busy.Expire sets Mobile only while the
  // expiring stance is still current).
  Stance stance;
  int last_tick_full_body_busy = 0;
  int stance_serial = 0;

  // Pawn_StanceTracker.FullBodyBusy includes a live stun as well as a busy
  // stance. World reads this pure state predicate to pause path following.
  bool full_body_busy() const { return stance.busy() || stunner.stunned(); }

  // Pawn_StanceTracker.stunner.
  StunHandlerState stunner;

  // StaggerHandler.staggerTicksLeft, staggerMoveSpeedFactor, staggerEffectTicksLeft.
  int stagger_ticks_left = 0;
  float stagger_move_speed_factor = 0.0f;
  int stagger_effect_ticks_left = 0;

  // Every verb the pawn can use right now, in the order
  // Pawn_MeleeVerbs.GetUpdatedAvailableVerbsList and VerbTracker build them.
  std::vector<VerbInstance> verbs;

  // Pawn_MeleeVerbs.curMeleeVerb, curMeleeVerbTarget, curMeleeVerbUpdateTick,
  // lastTerrainBasedVerbUseTick.
  VerbRef cur_melee_verb;
  Thing* cur_melee_verb_target = nullptr;
  int cur_melee_verb_update_tick = 0;
  int last_terrain_based_verb_use_tick = -99999;

  std::optional<ShieldState> shield;
  std::optional<MountedTurretState> mounted_turret;
  struct MechCarrier {
    int stock = 0;
    int cooldown = 0;
    std::vector<Pawn*> released;
  };
  std::optional<MechCarrier> carrier;
  // CompDevourer stores the victim in a ThingOwner for the duration of the digest job.
  struct Digestion {
    Pawn* victim;
    int ticks;
    int duration;
    bool was_drafted;
  };
  std::optional<Digestion> digestion;

  // CompAttachBase.attachments of the pawn (BasePawn carries the comp): the
  // fires attached to it, in attach order. FireUtility.TryAttachFire attaches
  // at most one.
  std::vector<Thing*> attachments;

  // Pawn.abilities (combat/ability.hpp owns the rules).
  AbilityTrackerState abilities;

  // Combat Extended's comps of the pawn.
  CePawnState ce;
};

// CombatExtended.CompArmorDurability's curDurability and timer, on a thing
// whose def has CompProperties_ArmorDurability (CE's natural armor of
// mechanoids and large animals): make_thing makes it full (PostPostMake),
// combat wears it down and regrows it, and StatPart_NaturalArmorDurability
// reads it.
struct ArmorDurabilityState {
  float cur_durability = 0.0f;
  int timer = 0;
};

// CombatExtended.CompAmmoUser's fields, on a thing whose def has
// CompProperties_AmmoUser (a CE gun, a turret's gun, a launcher): world's
// make_thing makes it (CompAmmoUser.Initialize), combat owns the rules
// (combat/ce_ammo.hpp). The rounds are AmmoDefs: ThingDefs with the ammo part.
struct AmmoUserState {
  // CompAmmoUser.curMagCountInt, tryReloadOn, currentAmmoInt and selectedAmmo.
  int cur_mag_count = 0;
  int try_reload_on = 0;
  const ThingDef* current_ammo = nullptr;
  const ThingDef* selected_ammo = nullptr;
  // CompAmmoUser.ammoToBeDeleted: the round TryPrepareShot took from the
  // inventory for a magazine-less weapon's coming shot.
  Thing* ammo_to_be_deleted = nullptr;
  // CompAmmoUser.turret: the Building_TurretGunCE whose gun this is, set when
  // the turret makes its gun (Building_TurretGunCE.InitGun). The verbs'
  // caster, which CompAmmoUser.Wielder reads, is Thing::verb_caster.
  Thing* turret = nullptr;
  // CompAmmoUser._lastReloadJobTick, TryStartReload's limit of one reload job
  // a tick.
  int last_reload_job_tick = -1;
};

// A CombatExtended.CompFragments.FragRoutine coroutine waiting at a
// WaitForEndOfFrame: the fragments of one ThingDefCountClass an explosion
// still has to throw. The routine throws CeilToInt(count / 10) a batch, its
// first batch at once and each later one at the end of a frame
// (combat/ce_explosion.hpp).
struct FragmentRoutine {
  // The thing whose explosion threw them (its combat streams draw the
  // batches), which may be destroyed by now.
  ThingId source = kNoThing;
  // pos.ToIntVec3() and (pos.x, pos.z).
  Cell cell;
  Vector2 exact_origin;
  float height = 0.0f;
  Thing* instigator = nullptr;
  const ThingDef* fragment = nullptr;
  int left = 0;
  int per_batch = 0;
  float speed_factor = 1.0f;
  float shadow_chance = 0.2f;
  // fragAngleSinRange: the sines of the elevation range's ends.
  FloatRange angle_sin_range;
  FloatRange xz_angle_range;
  float min_collision_distance = 0.0f;
  bool can_target_self = true;
};

// Combat Extended's static fields that carry a value from one of its rules
// to another within a damage application, kept on the World.
struct CeCombatStatics {
  // CombatExtended.Verb_MeleeAttackCE.LastAttackVerb: the melee verb whose
  // blow is being applied (its caster and verb), set around each TakeDamage
  // of the blow, which ArmorUtilityCE reads for the blow's blunt penetration.
  Thing* last_attack_verb_caster = nullptr;
  VerbRef last_attack_verb;
  // HarmonyCE.Harmony_DamageWorker_AddInjury_ApplyDamageToPart.shieldAbsorbed
  // and _applyingSecondary, and Patch_CheckDuplicateDamageToOuterParts
  // .lastHitPartHealth.
  bool shield_absorbed = false;
  bool applying_secondary = false;
  float last_hit_part_health = 0.0f;
  // The FragRoutine coroutines CompFragments started on the static
  // MonoDummy, in the order they wait to resume.
  std::vector<FragmentRoutine> fragment_routines;
};

// RimWorld.Building_TurretGun's state with Building_Turret's, for a building
// whose thingClass is a Building_TurretGun. World's make_thing makes it with
// the gun (Building_TurretGun.PostMake); the combat area owns the rules
// (combat/turret.hpp). The player's forcedTarget and holdFire are not
// modelled: no env action sets them.
struct TurretState {
  // Building_TurretGun.gun: made from BuildingProperties.turretGunDef right
  // after the turret (MakeGun), never spawned or held.
  Thing* gun = nullptr;
  // The gun's CompEquippable verbs (VerbTracker.AllVerbs), which the turret
  // casts (Building_TurretGun.UpdateGunVerbs), in VerbTracker order.
  std::vector<VerbInstance> verbs;
  // Building_TurretGun.burstCooldownTicksLeft and burstWarmupTicksLeft.
  int burst_cooldown_ticks_left = 0;
  int burst_warmup_ticks_left = 0;
  // Building_TurretGun.currentTargetInt (CurrentTarget and
  // TargetCurrentlyAimingAt).
  LocalTarget target;
  // Building_Turret.lastAttackedTarget and lastAttackTargetTick.
  LocalTarget last_attacked_target;
  int last_attack_target_tick = 0;
  int last_shot_tick = -1;
  // Building_TurretGunCE's ammunition fields: isReloading (a reload job's
  // wait sets it, TurretRegistry.SetReloading), ticksUntilAutoReload and
  // everSpawned. A vanilla turret leaves them at their defaults.
  bool is_reloading = false;
  int ticks_until_auto_reload = 0;
  bool ever_spawned = false;
  // CompChangeableProjectile on the Vanilla mortar gun. Its crew loads one shell.
  const ThingDef* loaded_shell = nullptr;
  LocalTarget forced_target;
};

// CombatExtended.TurretTracker's Turrets, the map component's HashSet of the
// spawned Building_TurretGunCEs (registered at SpawnSetup, unregistered at
// DeSpawn) in the order its slots enumerate, which a defender's search for
// a turret to reload walks.
struct CeTurretTrackerState {
  dotnet::HashSet<Thing*> turrets;
};

// Verse.ProjectileHitFlags, a flags enum.
enum class ProjectileHitFlags : std::int32_t {
  None = 0,
  IntendedTarget = 1,
  NonTargetPawns = 2,
  NonTargetWorld = 4,
  All = -1,
};
constexpr ProjectileHitFlags operator|(ProjectileHitFlags a, ProjectileHitFlags b) {
  return static_cast<ProjectileHitFlags>(static_cast<std::int32_t>(a) | static_cast<std::int32_t>(b));
}
constexpr ProjectileHitFlags operator&(ProjectileHitFlags a, ProjectileHitFlags b) {
  return static_cast<ProjectileHitFlags>(static_cast<std::int32_t>(a) & static_cast<std::int32_t>(b));
}
constexpr ProjectileHitFlags operator~(ProjectileHitFlags a) {
  return static_cast<ProjectileHitFlags>(~static_cast<std::int32_t>(a));
}
constexpr bool has_flag(ProjectileHitFlags flags, ProjectileHitFlags flag) {
  return (flags & flag) != ProjectileHitFlags::None;
}

// Verse.Projectile's fields. damageDefOverride and extraDamages stay at their
// defaults (null and empty): only CompUniqueWeapon traits set them, which are
// deferred.
struct ProjectileState {
  Vector3 origin;
  Vector3 destination;
  LocalTarget used_target;
  LocalTarget intended_target;
  Thing* equipment = nullptr;
  const ThingDef* equipment_def = nullptr;
  Thing* launcher = nullptr;
  const ThingDef* target_cover_def = nullptr;
  // Projectile.desiredHitFlags; HitFlags reads it through the def's
  // alwaysFreeIntercept and flyOverhead.
  ProjectileHitFlags desired_hit_flags = ProjectileHitFlags::All;
  bool prevent_friendly_fire = false;
  int lifetime = 0;
  QualityCategory equipment_quality = QualityCategory::Normal;
  float stopping_power = 0.0f;
  bool landed = false;
  int ticks_to_impact = 0;
  // Projectile_Explosive.ticksToDetonation: the fuse of a landed explosive.
  int ticks_to_detonation = 0;
};

// CombatExtended.ExplosionCE's own fields, for an Explosion whose thingClass
// is ExplosionCE (world's make_thing makes them; combat/ce_explosion.hpp owns
// the rules).
struct ExplosionCeState {
  float height = 0.0f;
  bool radius_change = false;
  bool to_be_merged = false;
  // ExplosionCE._falloffCurve: GenExplosionCE.DoExplosion's falloffCurve when
  // given; the FalloffCurve getter fills it on first use with the
  // projectile's explosionFalloffCurve, else ExplosionCE.defaultCurve.
  const SimpleCurve* falloff_curve = nullptr;
};

// Verse.Explosion's fields, which GenExplosion.DoExplosion fills from its
// arguments. The sound, screen shake and visual effect fields are left out.
struct ExplosionState {
  float radius = 0.0f;
  const DamageDef* dam_type = nullptr;
  int dam_amount = 0;
  float armor_penetration = 0.0f;
  Thing* instigator = nullptr;
  const ThingDef* weapon = nullptr;
  // Explosion.projectile: the projectile def that exploded (Combat Extended's
  // falloff curve and merge rule read it; the vanilla battle log is out of
  // scope).
  const ThingDef* projectile = nullptr;
  Thing* intended_target = nullptr;
  bool apply_damage_to_explosion_cells_neighbors = false;
  std::optional<FloatRange> affected_angle;
  const ThingDef* pre_explosion_spawn_thing_def = nullptr;
  float pre_explosion_spawn_chance = 0.0f;
  int pre_explosion_spawn_thing_count = 1;
  const ThingDef* post_explosion_spawn_thing_def = nullptr;
  const ThingDef* post_explosion_spawn_thing_def_water = nullptr;
  float post_explosion_spawn_chance = 0.0f;
  int post_explosion_spawn_thing_count = 1;
  float chance_to_start_fire = 0.0f;
  const SimpleCurve* flammability_chance_curve = nullptr;
  bool damage_falloff = false;
  std::optional<Cell> need_los_to_cell1;
  std::optional<Cell> need_los_to_cell2;
  float propagation_speed = 1.0f;
  float exclude_radius = 0.0f;
  std::vector<Cell> override_cells;
  const ThingDef* pre_explosion_spawn_single_thing_def = nullptr;
  const ThingDef* post_explosion_spawn_single_thing_def = nullptr;
  // Explosion.postExplosionGasType, postExplosionGasRadiusOverride and
  // postExplosionGasAmount.
  std::optional<GasType> post_explosion_gas_type;
  std::optional<float> post_explosion_gas_radius_override;
  int post_explosion_gas_amount = 255;
  int start_tick = 0;
  // Explosion.cellsToAffect, sorted by affect tick from the latest down, so
  // Explosion.Tick takes cells from the back.
  std::vector<Cell> cells_to_affect;
  std::vector<Thing*> damaged_things;
  std::vector<Thing*> ignored_things;
  // Explosion.addedCellsAffectedOnlyByDamage (a HashSet the game only asks Contains of).
  std::vector<Cell> added_cells_affected_only_by_damage;
  // Combat Extended's ExplosionCE fields; null for a Verse.Explosion.
  std::optional<ExplosionCeState> ce;
};

// RimWorld.IncineratorSpray: the IncineratorProjectileMotion entries its
// incinerator's shots add, of which only the age and lifespan reach a rule
// (the spray destroys itself once every one has completed; their motes are
// drawing), and numComplete.
struct IncineratorSprayMotion {
  int ticks = 0;
  int lifespan_ticks = 0;
};
struct IncineratorSprayState {
  std::vector<IncineratorSprayMotion> motions;
  int num_complete = 0;
};

// RimWorld.Filth's fields a fight reads: thickness, growTick and
// disappearAfterTicks (Filth.SpawnSetup draws it; nothing in a fight lasts
// long enough to read it). Its sources are labels.
struct FilthState {
  int thickness = 1;
  int grow_tick = 0;
  int disappear_after_ticks = 0;
};

// A transfer CombatExtended.Smoke.CalcSpreadToAdjacentCells plans for
// DoSpreadToAdjacentCells (Smoke.DensityTransfer): to the smoke on a
// neighbour, or to the empty neighbour's cell, which gets a new smoke.
struct SmokeTransfer {
  Thing* target = nullptr;
  Cell position;
  float amount = 0.0f;
};

// RimWorld.Gas.destroyTick with CombatExtended.Smoke's density and planned
// transfers, for CE's black smoke (combat/ce_smoke.hpp), the only Gas thing
// the sim makes. graphicRotation is drawing.
// CombatExtended.AmmoThing.numToCookOff: the rounds of a damaged stack still
// to cook off (combat/ce_ammo_thing.hpp).
struct AmmoThingState {
  int num_to_cook_off = 0;
};

struct SmokeState {
  int destroy_tick = 0;
  float density = 0.0f;
  std::vector<SmokeTransfer> transfers;
};

// RimWorld.Fire's fields and AttachableThing.parent.
struct FireState {
  int ticks_since_spawn = 0;
  float fire_size = 0.1f;
  int ticks_since_spread = 0;
  float flammability_max = 0.5f;
  Thing* instigator = nullptr;
  int ticks_until_smoke = 0;
  // AttachableThing.parent: the burning pawn, null for a fire on the ground.
  Thing* parent = nullptr;
};

// Fire.fireCount and Fire.lastFireCountUpdateTick: statics of the game's Fire
// class (the map's fire count, taken by the first fire to tick on a tick),
// kept on the World.
struct FireCountCache {
  int fire_count = 0;
  int last_update_tick = 0;
};

// RimWorld.CompExplosive's runtime fields. countdownTicksLeft and
// customExplosiveRadius have no writer in vanilla (no def sets countdownTicks,
// no rule sets the radius), and thingsIgnoredByExplosion holds the destroyed
// thing's leavings, which the sim does not make.
struct ExplosiveState {
  bool wick_started = false;
  int wick_ticks_left = 0;
  Thing* instigator = nullptr;
  bool destroyed_through_detonation = false;
};

// RimWorld.CompProjectileInterceptor's fields with their C# defaults
// (combat/projectile_interceptor.hpp holds the rules). World's make_thing
// makes it with CompProjectileInterceptor.PostPostMake's values;
// lastInterceptAngle, drawInterceptCone and the sustainer are drawing and
// sound, and debugInterceptNonHostileProjectiles is a developer toggle.
struct ProjectileInterceptorState {
  int last_intercept_ticks = -999999;
  // CompProjectileInterceptor.startedChargingTick.
  int started_charging_tick = -1;
  bool shut_down = false;
  // The comp's own StunHandler (EMP disarming), separate from a pawn parent's.
  StunHandlerState stunner;
  int current_hit_points = -1;
  std::optional<int> max_hit_points_override;
  int activated_tick = -999999;
};

// RimWorld.CompApparelVerbOwner_Charged's remainingCharges and
// CompApparelReloadable's replenishInTicks (combat/apparel_verbs.hpp holds the
// rules). World's make_thing makes it for a def with
// CompProperties_ApparelVerbOwnerCharged, the charges full
// (CompApparelVerbOwner_Charged.PostPostMake).
struct ApparelChargesState {
  int remaining_charges = 0;
  int replenish_in_ticks = -1;
};

// RimWorld.PawnFlyer's fields (combat/pawn_flyer.hpp holds the rules), on a
// thing of the PawnFlyer class, which combat makes (PawnFlyer.MakeFlyer).
// flying_thing is innerContainer's one thing (FlyingThing): the pawn in
// flight, whose holder is the flyer; world's ThingOwner removal clears it when
// the pawn is destroyed in flight. The captured job queue (PawnFlyer.jobQueue)
// is the ai's, on the flying pawn (AiState::flight_jobs). The effecters and
// the landing sound are drawing and sound, positionLastComputedTick and the
// drawn positions are recomputed (pawn_flyer.hpp), and triggeringAbility with
// target only reach CompAbilityEffect_ConsumeLeap (Anomaly's devourer).
// stale_holder_passes is the flyer's Thing.tmpHolders: the holder passes an
// exception out of the pawn's tick cut short before the list's Clear, each
// leaving the flyer's entry, so the next pass ticks the pawn once more for
// each (game's Simulation::do_tick).
struct PawnFlyerState {
  Thing* flying_thing = nullptr;
  Pawn* consume_target = nullptr;
  Vector3 start_vec;
  Cell dest_cell = Cell::invalid();
  float flight_distance = 0.0f;
  bool pawn_was_drafted = false;
  bool pawn_can_fire_at_will = true;
  int ticks_flight_time = 120;
  int ticks_flying = 0;
  int stale_holder_passes = 0;
};

// CombatExtended.FireMode and TargettingMode.
enum class FireMode : std::uint8_t { AutoFire, BurstFire, SingleFire };
enum class TargettingMode : std::uint8_t { Legs, Torso, Head, Automatic };

// CombatExtended.CompFireModes' current modes, on a weapon (or a turret's
// gun) whose def has CompProperties_FireModes. World's make_thing makes it
// as CompFireModes.InitAvailableFireModes and ResetModes leave a new comp
// (world/fire_modes.hpp); the available modes follow from the def alone.
struct FireModesState {
  FireMode current_fire_mode = FireMode::AutoFire;
  AimMode current_aim_mode = AimMode::AimedShot;
  TargettingMode target_mode = TargettingMode::Automatic;
};

// CombatExtended.BipodComp on a weapon whose def has CompProperties_BipodComp
// (CE's Bipod_Injector gives one to the LMG, the sniper rifle and the guns
// tagged for a BipodCategoryDef), under the Combat Extended ruleset; world's
// make_thing makes it, combat/ce_bipod.hpp owns the rules.
struct BipodState {
  // BipodComp.ShouldSetUpint (the deploy gizmo's) and IsSetUpRn.
  bool should_set_up_int = false;
  bool is_set_up_rn = false;
  // BipodComp.starts: SetUpStart acts on every fifth call.
  int starts = 5;
  // BipodComp.compFireMode != null: only PostSpawnSetup (the weapon spawned
  // once) and a save's load find the comp, so a gun a pawn was generated with
  // never sets its bipod up on its own.
  bool has_comp_fire_mode = false;
  // The primary verb's properties as BipodComp.AssignVerbProps left them:
  // the def's (verb_props_changed false) or a clone whose range,
  // recoilAmount and warmupTime the comp changed.
  bool verb_props_changed = false;
  float range = 0.0f;
  float recoil_amount = 0.0f;
  float warmup_time = 0.0f;
};

// CombatExtended.ProjectileCE's fields with its trajectory worker, on a thing
// whose class derives from ProjectileCE (a ThingWithComps, not a
// Verse.Projectile); world's make_thing makes it and combat/ce_projectile.hpp
// owns the rules. The shot line is ProjectileCE.ShotLine's cached ray, made
// once per FlightTicks.
struct ProjectileCeState {
  // The trajectory worker: BallisticsTrajectoryWorker, else
  // LerpedTrajectoryWorker.
  bool ballistic = false;
  float ballistic_coefficient = 0.0f;
  float mass = 0.0f;
  float radius = 0.0f;
  double gravity = 0.0;
  float gravity_per_width = 0.0f;
  float gravity_per_height = 0.0f;
  int fuel_ticks = 0;
  Vector3 velocity;
  float initial_speed = 0.0f;
  int ticks_to_true_position = 0;
  Vector2 origin;
  Cell origin_iv3;
  Vector2 destination;
  Thing* equipment = nullptr;
  const ThingDef* equipment_def = nullptr;
  Thing* launcher = nullptr;
  LocalTarget intended_target;
  float min_collision_distance = 0.0f;
  bool can_target_self = false;
  bool ignore_roof = false;
  bool landed = false;
  int ticks_to_impact = 0;
  float starting_ticks_to_impact = 0.0f;
  int flight_ticks = 0;
  float intended_target_height = 0.0f;
  Vector3 exact_position;
  Vector3 last_pos;
  // ProjectileCE.shotLine and lastShotLine.
  Vector3 shot_line_origin;
  Vector3 shot_line_direction;
  int shot_line_tick = -1;
  float shot_angle = 0.0f;
  float shot_rotation = 0.0f;
  float shot_height = 0.0f;
  float shot_speed = -1.0f;
  // ProjectileCE.mount: a pawn sharing the launcher's cell (GiddyUp's mount).
  Thing* mount = nullptr;
  float accuracy_factor = 0.0f;
  // ProjectileCE_Explosive.ticksToDetonation: the fuse of a landed explosive.
  int ticks_to_detonation = 0;
  // ProjectileCE_Bursting.ticksToBurst: the timed fuse of an airburst round.
  int ticks_to_burst = 0;
  // ProjectileCE_Flare.decentStarted, and _originToTargetDis, -1 until
  // OriginToTargetDist first reads it.
  bool descent_started = false;
  float origin_to_target_dist = -1.0f;
};

// One cell of CombatExtended.LightingTracker's muzzle flash grid
// (MuzzleRecord): the default record has createdAt and intensity 0.
struct MuzzleRecord {
  int created_at = 0;
  float intensity = 0.0f;
};

// CombatExtended.LightingTracker, the map component Combat Extended's
// shooting reads light and cover through: the muzzle flash grid and the
// per-tick caches of the ground glow and the highest cover of a cell
// (combat/ce_lighting.hpp owns the rules). Kept on the World and sized to the
// map on first use under the Combat Extended ruleset. The grids are mutable:
// the tracker's reads size them and fill the caches, which a const World
// answers through as the game's getters do.
struct LightingTrackerState {
  mutable std::vector<MuzzleRecord> muzzle_grid;
  mutable std::vector<float> glow_grid_cache;
  mutable std::vector<float> cover_grid_cache;
  // lastCoverTick and lastGlowTick, against TicksAbs (TicksGame in the sim),
  // which starts at -1: the first read of a tick refills the cache.
  mutable int last_cover_tick = -1;
  mutable int last_glow_tick = -1;
};

// CombatExtended.DangerTracker, the map component Combat Extended's bullets
// and blasts mark and its run for cover reads: dangerArray, per cell the tick
// its danger runs out (combat/ce_suppression.hpp owns the rules). Kept on the
// World and sized to the map at the first mark; a cell never marked reads
// as the array's initial 0.
struct DangerTrackerState {
  std::vector<int> danger_array;
};

// RimWorld.CompHunterDrone's runtime fuse state on a Drone_Hunter pawn.
struct HunterDroneState {
  bool wick_started = false;
  int wick_ticks = 0;
  bool detonated = false;
};

// RimWorld.CompReleaseGas's runtime release state (Apparel_PackTox).
struct ReleaseGasState {
  int remaining_gas = 0;
  bool started = false;
};

// The combat random streams opened for one thing on one tick: each stream
// combat opens with the thing as its entity takes the next sub, so two
// actions of the same thing in one tick (two hits on one victim) draw
// independent numbers (docs/ARCHITECTURE.md, Combat randomness).
struct CombatRngCounter {
  int tick = -1;
  std::uint16_t sequence = 0;
};

}  // namespace rwsim
