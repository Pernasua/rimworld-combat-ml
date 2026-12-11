#include "rwsim/tools/paired_eval.hpp"

#include <stdexcept>
#include <utility>

#include "rwsim/env/env.hpp"
#include "rwsim/tools/fight_runner.hpp"

namespace rwsim::tools {

env::EvalReport paired_eval(std::shared_ptr<const DataPack> pack, const PairedEval& eval) {
  if (eval.seeds.empty()) throw std::invalid_argument("paired_eval: no seeds");
  env::EnvConfig base = resolve_config(*pack, eval.config);
  if (base.scenario.teams.size() != 2) {
    throw std::invalid_argument("paired_eval: the scenario " + base.scenario.name + " has " +
                                std::to_string(base.scenario.teams.size()) + " teams, not two");
  }
  base.record_replay = !eval.replay_dir.empty();
  base.record_observations = false;
  // The two orderings, each with its own Env: A on team 0 and B on team 1,
  // then the sides swapped.
  struct Ordering {
    bool mirrored;
    std::vector<std::string> controllers;
    std::unique_ptr<env::Env> env;
  };
  std::vector<Ordering> orderings;
  for (const bool mirrored : {false, true}) {
    env::EnvConfig config = base;
    set_team_control(config, 0, mirrored ? eval.b : eval.a);
    set_team_control(config, 1, mirrored ? eval.a : eval.b);
    std::vector<std::string> controllers = team_controllers(config);
    orderings.push_back({mirrored, std::move(controllers), std::make_unique<env::Env>(pack, std::move(config))});
  }
  env::EvalReport report;
  for (const std::uint64_t seed : eval.seeds) {
    for (Ordering& o : orderings) {
      const std::filesystem::path replay =
          eval.replay_dir.empty() ? std::filesystem::path()
                                  : eval.replay_dir / replay_file_name(base.scenario.name, seed, o.mirrored);
      env::EvalEpisode episode = play_fight(*o.env, seed, o.mirrored, o.controllers, replay);
      if (report.team_roles.empty()) report = env::eval_report_for(*o.env);
      report.episodes.push_back(std::move(episode));
    }
  }
  report.seeds = eval.seeds;
  return report;
}

}  // namespace rwsim::tools
