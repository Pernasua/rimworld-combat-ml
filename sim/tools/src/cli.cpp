#include "rwsim/tools/cli.hpp"

#include <algorithm>
#include <charconv>
#include <limits>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/core/json_fields.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/env/bots.hpp"
#include "rwsim/env/episode.hpp"
#include "rwsim/env/tier.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/tools/fight_runner.hpp"

namespace rwsim::tools {

namespace {

constexpr std::uint64_t kMaxSeeds = 1'000'000;

// The comma separated values of an option, each at least one character.
std::vector<std::string> split(std::string_view option, std::string_view text) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (true) {
    const std::size_t comma = text.find(',', start);
    const std::size_t end = comma == std::string_view::npos ? text.size() : comma;
    const std::string_view item = text.substr(start, end - start);
    if (item.empty()) throw UsageError(std::string(option) + ": an empty item in \"" + std::string(text) + "\"");
    out.emplace_back(item);
    if (comma == std::string_view::npos) return out;
    start = comma + 1;
  }
}

std::string bot_list() {
  std::string names;
  for (const std::string_view name : env::bot_names()) names += (names.empty() ? "" : ", ") + std::string(name);
  for (const std::string_view name : env::ce_bot_names()) names += ", " + std::string(name);
  return names;
}

std::uint64_t parse_seed(std::string_view text, std::string_view whole) {
  std::uint64_t value = 0;
  const char* end = text.data() + text.size();
  const auto [ptr, error] = std::from_chars(text.data(), end, value);
  // The Env takes seeds below 2^63 (the C ABI and the report's integers).
  if (text.empty() || error != std::errc() || ptr != end ||
      value > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
    throw UsageError("--seeds: \"" + std::string(whole) + "\" is not A..B or A with seeds from 0 to 2^63 - 1");
  }
  return value;
}

}  // namespace

ArgReader::ArgReader(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) args_.emplace_back(argv[i]);
}

const std::string& ArgReader::value(std::string_view option) {
  if (done()) throw UsageError(std::string(option) + " needs a value");
  return next();
}

std::filesystem::path pack_path(const std::filesystem::path& data_dir, const std::filesystem::path& pack) {
  return pack.empty() ? data_dir / "packs" / "vanilla.json" : pack;
}

int parse_int(std::string_view option, std::string_view text, int min) {
  int value = 0;
  const char* end = text.data() + text.size();
  const auto [ptr, error] = std::from_chars(text.data(), end, value);
  if (text.empty() || error != std::errc() || ptr != end || value < min) {
    throw UsageError(std::string(option) + ": expected an integer of at least " + std::to_string(min) + ", got \"" +
                     std::string(text) + "\"");
  }
  return value;
}

std::vector<std::uint64_t> parse_seeds(std::string_view text) {
  const std::size_t dots = text.find("..");
  const std::uint64_t first = parse_seed(text.substr(0, dots), text);
  const std::uint64_t last = dots == std::string_view::npos ? first : parse_seed(text.substr(dots + 2), text);
  if (last < first) throw UsageError("--seeds: \"" + std::string(text) + "\" ends before it starts");
  if (last - first >= kMaxSeeds) throw UsageError("--seeds: at most 1000000 seeds");
  std::vector<std::uint64_t> seeds;
  for (std::uint64_t seed = first; seed <= last; ++seed) seeds.push_back(seed);
  return seeds;
}

std::string parse_tool_controller(std::string_view text) {
  env::SquadControl control;
  try {
    control = env::parse_squad_control(text);
  } catch (const std::invalid_argument& error) {
    throw UsageError(std::string(error.what()) + " (the bots: " + bot_list() + ")");
  }
  if (control.kind == env::ControllerKind::Policy) {
    throw UsageError(
        "the policy is not a controller of the C++ tools: its decisions need a trainer to answer them "
        "(python/rwsim); use vanilla or bot:<name>");
  }
  return std::string(text);
}

std::pair<int, std::string> parse_team_control(std::string_view text) {
  const std::size_t equals = text.find('=');
  if (equals == std::string_view::npos) {
    throw UsageError("--team: expected <team index>=<controller>, got \"" + std::string(text) + "\"");
  }
  const int team = parse_int("--team", text.substr(0, equals), 0);
  return {team, parse_tool_controller(text.substr(equals + 1))};
}

bool FightSource::read(std::string_view option, ArgReader& args) {
  if (option == "--scenario") {
    scenario = args.value(option);
  } else if (option == "--config") {
    config = args.value(option);
  } else if (option == "--tier") {
    tier = args.value(option);
    try {
      static_cast<void>(env::tier_preset(tier));
    } catch (const std::invalid_argument&) {
      throw UsageError("--tier: expected high, unshackled, medium or low, got \"" + tier + "\"");
    }
  } else if (option == "--data") {
    data_dir = args.value(option);
  } else if (option == "--pack") {
    pack = args.value(option);
  } else {
    return false;
  }
  return true;
}

