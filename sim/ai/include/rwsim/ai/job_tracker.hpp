#pragma once

// Verse.AI.Pawn_JobTracker (whole, except work prioritization, the master
// field work notification and the debug drawing), Verse.AI.JobQueue and
// Verse.JobMaker. Jobs are values: a queued job is copied into the queue and
// the tracker compares jobs by Job::load_id where the game compares
// references.

#include <optional>
#include <vector>

#include "rwsim/ai/ai_state.hpp"
#include "rwsim/ai/job_driver.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
class ThinkNode;

// JobMaker.MakeJob: a job of the def with the next load id.
Job make_job(AiContext& ctx, const JobDef& def, LocalTarget target_a = {}, LocalTarget target_b = {},
             LocalTarget target_c = {});
// JobMaker.MakeJob(def, expiryInterval, checkOverrideOnExpiry) and the
// overload with a target.
Job make_job(AiContext& ctx, const JobDef& def, LocalTarget target_a, int expiry_interval,
             bool check_override_on_expire = false);
Job make_job(AiContext& ctx, const JobDef& def, int expiry_interval, bool check_override_on_expire = false);

// Job.GetTarget, Job.SetTarget and Job.AnyTargetIs.
LocalTarget job_target(const Job& job, TargetIndex index);
void set_job_target(Job& job, TargetIndex index, LocalTarget target);
bool job_any_target_is(const Job& job, LocalTarget target);

// The arguments of Pawn_JobTracker.StartJob after the job, with the C#
// defaults. tag is the JobTag? argument.
struct StartJobParams {
  JobCondition last_job_end_condition = JobCondition::None;
  const ThinkNode* job_giver = nullptr;
  bool resume_cur_job_afterwards = false;
  bool cancel_busy_stances = true;
  const ThinkTreeDef* think_tree = nullptr;
  std::optional<JobTag> tag;
  bool from_queue = false;
  bool can_return_cur_job_to_pool = false;
  std::optional<bool> keep_carrying_thing_override;
  bool continue_sleeping = false;
  bool add_to_jobs_this_tick = true;
  bool pre_toil_reservations_can_fail = false;
};

// Pawn_JobTracker.StartJob. Throws std::invalid_argument for a job whose
// driver class has no registered driver.
void start_job(World& world, AiContext& ctx, Pawn& pawn, Job job, const StartJobParams& params = {});
// Pawn_JobTracker.EndCurrentJob (Pawn_JobTracker.cs 419): cleans the job up
// (soft stance cancel, reservations, the lord's Notify_PawnJobDone) and, with
// start_new_job, starts the next one in the same tick.
void end_current_job(World& world, AiContext& ctx, Pawn& pawn, JobCondition condition, bool start_new_job = true,
                     bool can_return_to_pool = true);
// Pawn_JobTracker.EndCurrentOrQueuedJob, the job named by its load id.
void end_current_or_queued_job(World& world, AiContext& ctx, Pawn& pawn, int job_load_id, JobCondition condition,
                               bool start_new_job = true, bool can_return_to_pool = true);
// Pawn_JobTracker.SuspendCurrentJob.
void suspend_current_job(World& world, AiContext& ctx, Pawn& pawn, JobCondition reason,
                         bool cancel_busy_stances = true, std::optional<bool> carry_thing_after_job_override = {});
// Pawn_JobTracker.CheckForJobOverride.
void check_for_job_override(World& world, AiContext& ctx, Pawn& pawn, float min_priority = 0.0f,
                            bool ignore_queue = true);
// RestUtility.IsLayingForJobCleanup: in a bed (none in a fight), or laying in
// a LayDown job.
bool is_laying_for_job_cleanup(const Pawn& pawn);
// Pawn_JobTracker.StopAll.
void stop_all(World& world, AiContext& ctx, Pawn& pawn, bool if_laying_keep_laying = false,
              bool can_return_to_pool = true);
// Pawn_JobTracker.ClearQueuedJobs, CaptureAndClearJobQueue and RestoreCapturedJobs.
void clear_queued_jobs(World& world, AiContext& ctx, Pawn& pawn, bool can_return_to_pool = true);
std::vector<QueuedJob> capture_and_clear_job_queue(World& world, AiContext& ctx, Pawn& pawn);
void restore_captured_jobs(World& world, AiContext& ctx, Pawn& pawn, std::vector<QueuedJob> captured);
// Pawn_JobTracker.IsCurrentJobPlayerInterruptible.
bool is_current_job_player_interruptible(const World& world, const Pawn& pawn);
// Pawn_JobTracker.TryTakeOrderedJob: the job becomes playerForced; true when
// it was started, queued, or is the current job already.
bool try_take_ordered_job(World& world, AiContext& ctx, Pawn& pawn, Job job,
                          std::optional<JobTag> tag = JobTag::Misc, bool request_queueing = false);
// Pawn_JobTracker.Notify_DamageTaken (the WorldListener's jobs_damage_taken).
void jobs_notify_damage_taken(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo);
// Pawn_JobTracker.ClearDriver.
void clear_driver(Pawn& pawn);
// Job.TryMakePreToilReservations through a driver made for the job.
bool try_make_pre_toil_reservations(World& world, AiContext& ctx, Pawn& pawn, Job& job, bool error_on_failed);

// Pawn_JobTracker.JobTrackerTick (Pawn.Tick): the driver's tick, then the
// count of jobs given this tick goes back to 0.
void jobs_tick(World& world, AiContext& ctx, Pawn& pawn);
// Pawn_JobTracker.JobTrackerTickInterval (Pawn.TickInterval): the constant
// tree every 30 hash ticks, job expiry, the driver's interval tick, a new job
// when the pawn has none, then FinalizeTick's ten-in-ten-ticks check.
void jobs_tick_interval(World& world, AiContext& ctx, Pawn& pawn, int delta);

// JobUtility.TryStartErrorRecoverJob, for a pawn that started too many jobs
// (Pawn_JobTracker.cs 252 and 291) and from the catches of the job driver and
// of DetermineNextJob: the current job ends Errored without a new one, then
// the pawn waits 150 ticks. The game logs the error; the sim recovers the
// same way. For a cleared job EndCurrentJob raises the game's
// NullReferenceException again, which leaves the catch.
void try_start_error_recover_job(World& world, AiContext& ctx, Pawn& pawn);

// Job.Clear of the current job, which Combat Extended's
// CompSuppressable.IsHunkering does to a HunkerDown job it finds hunkering
// without suppression: the job stays the current job with every field at
// Job.Clear's value (no def, invalid targets, load id -1, no giver, no verb),
// and the driver Job.MakeDriver made last loses its job: the current driver
// (JobDriver::job_cleared), unless Job.GetCachedDriver made a driver for the
// job since it started (TraverseParms.For of the pawn). Reads of the cleared
// job then raise the game's NullReferenceException (GameNullReference)
// where the game's do: EndCurrentJob, SuspendCurrentJob, a StartJob that
// would suspend it, IsCurrentJobPlayerInterruptible (so every player order),
// Notify_DamageTaken past its own checks, Job.GetCachedDriver (so
// TraverseParms.For of the pawn), and a driver that kept it tries to end it
// each tick; a StartJob that ends it, or StopAll, replaces it.
void clear_current_job(Pawn& pawn);

}  // namespace rwsim
