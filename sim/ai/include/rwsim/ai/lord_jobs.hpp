#pragma once

// The lord jobs the sim models, with their lord toils, triggers, trigger
// filters and transition actions: LordJob_AssaultColony (LordToil_AssaultColony,
// LordToil_ExitMap), LordJob_StageThenAttack (LordToil_Stage, the assault graph
// attached), LordJob_DefendPoint (LordToil_DefendPoint) and LordJob_ExitMapBest
// (LordToil_ExitMap, LordToil_ExitMapFighting), plus LordToil_PanicFlee, which
// Lord.SetJob adds for a faction that flees. The scenario builds a lord with
// make_lord (lord.hpp) and one of these jobs.

#include <optional>
#include <string>

#include "rwsim/ai/ai_state.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/core/ranges.hpp"

namespace rwsim {

// ---- Lord jobs ----------------------------------------------------------------

// RimWorld.LordJob_AssaultColony. The constructor keeps the game's arguments
// and defaults; canPickUpOpportunisticWeapons sets the assault duty's
// pickupOpportunisticWeapon (JobGiver_PickUpOpportunisticWeapon, ai's gear
// givers). The sapper, breacher, kidnap and steal branches are deferred:
// require_supported throws std::invalid_argument
// naming the rule when a flag would build one (canKidnap and canSteal only for
// a humanlike assaulter, as in the game), so a partial graph is never built.
class LordJob_AssaultColony final : public LordJob {
 public:
  explicit LordJob_AssaultColony(const Faction* assaulter_faction, bool can_kidnap = true,
                                 bool can_timeout_or_flee = true, bool sappers = false,
                                 bool use_avoid_grid_smart = false, bool can_steal = true, bool breachers = false,
                                 bool can_pick_up_opportunistic_weapons = false);

  std::string_view class_name() const override { return "LordJob_AssaultColony"; }
  void require_supported(const World& world) const override;
  StateGraph create_graph(World& world, AiContext& ctx, SeededRand& rand) override;
  // ILordAvoidTraps.AvoidTrapRatio: 0.3 with useAvoidGridSmart.
  float avoid_trap_ratio() const override { return use_avoid_grid_smart_ ? 0.3f : 0.0f; }

  // LordJob_AssaultColony.AssaultTimeBeforeGiveUp.
  static constexpr IntRange kAssaultTimeBeforeGiveUp{26000, 38000};

 private:
  FactionId assaulter_faction_;
  bool can_kidnap_;
  bool can_timeout_or_flee_;
  bool sappers_;
  bool use_avoid_grid_smart_;
  bool can_steal_;
  bool breachers_;
  bool can_pick_up_opportunistic_weapons_;
};

// RimWorld.LordJob_StageThenAttack: stage at the cell (Defend, radius 28) until
// the tick limit drawn from the raid seed has passed or 30% of the pawns were
// lost violently, then the assault graph (canKidnap and canSteal default true,
// so a humanlike raid passes false while those branches are deferred).
class LordJob_StageThenAttack final : public LordJob {
 public:
  LordJob_StageThenAttack(const Faction& faction, Cell stage_loc, int raid_seed, bool can_timeout_flee = true,
                          bool can_kidnap = true, bool can_steal = true,
                          std::optional<IntRange> delay = std::nullopt);

  std::string_view class_name() const override { return "LordJob_StageThenAttack"; }
  void require_supported(const World& world) const override;
  StateGraph create_graph(World& world, AiContext& ctx, SeededRand& rand) override;

  // The staging time: Rand.RangeSeeded(delay.min, delay.max, raidSeed), the
  // maximum exclusive. Every lord of one raid shares the raid seed, so the
  // groups attack together.
  int tick_limit() const;

