#include "rwsim/ai/job_tracker.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/mind_state.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/think_tree.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/attack_target_reservation_manager.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/run_and_gun.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// RunAndGun preserves the shot across Goto orders and when leaving Goto.
bool keeps_shot(const World& world, const Pawn& pawn, const Job& job) {
  return run_and_gun_enabled(world, pawn) && job.def && job.def->def_name == "Goto";
}

// Pawn_JobTracker.DistanceIntervalCurve.
const SimpleCurve& distance_interval_curve() {
  static const SimpleCurve curve(std::vector<CurvePoint>{{0.0f, 30.0f}, {50.0f, 120.0f}, {100.0f, 600.0f}});
  return curve;
}

// Pawn_JobTracker.MaxRecentJobs and the per-tick limit of StartJob.
constexpr int kMaxJobsPerTick = 10;
constexpr int kMaxRecentJobs = 10;
// Pawn_JobTracker.DamageCheckMinInterval.
constexpr int kDamageCheckMinInterval = 180;

// Pawn.ClearReservationsForJob: the attack target claims made for the job,
// and the pawn's destination claim (world's PawnDestinationReservationManager
// keeps one claim per pawn, not one per job). The reservation manager,
// physical interaction and enroute claims are left out with the physical
// reservations.
void clear_reservations_for_job(Pawn& pawn, const Job& job) {
  if (!pawn.spawned) return;
  pawn.map->attack_target_reservation_manager().release_claimed_by(pawn, job.load_id);
  pawn.map->pawn_destination_reservation_manager().release_all(pawn);
}

// Pawn_JobTracker.CleanupCurrentJob.
void cleanup_current_job(World& world, AiContext& ctx, Pawn& pawn, JobCondition condition, bool release_reservations,
                         bool cancel_busy_stances_soft, std::optional<bool> carry_thing_after_job_override) {
  AiState& ai = pawn.ai;
  if (!ai.cur_job.has_value()) return;
  lord_notify_pawn_job_done(world, ctx, pawn, condition);
  // TaleRecorder: tales are outside a fight, but a job that succeeds has its
  // def's taleOnCompletion read.
  if (condition == JobCondition::Succeeded && ai.cur_job->def == nullptr) {
    throw GameNullReference("Pawn_JobTracker.CleanupCurrentJob of the cleared job of " + describe(pawn));
  }
  if (release_reservations) clear_reservations_for_job(pawn, *ai.cur_job);
  if (ai.cur_driver != nullptr) {
    const std::shared_ptr<JobDriver> driver = ai.cur_driver;
    ai.driver.ended = true;
    driver->cleanup(condition);
  }
  clear_driver(pawn);
  const Job job = std::move(*ai.cur_job);
  ai.cur_job.reset();
  // Pawn.VerifyReservations only checks and logs.
  if (cancel_busy_stances_soft && !keeps_shot(world, pawn, job)) {
    combat::cancel_busy_stance(world, pawn, combat::BusyCancelMode::Soft);
  }
  if (pawn.carried != nullptr && !carry_thing_after_job_override.has_value() && job.def == nullptr) {
    throw GameNullReference("Pawn_JobTracker.CleanupCurrentJob of the cleared job of " + describe(pawn));
  }
  if (pawn.carried != nullptr && !carry_thing_after_job_override.value_or(job.def->carry_thing_after_job)) {
    try_drop_carried_thing(world, pawn, pawn.position);
  }
}

// QueuedJob.Cleanup.
void cleanup_queued_job(Pawn& pawn, const QueuedJob& queued) { clear_reservations_for_job(pawn, queued.job); }

bool same_target(LocalTarget a, LocalTarget b) { return a == b; }

// Job.JobIsSameAs: the same job, or the same def, verb and targets (bills
// and comm targets are outside a fight; no ported driver overrides
// IsSameJobAs).
bool job_is_same_as(const World& world, const Pawn& pawn, const Job& job, const Job& other) {
  if (job.load_id == other.load_id) return true;
  if (job.def != other.def || !(job.verb_to_use == other.verb_to_use)) return false;
  // GetCachedDriver(pawn).IsSameJobAs(other): no ported driver answers it.
  job_get_cached_driver(world, job, pawn);
  return same_target(job.target_a, other.target_a) && same_target(job.target_b, other.target_b) &&
         same_target(job.target_c, other.target_c);
}

