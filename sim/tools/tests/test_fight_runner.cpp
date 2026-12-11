// The fight runner (fight_runner.hpp): fights of a scenario over seeds with
// per team controllers, the same seed repeating byte for byte, the replays
// and the report it writes, the team controllers' names and the policy's
// refusal; the library's realistic raids by name through the fight runner,
// the paired evaluation and the replay dump.

#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/env/replay.hpp"
#include "rwsim/tools/cli.hpp"
#include "rwsim/tools/fight_runner.hpp"
#include "rwsim/tools/paired_eval.hpp"
#include "rwsim/tools/replay_dump.hpp"
#include "tools_fixture.hpp"

using namespace rwsim;
using namespace rwsim::tools;
using namespace rwsim::tools_test;

namespace {

FightRun duels(std::vector<std::uint64_t> seeds, const std::filesystem::path& replays) {
  FightRun run;
  run.config = library_config("duel_pistols", {"bot:rush", "bot:hold"});
  run.seeds = std::move(seeds);
  run.replay_dir = replays;
  return run;
}

}  // namespace

TEST_CASE("fight runner: four duels give four outcomes and four readable replays") {
  const TempDir dir("four_duels");
  const env::EvalReport report = run_fights(pack(), duels({1, 2, 3, 4}, dir.path()));
  REQUIRE(report.episodes.size() == 4u);
  CHECK(report.seeds == std::vector<std::uint64_t>({1, 2, 3, 4}));
  CHECK(report.team_roles == std::vector<std::string>({"skirmisher", "skirmisher"}));
  CHECK(!report.assault_only);
  CHECK_EQ(report.scenario.at("name").as_string(), "duel_pistols");
  for (std::size_t i = 0; i < report.episodes.size(); ++i) {
    const env::EvalEpisode& episode = report.episodes[i];
    CHECK_EQ(episode.seed, i + 1);
    CHECK(!episode.mirrored);
    CHECK(episode.controllers == std::vector<std::string>({"bot:rush", "bot:hold"}));
    CHECK(episode.outcome.state == env::EpisodeState::Terminated);
    CHECK(episode.outcome.reason != env::EndReason::None);
    CHECK_EQ(episode.outcome.teams.size(), 2u);
    REQUIRE(episode.stats.teams.size() == 2u);
    CHECK(episode.stats.teams[0].shots + episode.stats.teams[1].shots > 0);

    const std::filesystem::path file = dir.path() / ("duel_pistols-s" + std::to_string(i + 1) + ".replay.json");
    REQUIRE(std::filesystem::is_regular_file(file));
    const env::Replay replay = env::replay_from_json(Json::parse(io::read_file(file)));
    CHECK_EQ(replay.seed, i + 1);
    CHECK(replay.outcome == episode.outcome);
    CHECK_EQ(replay.teams.size(), 2u);
    CHECK_EQ(replay.teams[0].participants.at(0).controller, "bot:rush");
    CHECK(!replay.frames.empty());
  }
  // The report reads back as written.
  CHECK(env::eval_report_from_json(Json::parse(env::eval_report_to_json(report).dump())) == report);
}

TEST_CASE("fight runner: the same seeds give the same replay bytes and the same report") {
  const TempDir first("same_seed_a");
  const TempDir second("same_seed_b");
  const env::EvalReport a = run_fights(pack(), duels({5, 6}, first.path()));
  const env::EvalReport b = run_fights(pack(), duels({5, 6}, second.path()));
  CHECK_EQ(env::eval_report_to_json(a).dump(), env::eval_report_to_json(b).dump());
  for (const std::uint64_t seed : {5u, 6u}) {
    const std::string name = replay_file_name("duel_pistols", seed, false);
    const std::string bytes = io::read_file(first.path() / name);
    CHECK(!bytes.empty());
    CHECK(bytes == io::read_file(second.path() / name));
  }
  // Another seed is another fight.
  CHECK(io::read_file(first.path() / replay_file_name("duel_pistols", 5, false)) !=
        io::read_file(first.path() / replay_file_name("duel_pistols", 6, false)));
}

TEST_CASE("fight runner: without seeds one fight runs on the config's seed, else the scenario's") {
  FightRun run = duels({}, {});
  const env::EvalReport scenario_seed = run_fights(pack(), run);
  REQUIRE(scenario_seed.episodes.size() == 1u);
  CHECK_EQ(scenario_seed.episodes[0].seed, run.config.scenario.options.seed);
  run.config.seed = 9;
  const env::EvalReport config_seed = run_fights(pack(), run);
  REQUIRE(config_seed.episodes.size() == 1u);
  CHECK_EQ(config_seed.episodes[0].seed, 9u);
  CHECK(config_seed.seeds == std::vector<std::uint64_t>({9}));
}

