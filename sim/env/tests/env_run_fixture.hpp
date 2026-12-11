#pragma once

// Shared setup for the tests that run fights through the Env: library
// scenarios with their squads' control overridden, the caller's decision
// buffers, and helpers that answer every policy decision and count events.

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../../world/tests/world_fixture.hpp"
#include "rwsim/env/env.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/world/pawn.hpp"

namespace rwsim::env_test {

inline std::string data_dir() { return test::source_path("data"); }

inline scenario::ScenarioSpec library_spec(std::string_view name) {
  return scenario::load_scenario_file(test::source_path("data/scenarios/" + std::string(name) + ".json"),
                                      *world_test::vanilla_pack());
}

// A config for the scenario with each team's squads under the given control
// ("vanilla", "policy" or "bot:<name>"; one entry per team applies to all its
// squads) and tier.
inline env::EnvConfig config_for(const scenario::ScenarioSpec& spec, const std::vector<std::string>& team_control,
                                 const env::TierSettings& tier = env::TierSettings::unshackled()) {
  env::EnvConfig config;
  config.scenario = spec;
  config.data_dir = data_dir();
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    env::TeamConfig team;
    team.tier = tier;
    const std::string control = t < team_control.size() ? team_control[t] : "vanilla";
    team.squad_control.assign(spec.teams[t].squads.size(), control);
    config.teams.push_back(team);
  }
  return config;
}

// Buffers for every slot of an Env.
struct SlotBuffers {
  std::vector<float> features;
  std::vector<std::uint8_t> token_mask;
  std::vector<std::uint8_t> action_mask;

  explicit SlotBuffers(const env::Env& env)
      : features(static_cast<std::size_t>(env.schema().feature_size * env.max_decisions())),
        token_mask(static_cast<std::size_t>(env.schema().token_mask_size * env.max_decisions())),
        action_mask(static_cast<std::size_t>(env.schema().action_mask_size * env.max_decisions())) {}
  env::DecisionBuffers view() { return {features, token_mask, action_mask}; }

  // The action mask of a slot's decision.
  std::span<const std::uint8_t> mask(const env::Env& env, int slot) const {
    const std::size_t size = static_cast<std::size_t>(env.schema().action_mask_size);
    return std::span<const std::uint8_t>(action_mask).subspan(static_cast<std::size_t>(slot) * size, size);
  }
};

inline Pawn& pawn_of(env::Env& env, ThingId id) { return *as_pawn(*env.simulation().world().find(id)); }

// The longest run of consecutive ticks on which one moving pawn of a fight
// made a new path request. In the game only a path started anew on each tick
// does that: TrySetNewPathRequest keeps a pending request, and a request needs
// two path finder ticks to become ready, so a pawn whose request is replaced
// on every tick never moves again (Pawn_PathFollower). The fight runs from
// the seed to its end or max_ticks, with no decision answered.
struct RequestRun {
  int ticks = 0;
  ThingId pawn = kNoThing;
  int last_tick = 0;
  int fight_ticks = 0;
};

inline RequestRun longest_request_run(env::Env& env, std::uint64_t seed, int max_ticks) {
  SlotBuffers buffers(env);
  const env::StepResult* result = &env.reset(seed, buffers.view());
  std::map<ThingId, int> run;
  RequestRun longest;
  while (result->outcome.state == env::EpisodeState::Running && result->tick < max_ticks) {
    result = &env.step({}, buffers.view(), 1);
    ++longest.fight_ticks;
    const World& world = env.simulation().world();
    for (const Pawn* pawn : world.pawns()) {
      const std::optional<PathRequestState>& request = pawn->pather.cur_path_request;
      const bool made_now =
          pawn->spawned && pawn->pather.moving && request.has_value() && request->tick_created == world.tick();
      int& count = run[pawn->id];
      count = made_now ? count + 1 : 0;
      if (count > longest.ticks) {
        longest.ticks = count;
        longest.pawn = pawn->id;
        longest.last_tick = world.tick();
      }
    }
  }
  return longest;
}

// A scenario from an rwsim-scenario-1 document.
inline scenario::ScenarioSpec spec_from(std::string_view json) {
  return scenario::ScenarioSpec::from_json(Json::parse(json), *world_test::vanilla_pack());
}

// The colonist's seat for the tests that need a player pawn (orders, the
// leash, a colonist downed rather than killed): a drafted colonist with a
// revolver on the west edge of an open 40 x 40 arena against a mercenary
// gunner with a revolver assaulting from the east. The library's skirmishes
// pit two raider factions (docs/scenario.md "Balance").
inline scenario::ScenarioSpec colonist_duel() {
  return spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "colonist_duel",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_Revolver"}], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}
    ]
  })");
}

