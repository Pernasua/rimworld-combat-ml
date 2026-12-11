#pragma once

// Verse.AI.Group: Lord, LordManager, LordMaker, LordJob, LordToil, StateGraph,
// Transition, Trigger, TriggerFilter, TriggerSignal and TransitionAction. A
// lord moves its pawns between lord toils by the triggers of its job's state
// graph; each toil gives the pawns their duties (PawnDuty), which the think
// trees' ThinkNode_Duty run. The lord jobs, toils, triggers and transition
// actions the sim models are in lord_jobs.hpp.
//
// Lords live in AiContext::lords in creation order (LordManager.lords). A lord
// removed from the manager moves to AiContext::removed_lords, so references
// held by code that is still running (a transition action that removes its own
// lord) stay valid, as the C# object outlives its removal.

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct Thing;
struct Building;
struct Faction;
struct ClamorDef;
struct MentalStateDef;
enum class JobCondition : std::uint8_t;

// Verse.AI.Group.PawnLostCondition.
enum class PawnLostCondition : std::uint8_t {
  Undefined,
  Vanished,
  Incapped,
  Killed,
  MadePrisoner,
  ChangedFaction,
  ExitedMap,
  LeftVoluntarily,
  Drafted,
  ForcedToJoinOtherLord,
  ForcedByPlayerAction,
  ForcedByQuest,
  NoLongerEnteringTransportPods,
  MadeSlave,
  InMentalState,
  LordRejected
};

// Verse.AI.Group.TriggerSignalType.
enum class TriggerSignalType : std::uint8_t {
  Undefined,
  Tick,
  Memo,
  PawnDamaged,
  PawnArrestAttempted,
  PawnLost,
  BuildingDamaged,
  BuildingLost,
  FactionRelationsChanged,
  DormancyWakeup,
  Clamor,
  MechClusterDefeated,
  Signal,
  CorpseLost,
  AcquiredTarget
};

// Verse.AI.Group.TriggerSignal (the quest Signal payload is outside a fight).
struct TriggerSignal {
  TriggerSignalType type = TriggerSignalType::Undefined;
  std::string memo;
  Thing* thing = nullptr;
  Thing* other_thing = nullptr;
  // TriggerSignal.dinfo: default(DamageInfo) when the signal carries none.
  DamageInfo dinfo;
  PawnLostCondition condition = PawnLostCondition::Undefined;
  FactionId faction = kNoFaction;
  std::optional<FactionRelationKind> previous_relation_kind;
  const ClamorDef* clamor_type = nullptr;

  // TriggerSignal.Pawn: the thing as a pawn, null otherwise.
  Pawn* pawn() const;
};

class Lord;
class Transition;

// Verse.AI.Group.LordToil. A toil's LordToilData is the subclass's own fields.
class LordToil {
 public:
  LordToil() = default;
  LordToil(const LordToil&) = delete;
  LordToil& operator=(const LordToil&) = delete;
  virtual ~LordToil() = default;

  // The C# class name (LordToil.ToString keeps the part after the last '_').
  virtual std::string_view class_name() const = 0;
  // LordToil.FlagLoc.
  virtual Cell flag_loc() const { return Cell::invalid(); }
  // LordToil.Init, UpdateAllDuties, LordToilTick and Cleanup.
  virtual void init(World& world, AiContext& ctx) {}
  virtual void update_all_duties(World& world, AiContext& ctx) = 0;
  virtual void lord_toil_tick(World& world, AiContext& ctx) {}
  virtual void cleanup(World& world, AiContext& ctx) {}
  // The LordToil Notify_ virtuals that exist. No modelled toil overrides
  // them; they stay so a toil that reacts adds its override here.
  virtual void notify_pawn_lost(World& world, AiContext& ctx, Pawn& victim, PawnLostCondition condition) {}
  virtual void notify_pawn_job_done(World& world, AiContext& ctx, Pawn& pawn, JobCondition condition) {}
  virtual void notify_pawn_acquired_target(World& world, AiContext& ctx, Pawn& detector, Thing& target) {}
  virtual void notify_pawn_damaged(World& world, AiContext& ctx, Pawn& victim, const DamageInfo& dinfo) {}
  virtual void notify_reached_duty_location(World& world, AiContext& ctx, Pawn& pawn) {}
  // LordToil.AssignsDuties: false only for two Anomaly toils.
  virtual bool assigns_duties() const { return true; }
  // LordToil.ShouldFail: none of the modelled toils adds a fail condition.
  virtual bool should_fail() const { return false; }