// Pawn_JobTracker.DetermineNextConstantThinkTreeJob. Its catch starts the
// error recover job for the game's NullReferenceException (the sim's own
// exceptions propagate).
ThinkResult determine_next_constant_think_tree_job(World& world, AiContext& ctx, Pawn& pawn) {
  if (ctx.replay_recorded_jobs) return ThinkResult::no_job();
  const ThinkNode* root = constant_think_root(ctx, pawn);
  if (root == nullptr) return ThinkResult::no_job();
  try {
    return root->try_issue_job_package(world, ctx, pawn, JobIssueParams{});
  } catch (const GameNullReference&) {
    try_start_error_recover_job(world, ctx, pawn);
  }
  return ThinkResult::no_job();
}

// Pawn_JobTracker.DetermineNextJob. determiningNextJob goes back to false on
// each return, not in a finally block: an exception out of the error recover
// job a catch starts (a cleared job's EndCurrentJob) leaves it set, and the
// pawn determines no job again.
ThinkResult determine_next_job(World& world, AiContext& ctx, Pawn& pawn, const ThinkTreeDef*& tree,
                               bool ignore_queue = false) {
  AiState& ai = pawn.ai;
  if (ctx.replay_recorded_jobs || ai.determining_next_job) {
    tree = nullptr;
    return ThinkResult::no_job();
  }
  ai.determining_next_job = true;
  ThinkResult constant = determine_next_constant_think_tree_job(world, ctx, pawn);
  if (constant.job.has_value()) {
    tree = constant_think_tree(pawn);
    ai.determining_next_job = false;
    return constant;
  }
  JobIssueParams params;
  params.ignore_queue = ignore_queue;
  ThinkResult result;
  try {
    result = main_think_root(ctx, pawn).try_issue_job_package(world, ctx, pawn, params);
  } catch (const GameNullReference&) {
    try_start_error_recover_job(world, ctx, pawn);
    tree = nullptr;
    ai.determining_next_job = false;
    return ThinkResult::no_job();
  }
  tree = main_think_tree(pawn);
  ai.determining_next_job = false;
  return result;
}

// Pawn_JobTracker.CheckLeaveJoinableLordBecauseJobIssued: only a
// LordJob_VoluntarilyJoinable lord loses a pawn this way.
void check_leave_joinable_lord_because_job_issued(World& world, AiContext& ctx, Pawn& pawn, const ThinkResult& result) {
  if (!result.is_valid() || result.source_node == nullptr) return;
  Lord* lord = lord_of(ctx, pawn);
  if (lord == nullptr || !lord_job_voluntarily_joinable(*lord)) return;
  for (const ThinkNode* node = result.source_node; node != nullptr; node = node->parent) {
    if (node->leave_joinable_lord_if_issues_job) {
      lord_notify_pawn_lost(world, ctx, pawn, PawnLostCondition::LeftVoluntarily);
      return;
    }
  }
}

// Pawn_JobTracker.ShouldStartJobFromThinkTree.
bool should_start_job_from_think_tree(const Pawn& pawn, const ThinkResult& result) {
  const AiState& ai = pawn.ai;
  if (!ai.cur_job.has_value()) return true;
  if (ai.cur_job->load_id == result.job->load_id) return false;
  if (!result.from_queue && result.job->def == ai.cur_job->def && ai.cur_driver->is_continuation(*result.job)) {
    return result.source_node != ai.cur_job->job_giver;
  }
  return true;
}

// Pawn_JobTracker.TryFindAndStartJob.
void try_find_and_start_job(World& world, AiContext& ctx, Pawn& pawn) {
  // The game warns when the pawn still has a job.
  const ThinkTreeDef* tree = nullptr;
  ThinkResult result = determine_next_job(world, ctx, pawn, tree);
  if (!result.is_valid()) return;
  check_leave_joinable_lord_because_job_issued(world, ctx, pawn, result);
  StartJobParams params;
  params.job_giver = result.source_node;
  params.cancel_busy_stances = false;
  params.think_tree = tree;
  params.tag = result.tag;
  params.from_queue = result.from_queue;
  start_job(world, ctx, pawn, std::move(*result.job), params);
}

