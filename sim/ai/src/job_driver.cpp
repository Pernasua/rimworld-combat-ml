#include "rwsim/ai/job_driver.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/run_and_gun.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

void Toil::add_fail_condition(std::function<bool()> condition) {
  end_conditions.push_back([condition = std::move(condition)] {
    return condition() ? JobCondition::Incompletable : JobCondition::Ongoing;
  });
}

JobDriver::JobDriver(World& world, AiContext& ctx, Pawn& pawn, const Job& job)
    : world_(world), ctx_(ctx), pawn_(pawn), job_load_id_(job.load_id) {}

bool JobDriver::current() const {
  return pawn_.ai.cur_job.has_value() && pawn_.ai.cur_job->load_id == job_load_id_ &&
         pawn_.ai.cur_driver.get() == this;
}

bool JobDriver::held() const { return pawn_.ai.cur_driver.get() == this; }

Job& JobDriver::job() const {
  if (detached_job_ != nullptr) return *detached_job_;
  if (!current()) throw std::logic_error("job driver of job " + std::to_string(job_load_id_) + " is not current");
  return *pawn_.ai.cur_job;
}

JobDriverState& JobDriver::state() const {
  if (!held()) throw std::logic_error("job driver of job " + std::to_string(job_load_id_) + " is not current");
  return pawn_.ai.driver;
}

void JobDriver::job_cleared(bool loses_job) { job_load_id_ = loses_job ? kLostJob : -1; }

void JobDriver::set_initial_posture() { pawn_.ai.posture = PawnPosture::Standing; }

void JobDriver::notify_starting() { state().start_tick = world_.tick(); }

void JobDriver::notify_pather_arrived() {
  const Toil* toil = cur_toil();
  if (toil != nullptr && toil->default_complete_mode == ToilCompleteMode::PatherArrival) ready_for_next_toil();
}

void JobDriver::notify_pather_failed() { end_job_with(JobCondition::ErroredPather); }

void JobDriver::setup_toils() {
  // JobDriver.SetupToils: a toil left Undefined is logged and runs as
  // Instant; the sim throws for it. Its catch takes the game's
  // NullReferenceException, which a null toil a driver yields raises (Combat
  // Extended's JobDriver_Reload logs a gun its pawn no longer holds and
  // yields one), into JobUtility.TryStartErrorRecoverJob; the error recover
  // job ends this job before a toil of it runs.
  try {
    toils_ = make_new_toils();
  } catch (const GameNullReference&) {
    try_start_error_recover_job(world_, ctx_, pawn_);
    return;
  }
  for (const std::unique_ptr<Toil>& toil : toils_) {
    if (toil->default_complete_mode == ToilCompleteMode::Undefined) {
      throw std::logic_error("toil " + toil->debug_name + " has an undefined complete mode");
    }
  }
}

Toil* JobDriver::cur_toil() const {
  if (!current()) return nullptr;
  const int index = pawn_.ai.driver.cur_toil_index;
  if (index < 0) return nullptr;
  // The game logs an error for an index past the toils and answers null.
  if (index >= static_cast<int>(toils_.size())) {
    throw std::logic_error("job driver toil index " + std::to_string(index) + " is past its " +
                           std::to_string(toils_.size()) + " toils");
  }
  return toils_[static_cast<std::size_t>(index)].get();
}

const SkillDef* JobDriver::active_skill() const {
  if (!have_cur_toil()) return nullptr;
  const Toil* toil = toils_[static_cast<std::size_t>(pawn_.ai.driver.cur_toil_index)].get();
  return toil->active_skill ? toil->active_skill() : nullptr;
}

bool JobDriver::have_cur_toil() const {
  if (!current()) return false;
  const int index = pawn_.ai.driver.cur_toil_index;
  return index >= 0 && index < static_cast<int>(toils_.size());
}

bool JobDriver::can_start_next_toil_in_busy_stance() const {
  const int next = pawn_.ai.driver.cur_toil_index + 1;
  if (next >= static_cast<int>(toils_.size())) return false;
  if (toils_[static_cast<std::size_t>(next)]->atomic_with_previous) return true;
  if (!run_and_gun_enabled(world_, pawn_)) return false;
  const JobDef* def = job().def;
  return def && def->def_name == "Goto";
}

void JobDriver::run_toil_finish_actions(Toil& toil) {
  // Toil.Cleanup: the game logs an exception from a finish action and goes
  // on, which the sim does for the game's NullReferenceException; its own
  // exceptions propagate.
  for (std::size_t i = 0; i < toil.finish_actions.size(); ++i) {
    try {
      toil.finish_actions[i]();
    } catch (const GameNullReference&) {
    }
  }
}

void JobDriver::driver_tick() {
  // Callers keep the driver alive through AiState::cur_driver's copy.
  try {
    driver_tick_body();
  } catch (const GameNullReference&) {
    // JobDriver.DriverTick's catch.
    try_start_error_recover_job(world_, ctx_, pawn_);
  }
}

