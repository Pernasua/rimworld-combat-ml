// The programs' command lines (cli.hpp): seeds, team controllers, the fight
// source, each program's parser, and the mistakes each refuses.

#include <stdexcept>

#include "rwsim/core/io.hpp"
#include "rwsim/tools/cli.hpp"
#include "rwsim/tools/fight_runner.hpp"
#include "tools_fixture.hpp"

using namespace rwsim;
using namespace rwsim::tools;
using namespace rwsim::tools_test;

namespace {

ArgReader args(std::vector<std::string> list) { return ArgReader(std::move(list)); }

// The message of the UsageError the call throws, empty when it throws none.
template <class F>
std::string usage_error(F&& call) {
  try {
    call();
  } catch (const UsageError& error) {
    return error.what();
  }
  return "";
}

}  // namespace

TEST_CASE("cli: seed ranges") {
  CHECK(parse_seeds("3") == std::vector<std::uint64_t>({3}));
  CHECK(parse_seeds("1..4") == std::vector<std::uint64_t>({1, 2, 3, 4}));
  CHECK(parse_seeds("0..0") == std::vector<std::uint64_t>({0}));
  const std::vector<std::uint64_t> top = parse_seeds("9223372036854775807");
  CHECK_EQ(top.at(0), 9223372036854775807ull);
  for (const char* bad : {"", "a", "1..", "..3", "-1", "5..2", "1...3", "1..2x", "9223372036854775808", "0..1000000"}) {
    CHECK(!usage_error([&] { parse_seeds(bad); }).empty());
  }
  CHECK_EQ(parse_seeds("1..1000000").size(), 1000000u);
}

TEST_CASE("cli: team controllers, the policy refused with its reason") {
  const auto rush = parse_team_control("1=bot:rush");
  CHECK_EQ(rush.first, 1);
  CHECK_EQ(rush.second, "bot:rush");
  const auto vanilla = parse_team_control("0=vanilla");
  CHECK_EQ(vanilla.first, 0);
  CHECK_EQ(vanilla.second, "vanilla");
  for (const char* bad : {"1", "x=vanilla", "-1=vanilla", "=vanilla", "0=", "0=bot:"}) {
    CHECK(!usage_error([&] { parse_team_control(bad); }).empty());
  }
  CHECK(usage_error([] { parse_team_control("0=policy"); }).find("trainer") != std::string::npos);
  CHECK(usage_error([] { parse_tool_controller("bot:nope"); }).find("stagger_kiter") != std::string::npos);
}

TEST_CASE("cli: rwsim_fight's arguments") {
  const FightArgs fight = parse_fight_args(
      args({"--scenario", "duel_pistols", "--seeds", "1..3", "--team", "0=bot:rush", "--team", "1=vanilla",
            "--tier", "low", "--replays", "out", "--report", "r.json", "--quiet"}),
      data_dir());
  CHECK_EQ(fight.source.scenario, "duel_pistols");
  CHECK_EQ(fight.source.tier, "low");
  CHECK(fight.source.data_dir == data_dir());
  CHECK_EQ(fight.seeds.size(), 3u);
  CHECK_EQ(fight.teams.size(), 2u);
  CHECK(fight.replays == std::filesystem::path("out"));
  CHECK(fight.report == std::filesystem::path("r.json"));
  CHECK(fight.quiet);
  CHECK(parse_fight_args(args({"--help"}), data_dir()).help);

  const auto refused = [](std::vector<std::string> list) {
    return !usage_error([&] { parse_fight_args(args(std::move(list)), data_dir()); }).empty();
  };
  CHECK(refused({}));
  CHECK(refused({"--scenario", "duel_pistols", "--config", "c.json"}));
  CHECK(refused({"--scenario", "duel_pistols", "--frobnicate"}));
  CHECK(refused({"--scenario", "duel_pistols", "--seeds"}));
  CHECK(refused({"--scenario", "duel_pistols", "--team", "0=policy"}));
  CHECK(refused({"--scenario", "duel_pistols", "--tier", "godlike"}));
}

TEST_CASE("cli: rwsim_eval's arguments") {
  const EvalArgs eval =
      parse_eval_args(args({"--scenario", "raid_killbox_8v5", "--a", "vanilla", "--b", "bot:killbox_camper"}),
                      data_dir());
  CHECK_EQ(eval.a, "vanilla");
  CHECK_EQ(eval.b, "bot:killbox_camper");
  // The default seeds 1 to 20.
  REQUIRE(eval.seeds.size() == 20u);
  CHECK_EQ(eval.seeds.front(), 1u);
  CHECK_EQ(eval.seeds.back(), 20u);
  CHECK(!eval.verbose);
  const auto refused = [](std::vector<std::string> list) {
    return !usage_error([&] { parse_eval_args(args(std::move(list)), data_dir()); }).empty();
  };
  CHECK(refused({"--scenario", "duel_pistols", "--a", "vanilla"}));
  CHECK(refused({"--a", "vanilla", "--b", "vanilla"}));
  CHECK(refused({"--scenario", "duel_pistols", "--a", "vanilla", "--b", "policy"}));
  CHECK(refused({"--scenario", "duel_pistols", "--a", "vanilla", "--b", "bot:rush", "--seeds", "3..1"}));
}