// Pawn_JobTracker.FinalizeTick: each call records the tick's job count and
// drops one recorded tick per game tick since the last call; ten jobs
// recorded at once start the error recovery.
void finalize_tick(World& world, AiContext& ctx, Pawn& pawn) {
  AiState& ai = pawn.ai;
  ai.jobs_given_recent_ticks.push_back(ai.jobs_given_this_tick);
  const int elapsed = world.tick() - ai.last_tick_finalized;
  ai.last_tick_finalized = world.tick();
  for (int i = 0; i < elapsed && !ai.jobs_given_recent_ticks.empty(); ++i) {
    ai.jobs_given_recent_ticks.erase(ai.jobs_given_recent_ticks.begin());
  }
  if (ai.jobs_given_this_tick == 0) return;
  const int total = std::accumulate(ai.jobs_given_recent_ticks.begin(), ai.jobs_given_recent_ticks.end(), 0);
  if (total >= kMaxRecentJobs) {
    ai.jobs_given_recent_ticks.clear();
    try_start_error_recover_job(world, ctx, pawn);
  }
}

}  // namespace

// ---- Jobs -------------------------------------------------------------------

Job make_job(AiContext& ctx, const JobDef& def, LocalTarget target_a, LocalTarget target_b, LocalTarget target_c) {
  Job job;
  job.def = &def;
  job.target_a = target_a;
  job.target_b = target_b;
  job.target_c = target_c;
  job.load_id = ctx.next_job_id++;
  return job;
}

Job make_job(AiContext& ctx, const JobDef& def, LocalTarget target_a, int expiry_interval,
             bool check_override_on_expire) {
  Job job = make_job(ctx, def, target_a);
  job.expiry_interval = expiry_interval;
  job.check_override_on_expire = check_override_on_expire;
  return job;
}

Job make_job(AiContext& ctx, const JobDef& def, int expiry_interval, bool check_override_on_expire) {
  return make_job(ctx, def, LocalTarget::invalid(), expiry_interval, check_override_on_expire);
}

LocalTarget job_target(const Job& job, TargetIndex index) {
  switch (index) {
    case TargetIndex::A:
      return job.target_a;
    case TargetIndex::B:
      return job.target_b;
    case TargetIndex::C:
      return job.target_c;
    case TargetIndex::None:
      break;
  }
  throw std::invalid_argument("Job.GetTarget with TargetIndex.None");
}

void set_job_target(Job& job, TargetIndex index, LocalTarget target) {
  switch (index) {
    case TargetIndex::A:
      job.target_a = target;
      return;
    case TargetIndex::B:
      job.target_b = target;
      return;
    case TargetIndex::C:
      job.target_c = target;
      return;
    case TargetIndex::None:
      break;
  }
  throw std::invalid_argument("Job.SetTarget with TargetIndex.None");
}

bool job_any_target_is(const Job& job, LocalTarget target) {
  if (!target.is_valid()) return false;
  if (job.target_a == target || job.target_b == target || job.target_c == target) return true;
  return std::ranges::find(job.target_queue_a, target) != job.target_queue_a.end() ||
         std::ranges::find(job.target_queue_b, target) != job.target_queue_b.end();
}

void clear_driver(Pawn& pawn) {
  pawn.ai.cur_driver.reset();
  pawn.ai.driver = JobDriverState{};
}

bool try_make_pre_toil_reservations(World& world, AiContext& ctx, Pawn& pawn, Job& job, bool error_on_failed) {
  // Job.GetCachedDriver: a driver made for the job alone.
  job_get_cached_driver(world, job, pawn);
  const std::shared_ptr<JobDriver> driver = make_driver(world, ctx, pawn, job);
  driver->attach_detached_job(&job);
  return driver->try_make_pre_toil_reservations(error_on_failed);
}

// ---- Pawn_JobTracker --------------------------------------------------------