void JobDriver::driver_tick_body() {
  JobDriverState& s = state();
  --s.ticks_left_this_toil;
  Toil* toil = cur_toil();
  if (toil == nullptr) {
    if (!pawn_.combat.full_body_busy() || can_start_next_toil_in_busy_stance()) ready_for_next_toil();
    return;
  }
  if (check_current_toil_end_or_fail()) return;
  switch (toil->default_complete_mode) {
    case ToilCompleteMode::Instant:
      ready_for_next_toil();
      return;
    case ToilCompleteMode::Delay:
      if (s.ticks_left_this_toil <= 0) {
        ready_for_next_toil();
        return;
      }
      break;
    case ToilCompleteMode::FinishedBusy:
      if (!pawn_.combat.full_body_busy()) {
        ready_for_next_toil();
        return;
      }
      break;
    case ToilCompleteMode::Undefined:
    case ToilCompleteMode::PatherArrival:
    case ToilCompleteMode::Never:
      break;
  }
  if (s.want_begin_next_toil) {
    try_actually_start_next_toil();
    return;
  }
  // JobDriver.DriverTick's JobChanged: the current job is another object, or
  // the same object reused from the pool with another load id.
  const int starting_job = job_load_id_;
  const auto job_changed = [this, starting_job] {
    return !pawn_.ai.cur_job.has_value() || pawn_.ai.cur_job->load_id != starting_job ||
           pawn_.ai.cur_driver.get() != this;
  };
  for (std::size_t i = 0; i < toil->pre_tick_actions.size(); ++i) {
    toil->pre_tick_actions[i]();
    if (job_changed() || cur_toil() != toil || state().want_begin_next_toil) return;
  }
  if (toil->tick_action) {
    toil->tick_action();
    if (job_changed()) return;
  }
}

void JobDriver::driver_tick_interval(int delta) {
  try {
    driver_tick_interval_body(delta);
  } catch (const GameNullReference&) {
    // JobDriver.DriverTickInterval's catch.
    try_start_error_recover_job(world_, ctx_, pawn_);
  }
}

void JobDriver::driver_tick_interval_body(int delta) {
  if (state().want_begin_next_toil) return;
  Toil* toil = cur_toil();
  // DriverTickInterval reads CurToil without a check: a driver with none
  // that waits for no next toil is one whose job Job.Clear nulled, which the
  // driver's tick leaves waiting while the pawn is busy.
  if (toil == nullptr) {
    throw GameNullReference("JobDriver.DriverTickInterval of " + describe(pawn_) + " without a toil");
  }
  const int starting_job = job_load_id_;
  const auto job_changed = [this, starting_job] {
    return !pawn_.ai.cur_job.has_value() || pawn_.ai.cur_job->load_id != starting_job ||
           pawn_.ai.cur_driver.get() != this;
  };
  for (std::size_t i = 0; i < toil->pre_tick_interval_actions.size(); ++i) {
    toil->pre_tick_interval_actions[i](delta);
    if (job_changed() || cur_toil() != toil || state().want_begin_next_toil) return;
  }
  if (toil->tick_interval_action) toil->tick_interval_action(delta);
}

void JobDriver::ready_for_next_toil() {
  // A driver the tracker no longer holds only sets its own flag in the game;
  // one that lost its job sets the flag DriverTickInterval reads.
  // TryActuallyStartNextToil returns at once for either.
  if (!held()) return;
  state().want_begin_next_toil = true;
  try_actually_start_next_toil();
}

void JobDriver::try_actually_start_next_toil() {
  if ((pawn_.combat.full_body_busy() && !can_start_next_toil_in_busy_stance()) || !current()) return;
  if (have_cur_toil()) run_toil_finish_actions(*cur_toil());
  // A finish action that ended the job leaves this driver behind.
  if (!current()) return;
  JobDriverState& s = state();
  if (s.next_toil_index >= 0) {
    s.cur_toil_index = s.next_toil_index;
    s.next_toil_index = -1;
  } else {
    ++s.cur_toil_index;
  }
  s.want_begin_next_toil = false;
  if (!have_cur_toil()) {
    // The game also logs an error when this happens during a busy stance.
    end_job_with(JobCondition::Succeeded);
    return;
  }
  Toil* toil = cur_toil();
  s.ticks_left_this_toil = toil->default_duration;
  if (check_current_toil_end_or_fail()) return;
  // Each pre-init action and the init action in TryActuallyStartNextToil's
  // catches.
  for (std::size_t i = 0; i < toil->pre_init_actions.size(); ++i) {
    try {
      toil->pre_init_actions[i]();
    } catch (const GameNullReference&) {
      try_start_error_recover_job(world_, ctx_, pawn_);
      return;
    }
    if (cur_toil() != toil) break;
  }
  if (cur_toil() != toil) return;
  if (toil->init_action) {
    try {
      toil->init_action();
    } catch (const GameNullReference&) {
      try_start_error_recover_job(world_, ctx_, pawn_);
      return;
    }
  }
  if (current() && !state().ended && cur_toil() == toil && toil->default_complete_mode == ToilCompleteMode::Instant) {
    ready_for_next_toil();
  }
}

void JobDriver::end_job_with(JobCondition condition) {
  if (!pawn_.destroyed && current()) end_current_job(world_, ctx_, pawn_, condition);
}

