#pragma once

// Pawn mind state: Verse.AI.Pawn_MindState, PawnDuty, MentalState,
// Pawn_JobTracker with Job, QueuedJob and JobDriver, AutoUndrafter, lord
// membership and the needs (ai/needs_state.hpp). Plain data composed into
// Pawn by world/pawn.hpp; the ai area owns the rules and may add fields here
// (driver scratch state, think data).

#include <climits>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "rwsim/ai/needs_state.hpp"
#include "rwsim/combat/combat_state.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/ids.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

struct Pawn;
class ThinkNode;
class JobDriver;

// Verse.AI.JobTag.
RWSIM_ENUM(JobTag, Misc, MiscWork, Fieldwork, Idle, InMentalState, SatisfyingNeeds, DraftedOrder, UnspecifiedLordDuty,
           WaitingForOthersToFinishGatheringItems, TuckedIntoBed, RestingForMedicalReasons, ChangingApparel, Escaping,
           JoiningCaravan, TrainedAnimalBehavior, UnloadingOwnInventory, TakeForInventoryStock)

// RimWorld.PawnPosture: a flags value with LayingMask 1, FaceUpMask 2, InBedMask 4.
enum class PawnPosture : std::uint8_t {
  Standing = 0,
  LayingOnGroundNormal = 1,
  LayingOnGroundFaceUp = 3,
  LayingInBed = 5,
  LayingInBedFaceUp = 7
};

// Verse.AI.TargetIndex.
enum class TargetIndex : std::uint8_t { None, A, B, C };

// Verse.AI.Job: the fields the combat jobs read. Fields of other job families
// (hauling, bills, caravans) are not modelled. A Job is a value; the C#
// reference comparisons of jobs compare load_id.
struct Job {
  const JobDef* def = nullptr;
  LocalTarget target_a;
  LocalTarget target_b;
  LocalTarget target_c;
  std::vector<LocalTarget> target_queue_a;
  std::vector<LocalTarget> target_queue_b;
  int count = -1;
  // Job.loadID, from UniqueIDsManager.GetNextJobID (AiContext::next_job_id).
  int load_id = -1;
  int start_tick = -1;
  int expiry_interval = -1;
  bool check_override_on_expire = false;
  bool player_forced = false;
  bool player_interrupted_forced = false;
  // Job.intervalScalingTarget.
  TargetIndex interval_scaling_target = TargetIndex::None;
  int max_num_melee_attacks = INT_MAX;
  int max_num_static_attacks = INT_MAX;
  LocomotionUrgency locomotion_urgency = LocomotionUrgency::Jog;
  VerbRef verb_to_use;
  // Job.ability: the caster's AbilityState::id (-1 for none).
  int ability = -1;
  bool exit_map_on_arrival = false;
  bool kill_incapped_target = false;
  bool ignore_forbidden = false;
  bool ignore_designations = false;
  bool can_bash_doors = false;
  bool can_bash_fences = false;
  bool can_use_ranged_weapon = true;
  bool attack_door_if_target_lost = false;
  bool expire_requires_enemies_nearby = false;
  bool ensure_reachable = false;
  bool expire_on_enemies_nearby = false;
  LordId lord = kNoLord;
  bool collide_with_pawns = false;
  bool end_if_cant_shoot_target_from_cur_pos = false;
  bool end_if_cant_shoot_in_melee = false;
  bool reacting_to_melee_threat = false;
  bool prevent_friendly_fire = false;
  // Job.endAfterTendedOnce (Toils_Tend.FinalizeTend ends the job after one
  // tend) and Job.draftedTend (the drafted tend order: the patient waits
  // beside its doctor, JobDriver_TendPatient's WaitWith).
  bool end_after_tended_once = false;
  bool drafted_tend = false;
  std::string duty_tag;
  // Job.jobGiverThinkTree and Job.jobGiver: the tree and node that issued the
  // job (null for a job started directly).
  const ThinkTreeDef* job_giver_think_tree = nullptr;
  const ThinkNode* job_giver = nullptr;
  // Job.cachedDriver and Job.lastJobDriverMade as Job.Clear reads them
  // (job_tracker.hpp clear_current_job): whether Job.GetCachedDriver has made
  // the job's cached driver, and whether the driver Job.MakeDriver made last
  // is the one Pawn_JobTracker.StartJob made, the current driver. They change
  // where the game calls Job.GetCachedDriver, reads among them
  // (TraverseParms.For of the pawn, world/pawn.hpp job_get_cached_driver),
  // which change nothing else: mutable.
  mutable bool cached_driver = false;
  mutable bool current_driver_made_last = false;
};

