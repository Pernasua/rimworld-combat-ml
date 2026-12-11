#pragma once

// The fight runner (the tools brief's run_fights; app rwsim_fight): fights of
// one scenario over a list of seeds through the env's Env, each team's squads
// under the vanilla AI or a scripted bot, each fight run to its episode
// outcome (env/outcome.hpp: elimination, the colony damage that makes a raid
// leave, the timeout), gathered into an rwsim-eval-1 report and, on request,
// written one rwsim-replay-2 replay per fight. The policy is not a controller
// here: its decisions need a trainer to answer them (python/rwsim).

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/env/env.hpp"
#include "rwsim/env/env_config.hpp"
#include "rwsim/env/eval_report.hpp"

namespace rwsim {
class DataPack;
}

namespace rwsim::tools {

struct FightRun {
  // The scenario (inline, or scenario_file under data_dir), each team's tier
  // and its squads' controls: "vanilla" or "bot:<name>".
  env::EnvConfig config;
  // The seeds, one fight each; empty for one fight with the config's seed,
  // else the scenario's options.seed.
  std::vector<std::uint64_t> seeds;
  // When set, each fight's replay is written there (replay_file_name).
  std::filesystem::path replay_dir;
};

// The config with its scenario file read into config.scenario (relative to
// data_dir) and scenario_file cleared, and an entry for every team. Throws
// std::invalid_argument naming the file.
env::EnvConfig resolve_config(const DataPack& pack, env::EnvConfig config);

// Puts every squad of the team under the control, replacing the team's
// control and its squad entries. Throws std::invalid_argument for a team the
// config's scenario lacks.
void set_team_control(env::EnvConfig& config, std::size_t team, const std::string& control);

// Each team's controller as the report names it: the control its squads
// share, else their controls in squad order joined by "+". Throws
// std::invalid_argument for a squad under the policy.
std::vector<std::string> team_controllers(const env::EnvConfig& config);

// "<scenario>-s<seed>.replay.json", with "-mirrored" before the extension for
// the second ordering of a paired evaluation.
std::string replay_file_name(std::string_view scenario, std::uint64_t seed, bool mirrored);

// Resets the Env with the seed, runs it to the episode's outcome and returns
// the episode as the report records it; with a replay path, writes the
// fight's replay there (the Env must record replays).
env::EvalEpisode play_fight(env::Env& env, std::uint64_t seed, bool mirrored,
                            const std::vector<std::string>& controllers, const std::filesystem::path& replay_path);

// The fights of the run in seed order. Throws std::invalid_argument for a
// policy squad, an unknown control or a scenario that does not build.
env::EvalReport run_fights(std::shared_ptr<const DataPack> pack, const FightRun& run);

// The report as text: with episodes, one line per episode (seed, results, end
// reason and tick, shots and damage per team); then the timeout rate, the
// mean length and ticks to the first shot, and a Markdown table of each
// controller's wins with the Wilson 95 percent interval overall and per team
// it played, and its shots and damage per pawn minute.
std::string format_report(const env::EvalReport& report, bool episodes);

}  // namespace rwsim::tools