void JobDriver::cleanup(JobCondition condition) {
  // The game logs an exception from a global finish action and goes on, as
  // the sim does for its NullReferenceException.
  for (std::size_t i = 0; i < global_finish_actions_.size(); ++i) {
    try {
      global_finish_actions_[i](condition);
    } catch (const GameNullReference&) {
    }
  }
  // The toil at the index, whatever the driver's job.
  const int index = pawn_.ai.driver.cur_toil_index;
  if (held() && index >= 0 && index < static_cast<int>(toils_.size())) {
    run_toil_finish_actions(*toils_[static_cast<std::size_t>(index)]);
  }
}

bool JobDriver::check_current_toil_end_or_fail() {
  try {
    return check_current_toil_end_or_fail_body();
  } catch (const GameNullReference&) {
    // CheckCurrentToilEndOrFail's catch.
    try_start_error_recover_job(world_, ctx_, pawn_);
    return true;
  }
}

bool JobDriver::check_current_toil_end_or_fail_body() {
  Toil* toil = cur_toil();
  for (std::size_t i = 0; i < global_fail_conditions_.size(); ++i) {
    const JobCondition condition = global_fail_conditions_[i]();
    if (condition != JobCondition::Ongoing) {
      end_job_with(condition);
      return true;
    }
  }
  if (toil != nullptr) {
    for (std::size_t i = 0; i < toil->end_conditions.size(); ++i) {
      const JobCondition condition = toil->end_conditions[i]();
      if (condition != JobCondition::Ongoing) {
        end_job_with(condition);
        return true;
      }
    }
  }
  return false;
}

void JobDriver::jump_to_toil(const Toil* to) {
  if (!current()) return;
  // JobDriver.SetNextToil: the game warns about a toil it does not hold and
  // sets -1 (List.IndexOf), so the next toil follows the current one.
  int index = -1;
  for (std::size_t i = 0; i < toils_.size(); ++i) {
    if (toils_[i].get() == to) index = static_cast<int>(i);
  }
  if (index < 0) throw std::logic_error("JumpToToil to a toil the driver does not hold");
  state().next_toil_index = index;
  ready_for_next_toil();
}

void JobDriver::add_end_condition(std::function<JobCondition()> condition) {
  global_fail_conditions_.push_back(std::move(condition));
}

void JobDriver::add_fail_condition(std::function<bool()> condition) {
  global_fail_conditions_.push_back([condition = std::move(condition)] {
    return condition() ? JobCondition::Incompletable : JobCondition::Ongoing;
  });
}

void JobDriver::add_finish_action(std::function<void(JobCondition)> action) {
  global_finish_actions_.push_back(std::move(action));
}

// ---- Fail and end conditions ----------------------------------------------

bool despawned_or_null(LocalTarget target, const Pawn& actor) {
  const Thing* thing = target.thing;
  if (thing == nullptr && target.is_valid()) return false;
  return thing == nullptr || !thing->spawned || thing->map != actor.map;
}

std::function<JobCondition()> fail_on_despawned_or_null(const JobDriver& driver, TargetIndex index) {
  return [&driver, index] {
    return despawned_or_null(job_target(driver.job(), index), driver.pawn()) ? JobCondition::Incompletable
                                                                              : JobCondition::Ongoing;
  };
}

std::function<JobCondition()> fail_on_destroyed_or_null(const JobDriver& driver, TargetIndex index) {
  return [&driver, index] {
    const Thing* thing = job_target(driver.job(), index).thing;
    return thing == nullptr || thing->destroyed ? JobCondition::Incompletable : JobCondition::Ongoing;
  };
}

std::function<JobCondition()> fail_on_forbidden(const JobDriver& driver, TargetIndex index) {
  return [&driver, index] {
    const World& world = driver.world();
    const Pawn& actor = driver.pawn();
    if (!of_player(world, actor) || driver.job().ignore_forbidden) return JobCondition::Ongoing;
    const LocalTarget target = job_target(driver.job(), index);
    const Thing* thing = target.thing;
    // A thing in a pawn's carry tracker or inventory skips the cell's test.
    const Pawn* holder = thing != nullptr && thing->holder != nullptr ? as_pawn(*thing->holder) : nullptr;
    const bool held = holder != nullptr && (holder->carried == thing ||
                                            std::ranges::find(holder->inventory, thing) != holder->inventory.end());
    if (!held && target.is_valid() && cell_is_forbidden(world, target.cell_of(), actor)) return JobCondition::Incompletable;
    if (thing == nullptr) return JobCondition::Ongoing;
    return thing_is_forbidden(world, *thing, actor) ? JobCondition::Incompletable : JobCondition::Ongoing;
  };
}

std::function<JobCondition()> fail_on_cannot_touch(const JobDriver& driver, TargetIndex index, PathEndMode mode) {
  return [&driver, index, mode] {
    return pawn_can_reach_immediate(driver.pawn(), job_target(driver.job(), index), mode) ? JobCondition::Ongoing
                                                                                           : JobCondition::Incompletable;
  };
}

}  // namespace rwsim