// Verse.AI.QueuedJob. A job without a def stands for a null Job: Combat
// Extended's CompAmmoUser.TryPickupAmmo queues TryMakeReloadJob's null for a
// gun without a magazine (JobQueue.EnqueueFirst(null)); nothing else queues
// one.
struct QueuedJob {
  Job job;
  std::optional<JobTag> tag;

  // Whether the Job is null; a member read of it raises the game's
  // NullReferenceException (world/game_null_reference.hpp).
  bool null_job() const { return job.def == nullptr; }
};



// The fields Verse.AI.JobDriver declares, for the current driver. The driver
// object (an ai class, `AiState::cur_driver`) holds the toils and the fields
// its own class adds; world and combat read these (collideWithPawns, asleep,
// ended).
struct JobDriverState {
  int cur_toil_index = -1;
  int ticks_left_this_toil = 99999;
  bool want_begin_next_toil = false;
  int start_tick = -1;
  bool ended = false;
  int next_toil_index = -1;
  bool collide_with_pawns = false;
  // JobDriver.asleep, which Pawn.Awake uses for auto-target eligibility.
  bool asleep = false;
};

// Verse.AI.PawnDuty: the fields combat duties use.
struct Duty {
  const DutyDef* def = nullptr;
  LocalTarget focus;
  LocalTarget focus_second;
  LocalTarget focus_third;
  float radius = -1.0f;
  LocomotionUrgency locomotion = LocomotionUrgency::None;
  Danger max_danger = Danger::Unspecified;
  bool can_dig = false;
  bool attack_downed_if_starving = false;
  std::optional<float> wander_radius;
  bool pickup_opportunistic_weapon = false;
  std::string tag;
};

// Verse.AI.MentalState as MentalStateHandler.curStateInt holds it. The class
// behaviour (MentalState_PanicFlee, MentalState_Berserk) is the ai area's
// mental state registry, keyed by MentalStateDef::state_class.
struct MentalStateRecord {
  const MentalStateDef* def = nullptr;
  int age = 0;
  bool caused_by_mood = false;
  bool caused_by_damage = false;
  bool caused_by_psycast = false;
  Pawn* caused_by_pawn = nullptr;
  int force_recover_after_ticks = -1;
  FactionId source_faction = kNoFaction;
};

// Verse.AI.Pawn_MindState: the fields combat thinking reads, with the C#
// field initializers (Pawn_MindState.Reset sets several to other values).
struct MindState {
  JobTag last_job_tag = JobTag::Misc;
  bool can_flee_individual = true;
  int exit_map_after_tick = -99999;
  int last_disturbance_tick = -99999;
  Cell forced_goto_position = Cell::invalid();
  Thing* known_exploder = nullptr;
  Pawn* melee_threat = nullptr;
  int last_melee_threat_harm_tick = -99999;
  int last_engage_target_tick = -99999;
  int last_attack_target_tick = -99999;
  // Pawn_MindState.lastCombatantTick: the mind state tick stamps it while the
  // pawn fights or carries a weapon; AttackTargetFinder reads it (sight).
  int last_combatant_tick = -99999;
  LocalTarget last_attacked_target;
  Thing* enemy_target = nullptr;
  std::optional<Duty> duty;
  // Pawn_MindState.thinkData keyed by ThinkNode.UniqueSaveKey, sorted by key.
  std::vector<std::pair<int, int>> think_data;
  int last_harm_tick = -99999;
  // Pawn_MindState.lastRangedHarmTick, declared without an initializer.
  int last_ranged_harm_tick = 0;
  // Pawn_MindState.droppedWeapon: the primary a downing dropped
  // (Pawn.DropAndForbidEverything's rememberPrimary), which
  // JobGiver_PickupDroppedWeapon fetches; cleared when the pawn goes down
  // again, equips a primary (Pawn_EquipmentTracker.AddEquipment) or starts an
  // Equip job.
  Thing* dropped_weapon = nullptr;
  bool any_close_hostiles_recently = false;
  // CompSentryDrone stays in attack mode until 3,600 ticks after its last contact.
  int sentry_last_sensed_tick = -99999;
  int sightstealer_last_detected = -99999;