void start_job(World& world, AiContext& ctx, Pawn& pawn, Job new_job, const StartJobParams& params) {
  // Job.MakeDriver runs later in the game; making the driver first changes
  // nothing and lets an unmodelled driver or branch throw before the current
  // job ends.
  const std::shared_ptr<JobDriver> driver = make_driver(world, ctx, pawn, new_job);
  driver->attach_detached_job(&new_job);
  driver->require_supported();
  driver->attach_detached_job(nullptr);

  AiState& ai = pawn.ai;
  ai.starting_new_job = true;
  struct Reset {
    AiState& ai;
    ~Reset() { ai.starting_new_job = false; }
  } reset{ai};
  // The game skips the count only while paused within one frame.
  if (params.add_to_jobs_this_tick && !params.from_queue) ++ai.jobs_given_this_tick;
  if (ai.jobs_given_this_tick > kMaxJobsPerTick) {
    ai.jobs_given_this_tick = 0;
    ai.starting_new_job = false;
    clear_reservations_for_job(pawn, new_job);
    try_start_error_recover_job(world, ctx, pawn);
    return;
  }
  if (params.cancel_busy_stances && pawn.combat.full_body_busy() && !keeps_shot(world, pawn, new_job)) {
    combat::cancel_busy_stance(world, pawn, combat::BusyCancelMode::Hard);
    // Pawn_StanceTracker.SetStance tells the current driver, and
    // JobDriver_Wait.CheckForAutoAttack can strike an enemy whose Combat
    // Extended riposte kills this pawn. StartJob goes on for the dead pawn,
    // whose job tracker Pawn.Kill took (RemoveComponentsOnKilled): its next
    // read of it, JobDriver.SetInitialPosture's, or a reservation's read of
    // the Map before that, raises the game's NullReferenceException, and
    // nothing the dead pawn shows has changed by then.
    if (pawn.dead()) {
      throw GameNullReference("Pawn_JobTracker.StartJob of " + describe(pawn) +
                              ", killed as its busy stance was cancelled (JobDriver.SetInitialPosture)");
    }
  }
  const bool asleep = params.continue_sleeping && ai.cur_driver != nullptr && ai.driver.asleep;
  if (ai.cur_job.has_value()) {
    // The game warns about a job started without an end condition.
    const JobCondition condition = params.last_job_end_condition == JobCondition::None
                                       ? JobCondition::InterruptForced
                                       : params.last_job_end_condition;
    if (params.resume_cur_job_afterwards && ai.cur_job->def == nullptr) {
      throw GameNullReference("Pawn_JobTracker.StartJob suspending the cleared job of " + describe(pawn));
    }
    if (params.resume_cur_job_afterwards && ai.cur_job->def->suspendable) {
      suspend_current_job(world, ctx, pawn, condition, params.cancel_busy_stances, params.keep_carrying_thing_override);
    } else {
      // JobDriver.GetFinalizerJob: no ported driver sets a finalizer job.
      cleanup_current_job(world, ctx, pawn, condition, true, params.cancel_busy_stances,
                          params.keep_carrying_thing_override);
    }
  }
  new_job.start_tick = world.tick();
  if (pawn.drafted || new_job.player_forced) {
    new_job.ignore_forbidden = true;
    new_job.ignore_designations = true;
  }
  // HediffDef.TryGetReportStringOverrideFor only changes the report text.
  // Job.MakeDriver made the current driver, the job's last driver made.
  new_job.current_driver_made_last = true;
  const JobDef& started_def = *new_job.def;
  ai.cur_job = std::move(new_job);
  ai.cur_job->job_giver_think_tree = params.think_tree;
  ai.cur_job->job_giver = params.job_giver;
  ai.cur_driver = driver;
  ai.driver = JobDriverState{};
  ai.driver.asleep = asleep;
  if (driver->try_make_pre_toil_reservations(!params.pre_toil_reservations_can_fail && !params.from_queue)) {
    // Pawn_JobTracker.TryOpportunisticJob: no finalizer jobs, and the
    // opportunistic hauling it looks for is outside a fight.
    if (params.tag.has_value()) {
      // The Fieldwork notification to mastered animals is outside a fight.
      ai.mind.last_job_tag = *params.tag;
    }
    if (pawn.carried != nullptr && !params.keep_carrying_thing_override.value_or(!ai.cur_job->def->drop_thing_before_job)) {
      try_drop_carried_thing(world, pawn, pawn.position);
    }
    driver->set_initial_posture();
    driver->notify_starting();
    driver->setup_toils();
    // StartJob reads curDriver again: after SetupToils' catch it is the error
    // recover job's driver, whose ReadyForNextToil ends that job at once
    // unless the pawn is busy, or null, which the game dereferences.
    const std::shared_ptr<JobDriver> next = ai.cur_driver;
    if (next == nullptr) {
      throw GameNullReference("Pawn_JobTracker.StartJob's ReadyForNextToil of " + describe(pawn) +
                              ", whose curDriver SetupToils' catch left null");
    }
    next->ready_for_next_toil();
    // Pawn_FlightTracker.Notify_JobStarted. ReadyForNextToil can already have ended this job.
    if (started_def.try_start_flying && pawn.flight.can_start(world, pawn)) {
      const float chance = started_def.override_fly_chance >= 0.0f
                               ? started_def.override_fly_chance
                               : race_props(pawn).flight_start_chance_on_job_start;
      if (pawn_rand(world, pawn).chance(chance)) pawn.flight.start();
    } else if (!started_def.try_start_flying && !started_def.if_flying_keep_flying) {
      pawn.flight.force_land();
    }
  } else if (params.pre_toil_reservations_can_fail || params.from_queue) {
    end_current_job(world, ctx, pawn, JobCondition::QueuedNoLongerValid);
  } else {
    // The game warns that the reservations should have been checked first.
    end_current_job(world, ctx, pawn, JobCondition::Errored);
  }
}

