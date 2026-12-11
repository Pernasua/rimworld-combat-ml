#include "rwsim/tools/bench.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>
#include <span>
#include <stdexcept>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/env/env.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/scenario/soak.hpp"

namespace rwsim::tools {

namespace {

using Clock = std::chrono::steady_clock;

double seconds_between(Clock::time_point begin, Clock::time_point end) {
  return std::chrono::duration<double>(end - begin).count();
}

std::string format(const char* pattern, auto... values) {
  char text[256];
  std::snprintf(text, sizeof text, pattern, values...);
  return text;
}

// A whole number with thousands separators.
std::string grouped(double value) {
  const long long whole = std::llround(value);
  std::string digits = std::to_string(whole < 0 ? -whole : whole);
  for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) digits.insert(static_cast<std::size_t>(i), ",");
  return (whole < 0 ? "-" : "") + digits;
}

BenchSpread spread_of(std::vector<double> values) {
  BenchSpread s;
  if (values.empty()) return s;
  std::ranges::sort(values);
  const std::size_t n = values.size();
  s.median = n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
  s.min = values.front();
  s.max = values.back();
  return s;
}

double rate(double count, double seconds) { return seconds > 0.0 ? count / seconds : 0.0; }

env::EnvConfig config_for(const scenario::ScenarioSpec& spec, const std::filesystem::path& data_dir,
                          const BenchCase& bench) {
  env::EnvConfig config;
  config.pack_set = spec.pack_set;
  config.scenario = spec;
  config.data_dir = data_dir;
  for (const std::string& control : bench.controls) {
    env::TeamConfig team;
    team.control = control;
    config.teams.push_back(team);
  }
  config.truncate_after_ticks = bench.mode == BenchMode::Policy ? bench.truncate_after_ticks : 0;
  config.observation_cache = bench.observation_cache;
  config.observation_schema = bench.observation_schema;
  return config;
}

BenchSample run_sim(const std::shared_ptr<const DataPack>& pack, const std::filesystem::path& data_dir,
                    const scenario::ScenarioSpec& spec, const BenchCase& bench) {
  BenchSample sample;
  for (int e = 0; e < bench.episodes; ++e) {
    const Clock::time_point begin = Clock::now();
    scenario::BuiltScenario built = scenario::make_simulation(pack, spec, static_cast<std::uint64_t>(e + 1), data_dir);
    const Clock::time_point built_at = Clock::now();
    int ticks = 0;
    while (!scenario::fight_decided(*built.sim, built.instance) && ticks < built.instance.timeout_ticks) {
      built.sim->tick();
      ++ticks;
    }
    const Clock::time_point ran_at = Clock::now();
    built.sim.reset();
    const Clock::time_point end = Clock::now();
    sample.build_seconds += seconds_between(begin, built_at) + seconds_between(ran_at, end);
    sample.run_seconds += seconds_between(built_at, ran_at);
    sample.ticks += ticks;
    ++sample.episodes;
  }
  return sample;
}

BenchSample run_env(const std::shared_ptr<const DataPack>& pack, const std::filesystem::path& data_dir,
                    const scenario::ScenarioSpec& spec, const BenchCase& bench) {
  env::Env env(pack, config_for(spec, data_dir, bench));
  const env::ObservationSchema& schema = env.schema();
  const auto slots = static_cast<std::size_t>(env.max_decisions());
  std::vector<float> features(static_cast<std::size_t>(schema.feature_size) * slots);
  std::vector<std::uint8_t> token_mask(static_cast<std::size_t>(schema.token_mask_size) * slots);
  std::vector<std::uint8_t> action_mask(static_cast<std::size_t>(schema.action_mask_size) * slots);
  const env::DecisionBuffers buffers{features, token_mask, action_mask};
  const bool policy = bench.mode == BenchMode::Policy;
  BenchSample sample;
  for (int e = 0; e < bench.episodes; ++e) {
    const auto seed = static_cast<std::uint64_t>(e + 1);
    SeededRand rand(static_cast<std::int32_t>(seed));
    const Clock::time_point begin = Clock::now();
    const env::StepResult* result = &env.reset(seed, buffers);
    const Clock::time_point reset_at = Clock::now();
    sample.ticks += result->ticks_run;
    std::vector<env::Action> actions;
    while (result->outcome.state == env::EpisodeState::Running) {
      actions.clear();
      for (const env::DecisionRequest& d : result->decisions) {
        const std::size_t size = static_cast<std::size_t>(schema.action_mask_size);
        const std::span<const std::uint8_t> mask =
            std::span<const std::uint8_t>(action_mask).subspan(static_cast<std::size_t>(d.slot) * size, size);
        actions.push_back(env::sample_legal_action(rand, mask, schema));
      }
      sample.decisions += static_cast<std::int64_t>(actions.size());
      result = &env.step(actions, buffers);
      sample.ticks += result->ticks_run;
      sample.steps += policy ? 1 : 0;
    }
    const Clock::time_point end = Clock::now();
    sample.build_seconds += seconds_between(begin, reset_at);
    sample.run_seconds += seconds_between(reset_at, end);
    ++sample.episodes;
  }
  return sample;
}

void check_case(const BenchCase& bench, int warmup, int repeats) {
  const std::string label = "bench case " + bench.fight + " " + std::string(bench_mode_name(bench.mode));
  if (warmup < 0 || repeats < 1 || bench.episodes < 1) {
    throw std::invalid_argument(label + ": needs at least one repetition and one episode");
  }
  const auto policies = std::ranges::count(bench.controls, std::string("policy"));
  if (bench.mode == BenchMode::Sim && !bench.controls.empty()) {
    throw std::invalid_argument(label + ": the pure simulation runs the vanilla AI and takes no controls");
  }
  if (bench.mode == BenchMode::Env && policies != 0) {
    throw std::invalid_argument(label + ": env mode runs bots and the vanilla AI; the policy is policy mode");
  }
  if (bench.mode == BenchMode::Policy && policies != 1) {
    throw std::invalid_argument(label + ": policy mode needs exactly one policy team");
  }
}

}  // namespace