 private:
  FactionId faction_;
  Cell stage_loc_;
  int raid_seed_;
  bool can_timeout_flee_;
  bool can_kidnap_;
  bool can_steal_;
  IntRange delay_;
};

// Verse.AI.Group.LordJob_DefendPoint.
class LordJob_DefendPoint final : public LordJob {
 public:
  explicit LordJob_DefendPoint(Cell point, std::optional<float> wander_radius = std::nullopt,
                               std::optional<float> defend_radius = std::nullopt, bool is_caravan_sendable = false,
                               bool add_flee_toil = true);

  std::string_view class_name() const override { return "LordJob_DefendPoint"; }
  StateGraph create_graph(World& world, AiContext& ctx, SeededRand& rand) override;
  bool add_flee_toil() const override { return add_flee_toil_; }

 private:
  Cell point_;
  std::optional<float> wander_radius_;
  std::optional<float> defend_radius_;
  bool add_flee_toil_;
};

// Verse.AI.Group.LordJob_ExitMapBest: leave the map; with canDefendSelf the
// lord turns to LordToil_ExitMapFighting when one of its pawns is harmed.
class LordJob_ExitMapBest final : public LordJob {
 public:
  explicit LordJob_ExitMapBest(LocomotionUrgency locomotion = LocomotionUrgency::Jog, bool can_dig = false,
                               bool can_defend_self = false);

  std::string_view class_name() const override { return "LordJob_ExitMapBest"; }
  // canDig makes the exit duty dig out (DigUtility), which is deferred.
  void require_supported(const World& world) const override;
  StateGraph create_graph(World& world, AiContext& ctx, SeededRand& rand) override;

 private:
  LocomotionUrgency locomotion_;
  bool can_dig_;
  bool can_defend_self_;
};

// RimWorld.LordJob_ManTurrets assigns the ManClosestTurret duty.
class LordJob_ManTurrets final : public LordJob {
 public:
  std::string_view class_name() const override { return "LordJob_ManTurrets"; }
  StateGraph create_graph(World& world, AiContext& ctx, SeededRand& rand) override;
};

// ---- Lord toils -------------------------------------------------------------

// RimWorld.LordToil_AssaultColony: the AssaultColony duty for every pawn not
// already holding it, whose job ends (InterruptForced).
class LordToil_AssaultColony final : public LordToil {
 public:
  explicit LordToil_AssaultColony(bool attack_downed_if_starving = false, bool can_pick_up_opportunistic_weapons = false)
      : attack_downed_if_starving_(attack_downed_if_starving),
        can_pick_up_opportunistic_weapons_(can_pick_up_opportunistic_weapons) {}
  std::string_view class_name() const override { return "LordToil_AssaultColony"; }
  void update_all_duties(World& world, AiContext& ctx) override;

 private:
  bool attack_downed_if_starving_;
  bool can_pick_up_opportunistic_weapons_;
};

// Verse.AI.Group.LordToil_ExitMap (with LordToilData_ExitMap): the exit duty
// with the locomotion and dig flag, ending the current job when asked.
class LordToil_ExitMap : public LordToil {
 public:
  explicit LordToil_ExitMap(LocomotionUrgency locomotion = LocomotionUrgency::None, bool can_dig = false,
                            bool interrupt_current_job = false)
      : locomotion_(locomotion), can_dig_(can_dig), interrupt_current_job_(interrupt_current_job) {}
  std::string_view class_name() const override { return "LordToil_ExitMap"; }
  void update_all_duties(World& world, AiContext& ctx) override;
  // LordToil_ExitMap.ExitDuty.
  virtual const char* exit_duty() const { return "ExitMapBest"; }

 private:
  LocomotionUrgency locomotion_;
  bool can_dig_;
  bool interrupt_current_job_;
};

// Verse.AI.Group.LordToil_ExitMapFighting: the exit toil with the
// ExitMapBestAndDefendSelf duty.
class LordToil_ExitMapFighting final : public LordToil_ExitMap {
 public:
  using LordToil_ExitMap::LordToil_ExitMap;
  std::string_view class_name() const override { return "LordToil_ExitMapFighting"; }
  const char* exit_duty() const override { return "ExitMapBestAndDefendSelf"; }
};

// RimWorld.LordToil_Stage (with LordToilData_Stage): Defend at the staging
// point with radius 28.
class LordToil_Stage final : public LordToil {
 public:
  explicit LordToil_Stage(Cell staging_point) : staging_point_(staging_point) {}
  std::string_view class_name() const override { return "LordToil_Stage"; }
  Cell flag_loc() const override { return staging_point_; }
  void update_all_duties(World& world, AiContext& ctx) override;

