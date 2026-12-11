#pragma once

// Paired evaluation (the tools brief's paired_eval; app rwsim_eval):
// controller A against controller B on a two-team scenario, each seed played
// twice with the sides swapped: A's squads on team 0 and B's on team 1, then
// (mirrored) B on team 0 and A on team 1. Each controller plays every seed
// from both seats, so a side's advantage (the west start, the defended base)
// cancels in its overall rate and shows in its per-team rates; in a raid the
// per-team rates are the defence and the attack scored separately (DESIGN.md
// "One brain for both sides"). The result is an rwsim-eval-1 report whose
// episodes run seed by seed, the unmirrored ordering first, and whose summary
// gives each controller's wins with the Wilson 95 percent interval overall
// and per team, the timeout rate and the engagement measures. Each team keeps
// its tier from the config whichever controller plays it.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "rwsim/env/env_config.hpp"
#include "rwsim/env/eval_report.hpp"

namespace rwsim {
class DataPack;
}

namespace rwsim::tools {

struct PairedEval {
  // The scenario and the teams' tiers; the controls are replaced.
  env::EnvConfig config;
  // "vanilla" or "bot:<name>".
  std::string a;
  std::string b;
  std::vector<std::uint64_t> seeds;
  // When set, both orderings' replays are written there (replay_file_name).
  std::filesystem::path replay_dir;
};

// Throws std::invalid_argument for a scenario without exactly two teams, a
// controller the tools cannot run, or no seeds.
env::EvalReport paired_eval(std::shared_ptr<const DataPack> pack, const PairedEval& eval);

}  // namespace rwsim::tools