// Two drafted colonists (an assault rifle and a pump shotgun) on the west of
// a 50 x 50 walls_and_doors arena against two mercenary gunners with the same
// guns assaulting from the east.
inline scenario::ScenarioSpec colonist_squads() {
  return spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "colonist_squads",
    "map": {"generator": "walls_and_doors", "size": 50},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_AssaultRifle"},
                   {"kind": "Colonist", "weapon": "Gun_PumpShotgun"}], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"},
                   {"kind": "Mercenary_Gunner", "weapon": "Gun_PumpShotgun"}], "lord": "assault_colony"}]}
    ]
  })");
}

// A column of a row of a family in a slot's observation, by field name.
inline float slot_feature(const env::Env& env, const SlotBuffers& buffers, int slot, std::string_view family, int row,
                          std::string_view field, int column = 0) {
  const env::ObservationSchema& schema = env.schema();
  const env::TokenFamily& f = schema.family(family);
  const std::size_t base = static_cast<std::size_t>(slot) * static_cast<std::size_t>(schema.feature_size);
  return buffers.features[base + static_cast<std::size_t>(f.feature_offset + row * f.width + f.field(field).offset + column)];
}

// The first legal option of a mask part, -1 for none.
inline int first_legal(std::span<const std::uint8_t> mask, int offset, int count) {
  for (int i = 0; i < count; ++i) {
    if (mask[static_cast<std::size_t>(offset + i)] != 0) return i;
  }
  return -1;
}

// The pawns of a team in participant order.
inline std::vector<ThingId> team_pawns(const env::Env& env, int team) {
  std::vector<ThingId> pawns;
  for (const env::Participant& p : env.episode().teams[static_cast<std::size_t>(team)].participants) {
    pawns.push_back(p.pawn);
  }
  return pawns;
}

// Everything a run gave.
struct RunLog {
  std::vector<env::RewardEvent> rewards;
  std::vector<env::DecisionEventRecord> events;
  std::vector<std::pair<int, ThingId>> decisions;
  std::vector<std::uint64_t> hashes;
  int steps = 0;
  env::Outcome outcome;
};

using Policy = std::function<env::Action(env::Env&, const env::DecisionRequest&, SlotBuffers&)>;

inline env::Action continue_action(env::Env&, const env::DecisionRequest&, SlotBuffers&) {
  return {env::ActionKind::Continue, -1};
}

// A policy that reads only its mask: the first legal shot, else every third
// tick a Move to the first legal candidate after the current cell, else
// Continue.
inline env::Action scripted_policy(env::Env& env, const env::DecisionRequest& d, SlotBuffers& buffers) {
  const std::span<const std::uint8_t> mask = buffers.mask(env, d.slot);
  const env::ObservationSchema& schema = env.schema();
  for (int target = 0; target < env::kAttackTargetSlots; ++target) {
    const int option = env::attack_option(target, env::kVerbSlotPrimary);
    if (mask[static_cast<std::size_t>(schema.attack_mask_offset + option)] != 0) {
      return {env::ActionKind::Attack, option};
    }
  }
  if (env.simulation().world().tick() % 3 == 0) {
    const int move = first_legal(mask, schema.move_mask_offset + 1, env::kMaxCandidates - 1);
    if (move >= 0) return {env::ActionKind::Move, move + 1};
  }
  return {env::ActionKind::Continue, -1};
}

inline void absorb(RunLog& log, const env::StepResult& result) {
  log.rewards.insert(log.rewards.end(), result.rewards.begin(), result.rewards.end());
  log.events.insert(log.events.end(), result.decision_events.begin(), result.decision_events.end());
  for (const env::DecisionRequest& d : result.decisions) log.decisions.emplace_back(result.tick, d.pawn);
  log.outcome = result.outcome;
}

// Runs an episode to its end (or the step limit), answering every policy
// decision with the policy, recording the state hash after each step.
inline RunLog run_episode(env::Env& env, std::uint64_t seed, const Policy& policy = continue_action,
                          int max_steps = 100000) {
  SlotBuffers buffers(env);
  RunLog log;
  const env::StepResult* result = &env.reset(seed, buffers.view());
  absorb(log, *result);
  while (result->outcome.state == env::EpisodeState::Running && log.steps < max_steps) {
    std::vector<env::Action> actions;
    for (const env::DecisionRequest& d : result->decisions) actions.push_back(policy(env, d, buffers));
    result = &env.step(actions, buffers.view());
    absorb(log, *result);
    log.hashes.push_back(env.simulation().state_hash());
    ++log.steps;
  }
  return log;
}

inline float reward_sum(const RunLog& log, ThingId pawn, env::RewardComponent component) {
  float sum = 0.0f;
  for (const env::RewardEvent& e : log.rewards) {
    if (e.pawn == pawn && e.component == component) sum += e.value;
  }
  return sum;
}

inline int reward_count(const RunLog& log, env::RewardComponent component) {
  int count = 0;
  for (const env::RewardEvent& e : log.rewards) count += e.component == component ? 1 : 0;
  return count;
}

}  // namespace rwsim::env_test