void end_current_job(World& world, AiContext& ctx, Pawn& pawn, JobCondition condition, bool start_new_job,
                     bool can_return_to_pool) {
  if (condition == JobCondition::Ongoing) throw std::logic_error("EndCurrentJob with Ongoing");
  AiState& ai = pawn.ai;
  // collideWithPawns reads the def of the job when its own flag is off.
  if (ai.cur_job.has_value() && !ai.cur_job->collide_with_pawns && ai.cur_job->def == nullptr) {
    throw GameNullReference("Pawn_JobTracker.EndCurrentJob of the cleared job of " + describe(pawn));
  }
  const JobDef* ended_def = ai.cur_job.has_value() ? ai.cur_job->def : nullptr;
  const bool collide_with_pawns =
      ai.cur_job.has_value() && (ai.cur_job->collide_with_pawns || ai.cur_job->def->collide_with_pawns);
  // JobDriver.GetFinalizerJob: no ported driver sets a finalizer job, so the
  // carry override and the finalizer branch never apply. Jobs are values:
  // there is no pool to return them to.
  cleanup_current_job(world, ctx, pawn, condition, true, true, std::nullopt);
  if (!start_new_job) return;
  if (condition == JobCondition::ErroredPather || condition == JobCondition::Errored) {
    start_job(world, ctx, pawn, make_job(ctx, job_def(world, "Wait"), 250));
    return;
  }
  if (condition == JobCondition::Succeeded && ended_def != nullptr && ended_def->def_name != "Wait_MaintainPosture" &&
      ended_def->def_name != "Goto" && !pawn.pather.moving) {
    Job wait = make_job(ctx, job_def(world, "Wait_MaintainPosture"), 1);
    wait.collide_with_pawns = collide_with_pawns;
    StartJobParams params;
    params.cancel_busy_stances = false;
    params.add_to_jobs_this_tick = false;
    start_job(world, ctx, pawn, std::move(wait), params);
    return;
  }
  try_find_and_start_job(world, ctx, pawn);
}

void end_current_or_queued_job(World& world, AiContext& ctx, Pawn& pawn, int job_load_id, JobCondition condition,
                               bool start_new_job, bool can_return_to_pool) {
  std::vector<QueuedJob>& queue = pawn.ai.job_queue;
  const auto queued = std::ranges::find_if(queue, [job_load_id](const QueuedJob& q) { return q.job.load_id == job_load_id; });
  if (queued != queue.end()) {
    const QueuedJob extracted = *queued;
    queue.erase(queued);
    cleanup_queued_job(pawn, extracted);
  }
  if (pawn.ai.cur_job.has_value() && pawn.ai.cur_job->load_id == job_load_id) {
    end_current_job(world, ctx, pawn, condition, start_new_job, can_return_to_pool);
  }
}

