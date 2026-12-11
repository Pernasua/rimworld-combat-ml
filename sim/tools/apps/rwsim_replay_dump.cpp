// The replay dump (docs/eval.md; replay_dump.hpp): an rwsim-replay-4 replay
// as text. Usage: rwsim_replay_dump --help.

#include <cstdio>
#include <exception>
#include <iostream>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/env/replay.hpp"
#include "rwsim/tools/cli.hpp"
#include "rwsim/tools/replay_dump.hpp"

using namespace rwsim;
using namespace rwsim::tools;

int main(int argc, char** argv) {
  ReplayDumpArgs args;
  try {
    args = parse_replay_dump_args(ArgReader(argc, argv));
  } catch (const UsageError& error) {
    std::fprintf(stderr, "rwsim_replay_dump: %s\n\n%.*s", error.what(), static_cast<int>(kReplayDumpUsage.size()),
                 kReplayDumpUsage.data());
    return 2;
  }
  if (args.help) {
    std::fwrite(kReplayDumpUsage.data(), 1, kReplayDumpUsage.size(), stdout);
    return 0;
  }
  try {
    const env::Replay replay = env::replay_from_json(Json::parse(io::read_file(args.replay)));
    dump_replay(replay, args.options, std::cout);
  } catch (const std::exception& error) {
    std::fprintf(stderr, "rwsim_replay_dump: %s: %s\n", args.replay.string().c_str(), error.what());
    return 1;
  }
  return 0;
}