  enum class RevenantState { Wander, Attack, Escape, Sleep };
  RevenantState revenant_state = RevenantState::Wander;
  int next_hypnosis = -99999;
  int hide_after_tick = -1;
  int escape_started = -1;
  Pawn* hypnotized_by = nullptr;
  // Pawn_MindState.activeInt.
  bool active = true;
  bool next_move_order_is_wait = false;
  bool next_move_order_is_crawl_break = false;
  int last_take_combat_enhancing_drug_tick = -99999;
  // Pawn_MindState.applyBedThoughtsTick: set (with a draw) when the pawn
  // first lies down in a LayDown job; the bed thoughts it times are out of
  // scope.
  int apply_bed_thoughts_tick = 0;
  // Pawn_MindState.maxDistToSquadFlag, set by ThinkNode_ForbidOutsideFlagRadius
  // for the duration of its subtree.
  float max_dist_to_squad_flag = -1.0f;
  // MentalStateHandler.curStateInt and neverFleeIndividual.
  std::optional<MentalStateRecord> mental_state;
  bool never_flee_individual = false;
};

// RimWorld.HostilityResponseMode.
enum class HostilityResponseMode : std::uint8_t { Ignore, Attack, Flee };

// A pawn's combat intent is the action Continue keeps and Idle replaces. The
// active Job remains the executable form; this record preserves the command
// identity needed to prevent a wait job from starting its own attacks.
enum class IntentKind : std::uint8_t { Native, Idle, Move, Attack, ManTurret };

struct PawnIntent {
  IntentKind kind = IntentKind::Native;
  LocalTarget target;
  VerbRef verb;
};

// CombatExtended.CompTacticalManager and the CombatExtended.AI.ICompTactics
// it holds (CE 1.6.7.4.0), on a pawn whose def has
// CompProperties_TacticalManager under the Combat Extended ruleset: world's
// make_thing makes it at the fields' initializers, ai/ce_tactics.hpp owns
// the rules. The comps run in CE's order, by Priority descending:
// CompOpportunisticSwitch 500, CompTend 250, CompReload 200, CompGasMask 50,
// CompUrgentWeaponPickup 20, CompFireSelection 0. The manager's targetedBy
// lists are left out: TargetedBy returns a cache nothing fills, so no rule
// reads what CompTickInterval records. The cooldowns CE reads without a -1
// guard start long ago (kCeLongAgoTick, the fight-start convention); those
// it reads as never while -1 start there.
struct CeTacticsState {
  // CompTacticalManager._counter: CompTickRare runs the comps' TickRarer on
  // every other call.
  int counter = 0;
  // CompOpportunisticSwitch: lastFlared, lastUsedAEOWeapon,
  // lastOptimizedWeapon, lastOpportunisticSwitch and its NightVisionEfficiency
  // cache (_NVEfficiency, _NVEfficiencyAge).
  int last_flared = -1;
  int last_used_aoe_weapon = -1;
  int last_optimized_weapon = -1;
  int last_opportunistic_switch = kCeLongAgoTick;
  float switch_night_vision = -1.0f;
  int switch_night_vision_age = -1;
  // CompTend: lastTendJobAt and lastTendJobCheckedAt.
  int last_tend_job_at = kCeLongAgoTick;
  int last_tend_job_checked_at = kCeLongAgoTick;
  // CompGasMask: lastSmokeTick, maskEquiped and its TickRarer counter.
  int last_smoke_tick = -1;
  bool mask_equiped = false;
  int gas_mask_ticks = 0;
  // CompUrgentWeaponPickup: lastBulletImpact and lastPrimaryOptimization.
  int last_bullet_impact = kCeLongAgoTick;
  int last_primary_optimization = kCeLongAgoTick;
  // CompFireSelection: the targets StartCastChecks keeps for
  // OnStartCastSuccess (_castTarg, _destTarg; null outside a cast check) and
  // its NightVisionEfficiency cache. lastFireMode and lastAimMode are saved
  // but read by nothing.
  std::optional<LocalTarget> cast_targ;
  std::optional<LocalTarget> dest_targ;
  float fire_selection_night_vision = -1.0f;
  int fire_selection_night_vision_age = -1;
};