TEST_CASE("cli: rwsim_replay_dump's arguments") {
  const ReplayDumpArgs dump =
      parse_replay_dump_args(args({"fight.json", "--from", "10", "--to", "20", "--pawn", "3", "--pawn", "7",
                                   "--summary"}));
  CHECK(dump.replay == std::filesystem::path("fight.json"));
  CHECK_EQ(dump.options.from, 10);
  CHECK_EQ(dump.options.to, 20);
  CHECK(dump.options.pawns == std::vector<ThingId>({3, 7}));
  CHECK(dump.options.summary_only);
  const auto refused = [](std::vector<std::string> list) {
    return !usage_error([&] { parse_replay_dump_args(args(std::move(list))); }).empty();
  };
  CHECK(refused({}));
  CHECK(refused({"a.json", "b.json"}));
  CHECK(refused({"a.json", "--from", "20", "--to", "10"}));
  CHECK(refused({"a.json", "--pawn", "x"}));
  CHECK(refused({"a.json", "--everything"}));
}

TEST_CASE("cli: rwsim_bench's arguments select and scale the default cases") {
  const BenchArgs bench = parse_bench_args(
      args({"--fights", "5v5,killbox", "--modes", "env", "--episode-scale", "2", "--warmup", "0", "--repeats", "3"}),
      data_dir());
  CHECK_EQ(bench.warmup, 0);
  CHECK_EQ(bench.repeats, 3);
  const std::vector<BenchCase> cases = bench_cases(bench);
  // Each fight's two env cases (vanilla, then bots).
  REQUIRE(cases.size() == 4u);
  for (const BenchCase& c : cases) {
    CHECK(c.mode == BenchMode::Env);
    CHECK(c.fight != "1v1");
  }
  CHECK_EQ(cases[0].episodes, 2 * default_bench_cases()[5].episodes);
  CHECK(cases[0].observation_cache);
  CHECK_EQ(bench_cases(parse_bench_args(args({}), data_dir())).size(), default_bench_cases().size());
  for (const BenchCase& c : bench_cases(parse_bench_args(args({"--observation-cache", "off"}), data_dir()))) {
    CHECK(!c.observation_cache);
  }
  const auto orbital = bench_cases(parse_bench_args(args({"--fights", "orbital", "--modes", "policy"}), data_dir()));
  REQUIRE(orbital.size() == 2u);
  CHECK_EQ(orbital[0].observation_schema, "v4_space");
  CHECK_EQ(orbital[1].observation_schema, "v4_ce_space");
  const auto refused = [](std::vector<std::string> list) {
    return !usage_error([&] { parse_bench_args(args(std::move(list)), data_dir()); }).empty();
  };
  CHECK(refused({"--fights", "2v2"}));
  CHECK(refused({"--fights", "1v1,"}));
  CHECK(refused({"--modes", "fast"}));
  CHECK(refused({"--repeats", "0"}));
  CHECK(refused({"--episode-scale", "0"}));
  CHECK(refused({"--observation-cache", "maybe"}));
}

TEST_CASE("cli: the fight source reads a scenario by name or file, or a config, with a tier for every team") {
  CHECK(scenario_path("duel_pistols", data_dir()) == data_dir() / "scenarios" / "duel_pistols.json");
  CHECK(scenario_path("duel_pistols.json", data_dir()) == data_dir() / "scenarios" / "duel_pistols.json");
  const std::filesystem::path file = data_dir() / "scenarios" / "duel_cover.json";
  CHECK(scenario_path(file.string(), data_dir()) == file);
  CHECK(!usage_error([] { scenario_path("no_such_scenario", data_dir()); }).empty());

  FightSource source;
  source.data_dir = data_dir();
  source.scenario = "squad_2v2_walls";
  source.tier = "low";
  const env::EnvConfig config = load_fight_config(source, *pack());
  CHECK_EQ(config.scenario.name, "squad_2v2_walls");
  REQUIRE(config.teams.size() == 2u);
  CHECK(config.teams[0].tier == env::TierSettings::low());
  CHECK(config.teams[1].tier == env::TierSettings::low());

  const TempDir dir("config_source");
  const std::filesystem::path config_file = dir.path() / "fight.json";
  io::write_file(config_file, R"({"format": "rwsim-env-config-1", "scenario_file": "scenarios/duel_pistols.json",
                                  "seed": 4, "teams": [{"control": "bot:hold"}]})");
  FightSource from_config;
  from_config.data_dir = data_dir();
  from_config.config = config_file;
  const env::EnvConfig read = load_fight_config(from_config, *pack());
  CHECK_EQ(read.scenario.name, "duel_pistols");
  CHECK(read.seed == std::optional<std::uint64_t>(4));
  CHECK(team_controllers(read) == std::vector<std::string>({"bot:hold", "vanilla"}));
}
