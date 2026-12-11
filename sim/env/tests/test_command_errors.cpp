// A policy's or bot's command the Env applies that raises the game's
// NullReferenceException (GameNullReference): the Env treats it as the game's
// UI treats one out of a player's command, logged and gone on from. The
// step's command_errors and the replay's command_error event record it, and
// what the command did before it stays. The Combat Extended fixtures exercise
// StartJob's exception during a reload and SetupToils' catch for a queued
// reload of a dropped weapon.

#include <cstdint>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "ce_env_fixture.hpp"
#include "ce_reload_exception_fixture.hpp"
#include "env_fixture.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/env/replay.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// The frame events of the replay at the tick.
std::vector<ReplayEvent> events_at(const Replay& replay, int tick) {
  for (const ReplayFrame& frame : replay.frames) {
    if (frame.tick == tick) return frame.events;
  }
  return {};
}

}  // namespace

TEST_CASE("env command errors: a policy command that raises the game's exception is logged and the fight goes on") {
  // A psycaster with Painblock under the policy against a pirate the hold bot
  // keeps still.
  const Json scenario = Json::parse(R"({
    "format": "rwsim-scenario-1",
    "name": "command_error",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_Revolver",
                    "psycasts": {"psylink_level": 1, "abilities": ["Painblock"]}}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}
    ]})");
  EnvConfig config =
      config_for(scenario::ScenarioSpec::from_json(scenario, *world_test::vanilla_pack()), {"policy", "bot:hold"});
  config.record_replay = true;
  Env env(world_test::vanilla_pack(), config);
  SlotBuffers buffers(env);
  const StepResult& first = env.reset(3, buffers.view());
  REQUIRE(first.decisions.size() == 1u);
  const DecisionRequest d = first.decisions.front();
  // The first Painblock the mask allows: its row and a target, the pawn itself
  // among them.
  const ObservationSchema& schema = env.schema();
  const std::span<const std::uint8_t> mask = buffers.mask(env, d.slot);
  Action painblock{ActionKind::Continue, -1};
  for (int row = 0; row < kMaxAbilities && painblock.kind == ActionKind::Continue; ++row) {
    if (mask[static_cast<std::size_t>(schema.ability_mask_offset + row)] == 0) continue;
    for (int target = 0; target < kAbilityTargets && painblock.kind == ActionKind::Continue; ++target) {
      if (mask[static_cast<std::size_t>(schema.ability_target1_mask_offset + row * kAbilityTargets + target)] != 0) {
        painblock = Action{ActionKind::UseAbility, row, target, -1};
      }
    }
  }
  REQUIRE(painblock.kind == ActionKind::UseAbility);
  // A null job waits first in the queue, as Combat Extended's
  // CompAmmoUser.TryPickupAmmo queues one for a gun without a magazine: the
  // psycast's cast check (PsycastUtility.TotalEntropyFromQueuedPsycasts)
  // reads it and raises the game's NullReferenceException.
  Pawn& pawn = pawn_of(env, d.pawn);
  pawn.ai.job_queue.insert(pawn.ai.job_queue.begin(), QueuedJob{});
  const int tick = env.simulation().world().tick();
  const std::vector<Action> actions{painblock};
  const StepResult& result = env.step(actions, buffers.view(), 5);
  REQUIRE(result.command_errors.size() == 1u);
  const CommandError& error = result.command_errors.front();
  CHECK_EQ(error.tick, tick);
  CHECK_EQ(error.pawn, d.pawn);
  CHECK_EQ(error.command, "ability");
  CHECK(error.exception.find("a queued null job") != std::string::npos);
  // The step ran its ticks.
  CHECK_EQ(result.ticks_run, 5);
  CHECK(result.outcome.state == EpisodeState::Running);
  // The replay holds the error after the decision.
  const std::vector<ReplayEvent> events = events_at(*env.replay(), tick);
  std::size_t decision = events.size();
  std::size_t logged = events.size();
  for (std::size_t i = 0; i < events.size(); ++i) {
    if (const auto* e = std::get_if<ReplayDecision>(&events[i]); e != nullptr && e->pawn == d.pawn) decision = i;
    if (const auto* e = std::get_if<ReplayCommandError>(&events[i]); e != nullptr) {
      CHECK((*e == ReplayCommandError{d.pawn, "ability", error.exception}));
      logged = i;
    }
  }
  REQUIRE(logged < events.size());
  CHECK(decision < logged);
  // With the queue emptied the fight goes on, each step without an error.
  pawn.ai.job_queue.clear();
  const StepResult* next = &result;
  for (int step = 0; step < 5 && next->outcome.state == EpisodeState::Running; ++step) {
    const std::vector<Action> keep(next->decisions.size(), Action{ActionKind::Continue, -1});
    next = &env.step(keep, buffers.view(), 5);
    CHECK(next->command_errors.empty());
  }
  CHECK(next->tick > tick + 5);
}