void suspend_current_job(World& world, AiContext& ctx, Pawn& pawn, JobCondition reason, bool cancel_busy_stances,
                         std::optional<bool> carry_thing_after_job_override) {
  AiState& ai = pawn.ai;
  if (ai.cur_job->def == nullptr) {
    throw GameNullReference("Pawn_JobTracker.SuspendCurrentJob of the cleared job of " + describe(pawn));
  }
  if (ai.cur_job->def->suspendable) {
    ai.job_queue.insert(ai.job_queue.begin(), QueuedJob{*ai.cur_job, std::nullopt});
    cleanup_current_job(world, ctx, pawn, reason, false, cancel_busy_stances, carry_thing_after_job_override);
  } else {
    cleanup_current_job(world, ctx, pawn, reason, true, cancel_busy_stances, carry_thing_after_job_override);
  }
}

void check_for_job_override(World& world, AiContext& ctx, Pawn& pawn, float min_priority, bool ignore_queue) {
  const ThinkTreeDef* tree = nullptr;
  ThinkResult result = determine_next_job(world, ctx, pawn, tree, ignore_queue);
  if (!result.is_valid()) return;
  float priority = 0.0f;
  if (should_start_job_from_think_tree(pawn, result) &&
      (min_priority == 0.0f ||
       (result.source_node->try_get_priority(world, ctx, pawn, priority) && priority >= min_priority))) {
    check_leave_joinable_lord_because_job_issued(world, ctx, pawn, result);
    StartJobParams params;
    params.last_job_end_condition = JobCondition::InterruptOptional;
    params.job_giver = result.source_node;
    params.cancel_busy_stances = false;
    params.think_tree = tree;
    params.tag = result.tag;
    params.from_queue = result.from_queue;
    start_job(world, ctx, pawn, std::move(*result.job), params);
  }
  // A job not started returns to the pool in the game; a queued job taken
  // by ThinkNode_QueuedJob is dropped either way.
}

bool is_laying_for_job_cleanup(const Pawn& pawn) {
  // Pawn.InBed: no bed takes a pawn in a fight. A LayDown job comes from
  // JobGiver_KeepLyingDown, which Combat Extended's ShellShock reaches.
  const JobDef* def = cur_job_def(pawn);
  return def != nullptr && def->def_name == "LayDown" && (static_cast<int>(health::posture(pawn)) & 1) != 0;
}

void stop_all(World& world, AiContext& ctx, Pawn& pawn, bool if_laying_keep_laying, bool can_return_to_pool) {
  if (!is_laying_for_job_cleanup(pawn) || !if_laying_keep_laying) {
    cleanup_current_job(world, ctx, pawn, JobCondition::InterruptForced, true, true, std::nullopt);
  }
  clear_queued_jobs(world, ctx, pawn, can_return_to_pool);
}

void clear_queued_jobs(World&, AiContext&, Pawn& pawn, bool) {
  std::vector<QueuedJob> queue = std::move(pawn.ai.job_queue);
  pawn.ai.job_queue.clear();
  for (const QueuedJob& queued : queue) cleanup_queued_job(pawn, queued);
}

std::vector<QueuedJob> capture_and_clear_job_queue(World& world, AiContext& ctx, Pawn& pawn) {
  std::vector<QueuedJob> captured = pawn.ai.job_queue;
  // ClearQueuedJobs(canReturnToPool: false) still releases the reservations.
  clear_queued_jobs(world, ctx, pawn, false);
  return captured;
}

void restore_captured_jobs(World& world, AiContext& ctx, Pawn& pawn, std::vector<QueuedJob> captured) {
  bool failed = false;
  for (QueuedJob& queued : captured) {
    if (failed) continue;
    // TryTakeOrderedJob of a queued null job raises a NullReferenceException
    // that ends PawnFlyer.RespawnPawn early.
    if (queued.null_job()) {
      throw GameNullReference("Pawn_JobTracker.TryTakeOrderedJob, a queued null job");
    }
    if (!try_take_ordered_job(world, ctx, pawn, std::move(queued.job), queued.tag, true)) failed = true;
  }
}