  // LordToil.lord and useAvoidGrid.
  Lord* lord = nullptr;
  bool use_avoid_grid = false;
};

// Verse.AI.Group.TriggerFilter.
class TriggerFilter {
 public:
  virtual ~TriggerFilter() = default;
  virtual bool allow_activation(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) const = 0;
};

// Verse.AI.Group.Trigger. A trigger's TriggerData is the subclass's own fields.
class Trigger {
 public:
  Trigger() = default;
  Trigger(const Trigger&) = delete;
  Trigger& operator=(const Trigger&) = delete;
  virtual ~Trigger() = default;

  virtual std::string_view class_name() const = 0;
  // Trigger.ActivateOn.
  virtual bool activate_on(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) = 0;
  // Trigger.SourceToilBecameActive.
  virtual void source_toil_became_active(World& world, const Transition& transition, const LordToil* previous) {}

  // TriggerFilterExtension.WithFilter: appends a filter.
  Trigger& with_filter(std::unique_ptr<TriggerFilter> filter);
  std::vector<std::unique_ptr<TriggerFilter>> filters;
};

// Verse.AI.Group.TransitionAction.
class TransitionAction {
 public:
  virtual ~TransitionAction() = default;
  virtual void do_action(World& world, AiContext& ctx, Transition& transition) = 0;
};

// Verse.AI.Group.Transition.
class Transition {
 public:
  Transition(LordToil* first_source, LordToil* target, bool can_move_to_same_state = false,
             bool update_duties_if_moved_to_same_state = true);

  // Transition.AddSource (the game logs an error for a source added twice or
  // a source that is the target without canMoveToSameState; the sim throws).
  void add_source(LordToil* source);
  void add_sources(std::span<LordToil* const> sources);
  Trigger& add_trigger(std::unique_ptr<Trigger> trigger);
  void add_pre_action(std::unique_ptr<TransitionAction> action);
  void add_post_action(std::unique_ptr<TransitionAction> action);
  bool has_source(const LordToil* toil) const;

  // Transition.SourceToilBecameActive, CheckSignal and Execute.
  void source_toil_became_active(World& world, const LordToil* previous);
  bool check_signal(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal);
  void execute(World& world, AiContext& ctx, Lord& lord, const Trigger* fired);

  std::vector<LordToil*> sources;
  LordToil* target = nullptr;
  std::vector<std::unique_ptr<Trigger>> triggers;
  std::vector<std::unique_ptr<TransitionAction>> pre_actions;
  std::vector<std::unique_ptr<TransitionAction>> post_actions;
  bool can_move_to_same_state = false;
  bool update_duties_if_moved_to_same_state = true;
};

// Verse.AI.Group.StateGraph: it owns its toils and transitions.
class StateGraph {
 public:
  // StateGraph.StartingToil: the first toil; setting it moves the toil to the front.
  LordToil* starting_toil() const;
  void set_starting_toil(LordToil* toil);
  // StateGraph.AddToil and AddTransition (a high priority transition goes first).
  LordToil* add_toil(std::unique_ptr<LordToil> toil);
  template <class T, class... Args>
  T* add_toil(Args&&... args) {
    return static_cast<T*>(add_toil(std::make_unique<T>(std::forward<Args>(args)...)));
  }
  Transition& add_transition(std::unique_ptr<Transition> transition, bool high_priority = false);
  // StateGraph.AttachSubgraph: the subgraph's toils and transitions join this
  // one; returns the subgraph's starting toil.
  LordToil* attach_subgraph(StateGraph&& sub);
  // StateGraph.ErrorCheck (the game logs; the sim throws std::logic_error).
  void error_check() const;
  int index_of(const LordToil* toil) const;

  std::vector<std::unique_ptr<LordToil>> lord_toils;
  std::vector<std::unique_ptr<Transition>> transitions;
};

// Verse.AI.Group.LordJob: the base with the members the modelled jobs use.
class LordJob {
 public:
  LordJob() = default;
  LordJob(const LordJob&) = delete;
  LordJob& operator=(const LordJob&) = delete;
  virtual ~LordJob() = default;

