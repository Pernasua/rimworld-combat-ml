#pragma once

// Verse.AI.JobDriver, Verse.AI.Toil, ToilCompleteMode, JobCondition, the fail
// and end conditions of Verse.AI.ToilFailConditions the ported drivers use,
// and the driver registry keyed by JobDef::driver_class.
//
// A driver object belongs to one job of one pawn. The current driver is
// AiState::cur_driver and its base fields are AiState::driver (world and
// combat read them). Toil code can end the job it runs in (a pather callback,
// a lord transition after a kill); the tracker keeps the ended driver alive
// through the shared pointer until the call returns, and a driver that is no
// longer current changes nothing, as a C# driver object left behind writes
// only to itself.

#include <climits>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/ai/ai_state.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;

// Verse.AI.JobCondition, a flags enum.
enum class JobCondition : std::uint8_t {
  None = 0,
  Ongoing = 1,
  Succeeded = 2,
  Incompletable = 4,
  InterruptOptional = 8,
  InterruptForced = 0x10,
  QueuedNoLongerValid = 0x20,
  Errored = 0x40,
  ErroredPather = 0x80
};

// Verse.AI.ToilCompleteMode.
enum class ToilCompleteMode : std::uint8_t { Undefined, Instant, PatherArrival, Delay, FinishedBusy, Never };

// Verse.AI.Toil. Actions capture the driver that made the toil.
struct Toil {
  std::string debug_name;
  std::function<void()> init_action;
  std::function<void()> tick_action;
  std::function<void(int)> tick_interval_action;
  std::vector<std::function<JobCondition()>> end_conditions;
  std::vector<std::function<void()>> pre_init_actions;
  std::vector<std::function<void()>> pre_tick_actions;
  std::vector<std::function<void(int)>> pre_tick_interval_actions;
  std::vector<std::function<void()>> finish_actions;
  bool atomic_with_previous = false;
  ToilCompleteMode default_complete_mode = ToilCompleteMode::Instant;
  int default_duration = 0;
  // Toil.activeSkill: the skill the toil exercises (the attack toils'
  // weapon skill, a tend's Medicine), which ThoughtWorker_PassionateWork reads.
  std::function<const SkillDef*()> active_skill;

  explicit Toil(std::string name) : debug_name(std::move(name)) {}

  // Toil.AddFailCondition, AddEndCondition and AddFinishAction.
  void add_fail_condition(std::function<bool()> condition);
  void add_end_condition(std::function<JobCondition()> condition) { end_conditions.push_back(std::move(condition)); }
  void add_finish_action(std::function<void()> action) { finish_actions.push_back(std::move(action)); }
};

class JobDriver {
 public:
  JobDriver(World& world, AiContext& ctx, Pawn& pawn, const Job& job);
  JobDriver(const JobDriver&) = delete;
  JobDriver& operator=(const JobDriver&) = delete;
  virtual ~JobDriver() = default;

  Pawn& pawn() const { return pawn_; }
  World& world() const { return world_; }
  AiContext& context() const { return ctx_; }
  int job_load_id() const { return job_load_id_; }

  // The driver is the pawn's current one: its job is the current job
  // (JobDriver.CurToil's `pawn.CurJob == job`) and the tracker holds it.
  bool current() const;
  // The tracker holds the driver (Pawn_JobTracker.curDriver), whether or not
  // its job is still the current job: a driver whose job Job.Clear nulled
  // (job_cleared) is held without being current.
  bool held() const;
  // The driver's job while it is current (or, for a driver made only to ask
  // about a queued job, that job), and its base fields while the tracker
  // holds it; each throws std::logic_error otherwise.
  Job& job() const;
  JobDriverState& state() const;
  // Job.Clear of the current job, this driver's (clear_current_job): the
  // driver keeps the cleared job, whose load id is now -1, or, as the driver
  // Job.MakeDriver made last, loses it (JobDriver.job is null): then the
  // tracker still holds it but it has no current toil and cannot end the job.
  void job_cleared(bool loses_job);

  // JobDriver.TryMakePreToilReservations.
  virtual bool try_make_pre_toil_reservations(bool error_on_failed) = 0;
  // Throws std::logic_error when the job takes a branch of the driver the sim
  // does not model; start_job asks before the current job ends.
  virtual void require_supported() const {}
  // JobDriver.SetInitialPosture.
  virtual void set_initial_posture();
  // JobDriver.Notify_Starting.
  virtual void notify_starting();
  // JobDriver.Notify_PatherArrived, Notify_PatherFailed, Notify_StanceChanged
  // and Notify_DamageTaken.
  virtual void notify_pather_arrived();
  virtual void notify_pather_failed();
  virtual void notify_stance_changed() {}
  virtual void notify_damage_taken(const DamageInfo& dinfo) {}
  // JobDriver.IsContinuation, IsSameJobAs, PlayerInterruptable and
  // CanBeginNowWhileLyingDown.
  virtual bool is_continuation(const Job& other) const { return true; }
  virtual std::optional<bool> is_same_job_as(const Job& other) const { return std::nullopt; }
  virtual bool player_interruptable() const { return true; }
  virtual bool can_begin_now_while_lying_down() const { return false; }

