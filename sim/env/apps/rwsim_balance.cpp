// The balance runner (docs/scenario.md "Balance"): runs library scenarios, or
// scenario files, over a seed range through the Env with every squad under
// the vanilla AI (or the controls given), each fight to the episode's own
// outcome (outcome.hpp: elimination, the colony damage that makes a raid
// leave, the timeout), and prints per scenario how often each team won with a
// 95% Wilson score interval, how the fights ended, and, for two teams, the
// first team's share of the fights one team won. DESIGN.md wants a mirrored
// skirmish to split evenly and a raid's strength set so wins stay near even.
//
// Usage: rwsim_balance [--seeds N] [--first-seed S] [--only NAME[,NAME...]]
//                      [--file PATH]... [--control C[,C...]] [--data DIR]
//                      [--pack FILE] [--verbose]
// NAME is a library scenario, the vanilla library's or the Combat Extended
// library's; --file adds a scenario file (repeatable).
// --control gives each team's squads, in team order, "vanilla" or
// "bot:<name>"; teams beyond the list keep the scenario's control.
// --pack is the vanilla pack (default <data>/packs/vanilla.json); each
// scenario runs on the pack set it names, its mod packs read from that
// pack's folder, each set loaded once.
// --verbose prints each fight's result. Exits 1 when any fight threw.

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/env/env.hpp"
#include "rwsim/scenario/scenario_spec.hpp"

using namespace rwsim;
using namespace rwsim::env;

namespace {

struct Options {
  int seeds = 200;
  std::uint64_t first_seed = 1;
  std::vector<std::string> only;
  std::vector<std::filesystem::path> files;
  std::vector<std::string> control;
  std::filesystem::path data_dir = std::filesystem::path(RWSIM_SOURCE_DIR) / "data";
  std::filesystem::path pack;
  bool verbose = false;
};

struct Fight {
  std::string label;
  std::shared_ptr<const DataPack> pack;
  scenario::ScenarioSpec spec;
};

struct Summary {
  int fights = 0;
  int throws = 0;
  std::vector<int> wins;
  int no_winner = 0;
  std::map<std::string, int> ends;
  std::map<std::string, int> causes;
  long long ticks = 0;
  double seconds = 0.0;
};

std::vector<std::string> split(std::string_view text) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t comma = text.find(',', start);
    const std::size_t end = comma == std::string_view::npos ? text.size() : comma;
    if (end > start) out.emplace_back(text.substr(start, end - start));
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return out;
}

[[noreturn]] void usage(const char* message) {
  std::fprintf(stderr, "rwsim_balance: %s\n", message);
  std::fprintf(stderr,
               "usage: rwsim_balance [--seeds N] [--first-seed S] [--only NAME[,NAME...]] [--file PATH]... "
               "[--control C[,C...]] [--data DIR] [--pack FILE] [--verbose]\n");
  std::exit(2);
}

Options parse(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const auto value = [&]() -> std::string_view {
      if (i + 1 >= argc) usage("missing value");
      return argv[++i];
    };
    if (arg == "--seeds") {
      options.seeds = std::stoi(std::string(value()));
    } else if (arg == "--first-seed") {
      options.first_seed = std::stoull(std::string(value()));
    } else if (arg == "--only") {
      options.only = split(value());
    } else if (arg == "--file") {
      options.files.emplace_back(value());
    } else if (arg == "--control") {
      options.control = split(value());
    } else if (arg == "--data") {
      options.data_dir = value();
    } else if (arg == "--pack") {
      options.pack = value();
    } else if (arg == "--verbose") {
      options.verbose = true;
    } else {
      usage("unknown argument");
    }
  }
  if (options.seeds < 1) usage("--seeds must be at least 1");
  for (const std::string& control : options.control) {
    // A policy squad would wait for actions this runner cannot give.
    if (control != "vanilla" && !control.starts_with("bot:")) usage("--control takes vanilla or bot:<name>");
  }
  if (options.pack.empty()) options.pack = options.data_dir / "packs" / "vanilla.json";
  return options;
}

// The scenario file on the pack set it names.
Fight fight_of(std::string label, const std::filesystem::path& path, PackSetCache& packs) {
  const std::shared_ptr<const DataPack> pack = packs.get(scenario::scenario_file_pack_set(path).mod_packs);
  return {std::move(label), pack, scenario::load_scenario_file(path, *pack)};
}

std::vector<Fight> fights_for(const Options& options, PackSetCache& packs) {
  std::vector<Fight> fights;
  const bool library = options.files.empty() || !options.only.empty();
  for (const std::string_view name : scenario::library_scenarios()) {
    if (!library) break;
    bool wanted = options.only.empty();
    for (const std::string& only : options.only) wanted = wanted || only == name;
    if (!wanted) continue;
    fights.push_back(
        fight_of(std::string(name), options.data_dir / "scenarios" / (std::string(name) + ".json"), packs));
  }
  for (const std::filesystem::path& file : options.files) fights.push_back(fight_of(file.stem().string(), file, packs));
  if (fights.empty()) usage("no scenario matches --only");
  return fights;
}

EnvConfig config_for(const Options& options, const scenario::ScenarioSpec& spec) {
  EnvConfig config;
  config.pack_set = spec.pack_set;
  config.scenario = spec;
  config.data_dir = options.data_dir;
  for (std::size_t t = 0; t < spec.teams.size() && t < options.control.size(); ++t) {
    TeamConfig team;
    team.squad_control.assign(spec.teams[t].squads.size(), options.control[t]);
    config.teams.push_back(team);
  }
  return config;
}