  virtual std::string_view class_name() const = 0;
  // Throws std::invalid_argument when the job would build a branch the sim
  // defers; make_lord asks before anything changes.
  virtual void require_supported(const World& world) const {}
  // LordJob.CreateGraph. Lord.SetJob runs it with the game's generator
  // reseeded to the lord's loadID * 193; every Verse.Rand draw it makes comes
  // from `rand` in the game's order.
  virtual StateGraph create_graph(World& world, AiContext& ctx, SeededRand& rand) = 0;
  // LordJob.AddFleeToil.
  virtual bool add_flee_toil() const { return true; }
  // LordJob.LordJobTick.
  virtual void lord_job_tick(World& world, AiContext& ctx) {}
  // LordJob.CanOpenAnyDoor: false but for the slave rebellion, caravan
  // forming, trading and prison break lord jobs, none of them in the sim.
  virtual bool can_open_any_door(const Pawn& pawn) const { return false; }
  // LordJob.ShouldRemovePawn, EndPawnJobOnCleanup, ShouldExistWithoutPawns,
  // KeepExistingWhileHasAnyBuilding and DontInterruptLayingPawnsOnCleanup.
  virtual bool should_remove_pawn(const Pawn& pawn, PawnLostCondition reason) const { return true; }
  virtual bool end_pawn_job_on_cleanup(const Pawn& pawn) const { return true; }
  virtual bool should_exist_without_pawns() const { return false; }
  virtual bool keep_existing_while_has_any_building() const { return false; }
  virtual bool dont_interrupt_laying_pawns_on_cleanup() const { return false; }
  // ILordAvoidTraps.AvoidTrapRatio; 0 for a job that does not implement it.
  virtual float avoid_trap_ratio() const { return 0.0f; }
  // LordJob.Notify_InMentalState: only the ritual and bestowing lord jobs,
  // which the sim does not have, react.
  virtual void notify_in_mental_state(World& world, AiContext& ctx, Pawn& pawn, const MentalStateDef& def) {}

  // LordJob.lord.
  Lord* lord = nullptr;
};

// The latest transition a lord made (the C# keeps no such record; it changes
// no behaviour and serves the env's raid outcome and the replay's lord event).
struct LordTransitionRecord {
  int tick = -1;
  std::string source_toil;
  std::string target_toil;
  std::string trigger;
};

// Verse.AI.Group.Lord.
class Lord {
 public:
  Lord() = default;
  Lord(const Lord&) = delete;
  Lord& operator=(const Lord&) = delete;

  // Lord.loadID, faction, ownedPawns (and ownedBuildings, which no modelled
  // lord job fills), ticksInToil, numPawnsLostViolently, numPawnsEverGained,
  // initialColonyHealthTotal and lastPawnHarmTick.
  LordId load_id = kNoLord;
  FactionId faction = kNoFaction;
  std::vector<Pawn*> owned_pawns;
  std::vector<Building*> owned_buildings;
  int ticks_in_toil = 0;
  int num_pawns_lost_violently = 0;
  int num_pawns_ever_gained = 0;
  int initial_colony_health_total = 0;
  int last_pawn_harm_tick = -99999;
  bool initialized = false;
  LordTransitionRecord last_transition;
  // The lord's random stream for the current tick (lord_rand).
  std::optional<Rand> rand;
  int rand_tick = -1;

  LordJob& job() const { return *job_; }
  const StateGraph& graph() const { return graph_; }
  StateGraph& graph() { return graph_; }
  LordToil* cur_lord_toil() const { return cur_lord_toil_; }

  // Lord.SetJob, GotoToil, LordTick and CheckTransitionOnSignal.
  void set_job(World& world, AiContext& ctx, std::unique_ptr<LordJob> job);
  void goto_toil(World& world, AiContext& ctx, LordToil& toil);
  void lord_tick(World& world, AiContext& ctx);
  bool check_transition_on_signal(World& world, AiContext& ctx, const TriggerSignal& signal);
  // Lord.AddPawn (with its CanAddPawn check) and RemovePawn.
  void add_pawn(World& world, AiContext& ctx, Pawn& pawn);
  void remove_pawn(World& world, Pawn& pawn);
  // Lord.AnyActivePawn.
  bool any_active_pawn() const;

 private:
  friend LordId make_lord(World&, AiContext&, const Faction&, std::unique_ptr<LordJob>, std::span<Pawn* const>);
  void add_pawn_internal(World& world, AiContext& ctx, Pawn& pawn, bool update_duties);

  std::unique_ptr<LordJob> job_;
  StateGraph graph_;
  LordToil* cur_lord_toil_ = nullptr;
};