std::string_view bench_mode_name(BenchMode mode) {
  switch (mode) {
    case BenchMode::Sim: return "sim";
    case BenchMode::Env: return "env";
    case BenchMode::Policy: return "policy";
  }
  return "";
}

BenchMode parse_bench_mode(std::string_view name) {
  for (const BenchMode mode : {BenchMode::Sim, BenchMode::Env, BenchMode::Policy}) {
    if (bench_mode_name(mode) == name) return mode;
  }
  throw std::invalid_argument("unknown bench mode \"" + std::string(name) + "\"; expected sim, env or policy");
}

BenchSpread BenchResult::ticks_per_second() const {
  std::vector<double> values;
  for (const BenchSample& s : samples) values.push_back(rate(static_cast<double>(s.ticks), s.run_seconds));
  return spread_of(std::move(values));
}

BenchSpread BenchResult::episodes_per_second() const {
  std::vector<double> values;
  for (const BenchSample& s : samples) values.push_back(rate(s.episodes, s.build_seconds + s.run_seconds));
  return spread_of(std::move(values));
}

BenchSpread BenchResult::steps_per_second() const {
  std::vector<double> values;
  for (const BenchSample& s : samples) values.push_back(rate(static_cast<double>(s.steps), s.run_seconds));
  return spread_of(std::move(values));
}

std::vector<BenchCase> default_bench_cases() {
  using enum BenchMode;
  constexpr int kPolicyTicks = 3000;
  return {
      {"1v1", "duel_pistols", Sim, {}, 32, 0},
      {"1v1", "duel_pistols", Env, {"vanilla", "vanilla"}, 32, 0},
      {"1v1", "duel_pistols", Env, {"bot:rush", "bot:range"}, 32, 0},
      {"1v1", "duel_pistols", Policy, {"policy", "bot:range"}, 8, kPolicyTicks},
      {"5v5", "bench_5v5_open", Sim, {}, 16, 0},
      {"5v5", "bench_5v5_open", Env, {"vanilla", "vanilla"}, 16, 0},
      {"5v5", "bench_5v5_open", Env, {"bot:focus", "bot:rush"}, 16, 0},
      {"5v5", "bench_5v5_open", Policy, {"policy", "bot:rush"}, 4, kPolicyTicks},
      {"killbox", "raid_killbox_8v5", Sim, {}, 8, 0},
      {"killbox", "raid_killbox_8v5", Env, {"vanilla", "vanilla"}, 8, 0},
      {"killbox", "raid_killbox_8v5", Env, {"bot:killbox_camper", "bot:deathball_focus"}, 4, 0},
      {"killbox", "raid_killbox_8v5", Policy, {"bot:killbox_camper", "policy"}, 2, kPolicyTicks},
      {"full_suite", "squad_4v4_full_suite", Sim, {}, 8, 0},
      {"full_suite", "squad_4v4_full_suite", Env, {"vanilla", "vanilla"}, 8, 0},
      {"full_suite", "squad_4v4_full_suite", Policy, {"policy", "vanilla"}, 4, kPolicyTicks},
      {"full_suite", "raid_killbox_full_suite", Sim, {}, 4, 0},
      {"full_suite", "raid_killbox_full_suite", Env, {"vanilla", "vanilla"}, 4, 0},
      {"full_suite", "raid_killbox_full_suite", Policy, {"vanilla", "policy"}, 2, kPolicyTicks},
      {"raids", "raid_walls_outlanders", Sim, {}, 4, 0},
      {"raids", "raid_walls_outlanders", Env, {"vanilla", "vanilla"}, 4, 0},
      {"raids", "raid_walls_outlanders", Policy, {"policy", "vanilla"}, 2, kPolicyTicks},
      {"raids", "raid_killbox_tribals", Sim, {}, 4, 0},
      {"raids", "raid_killbox_tribals", Env, {"vanilla", "vanilla"}, 4, 0},
      {"raids", "raid_killbox_tribals", Policy, {"policy", "vanilla"}, 2, kPolicyTicks},
      {"raids", "raid_bunker_imperials", Sim, {}, 4, 0},
      {"raids", "raid_bunker_imperials", Env, {"vanilla", "vanilla"}, 4, 0},
      {"raids", "raid_bunker_imperials", Policy, {"policy", "vanilla"}, 2, kPolicyTicks},
      {"ce", "ce_duel_cover", Sim, {}, 16, 0},
      {"ce", "ce_duel_cover", Env, {"vanilla", "vanilla"}, 16, 0},
      {"ce", "ce_duel_cover", Policy, {"policy", "vanilla"}, 8, kPolicyTicks},
      {"ce", "ce_squad_4v4_fireteam", Sim, {}, 8, 0},
      {"ce", "ce_squad_4v4_fireteam", Env, {"vanilla", "vanilla"}, 8, 0},
      {"ce", "ce_squad_4v4_fireteam", Policy, {"policy", "vanilla"}, 4, kPolicyTicks},
      {"ce", "ce_raid_embrasure_bunker", Sim, {}, 4, 0},
      {"ce", "ce_raid_embrasure_bunker", Env, {"vanilla", "vanilla"}, 4, 0},
      {"ce", "ce_raid_embrasure_bunker", Policy, {"policy", "vanilla"}, 2, kPolicyTicks},
      {"ce", "ce_raid_full_suite", Sim, {}, 4, 0},
      {"ce", "ce_raid_full_suite", Env, {"vanilla", "vanilla"}, 4, 0},
      {"ce", "ce_raid_full_suite", Policy, {"vanilla", "policy"}, 2, kPolicyTicks},
      {"orbital", "raid_orbital_ebon_hawk", Sim, {}, 2, 0},
      {"orbital", "raid_orbital_ebon_hawk", Policy, {"policy", "vanilla"}, 2, kPolicyTicks, true, "v4_space"},
      {"orbital", "ce_raid_orbital_ebon_hawk", Sim, {}, 2, 0},
      {"orbital", "ce_raid_orbital_ebon_hawk", Policy, {"policy", "vanilla"}, 2, kPolicyTicks, true, "v4_ce_space"},
  };
}