 private:
  Cell staging_point_;
};

// Verse.AI.Group.LordToil_DefendPoint (with LordToilData_DefendPoint): Defend
// at the point, the second focus the point too, the radius the kind's
// defendPointRadius when not negative, else the toil's (28 by default), and
// the toil's wander radius.
class LordToil_DefendPoint final : public LordToil {
 public:
  LordToil_DefendPoint(Cell defend_point, std::optional<float> defend_radius = std::nullopt,
                       std::optional<float> wander_radius = std::nullopt)
      : defend_point_(defend_point), defend_radius_(defend_radius.value_or(28.0f)), wander_radius_(wander_radius) {}
  std::string_view class_name() const override { return "LordToil_DefendPoint"; }
  Cell flag_loc() const override { return defend_point_; }
  void update_all_duties(World& world, AiContext& ctx) override;
 private:
  Cell defend_point_;
  float defend_radius_;
  std::optional<float> wander_radius_;
};

// RimWorld.LordToil_PanicFlee: on Init every pawn not in an aggro mental state
// and without a fleeing duty (or with ExitMapRandom) starts PanicFlee; the
// duties become ExitMapRandom.
class LordToil_PanicFlee final : public LordToil {
 public:
  std::string_view class_name() const override { return "LordToil_PanicFlee"; }
  void init(World& world, AiContext& ctx) override;
  void update_all_duties(World& world, AiContext& ctx) override;
};

// ---- Triggers -----------------------------------------------------------------

// Verse.AI.Group.Trigger_TicksPassed (with TriggerData_TicksPassed): fires on
// the tick signal once more than the duration has passed since its source
// toil became active from outside the transition's sources.
class Trigger_TicksPassed final : public Trigger {
 public:
  explicit Trigger_TicksPassed(int tick_limit) : duration_(tick_limit) {}
  std::string_view class_name() const override { return "Trigger_TicksPassed"; }
  bool activate_on(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) override;
  void source_toil_became_active(World& world, const Transition& transition, const LordToil* previous) override;
  int duration() const { return duration_; }
  int ticks_passed() const { return ticks_passed_; }

 private:
  int duration_ = 100;
  int ticks_passed_ = 0;
};

// Verse.AI.Group.Trigger_FractionPawnsLost: on a PawnLost signal, when the
// violent losses reach the fraction of every pawn the lord ever gained.
class Trigger_FractionPawnsLost final : public Trigger {
 public:
  explicit Trigger_FractionPawnsLost(float fraction) : fraction_(fraction) {}
  std::string_view class_name() const override { return "Trigger_FractionPawnsLost"; }
  bool activate_on(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) override;
  float fraction() const { return fraction_; }

 private:
  float fraction_ = 0.5f;
};

// RimWorld.Trigger_FractionColonyDamageTaken (with its data): on the tick
// signal, when the colony damage since the source toil became active exceeds
// max(initialColonyHealthTotal * fraction, minDamage).
class Trigger_FractionColonyDamageTaken final : public Trigger {
 public:
  Trigger_FractionColonyDamageTaken(float desired_colony_damage_fraction, float min_damage = 3.4028235e38f)
      : desired_colony_damage_fraction_(desired_colony_damage_fraction), min_damage_(min_damage) {}
  std::string_view class_name() const override { return "Trigger_FractionColonyDamageTaken"; }
  bool activate_on(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) override;
  void source_toil_became_active(World& world, const Transition& transition, const LordToil* previous) override;
  float desired_colony_damage_fraction() const { return desired_colony_damage_fraction_; }
  float start_colony_damage() const { return start_colony_damage_; }
  // The colony damage beyond start_colony_damage that fires the trigger:
  // max(initialColonyHealthTotal * fraction, minDamage).
  float damage_needed(const Lord& lord) const;