// LordMaker.MakeNewLord: a new lord of the faction (the next loadID) joins
// the manager, takes the starting pawns without duties, sets its job (the
// graph, the panic flight transitions when the faction flees) and goes to the
// graph's starting toil, which gives the duties. Throws std::invalid_argument
// for a pawn already in a lord, a dead or unspawned pawn, a pawn listed twice,
// or a lord job branch the sim defers.
LordId make_lord(World& world, AiContext& ctx, const Faction& faction, std::unique_ptr<LordJob> job,
                 std::span<Pawn* const> pawns = {});
// LordManager.LordManagerTick: each lord's LordTick in order, then the lords
// whose toil is null or should fail are removed, from the end. The game runs it
// in Map.MapPostTick, after every thing of the tick has ticked.
void lord_tick(World& world, AiContext& ctx);
// LordManager.RemoveLord: the lord leaves the manager and cleans up
// (Lord.Cleanup: duties cleared, pawns released, their jobs ended).
void remove_lord(World& world, AiContext& ctx, Lord& lord);

// Pawn.GetLord: the lord that owns the pawn, null without one.
Lord* lord_of(AiContext& ctx, const Pawn& pawn);
const Lord* lord_of(const AiContext& ctx, const Pawn& pawn);
// The manager's lord with the id, null when none is active.
Lord* find_lord(AiContext& ctx, LordId id);
// `lord.LordJob is LordJob_VoluntarilyJoinable`: the gatherings, rituals and
// caravans are; the modelled lord jobs are not.
bool lord_job_voluntarily_joinable(const Lord& lord);

// The lord's random stream for the current tick (rng_purpose::kAiLord, keyed
// by the lord's loadID): the Verse.Rand draws a lord makes while the game runs
// (Trigger_PawnHarmed.chance), in the game's order within the tick.
Rand& lord_rand(World& world, AiContext& ctx, Lord& lord);

// ---- Notifications to the pawn's lord (pawn.GetLord()?.Notify_...) --------
// Each does nothing for a pawn without a lord.

// Lord.Notify_PawnLost: the pawn leaves the lord (Incapped, Killed and
// MadePrisoner count as violent), the lord is destroyed when it should no
// longer exist, else its toil hears of it and the PawnLost signal goes to the
// transitions. The pawn's lord field is cleared either way.
void lord_notify_pawn_lost(World& world, AiContext& ctx, Pawn& pawn, PawnLostCondition condition,
                           const DamageInfo* dinfo = nullptr);
// Lord.Notify_PawnJobDone, from Pawn_JobTracker.CleanupCurrentJob.
void lord_notify_pawn_job_done(World& world, AiContext& ctx, Pawn& pawn, JobCondition condition);
// Lord.Notify_PawnDamaged, from Pawn_HealthTracker.PreApplyDamage.
void lord_notify_pawn_damaged(World& world, AiContext& ctx, Pawn& victim, const DamageInfo& dinfo);
// Lord.Notify_PawnAcquiredTarget, from JobGiver_AIFightEnemy.UpdateEnemyTarget.
void lord_notify_pawn_acquired_target(World& world, AiContext& ctx, Pawn& detector, Thing& target);
// Lord.Notify_Clamor, from Pawn.NotifyLordOfClamor.
void lord_notify_clamor(World& world, AiContext& ctx, Pawn& hearer, Thing& source, const ClamorDef& type);
// Lord.Notify_InMentalState, from MentalStateHandler.TryStartMentalState.
void lord_notify_in_mental_state(World& world, AiContext& ctx, Pawn& pawn, const MentalStateDef& def);
// Lord.Notify_DormancyWakeup, from MentalStateHandler.TryStartMentalState with forceWake.
void lord_notify_dormancy_wakeup(World& world, AiContext& ctx, Pawn& pawn);
// Lord.Notify_PawnDowned and Notify_PawnUndowned: LordJob's default updates
// the current toil's duties.
void lord_notify_pawn_downed(World& world, AiContext& ctx, Pawn& pawn);
void lord_notify_pawn_undowned(World& world, AiContext& ctx, Pawn& pawn);
// Lord.Notify_BuildingDamaged for every lord of the building's faction (the
// lord_building_damaged hook).
void lords_notify_building_damaged(World& world, AiContext& ctx, Building& building, const DamageInfo& dinfo);

// WealthWatcher.HealthTotal for the fight's map: the hit points of the player
// faction's artificial buildings plus, per free colonist,
// RoundToInt(SummaryHealthPercent * 100), recounted when more than 5000
// ticks old (pocket maps are outside a fight).
int colony_health_total(World& world, AiContext& ctx);

}  // namespace rwsim
