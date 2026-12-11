// Paired evaluation (docs/eval.md; paired_eval.hpp): controller A against
// controller B on a two-team scenario, each seed played from both seats.
// Usage: rwsim_eval --help.

#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>

#include "rwsim/core/io.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/tools/cli.hpp"
#include "rwsim/tools/fight_runner.hpp"
#include "rwsim/tools/paired_eval.hpp"

using namespace rwsim;
using namespace rwsim::tools;

int main(int argc, char** argv) {
  EvalArgs args;
  try {
    args = parse_eval_args(ArgReader(argc, argv), std::filesystem::path(RWSIM_SOURCE_DIR) / "data");
  } catch (const UsageError& error) {
    std::fprintf(stderr, "rwsim_eval: %s\n\n%.*s", error.what(), static_cast<int>(kEvalUsage.size()),
                 kEvalUsage.data());
    return 2;
  }
  if (args.help) {
    std::fwrite(kEvalUsage.data(), 1, kEvalUsage.size(), stdout);
    return 0;
  }
  try {
    const std::shared_ptr<const DataPack> pack = load_source_pack(args.source);
    PairedEval eval;
    eval.config = load_fight_config(args.source, *pack);
    eval.a = args.a;
    eval.b = args.b;
    eval.seeds = args.seeds;
    eval.replay_dir = args.replays;
    const env::EvalReport report = paired_eval(pack, eval);
    std::fputs(format_report(report, args.verbose).c_str(), stdout);
    if (!args.report.empty()) io::write_file(args.report, env::eval_report_to_json(report).dump(2) + "\n");
  } catch (const std::exception& error) {
    std::fprintf(stderr, "rwsim_eval: %s\n", error.what());
    return 1;
  }
  return 0;
}
