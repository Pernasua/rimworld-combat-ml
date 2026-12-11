#include "rwsim/tools/fight_runner.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/core/io.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/env/replay.hpp"
#include "rwsim/scenario/scenario_spec.hpp"

namespace rwsim::tools {

namespace {

std::string format(const char* pattern, auto... values) {
  char text[256];
  std::snprintf(text, sizeof text, pattern, values...);
  return text;
}

std::string rate_text(const env::WinRate& w) {
  if (w.episodes == 0) return "-";
  return format("%d of %d, %.1f%% [%.1f, %.1f]", w.wins, w.episodes, 100.0 * w.rate, 100.0 * w.low, 100.0 * w.high);
}

}  // namespace

env::EnvConfig resolve_config(const DataPack& pack, env::EnvConfig config) {
  if (!config.scenario_file.empty()) {
    std::filesystem::path file = config.scenario_file;
    if (file.is_relative()) file = config.data_dir / file;
    config.scenario = scenario::load_scenario_file(file, pack);
    config.scenario_file.clear();
  }
  if (config.teams.size() > config.scenario.teams.size()) {
    throw std::invalid_argument("the config has more teams than the scenario's " +
                                std::to_string(config.scenario.teams.size()));
  }
  config.teams.resize(config.scenario.teams.size());
  return config;
}

void set_team_control(env::EnvConfig& config, std::size_t team, const std::string& control) {
  if (team >= config.scenario.teams.size()) {
    throw std::invalid_argument("team " + std::to_string(team) + ": the scenario " + config.scenario.name + " has " +
                                std::to_string(config.scenario.teams.size()) + " teams");
  }
  if (config.teams.size() <= team) config.teams.resize(team + 1);
  config.teams[team].control = control;
  config.teams[team].squad_control.clear();
}

std::vector<std::string> team_controllers(const env::EnvConfig& config) {
  std::vector<std::string> out;
  for (std::size_t t = 0; t < config.scenario.teams.size(); ++t) {
    std::string joined;
    bool same = true;
    const std::string* first = nullptr;
    for (std::size_t s = 0; s < config.scenario.teams[t].squads.size(); ++s) {
      const std::string& control = env::squad_control(config, t, s);
      if (env::parse_squad_control(control).kind == env::ControllerKind::Policy) {
        throw std::invalid_argument("team " + std::to_string(t) + " squad " + std::to_string(s) +
                                    " is under the policy, which the C++ tools cannot run: its decisions need a "
                                    "trainer to answer them (python/rwsim)");
      }
      same = same && (first == nullptr || *first == control);
      if (first == nullptr) first = &control;
      joined += (joined.empty() ? "" : "+") + control;
    }
    out.push_back(same && first != nullptr ? *first : joined);
  }
  return out;
}

std::string replay_file_name(std::string_view scenario, std::uint64_t seed, bool mirrored) {
  return std::string(scenario) + "-s" + std::to_string(seed) + (mirrored ? "-mirrored" : "") + ".replay.json";
}

env::EvalEpisode play_fight(env::Env& env, std::uint64_t seed, bool mirrored,
                            const std::vector<std::string>& controllers, const std::filesystem::path& replay_path) {
  const env::ObservationSchema& schema = env.schema();
  const auto slots = static_cast<std::size_t>(env.max_decisions());
  std::vector<float> features(static_cast<std::size_t>(schema.feature_size) * slots);
  std::vector<std::uint8_t> token_mask(static_cast<std::size_t>(schema.token_mask_size) * slots);
  std::vector<std::uint8_t> action_mask(static_cast<std::size_t>(schema.action_mask_size) * slots);
  const env::DecisionBuffers buffers{features, token_mask, action_mask};
  const env::StepResult* result = &env.reset(seed, buffers);
  while (result->outcome.state == env::EpisodeState::Running) {
    if (!result->decisions.empty()) throw std::logic_error("a policy decision in a fight without a policy");
    result = &env.step({}, buffers);
  }
  if (!replay_path.empty()) {
    if (env.replay() == nullptr) throw std::logic_error("play_fight: the Env does not record replays");
    io::write_file(replay_path, env::replay_to_json(*env.replay()).dump());
  }
  return env::eval_episode(env, seed, mirrored, controllers);
}

env::EvalReport run_fights(std::shared_ptr<const DataPack> pack, const FightRun& run) {
  env::EnvConfig config = resolve_config(*pack, run.config);
  config.record_replay = !run.replay_dir.empty();
  config.record_observations = false;
  const std::vector<std::string> controllers = team_controllers(config);
  std::vector<std::uint64_t> seeds = run.seeds;
  if (seeds.empty()) seeds.push_back(config.seed.value_or(config.scenario.options.seed));
  const std::string name = config.scenario.name;
  env::Env env(std::move(pack), std::move(config));
  env::EvalReport report;
  for (const std::uint64_t seed : seeds) {
    const std::filesystem::path replay =
        run.replay_dir.empty() ? std::filesystem::path() : run.replay_dir / replay_file_name(name, seed, false);
    env::EvalEpisode episode = play_fight(env, seed, false, controllers, replay);
    if (report.team_roles.empty()) report = env::eval_report_for(env);
    report.episodes.push_back(std::move(episode));
  }
  report.seeds = std::move(seeds);
  return report;
}

std::string format_report(const env::EvalReport& report, bool episodes) {
  const env::EvalSummary summary = env::summarize(report);
  std::string out;
  std::string roles;
  for (const std::string& role : report.team_roles) roles += (roles.empty() ? "" : " vs ") + role;
  const std::string name = report.scenario.is_object() && report.scenario.find("name") != nullptr
                               ? report.scenario.at("name").as_string()
                               : std::string("scenario");
  out += name + " (" + roles + (report.assault_only ? ", assault only" : "") + "): " +
         std::to_string(summary.episodes) + " episodes\n";
  if (episodes) {
    for (const env::EvalEpisode& e : report.episodes) {
      std::string teams;
      std::string shots;
      std::string damage;
      for (std::size_t t = 0; t < e.controllers.size(); ++t) {
        const std::string result =
            t < e.outcome.teams.size() ? std::string(env::team_result_name(e.outcome.teams[t])) : "?";
        teams += (t == 0 ? "" : ", ") + format("team %zu ", t) + e.controllers[t] + " " + result;
        if (t < e.stats.teams.size()) {
          shots += (t == 0 ? "" : " ") + std::to_string(e.stats.teams[t].shots);
          damage += (t == 0 ? "" : " ") + format("%.1f", static_cast<double>(e.stats.teams[t].damage_dealt));
        }
      }
      out += format("  seed %llu%s: ", static_cast<unsigned long long>(e.seed), e.mirrored ? " mirrored" : "") + teams +
             "; " + std::string(env::end_reason_name(e.outcome.reason)) +
             format(" at tick %d (%d ticks)", e.outcome.end_tick, e.outcome.end_tick - e.start_tick) +
             "; shots " + shots + "; damage " + damage + "\n";
    }
  }
  out += format("timeouts %.1f%%, mean length %.0f ticks, mean ticks to the first shot %.0f\n",
                100.0 * summary.timeout_rate, summary.mean_length_ticks, summary.mean_ticks_to_first_shot);
  std::string header = "| controller | wins overall [95% CI] |";
  std::string rule = "| --- | --- |";
  for (std::size_t t = 0; t < report.team_roles.size(); ++t) {
    header += format(" as team %zu (", t) + report.team_roles[t] + ") |";
    rule += " --- |";
  }
  out += header + " shots/pawn-min | damage/pawn-min |\n" + rule + " ---: | ---: |\n";
  for (const env::ControllerSummary& c : summary.controllers) {
    std::string row = "| " + c.controller + " | " + rate_text(c.overall) + " |";
    for (std::size_t t = 0; t < report.team_roles.size(); ++t) {
      row += " " + (t < c.by_team.size() ? rate_text(c.by_team[t]) : std::string("-")) + " |";
    }
    out += row + format(" %.2f | %.2f |\n", c.shots_per_pawn_minute, c.damage_per_pawn_minute);
  }
  return out;
}

}  // namespace rwsim::tools