bool is_current_job_player_interruptible(const World& world, const Pawn& pawn) {
  if (pawn.ai.cur_job.has_value()) {
    if (pawn.ai.cur_job->def == nullptr) {
      throw GameNullReference("Pawn_JobTracker.IsCurrentJobPlayerInterruptible of the cleared job of " +
                              describe(pawn));
    }
    if (!pawn.ai.cur_job->def->player_interruptible) return false;
    if (pawn.ai.cur_driver != nullptr && !pawn.ai.cur_driver->player_interruptable()) return false;
  }
  // Thing.HasAttachment(ThingDefOf.Fire).
  return combat::attached_fire(pawn) == nullptr;
}

bool try_take_ordered_job(World& world, AiContext& ctx, Pawn& pawn, Job job, std::optional<JobTag> tag,
                          bool request_queueing) {
  AiState& ai = pawn.ai;
  job.player_forced = true;
  if (ai.cur_job.has_value() && job_is_same_as(world, pawn, *ai.cur_job, job)) return true;
  const bool interruptible = is_current_job_player_interruptible(world, pawn);
  const bool force_complete = ai.cur_job.has_value() && ai.cur_job->def->force_complete_before_next_job;
  const bool can_interrupt = interruptible && !force_complete;
  const bool idle = mind_is_idle(pawn) || !ai.cur_job.has_value() || ai.cur_job->def->is_idle;
  // KeyBindingDefOf.QueueOrder is the player's shift key: request_queueing.
  const bool queue = request_queueing;
  if (can_interrupt && (!queue || idle)) {
    if (ai.cur_job.has_value()) ai.cur_job->player_interrupted_forced = true;
    if (!keeps_shot(world, pawn, job)) combat::cancel_busy_stance(world, pawn, combat::BusyCancelMode::Soft);
    clear_queued_jobs(world, ctx, pawn);
    if (!try_make_pre_toil_reservations(world, ctx, pawn, job, true)) {
      // The game warns that the reservations should have been checked first.
      clear_reservations_for_job(pawn, job);
      return false;
    }
    ai.job_queue.insert(ai.job_queue.begin(), QueuedJob{std::move(job), tag});
    if (ai.cur_job.has_value()) {
      const std::shared_ptr<JobDriver> driver = ai.cur_driver;
      driver->end_job_with(JobCondition::InterruptForced);
    } else {
      check_for_job_override(world, ctx, pawn, 0.0f, false);
    }
    return true;
  }
  if (!queue) clear_queued_jobs(world, ctx, pawn);
  if (!try_make_pre_toil_reservations(world, ctx, pawn, job, true)) {
    clear_reservations_for_job(pawn, job);
    return false;
  }
  ai.job_queue.push_back(QueuedJob{std::move(job), tag});
  return true;
}

void jobs_notify_damage_taken(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo) {
  AiState& ai = pawn.ai;
  if (!ai.cur_job.has_value()) return;
  const int job_load_id = ai.cur_job->load_id;
  {
    const std::shared_ptr<JobDriver> driver = ai.cur_driver;
    driver->notify_damage_taken(dinfo);
  }
  if (!ai.cur_job.has_value() || ai.cur_job->load_id != job_load_id || dinfo.def == nullptr ||
      !health::external_violence_for(*dinfo.def, pawn) || !dinfo.def->can_interrupt_jobs || ai.cur_job->player_forced ||
      world.tick() < ai.last_damage_check_tick + kDamageCheckMinInterval) {
    return;
  }
  if (ai.cur_job->def == nullptr) {
    throw GameNullReference("Pawn_JobTracker.Notify_DamageTaken of the cleared job of " + describe(pawn));
  }
  const CheckJobOverrideOnDamageMode mode = ai.cur_job->def->check_override_on_damage;
  if (mode == CheckJobOverrideOnDamageMode::Always ||
      (mode == CheckJobOverrideOnDamageMode::OnlyIfInstigatorNotJobTarget &&
       !job_any_target_is(*ai.cur_job, LocalTarget(dinfo.instigator)))) {
    ai.last_damage_check_tick = world.tick();
    check_for_job_override(world, ctx, pawn);
  }
}