 private:
  float desired_colony_damage_fraction_;
  float min_damage_;
  float start_colony_damage_ = 0.0f;
};

// Verse.AI.Group.Trigger_BecameNonHostileToPlayer: on a FactionRelationsChanged
// signal from Hostile, when the lord's faction is no longer hostile to the
// player. The sim's faction relations do not change during a fight, so the
// signal never comes.
class Trigger_BecameNonHostileToPlayer final : public Trigger {
 public:
  std::string_view class_name() const override { return "Trigger_BecameNonHostileToPlayer"; }
  bool activate_on(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) override;
};

// RimWorld.Trigger_GameEnding: on the tick signal, once Find.GameEnder.gameEnding
// has held for triggerAfterTicks with an active pawn. The sim has no game
// ender, so gameEnding is never set and the trigger never fires.
class Trigger_GameEnding final : public Trigger {
 public:
  explicit Trigger_GameEnding(int trigger_after_ticks = 2500) : trigger_after_ticks_(trigger_after_ticks) {}
  std::string_view class_name() const override { return "Trigger_GameEnding"; }
  bool activate_on(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) override;

 private:
  int trigger_after_ticks_;
  bool require_active_pawns_ = true;
  int game_ending_since_tick_ = -1;
};

// Verse.AI.Group.Trigger_PawnHarmed: a harm signal (external violence to a
// member, or a member lost Incapped, Killed or MadePrisoner, or an arrest
// attempt) passing the instigator, duty and minimum tick tests, then
// Rand.Value < chance from the lord's stream.
class Trigger_PawnHarmed final : public Trigger {
 public:
  explicit Trigger_PawnHarmed(float chance = 1.0f, bool require_instigator_with_faction = false,
                              const Faction* require_instigator_with_specific_faction = nullptr,
                              const DutyDef* skip_duty = nullptr, std::optional<int> min_ticks = std::nullopt);
  std::string_view class_name() const override { return "Trigger_PawnHarmed"; }
  bool activate_on(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) override;
  void source_toil_became_active(World& world, const Transition& transition, const LordToil* previous) override;
  // Trigger_PawnHarmed.SignalIsHarm.
  static bool signal_is_harm(const TriggerSignal& signal);

 private:
  float chance_;
  bool require_instigator_with_faction_;
  FactionId require_instigator_with_specific_faction_;
  const DutyDef* skip_duty_;
  std::optional<int> min_ticks_;
  std::optional<int> min_tick_;
};

// Verse.AI.Group.TriggerFilter_MapExitable: Map.CanEverExit, true for the
// fight's map (it is not a pocket map).
class TriggerFilter_MapExitable final : public TriggerFilter {
 public:
  bool allow_activation(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) const override;
};

// ---- Transition actions -----------------------------------------------------

// Verse.AI.Group.TransitionAction_Message and TransitionAction_Letter show
// text to the player: they change nothing in the sim and carry no text.
class TransitionAction_Message final : public TransitionAction {
 public:
  void do_action(World& world, AiContext& ctx, Transition& transition) override {}
};

// Verse.AI.Group.TransitionAction_WakeAll: RestUtility.WakeUp for each pawn
// (its job ends when it lies down and is not downed). No modelled lord owns
// buildings, so no CompCanBeDormant wakes.
class TransitionAction_WakeAll final : public TransitionAction {
 public:
  void do_action(World& world, AiContext& ctx, Transition& transition) override;
};

// Verse.AI.Group.TransitionAction_EndAllJobs: each pawn with a job ends it
// (InterruptForced).
class TransitionAction_EndAllJobs final : public TransitionAction {
 public:
  void do_action(World& world, AiContext& ctx, Transition& transition) override;
};

}  // namespace rwsim