namespace {

void check_reload_exception(bool record_replay) {
  EnvConfig config = ce_config_for(ce_reload_exception_spec(), {"policy", "policy"}, TierSettings{});
  config.record_replay = record_replay;
  Env env(ce_pack(), config);
  SlotBuffers buffers(env);
  const StepResult* result = &env.reset(kCeReloadExceptionSeed, buffers.view());
  std::vector<CommandError> errors;
  while (true) {
    errors.insert(errors.end(), result->command_errors.begin(), result->command_errors.end());
    if (result->outcome.state != EpisodeState::Running) break;
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) {
      actions.push_back(ce_reload_exception_action(d.team, result->tick, buffers.mask(env, d.slot), env.schema()));
    }
    result = &env.step(actions, buffers.view());
  }
  REQUIRE(errors.size() == 1u);
  CHECK_EQ(errors.front().tick, kCeReloadExceptionTick);
  CHECK_EQ(errors.front().pawn, kCeReloadExceptionPawn);
  CHECK_EQ(errors.front().command, "reload");
  CHECK(errors.front().exception.find("killed as its busy stance was cancelled") != std::string::npos);
  CHECK(pawn_of(env, kCeReloadExceptionPawn).dead());
  CHECK(result->tick > kCeReloadExceptionTick);
  if (record_replay) {
    bool logged = false;
    for (const ReplayEvent& event : events_at(*env.replay(), kCeReloadExceptionTick)) {
      if (const auto* e = std::get_if<ReplayCommandError>(&event)) {
        logged = logged || (e->pawn == kCeReloadExceptionPawn);
      }
    }
    CHECK(logged);
  }
}

}  // namespace

TEST_CASE("env command errors: a reload logs the cancelled stance exception in the replay") {
  check_reload_exception(true);
}

TEST_CASE("env command errors: a reload logs the cancelled stance exception with replay recording off") {
  check_reload_exception(false);
}

TEST_CASE("env command errors: a stale reload recovers and the fight plays on") {
  // Set up the soak's stale reload. Lost Manipulation drops the queued gun.
  Env env(ce_pack(), ce_config_for(ce_rifles(), {"vanilla", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult& initial = env.reset(147, buffers.view());
  REQUIRE(initial.outcome.state == EpisodeState::Running);
  const int queued_tick = initial.tick;
  auto& sim = env.simulation();
  Pawn& pawn = *sim.world().pawns().front();
  const DataPack& pack = *ce_pack();
  Thing* gun = primary(pawn);
  REQUIRE(gun != nullptr);
  start_job(sim.world(), sim.ai(), pawn, make_job(sim.ai(), pack.get<JobDef>("Wait"), 10));
  pawn.ai.job_queue.push_back(
      {make_job(sim.ai(), pack.get<JobDef>("ReloadWeapon"), LocalTarget(&pawn), LocalTarget(gun)), {}});
  const HediffDef& missing = pack.get<HediffDef>("MissingBodyPart");
  for (const BodyPartRecord* part : health::body(pawn).all_parts) {
    if (part->custom_label == "left shoulder" || part->custom_label == "right shoulder") {
      health::add_hediff(sim.world(), pawn, missing, part);
    }
  }
  REQUIRE(!pawn.downed());
  REQUIRE(primary(pawn) == nullptr);
  REQUIRE(gun->spawned);
  REQUIRE(pawn.ai.job_queue.size() == 1u);
  // Ending the wait starts the queued reload. SetupToils recovers, and
  // the recovery wait is advanced to the one-tick posture wait.
  end_current_job(sim.world(), sim.ai(), pawn, JobCondition::InterruptForced);
  REQUIRE(pawn.ai.cur_job.has_value());
  CHECK_EQ(pawn.ai.cur_job->def->def_name, "Wait_MaintainPosture");
  CHECK_EQ(pawn.ai.cur_job->expiry_interval, 1);
  CHECK(pawn.ai.job_queue.empty());

  const StepResult& result = env.step({}, buffers.view());
  CHECK(result.outcome.state != EpisodeState::Running);
  CHECK(result.command_errors.empty());
  CHECK(result.tick > queued_tick);
}