void try_start_error_recover_job(World& world, AiContext& ctx, Pawn& pawn) {
  // The game logs the error with the job list.
  if (pawn.ai.cur_job.has_value()) end_current_job(world, ctx, pawn, JobCondition::Errored, false);
  if (ctx.starting_error_recover_job) {
    throw std::logic_error("an error occurred while starting an error recover job for " + describe(pawn));
  }
  ctx.starting_error_recover_job = true;
  struct Reset {
    AiContext& ctx;
    ~Reset() { ctx.starting_error_recover_job = false; }
  } reset{ctx};
  start_job(world, ctx, pawn, make_job(ctx, job_def(world, "Wait"), 150));
}

void clear_current_job(Pawn& pawn) {
  AiState& ai = pawn.ai;
  if (!ai.cur_job.has_value()) {
    throw std::logic_error("Job.Clear of the current job of " + describe(pawn) + ", who has none");
  }
  Job& job = *ai.cur_job;
  const bool driver_loses_job = job.current_driver_made_last;
  // Job.Clear resets every field the sim models to its initializer, except
  // expireOnEnemiesNearby, which it leaves; the cached driver and the last
  // driver made go null.
  const bool expire_on_enemies_nearby = job.expire_on_enemies_nearby;
  job = Job{};
  job.expire_on_enemies_nearby = expire_on_enemies_nearby;
  if (ai.cur_driver != nullptr) ai.cur_driver->job_cleared(driver_loses_job);
}

void jobs_tick(World& world, AiContext&, Pawn& pawn) {
  if (const std::shared_ptr<JobDriver> driver = pawn.ai.cur_driver) driver->driver_tick();
  pawn.ai.jobs_given_this_tick = 0;
}

void jobs_tick_interval(World& world, AiContext& ctx, Pawn& pawn, int delta) {
  AiState& ai = pawn.ai;
  if (gen::is_hash_interval_tick(world.tick(), pawn.id, 30, delta)) {
    ThinkResult result = determine_next_constant_think_tree_job(world, ctx, pawn);
    if (result.is_valid() && should_start_job_from_think_tree(pawn, result)) {
      check_leave_joinable_lord_because_job_issued(world, ctx, pawn, result);
      StartJobParams params;
      params.last_job_end_condition = JobCondition::InterruptForced;
      params.job_giver = result.source_node;
      params.cancel_busy_stances = false;
      params.think_tree = constant_think_tree(pawn);
      params.tag = result.tag;
      start_job(world, ctx, pawn, std::move(*result.job), params);
    }
  }
  if (ai.cur_driver != nullptr) {
    Job& job = *ai.cur_job;
    if (world.tick() != job.start_tick) {
      if (job.interval_scaling_target != TargetIndex::None) {
        const int manhattan = (job_target(job, job.interval_scaling_target).cell_of() - pawn.position).length_manhattan();
        job.expiry_interval = static_cast<int>(distance_interval_curve().evaluate(static_cast<float>(manhattan)));
      }
      bool expired = false;
      if (job.expiry_interval > 0) {
        expired = job.start_tick + job.expiry_interval <= world.tick() &&
                  gen::is_hash_interval_tick(world.tick(), pawn.id, job.expiry_interval, delta);
      }
      if (expired && (!job.expire_requires_enemies_nearby || enemies_are_nearby(world, pawn, 25))) {
        if (!job.check_override_on_expire) {
          end_current_job(world, ctx, pawn, JobCondition::Succeeded);
        } else {
          check_for_job_override(world, ctx, pawn);
        }
        finalize_tick(world, ctx, pawn);
        return;
      }
    }
    const std::shared_ptr<JobDriver> driver = ai.cur_driver;
    driver->driver_tick_interval(delta);
  }
  if (!ai.cur_job.has_value() && !pawn.dead() && ai.mind.active) try_find_and_start_job(world, ctx, pawn);
  finalize_tick(world, ctx, pawn);
}

}  // namespace rwsim