std::filesystem::path bench_scenario_path(const std::filesystem::path& data_dir, const BenchCase& bench) {
  return data_dir / "scenarios" / (bench.scenario + ".json");
}

BenchResult run_bench_case(std::shared_ptr<const DataPack> pack, const std::filesystem::path& data_dir,
                           const BenchCase& bench, int warmup, int repeats) {
  check_case(bench, warmup, repeats);
  const scenario::ScenarioSpec spec = scenario::load_scenario_file(bench_scenario_path(data_dir, bench), *pack);
  BenchResult result{bench, warmup, {}};
  std::optional<BenchSample> first;
  for (int r = 0; r < warmup + repeats; ++r) {
    const BenchSample sample =
        bench.mode == BenchMode::Sim ? run_sim(pack, data_dir, spec, bench) : run_env(pack, data_dir, spec, bench);
    if (!first) first = sample;
    if (sample.ticks != first->ticks || sample.steps != first->steps || sample.decisions != first->decisions) {
      throw std::logic_error("bench case " + bench.fight + " " + std::string(bench_mode_name(bench.mode)) +
                             ": a repetition ran other work than the first (" + std::to_string(sample.ticks) +
                             " ticks against " + std::to_string(first->ticks) + "): the fights are not deterministic");
    }
    if (r >= warmup) result.samples.push_back(sample);
  }
  return result;
}

std::string bench_table(const std::vector<BenchResult>& results) {
  std::string out =
      "| Fight | Mode | Controls | Episodes | Ticks | Ticks/s (median) | Spread | Episodes/s | Policy steps/s |\n"
      "| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |\n";
  for (const BenchResult& r : results) {
    std::string controls;
    for (const std::string& c : r.bench.controls) controls += (controls.empty() ? "" : " vs ") + c;
    if (r.bench.mode == BenchMode::Sim) controls = "vanilla AI";
    if (r.bench.mode == BenchMode::Policy) controls += format(", truncated at %d", r.bench.truncate_after_ticks);
    if (r.bench.mode != BenchMode::Sim && !r.bench.observation_cache) controls += ", observation cache off";
    const BenchSpread ticks = r.ticks_per_second();
    const double spread = ticks.median > 0.0 ? 100.0 * (ticks.max - ticks.min) / ticks.median : 0.0;
    const std::int64_t work = r.samples.empty() ? 0 : r.samples.front().ticks;
    out += "| " + r.bench.fight + " " + r.bench.scenario + " | " + std::string(bench_mode_name(r.bench.mode)) + " | " +
           controls + " | " + std::to_string(r.bench.episodes) + " | " + grouped(static_cast<double>(work)) + " | " +
           grouped(ticks.median) + " | " + format("%.1f%%", spread) + " | " +
           format("%.1f", r.episodes_per_second().median) + " | " +
           (r.bench.mode == BenchMode::Policy ? grouped(r.steps_per_second().median) : std::string("-")) + " |\n";
  }
  return out;
}

}  // namespace rwsim::tools