  // JobDriver.SetupToils: MakeNewToils, each toil's actor set; the game's
  // NullReferenceException (GameNullReference) out of MakeNewToils goes to its
  // catch, JobUtility.TryStartErrorRecoverJob.
  void setup_toils();
  // JobDriver.DriverTick and DriverTickInterval. The game's NullReferenceException
  // (GameNullReference) out of either, of CheckCurrentToilEndOrFail or of a
  // toil's init actions goes to their catches, JobUtility.TryStartErrorRecoverJob
  // (job_tracker.hpp try_start_error_recover_job), and a toil's or a global
  // finish action's is passed over, as the game logs it; the sim's other
  // exceptions propagate.
  void driver_tick();
  void driver_tick_interval(int delta);
  // JobDriver.ReadyForNextToil and JumpToToil.
  void ready_for_next_toil();
  void jump_to_toil(const Toil* to);
  // JobDriver.EndJobWith.
  void end_job_with(JobCondition condition);
  // JobDriver.Cleanup: the global finish actions, then the finish actions of
  // the toil at the current toil index (a driver that lost its job included).
  void cleanup(JobCondition condition);

  // JobDriver.AddEndCondition, AddFailCondition and AddFinishAction.
  void add_end_condition(std::function<JobCondition()> condition);
  void add_fail_condition(std::function<bool()> condition);
  void add_finish_action(std::function<void(JobCondition)> action);

  // JobDriver.CurToil, null when the driver is not current or has no toil.
  Toil* cur_toil() const;
  // JobDriver.ActiveSkill: the current toil's activeSkill, null without a
  // current toil or one that exercises a skill.
  const SkillDef* active_skill() const;
  int toil_count() const { return static_cast<int>(toils_.size()); }

  // A driver made through Job.GetCachedDriver to ask about a job that is not
  // the current one (TryMakePreToilReservations of a queued order,
  // Job.CanBeginNow, Job.JobIsSameAs): job() returns that job.
  void attach_detached_job(Job* job) { detached_job_ = job; }

 protected:
  // JobDriver.MakeNewToils: the toils in order. Called once, from setup_toils.
  virtual std::vector<std::unique_ptr<Toil>> make_new_toils() = 0;

  World& world_;
  AiContext& ctx_;
  Pawn& pawn_;

 private:
  bool have_cur_toil() const;
  bool can_start_next_toil_in_busy_stance() const;
  void driver_tick_body();
  void driver_tick_interval_body(int delta);
  void try_actually_start_next_toil();
  bool check_current_toil_end_or_fail();
  bool check_current_toil_end_or_fail_body();
  void run_toil_finish_actions(Toil& toil);

  // The load id of the driver's job: -1 once Job.Clear cleared it, kLostJob
  // once it lost the job.
  static constexpr int kLostJob = INT_MIN;
  int job_load_id_;
  Job* detached_job_ = nullptr;
  std::vector<std::unique_ptr<Toil>> toils_;
  std::vector<std::function<JobCondition()>> global_fail_conditions_;
  std::vector<std::function<void(JobCondition)>> global_finish_actions_;
};

// ---- Fail and end conditions (Verse.AI.ToilFailConditions) ---------------

// ToilFailConditions.DespawnedOrNull: a thing target that is gone or on
// another map; a cell target never is.
bool despawned_or_null(LocalTarget target, const Pawn& actor);
// FailOnDespawnedOrNull, FailOnDestroyedOrNull, FailOnCannotTouch and
// EndOnDespawnedOrNull as end conditions over the driver's job.
std::function<JobCondition()> fail_on_despawned_or_null(const JobDriver& driver, TargetIndex index);
std::function<JobCondition()> fail_on_destroyed_or_null(const JobDriver& driver, TargetIndex index);
std::function<JobCondition()> fail_on_cannot_touch(const JobDriver& driver, TargetIndex index, PathEndMode mode);
// FailOnForbidden: for a pawn of the player's faction on a job that does not
// ignore forbidding, a target cell forbidden to it (unless a pawn carries or
// holds the target in its inventory) or a target thing forbidden to it
// (thing_is_forbidden) fails the job.
std::function<JobCondition()> fail_on_forbidden(const JobDriver& driver, TargetIndex index);

// ---- Driver registry ------------------------------------------------------

// Job.MakeDriver: the driver of the job's JobDef::driver_class. Throws
// std::invalid_argument for a class with no registered driver.
std::shared_ptr<JobDriver> make_driver(World& world, AiContext& ctx, Pawn& pawn, const Job& job);
// Whether make_driver knows the class.
bool driver_class_registered(std::string_view driver_class);

}  // namespace rwsim