void FightSource::check() const {
  if (scenario.empty() == config.empty()) throw UsageError("give exactly one of --scenario and --config");
}

std::filesystem::path scenario_path(std::string_view scenario, const std::filesystem::path& data_dir) {
  const std::filesystem::path given(scenario);
  if (std::filesystem::is_regular_file(given)) return given;
  if (!given.has_parent_path()) {
    std::string name(scenario);
    if (!name.ends_with(".json")) name += ".json";
    const std::filesystem::path library = data_dir / "scenarios" / name;
    if (std::filesystem::is_regular_file(library)) return library;
  }
  throw UsageError("--scenario: no file \"" + std::string(scenario) + "\" and no scenario of that name in " +
                   (data_dir / "scenarios").string());
}

PackSet source_pack_set(const FightSource& source) {
  source.check();
  if (!source.scenario.empty()) {
    return scenario::scenario_file_pack_set(scenario_path(source.scenario, source.data_dir));
  }
  return read_pack_set(json_fields::Field(env::kEnvConfigFormat, "", Json::parse(io::read_file(source.config))));
}

std::shared_ptr<const DataPack> load_source_pack(const FightSource& source) {
  return DataPack::load_set(pack_path(source.data_dir, source.pack), source_pack_set(source).mod_packs);
}

env::EnvConfig load_fight_config(const FightSource& source, const DataPack& pack) {
  source.check();
  env::EnvConfig config;
  if (!source.scenario.empty()) {
    config.pack_set = pack.pack_set();
    config.scenario_file = std::filesystem::absolute(scenario_path(source.scenario, source.data_dir));
  } else {
    config = env::EnvConfig::from_json(Json::parse(io::read_file(source.config)), pack);
  }
  if (config.data_dir.empty()) config.data_dir = source.data_dir;
  config = resolve_config(pack, std::move(config));
  if (!source.tier.empty()) {
    for (env::TeamConfig& team : config.teams) team.tier = env::tier_preset(source.tier);
  }
  return config;
}

const std::string_view kFightUsage = R"(usage: rwsim_fight (--scenario NAME|FILE | --config FILE) [options]

Runs fights of one scenario through the Env, one per seed, each to its
episode outcome (elimination, the colony damage that makes a raid leave, or
the timeout), prints each fight and each controller's wins with 95% Wilson
intervals, and writes an rwsim-eval-1 report and rwsim-replay-4 replays on
request.

  --scenario NAME|FILE   a scenario file, or a name under <data>/scenarios
                         (duel_pistols, raid_killbox_8v5, ...)
  --config FILE          an rwsim-env-config-1 file (scenario, tiers, controls)
  --seeds A..B | A       the seeds, one fight each (default: the config's
                         seed, else the scenario's options.seed)
  --team I=CONTROLLER    every squad of team I under CONTROLLER: vanilla or
                         bot:<name> (rush, hold, range, focus, killbox_camper,
                         door_peeker, deathball_focus, stagger_kiter; on the
                         Combat Extended ruleset also ce_embrasure_defender
                         and ce_suppress_flanker); repeatable. The policy is
                         not available in the C++ tools: its decisions need a
                         trainer (python/rwsim).
  --tier PRESET          every team's tier: high (the default), unshackled,
                         medium or low
  --replays DIR          write each fight's replay to
                         DIR/<scenario>-s<seed>.replay.json
  --report FILE          write the rwsim-eval-1 report
  --quiet                print the summary without a line per fight
  --data DIR             the data directory (default: the repository's data/)
  --pack FILE            the vanilla def pack (default: <data>/packs/vanilla.json);
                         the mod packs of the pack set a scenario or config
                         names are read from its folder
  --help                 this text

Example:
  build/rwsim_fight --scenario duel_pistols --seeds 1..20 --team 0=bot:rush \
      --team 1=bot:hold --replays /tmp/duels --report /tmp/duels.eval.json
)";

const std::string_view kEvalUsage = R"(usage: rwsim_eval (--scenario NAME|FILE | --config FILE)
                  --a CONTROLLER --b CONTROLLER [options]

Paired evaluation of controller A against controller B on a two-team
scenario. Each seed is played twice: A on team 0 and B on team 1, then
mirrored, B on team 0 and A on team 1, so each controller plays every seed
from both seats (in a raid, as the defence and as the attack). Prints each
controller's wins with 95% Wilson intervals overall and per team, the
timeout rate, the mean length and the shots and damage per pawn minute, and
writes the rwsim-eval-1 report.

  --scenario NAME|FILE   a scenario file, or a name under <data>/scenarios
  --config FILE          an rwsim-env-config-1 file (its controls are replaced)
  --a CONTROLLER         vanilla or bot:<name> (rush, hold, range, focus,
  --b CONTROLLER         killbox_camper, door_peeker, deathball_focus,
                         stagger_kiter; on the Combat Extended ruleset also
                         ce_embrasure_defender and ce_suppress_flanker). The
                         policy is not available in the C++ tools: its
                         decisions need a trainer (python/rwsim).
  --seeds A..B | A       the seeds (default 1..20), each played twice
  --tier PRESET          every team's tier: high (the default), unshackled,
                         medium or low
  --replays DIR          write the replays to DIR/<scenario>-s<seed>.replay.json
                         and DIR/<scenario>-s<seed>-mirrored.replay.json
  --report FILE          write the rwsim-eval-1 report
  --verbose              print a line per episode
  --data DIR             the data directory (default: the repository's data/)
  --pack FILE            the vanilla def pack (default: <data>/packs/vanilla.json);
                         the mod packs of the pack set a scenario or config
                         names are read from its folder
  --help                 this text

Example:
  build/rwsim_eval --scenario raid_killbox_8v5 --a vanilla --b bot:killbox_camper \
      --seeds 1..50 --report /tmp/killbox.eval.json
)";

const std::string_view kReplayDumpUsage = R"(usage: rwsim_replay_dump REPLAY [--from TICK] [--to TICK] [--pawn ID]...
                         [--summary]

Prints an rwsim-replay-4 replay (or an rwsim-replay-3 or -2 one) as text:
the header (pack, seed, scenario, run options, map, teams and participants,
the things at the start, the outcome), then each frame with events as a
summary line (its event counts by type) and one line per event.

  --from TICK, --to TICK  only the frames from and to these ticks (included)
  --pawn ID               only the events concerning the thing: its state and
                          decisions, its shots and their impacts, damage it
                          dealt or took, its explosions and fires, its
                          abilities, flights and timed effects; repeatable
  --summary               the frame summary lines without the events
  --help                  this text

Example:
  build/rwsim_replay_dump /tmp/duels/duel_pistols-s1.replay.json --pawn 12 --from 100 --to 400
)";