// The 95% Wilson score interval of k successes in n trials, in percent.
std::pair<double, double> wilson(int k, int n) {
  constexpr double z = 1.959964;
  const double p = static_cast<double>(k) / n;
  const double z2n = z * z / n;
  const double center = (p + z2n / 2.0) / (1.0 + z2n);
  const double half = z * std::sqrt(p * (1.0 - p) / n + z2n / (4.0 * n)) / (1.0 + z2n);
  return {100.0 * (center - half), 100.0 * (center + half)};
}

std::string share(int k, int n) {
  if (n == 0) return "-";
  const auto [low, high] = wilson(k, n);
  char text[96];
  std::snprintf(text, sizeof text, "%d of %d = %.1f%% [%.1f, %.1f]", k, n, 100.0 * k / n, low, high);
  return text;
}

std::string role_name(TeamRole role) {
  switch (role) {
    case TeamRole::Attacker: return "attacker";
    case TeamRole::Defender: return "defender";
    case TeamRole::Skirmisher: return "skirmisher";
  }
  return "";
}

std::string cause_of(std::string_view message) {
  std::string cause;
  bool in_number = false;
  for (const char c : message) {
    const bool digit = c >= '0' && c <= '9';
    if (digit && !in_number) cause += '#';
    if (!digit) cause += c;
    in_number = digit;
  }
  return cause;
}

}  // namespace

int main(int argc, char** argv) {
  const Options options = parse(argc, argv);
  PackSetCache packs(options.pack);
  const std::vector<Fight> fights = fights_for(options, packs);
  using Clock = std::chrono::steady_clock;

  int throws = 0;
  for (const Fight& fight : fights) {
    Summary summary;
    summary.wins.assign(fight.spec.teams.size(), 0);
    std::vector<std::string> teams;
    for (int s = 0; s < options.seeds; ++s) {
      const std::uint64_t seed = options.first_seed + static_cast<std::uint64_t>(s);
      ++summary.fights;
      const Clock::time_point start = Clock::now();
      int tick = -1;
      try {
        Env env(fight.pack, config_for(options, fight.spec));
        const ObservationSchema& schema = env.schema();
        const auto slots = static_cast<std::size_t>(env.max_decisions());
        std::vector<float> features(static_cast<std::size_t>(schema.feature_size) * slots);
        std::vector<std::uint8_t> token_mask(static_cast<std::size_t>(schema.token_mask_size) * slots);
        std::vector<std::uint8_t> action_mask(static_cast<std::size_t>(schema.action_mask_size) * slots);
        const DecisionBuffers buffers{features, token_mask, action_mask};
        const StepResult* result = &env.reset(seed, buffers);
        if (teams.empty()) {
          for (const Team& team : env.episode().teams) teams.push_back(team.name + " (" + role_name(team.role) + ")");
        }
        while (result->outcome.state == EpisodeState::Running) {
          tick = result->tick;
          result = &env.step({}, buffers);
        }
        const Outcome& outcome = result->outcome;
        tick = outcome.end_tick;
        summary.seconds += std::chrono::duration<double>(Clock::now() - start).count();
        summary.ticks += outcome.end_tick - env.instance().start_tick;
        ++summary.ends[std::string(end_reason_name(outcome.reason))];
        int winner = -1;
        for (std::size_t t = 0; t < outcome.teams.size(); ++t) {
          if (outcome.teams[t] != TeamResult::Win) continue;
          ++summary.wins[t];
          winner = static_cast<int>(t);
        }
        if (winner < 0) ++summary.no_winner;
        if (options.verbose) {
          std::printf("fight %s seed %llu: %s after %d ticks (%s)\n", fight.label.c_str(),
                      static_cast<unsigned long long>(seed),
                      winner < 0 ? "no winner" : (teams[static_cast<std::size_t>(winner)] + " won").c_str(),
                      outcome.end_tick, std::string(end_reason_name(outcome.reason)).c_str());
          std::fflush(stdout);
        }
      } catch (const std::exception& error) {
        ++summary.throws;
        ++summary.causes[cause_of(error.what())];
        std::printf("THROW %s seed %llu tick %d: %s\n", fight.label.c_str(), static_cast<unsigned long long>(seed),
                    tick, error.what());
        std::fflush(stdout);
      }
    }

    const int ran = summary.fights - summary.throws;
    std::printf("%s: %d fights, %d throws, seeds %llu to %llu, mean %.0f ticks, %.0f ticks/s\n", fight.label.c_str(),
                summary.fights, summary.throws, static_cast<unsigned long long>(options.first_seed),
                static_cast<unsigned long long>(options.first_seed + static_cast<std::uint64_t>(options.seeds) - 1),
                ran > 0 ? static_cast<double>(summary.ticks) / ran : 0.0,
                summary.seconds > 0.0 ? static_cast<double>(summary.ticks) / summary.seconds : 0.0);
    std::string ends;
    for (const auto& [reason, count] : summary.ends) {
      ends += (ends.empty() ? "" : ", ") + reason + " " + std::to_string(count);
    }
    std::printf("  ends: %s\n", ends.c_str());
    for (std::size_t t = 0; t < teams.size(); ++t) {
      std::printf("  team %zu %s won %s\n", t, teams[t].c_str(), share(summary.wins[t], ran).c_str());
    }
    std::printf("  no winner %s\n", share(summary.no_winner, ran).c_str());
    if (teams.size() == 2) {
      std::printf("  of the decided fights, team 0 won %s\n",
                  share(summary.wins[0], summary.wins[0] + summary.wins[1]).c_str());
    }
    for (const auto& [cause, count] : summary.causes) std::printf("    %4d x %s\n", count, cause.c_str());
    std::fflush(stdout);
    throws += summary.throws;
  }
  std::printf("balance: %d throws\n", throws);
  return throws > 0 ? 1 : 0;
}
