// The fight runner (docs/eval.md; fight_runner.hpp): fights of one scenario
// over a seed range through the Env, each team under the vanilla AI or a
// scripted bot. Usage: rwsim_fight --help.

#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>

#include "rwsim/core/io.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/tools/cli.hpp"
#include "rwsim/tools/fight_runner.hpp"

using namespace rwsim;
using namespace rwsim::tools;

int main(int argc, char** argv) {
  FightArgs args;
  try {
    args = parse_fight_args(ArgReader(argc, argv), std::filesystem::path(RWSIM_SOURCE_DIR) / "data");
  } catch (const UsageError& error) {
    std::fprintf(stderr, "rwsim_fight: %s\n\n%.*s", error.what(), static_cast<int>(kFightUsage.size()),
                 kFightUsage.data());
    return 2;
  }
  if (args.help) {
    std::fwrite(kFightUsage.data(), 1, kFightUsage.size(), stdout);
    return 0;
  }
  try {
    const std::shared_ptr<const DataPack> pack = load_source_pack(args.source);
    FightRun run;
    run.config = load_fight_config(args.source, *pack);
    for (const auto& [team, control] : args.teams) {
      set_team_control(run.config, static_cast<std::size_t>(team), control);
    }
    run.seeds = args.seeds;
    run.replay_dir = args.replays;
    const env::EvalReport report = run_fights(pack, run);
    std::fputs(format_report(report, !args.quiet).c_str(), stdout);
    if (!args.report.empty()) io::write_file(args.report, env::eval_report_to_json(report).dump(2) + "\n");
  } catch (const std::exception& error) {
    std::fprintf(stderr, "rwsim_fight: %s\n", error.what());
    return 1;
  }
  return 0;
}