const std::string_view kBenchUsage = R"(usage: rwsim_bench [--fights LIST] [--modes LIST] [--episode-scale N]
                   [--warmup N] [--repeats N] [--observation-cache on|off]

The simulator speed bench on one thread: whole fights of a 1v1 duel
(duel_pistols), a 5v5 rifle fight on an open map (bench_5v5_open), the
killbox raid (raid_killbox_8v5), the full suite (squad_4v4_full_suite,
raid_killbox_full_suite), the realistic raids (raid_walls_outlanders,
raid_killbox_tribals, raid_bunker_imperials) and the Combat Extended library
(ce_duel_cover, ce_squad_4v4_fireteam, ce_raid_embrasure_bunker,
ce_raid_full_suite, on its pack set), and the orbital boarding scenarios
(raid_orbital_ebon_hawk and ce_raid_orbital_ebon_hawk, sim and policy modes), each as
  sim     pure simulation, the vanilla AI through Simulation::tick;
  env     Env::step with the vanilla AI, then scripted bots, on both sides
          (the full suite, the realistic raids and the Combat Extended
          library: the vanilla AI only);
  policy  Env::step decision by decision, one team answered by a seeded
          random legal action (one observation per decision).
Each case runs warm-up repetitions, then the measured ones over the same
seeds; prints the build type, the machine and the commit, then a Markdown
table of ticks/s (median and spread), episodes/s and policy steps/s.

  --fights LIST          of 1v1, 5v5, killbox, full_suite, raids, ce, orbital (default: all)
  --modes LIST           of sim, env, policy (default: all)
  --episode-scale N      multiply each case's episodes per repetition by N
  --warmup N             unmeasured repetitions per case (default 1)
  --repeats N            measured repetitions per case (default 5)
  --observation-cache on|off
                         the Env's observation cache in the env and policy
                         cases (default on; off plays the same fights)
  --data DIR             the data directory (default: the repository's data/)
  --pack FILE            the vanilla def pack (default: <data>/packs/vanilla.json);
                         each case runs on the pack set its scenario names,
                         the mod packs read from that pack's folder
  --help                 this text

Build Release or RelWithDebInfo (scripts/check.sh's) to measure; the
playbook's target is 60,000 ticks/s for the 5v5 with scripted bots.
)";

FightArgs parse_fight_args(ArgReader args, const std::filesystem::path& data_dir) {
  FightArgs out;
  out.source.data_dir = data_dir;
  while (!args.done()) {
    const std::string option = args.next();
    if (out.source.read(option, args)) continue;
    if (option == "--seeds") {
      out.seeds = parse_seeds(args.value(option));
    } else if (option == "--team") {
      out.teams.push_back(parse_team_control(args.value(option)));
    } else if (option == "--replays") {
      out.replays = args.value(option);
    } else if (option == "--report") {
      out.report = args.value(option);
    } else if (option == "--quiet") {
      out.quiet = true;
    } else if (option == "--help" || option == "-h") {
      out.help = true;
      return out;
    } else {
      throw UsageError("unknown argument \"" + option + "\"");
    }
  }
  out.source.check();
  return out;
}

EvalArgs parse_eval_args(ArgReader args, const std::filesystem::path& data_dir) {
  EvalArgs out;
  out.source.data_dir = data_dir;
  out.seeds = parse_seeds("1..20");
  while (!args.done()) {
    const std::string option = args.next();
    if (out.source.read(option, args)) continue;
    if (option == "--a") {
      out.a = parse_tool_controller(args.value(option));
    } else if (option == "--b") {
      out.b = parse_tool_controller(args.value(option));
    } else if (option == "--seeds") {
      out.seeds = parse_seeds(args.value(option));
    } else if (option == "--replays") {
      out.replays = args.value(option);
    } else if (option == "--report") {
      out.report = args.value(option);
    } else if (option == "--verbose") {
      out.verbose = true;
    } else if (option == "--help" || option == "-h") {
      out.help = true;
      return out;
    } else {
      throw UsageError("unknown argument \"" + option + "\"");
    }
  }
  out.source.check();
  if (out.a.empty() || out.b.empty()) throw UsageError("give both --a and --b");
  return out;
}

ReplayDumpArgs parse_replay_dump_args(ArgReader args) {
  ReplayDumpArgs out;
  while (!args.done()) {
    const std::string option = args.next();
    if (option == "--from") {
      out.options.from = parse_int(option, args.value(option), 0);
    } else if (option == "--to") {
      out.options.to = parse_int(option, args.value(option), 0);
    } else if (option == "--pawn") {
      out.options.pawns.push_back(parse_int(option, args.value(option), 0));
    } else if (option == "--summary") {
      out.options.summary_only = true;
    } else if (option == "--help" || option == "-h") {
      out.help = true;
      return out;
    } else if (option.starts_with("-")) {
      throw UsageError("unknown argument \"" + option + "\"");
    } else if (!out.replay.empty()) {
      throw UsageError("one replay at a time (\"" + out.replay.string() + "\" and \"" + option + "\")");
    } else {
      out.replay = option;
    }
  }
  if (out.replay.empty()) throw UsageError("give the replay file");
  if (out.options.from > out.options.to) throw UsageError("--from is after --to");
  return out;
}

BenchArgs parse_bench_args(ArgReader args, const std::filesystem::path& data_dir) {
  BenchArgs out;
  out.data_dir = data_dir;
  while (!args.done()) {
    const std::string option = args.next();
    if (option == "--fights") {
      out.fights = split(option, args.value(option));
      const auto cases = default_bench_cases();
      for (const std::string& fight : out.fights) {
        if (std::ranges::find(cases, fight, &BenchCase::fight) == cases.end()) {
          throw UsageError("--fights: unknown fight \"" + fight +
                           "\"; expected 1v1, 5v5, killbox, full_suite, raids, ce or orbital");
        }
      }
    } else if (option == "--modes") {
      for (const std::string& mode : split(option, args.value(option))) {
        try {
          out.modes.push_back(parse_bench_mode(mode));
        } catch (const std::invalid_argument& error) {
          throw UsageError("--modes: " + std::string(error.what()));
        }
      }
    } else if (option == "--episode-scale") {
      out.episode_scale = parse_int(option, args.value(option), 1);
    } else if (option == "--warmup") {
      out.warmup = parse_int(option, args.value(option), 0);
    } else if (option == "--repeats") {
      out.repeats = parse_int(option, args.value(option), 1);
    } else if (option == "--observation-cache") {
      const std::string value = args.value(option);
      if (value != "on" && value != "off") throw UsageError("--observation-cache: expected on or off");
      out.observation_cache = value == "on";
    } else if (option == "--data") {
      out.data_dir = args.value(option);
    } else if (option == "--pack") {
      out.pack = args.value(option);
    } else if (option == "--help" || option == "-h") {
      out.help = true;
      return out;
    } else {
      throw UsageError("unknown argument \"" + option + "\"");
    }
  }
  return out;
}

std::vector<BenchCase> bench_cases(const BenchArgs& args) {
  std::vector<BenchCase> out;
  for (BenchCase bench : default_bench_cases()) {
    if (!args.fights.empty() && std::ranges::find(args.fights, bench.fight) == args.fights.end()) continue;
    if (!args.modes.empty() && std::ranges::find(args.modes, bench.mode) == args.modes.end()) continue;
    bench.episodes *= args.episode_scale;
    bench.observation_cache = args.observation_cache;
    out.push_back(std::move(bench));
  }
  return out;
}

}  // namespace rwsim::tools