TEST_CASE("fight runner: a team's controller is its squads' control, joined when they differ") {
  env::EnvConfig config = resolve_config(*pack(), library_config("raid_killbox_8v5", {}));
  REQUIRE(config.teams.size() == 2u);
  CHECK(team_controllers(config) == std::vector<std::string>({"vanilla", "vanilla"}));
  config.teams[1].squad_control = {"bot:rush", ""};
  config.teams[1].control = "bot:hold";
  CHECK(team_controllers(config) == std::vector<std::string>({"vanilla", "bot:rush+bot:hold"}));
  set_team_control(config, 1, "bot:deathball_focus");
  CHECK(config.teams[1].squad_control.empty());
  CHECK(team_controllers(config) == std::vector<std::string>({"vanilla", "bot:deathball_focus"}));
  CHECK_THROWS_AS(set_team_control(config, 2, "vanilla"), std::invalid_argument);
}

TEST_CASE("fight runner: a policy squad is refused, the policy needs a trainer") {
  FightRun run = duels({1}, {});
  run.config.teams[1].control = "policy";
  CHECK_THROWS_AS(team_controllers(resolve_config(*pack(), run.config)), std::invalid_argument);
  CHECK_THROWS_AS(run_fights(pack(), run), std::invalid_argument);
  run.config.teams[1].control = "bot:no_such_bot";
  CHECK_THROWS_AS(run_fights(pack(), run), std::invalid_argument);
}

TEST_CASE("fight runner: a scenario file resolves against the data directory") {
  env::EnvConfig config;
  config.scenario_file = "scenarios/duel_cover.json";
  config.data_dir = data_dir();
  const env::EnvConfig resolved = resolve_config(*pack(), config);
  CHECK(resolved.scenario_file.empty());
  CHECK_EQ(resolved.scenario.name, "duel_cover");
  CHECK_EQ(resolved.teams.size(), 2u);
  config.scenario_file = "scenarios/no_such_scenario.json";
  CHECK_THROWS(resolve_config(*pack(), config));
}

TEST_CASE("fight runner: the text report lists each fight and each controller per team") {
  const env::EvalReport report = run_fights(pack(), duels({1, 2}, {}));
  const std::string text = format_report(report, true);
  CHECK(text.find("duel_pistols (skirmisher vs skirmisher): 2 episodes") != std::string::npos);
  CHECK(text.find("  seed 1: team 0 bot:rush ") != std::string::npos);
  CHECK(text.find("  seed 2: team 0 bot:rush ") != std::string::npos);
  CHECK(text.find("| bot:rush | ") != std::string::npos);
  CHECK(text.find("| bot:hold | ") != std::string::npos);
  CHECK(format_report(report, false).find("  seed 1") == std::string::npos);
}

TEST_CASE("fight runner: the realistic raids by name run their fights, a paired evaluation and a dump") {
  // rwsim_fight, rwsim_eval and rwsim_replay_dump on each raid named as the
  // programs take it (--scenario raid_walls_outlanders): the vanilla pack
  // set, a fight to its outcome under the vanilla AI, its replay dumped with
  // the scenario's name and its teams, and both orderings of the paired
  // evaluation.
  for (const auto& [name, raiders] : {std::pair{"raid_walls_outlanders", "OutlanderRough"},
                                      std::pair{"raid_killbox_tribals", "TribeRough"},
                                      std::pair{"raid_bunker_imperials", "Empire"}}) {
    const std::string label(name);
    const TempDir replays("realistic_raid_replays");
    FightSource source;
    source.data_dir = data_dir();
    source.scenario = label;
    CHECK(source_pack_set(source) == PackSet{});
    const std::shared_ptr<const DataPack> loaded = load_source_pack(source);
    FightRun run;
    run.config = load_fight_config(source, *loaded);
    run.seeds = {1};
    run.replay_dir = replays.path();
    const env::EvalReport report = run_fights(loaded, run);
    REQUIRE(report.episodes.size() == 1u);
    CHECK(report.episodes[0].outcome.state != env::EpisodeState::Running);
    CHECK(report.team_roles == std::vector<std::string>({"defender", "attacker"}));
    const env::Replay replay =
        env::replay_from_json(Json::parse(io::read_file(replays.path() / (label + "-s1.replay.json"))));
    std::ostringstream out;
    dump_replay(replay, ReplayDumpOptions{}, out);
    CHECK(out.str().find(std::string(env::kReplayFormat) + ": " + label + ", seed 1") != std::string::npos);
    CHECK(out.str().find("actions of observation schema 2") != std::string::npos);
    CHECK(out.str().find("team 0 PlayerColony (faction 0, defender, colonist)") != std::string::npos);
    CHECK(out.str().find("team 1 " + std::string(raiders) + " (faction 1, attacker, raider)") != std::string::npos);

    PairedEval eval;
    eval.config = load_fight_config(source, *loaded);
    eval.a = "vanilla";
    eval.b = "bot:rush";
    eval.seeds = {2};
    const env::EvalReport paired = paired_eval(loaded, eval);
    REQUIRE(paired.episodes.size() == 2u);
    for (const env::EvalEpisode& episode : paired.episodes) CHECK(episode.outcome.state != env::EpisodeState::Running);
  }
}
