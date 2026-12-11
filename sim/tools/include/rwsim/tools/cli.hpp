#pragma once

// The command lines of the tools' programs (sim/tools/apps): each program's
// usage text and argument parser, and what they share (seed ranges, team
// controllers, the source of a fight). A mistake on the command line is a
// UsageError; the programs print it with their usage and exit 2.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/data/pack_set.hpp"
#include "rwsim/env/env_config.hpp"
#include "rwsim/tools/bench.hpp"
#include "rwsim/tools/replay_dump.hpp"

namespace rwsim {
class DataPack;
}

namespace rwsim::tools {

struct UsageError : std::invalid_argument {
  using std::invalid_argument::invalid_argument;
};

// A program's arguments after its name, read front to back.
class ArgReader {
 public:
  explicit ArgReader(std::vector<std::string> args) : args_(std::move(args)) {}
  ArgReader(int argc, char** argv);

  bool done() const { return next_ >= args_.size(); }
  const std::string& next() { return args_[next_++]; }
  // The value after an option; a UsageError when the arguments end.
  const std::string& value(std::string_view option);

 private:
  std::vector<std::string> args_;
  std::size_t next_ = 0;
};

// The --pack option's file, else <data_dir>/packs/vanilla.json: the vanilla
// pack, beside which a pack set's mod packs are read.
std::filesystem::path pack_path(const std::filesystem::path& data_dir, const std::filesystem::path& pack);

// An integer of at least min.
int parse_int(std::string_view option, std::string_view text, int min);
// "A..B" (inclusive, A <= B) or "A": the seeds in order, below 2^63, at most
// 1,000,000 of them.
std::vector<std::uint64_t> parse_seeds(std::string_view text);
// A controller the C++ tools can run: "vanilla" or "bot:<name>" of
// env::bot_names() or env::ce_bot_names() (which the Env runs only on the
// Combat Extended ruleset). The policy needs a trainer to answer its decisions
// (python/rwsim), so it is refused here with that reason.
std::string parse_tool_controller(std::string_view text);
// "<team index>=<controller>".
std::pair<int, std::string> parse_team_control(std::string_view text);

// Where a fight comes from: exactly one of a scenario (a file, or the name of
// a scenario under <data>/scenarios) and an rwsim-env-config-1 file; a tier
// preset for every team when tier is set.
struct FightSource {
  std::string scenario;
  std::filesystem::path config;
  std::string tier;
  std::filesystem::path data_dir;
  std::filesystem::path pack;

  // Reads the option when it is one of the source's (--scenario, --config,
  // --tier, --data, --pack), taking its value from args; returns whether it
  // was.
  bool read(std::string_view option, ArgReader& args);
  // UsageError unless exactly one of scenario and config is given.
  void check() const;
};

// The scenario argument as a file: an existing file as given, else
// <data_dir>/scenarios/<name>.json for a bare name ("duel_pistols" or
// "duel_pistols.json"); a UsageError for neither.
std::filesystem::path scenario_path(std::string_view scenario, const std::filesystem::path& data_dir);

// The pack set the source names, read without a pack: a config's ruleset and
// mod_packs, else its scenario's.
PackSet source_pack_set(const FightSource& source);
// That pack set loaded: the vanilla pack (pack_path) with the mod packs from
// its folder.
std::shared_ptr<const DataPack> load_source_pack(const FightSource& source);

// The source as an EnvConfig with its scenario read in (resolve_config in
// fight_runner.hpp), the tier preset applied to every team, and an entry for
// every team. A scenario's config names the pack's pack set.
env::EnvConfig load_fight_config(const FightSource& source, const DataPack& pack);

// rwsim_fight.
extern const std::string_view kFightUsage;
struct FightArgs {
  FightSource source;
  std::vector<std::uint64_t> seeds;
  std::vector<std::pair<int, std::string>> teams;
  std::filesystem::path replays;
  std::filesystem::path report;
  bool quiet = false;
  bool help = false;
};
FightArgs parse_fight_args(ArgReader args, const std::filesystem::path& data_dir);

// rwsim_eval.
extern const std::string_view kEvalUsage;
struct EvalArgs {
  FightSource source;
  std::string a;
  std::string b;
  std::vector<std::uint64_t> seeds;
  std::filesystem::path replays;
  std::filesystem::path report;
  bool verbose = false;
  bool help = false;
};
EvalArgs parse_eval_args(ArgReader args, const std::filesystem::path& data_dir);

// rwsim_replay_dump.
extern const std::string_view kReplayDumpUsage;
struct ReplayDumpArgs {
  std::filesystem::path replay;
  ReplayDumpOptions options;
  bool help = false;
};
ReplayDumpArgs parse_replay_dump_args(ArgReader args);

// rwsim_bench.
extern const std::string_view kBenchUsage;
struct BenchArgs {
  std::filesystem::path data_dir;
  std::filesystem::path pack;
  // The default cases (bench.hpp) whose fight and mode are listed (all when
  // empty), each with its episodes multiplied by episode_scale.
  std::vector<std::string> fights;
  std::vector<BenchMode> modes;
  int episode_scale = 1;
  int warmup = 1;
  int repeats = 5;
  // The Env's observation cache in the env and policy cases.
  bool observation_cache = true;
  bool help = false;
};
BenchArgs parse_bench_args(ArgReader args, const std::filesystem::path& data_dir);
// The default cases the arguments select.
std::vector<BenchCase> bench_cases(const BenchArgs& args);

}  // namespace rwsim::tools
