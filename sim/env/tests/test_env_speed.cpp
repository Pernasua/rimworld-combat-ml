// Speed of the Env on one thread, printed for the reports (no assertion; the
// playbook's sim_bench target is 60,000 ticks a second for a scripted 5
// against 5): whole episodes with scripted bots on both sides (ticks per
// second, bot decisions per second), and the policy path (steps per second,
// each building one observation, and ticks per second).

#include <chrono>
#include <cstdio>
#include <string>

#include "env_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

constexpr std::string_view kOpen5v5 = R"({
  "format": "rwsim-scenario-1",
  "name": "team_5v5_open",
  "map": {"generator": "open", "size": 60},
  "teams": [
    {"faction": "PlayerColony", "side": "west", "squads": [{"pawns": [
      {"kind": "Colonist", "weapon": "Gun_AssaultRifle"}, {"kind": "Colonist", "weapon": "Gun_AssaultRifle"},
      {"kind": "Colonist", "weapon": "Gun_AssaultRifle"}, {"kind": "Colonist", "weapon": "Gun_AssaultRifle"},
      {"kind": "Colonist", "weapon": "Gun_AssaultRifle"}], "lord": "none", "drafted": true}]},
    {"faction": "Pirate", "side": "east", "squads": [{"pawns": [
      {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"}, {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"},
      {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"}, {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"},
      {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"}], "lord": "assault_colony"}]}
  ]
})";

double seconds_since(std::chrono::steady_clock::time_point begin) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
}

void bots(std::string_view label, const scenario::ScenarioSpec& spec, const std::vector<std::string>& control,
          int episodes) {
  long ticks = 0;
  long events = 0;
  double seconds = 0.0;
  for (int i = 0; i < episodes; ++i) {
    Env env(world_test::vanilla_pack(), config_for(spec, control, TierSettings::high()));
    SlotBuffers buffers(env);
    env.reset(static_cast<std::uint64_t>(100 + i), buffers.view());
    const auto begin = std::chrono::steady_clock::now();
    const StepResult& result = env.step({}, buffers.view());
    seconds += seconds_since(begin);
    ticks += result.ticks_run;
    events += static_cast<long>(result.decision_events.size());
  }
  std::printf("speed: %-34s bots %-34s %2d episodes, %6ld ticks, %8.0f ticks/s, %7.0f decision events/s\n",
              std::string(label).c_str(), (control[0] + " vs " + control[1]).c_str(), episodes, ticks,
              static_cast<double>(ticks) / seconds, static_cast<double>(events) / seconds);
}

void policy(std::string_view label, const scenario::ScenarioSpec& spec, const std::vector<std::string>& control,
            int max_ticks) {
  Env env(world_test::vanilla_pack(), config_for(spec, control, TierSettings::high()));
  SlotBuffers buffers(env);
  const auto begin = std::chrono::steady_clock::now();
  const StepResult* result = &env.reset(7, buffers.view());
  long steps = 0;
  long decisions = 0;
  while (result->outcome.state == EpisodeState::Running && result->tick < max_ticks) {
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) {
      const std::span<const std::uint8_t> mask = buffers.mask(env, d.slot);
      const int attack = first_legal(mask, env.schema().attack_mask_offset, kMaxAttackOptions);
      actions.push_back(attack >= 0 ? Action{ActionKind::Attack, attack} : Action{ActionKind::Continue, -1});
    }
    decisions += static_cast<long>(actions.size());
    result = &env.step(actions, buffers.view());
    ++steps;
  }
  const double seconds = seconds_since(begin);
  std::printf("speed: %-34s policy %-32s %6ld steps, %6ld decisions, %5d ticks: %7.0f steps/s, %7.0f ticks/s\n",
              std::string(label).c_str(), (control[0] + " vs " + control[1]).c_str(), steps, decisions, result->tick,
              static_cast<double>(steps) / seconds, static_cast<double>(result->tick) / seconds);
}

}  // namespace

TEST_CASE("speed: scripted bots on both sides, 1v1, 5v5 and the killbox raid") {
  bots("1v1 duel_pistols", library_spec("duel_pistols"), {"bot:rush", "bot:range"}, 4);
  bots("5v5 open 60x60 rifles", spec_from(kOpen5v5), {"bot:focus", "bot:rush"}, 2);
  bots("5v5 open 60x60 rifles", spec_from(kOpen5v5), {"vanilla", "vanilla"}, 2);
  bots("8v5 raid_killbox_8v5", library_spec("raid_killbox_8v5"), {"bot:killbox_camper", "bot:deathball_focus"}, 1);
}

TEST_CASE("speed: the policy path, one observation per step") {
  policy("1v1 duel_pistols", library_spec("duel_pistols"), {"policy", "bot:hold"}, 3000);
  policy("5v5 open 60x60 rifles", spec_from(kOpen5v5), {"policy", "bot:focus"}, 1500);
  policy("8v5 raid_killbox_8v5 (raiders)", library_spec("raid_killbox_8v5"), {"bot:killbox_camper", "policy"}, 1500);
}