// A controller's carry of a downed pawn to a cell (ai/carry.hpp
// carry_to_cell): the player's three inputs, the Carry order, the drafted
// move shift-queued behind it, and the Drop command pressed once the pawn
// stands on the move's cell. The game keeps no such record; it holds what
// the third input waits for.
struct CarryOrder {
  // The pawn to carry.
  ThingId takee = kNoThing;
  // Job::load_id of the queued Goto.
  int goto_job = -1;
  // The Goto's cell (RCellFinder.BestOrderedGotoDestNear of the clicked cell).
  Cell destination;
};

struct AiState {
  MindState mind;
  PawnIntent intent;
  // The controller's carry waiting for its Drop (carry_to_cell), present
  // from the order until the drop or until the plan cannot finish.
  std::optional<CarryOrder> carry_order;

  // Pawn_JobTracker.curJob, curDriver (the driver object, made by the ai
  // area's driver registry, and the base fields of the current driver),
  // jobQueue, posture, startingNewJob, determiningNextJob, jobsGivenThisTick,
  // jobsGivenRecentTicks, lastTickFinalized and lastDamageCheckTick.
  std::optional<Job> cur_job;
  std::shared_ptr<JobDriver> cur_driver;
  JobDriverState driver;
  std::vector<QueuedJob> job_queue;
  PawnPosture posture = PawnPosture::Standing;
  bool starting_new_job = false;
  bool determining_next_job = false;
  int jobs_given_this_tick = 0;
  std::vector<int> jobs_given_recent_ticks;
  int last_tick_finalized = -1;
  int last_damage_check_tick = -99999;

  // AutoUndrafter.lastNonWaitingTick.
  int last_non_waiting_tick = 0;
  // Pawn_PlayerSettings.hostilityResponse: what an undrafted colonist does
  // about a threat (JobGiver_ConfigurableHostilityResponse). The scenario sets
  // it; the game's default is Flee.
  HostilityResponseMode hostility_response = HostilityResponseMode::Flee;
  // Pawn_PlayerSettings.selfTend: whether the player lets the pawn tend
  // itself, off by default as in the game. A pawn the policy or a bot
  // controls is a player's pawn with it on (the env sets it with the field
  // tend usable); ai/tend.hpp reads it.
  bool self_tend = false;

  // The pawn's ai random stream for the current tick (rng_purpose::kAiPawn,
  // keyed by the pawn): every pawn-level draw of one tick continues it, in
  // the order Verse.Rand would be called.
  std::optional<Rand> rand;
  int rand_tick = -1;

  // The lord that owns this pawn (LordManager, Lord.ownedPawns).
  LordId lord = kNoLord;

  // CombatExtended.CompTacticalManager's state (CeTacticsState), present
  // for a pawn whose def has the comp under the Combat Extended ruleset.
  std::optional<CeTacticsState> ce_tactics;

  // Pawn_NeedsTracker: the mood need (ai/needs.hpp).
  NeedsState needs;

  // PawnFlyer.jobQueue: the queue Pawn_JobTracker.CaptureAndClearJobQueue
  // took when the pawn took off in a flyer (combat/pawn_flyer.hpp), kept on
  // the pawn until it lands; present only while the pawn flies.
  std::optional<std::vector<QueuedJob>> flight_jobs;
};

}  // namespace rwsim
