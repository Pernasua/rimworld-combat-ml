// The tools on a pack set: a scenario or an env config names the pack set the
// programs load (source_pack_set, load_source_pack), the fight runner, the
// paired evaluation and the bench run their fights on it, and the replay
// dump names it in its header. The pack set is the overlay fixture's
// (sim/data/tests/mod_pack_fixture.hpp) in a temporary data directory.

#include <sstream>
#include <string>
#include <vector>

#include "../../data/tests/mod_pack_fixture.hpp"
#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/env/replay.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/tools/bench.hpp"
#include "rwsim/tools/cli.hpp"
#include "rwsim/tools/fight_runner.hpp"
#include "rwsim/tools/paired_eval.hpp"
#include "rwsim/tools/replay_dump.hpp"
#include "tools_fixture.hpp"

using namespace rwsim;
using namespace rwsim::tools;
using namespace rwsim::tools_test;

namespace {

// A data directory with the fixture's packs, its duel as
// scenarios/fixture_duel.json and a config naming the pack set.
struct FixtureData {
  data_test::FixturePacks packs;

  explicit FixtureData(std::string_view name) : packs(name) {
    io::write_file(root() / "scenarios" / "fixture_duel.json", data_test::fixture_duel_scenario().dump(2));
    io::write_file(root() / "fixture.config.json", R"({"format": "rwsim-env-config-1",
      "mod_packs": ["mods/overlay_fixture.json"], "scenario_file": "scenarios/fixture_duel.json"})");
  }
  const std::filesystem::path& root() const { return packs.root(); }

  FightSource scenario_source() const {
    FightSource source;
    source.data_dir = root();
    source.scenario = "fixture_duel";
    return source;
  }
};

}  // namespace

TEST_CASE("tools pack set: the programs load the pack set a scenario or a config names") {
  const FixtureData data("tools_source");
  const FightSource source = data.scenario_source();
  CHECK(source_pack_set(source) == data_test::fixture_set());
  const std::shared_ptr<const DataPack> pack = load_source_pack(source);
  CHECK(pack->pack_set() == data_test::fixture_set());
  const env::EnvConfig config = load_fight_config(source, *pack);
  CHECK(config.pack_set == data_test::fixture_set());
  CHECK(config.scenario.pack_set == data_test::fixture_set());
  CHECK_EQ(config.scenario.teams[0].squads[0].pawns[0].weapon, "Gun_FixtureCarbine");

  FightSource from_config;
  from_config.data_dir = data.root();
  from_config.config = data.root() / "fixture.config.json";
  CHECK(source_pack_set(from_config) == data_test::fixture_set());
  const env::EnvConfig read = load_fight_config(from_config, *load_source_pack(from_config));
  CHECK(read.pack_set == data_test::fixture_set());
  CHECK(read.scenario == config.scenario);

  // A library scenario names the vanilla pack set, which the programs load
  // from the same folder.
  FightSource library;
  library.data_dir = data_dir();
  library.scenario = "duel_pistols";
  CHECK(source_pack_set(library) == PackSet{});
  library.pack = data.packs.vanilla_file();
  CHECK(load_source_pack(library)->mod_packs().empty());
}

TEST_CASE("tools pack set: fights and a paired evaluation on an overlay pack set, the dump naming it") {
  const FixtureData data("tools_fights");
  const TempDir replays("pack_set_replays");
  const FightSource source = data.scenario_source();
  const std::shared_ptr<const DataPack> pack = load_source_pack(source);
  FightRun run;
  run.config = load_fight_config(source, *pack);
  set_team_control(run.config, 0, "bot:rush");
  set_team_control(run.config, 1, "bot:hold");
  run.seeds = {1, 2};
  run.replay_dir = replays.path();
  const env::EvalReport report = run_fights(pack, run);
  REQUIRE(report.episodes.size() == 2u);
  CHECK(report.scenario.at("mod_packs") == Json::parse(R"(["mods/overlay_fixture.json"])"));
  for (const env::EvalEpisode& episode : report.episodes) CHECK(episode.outcome.state != env::EpisodeState::Running);

  const env::Replay replay =
      env::replay_from_json(Json::parse(io::read_file(replays.path() / "fixture_duel-s1.replay.json")));
  CHECK_EQ(replay.pack_source_hash, pack->source_hash());
  std::ostringstream out;
  dump_replay(replay, ReplayDumpOptions{}, out);
  std::istringstream lines(out.str());
  std::string first;
  std::string second;
  std::getline(lines, first);
  std::getline(lines, second);
  CHECK_EQ(first, "rwsim-replay-4: fixture_duel, seed 1");
  CHECK(second.starts_with("pack " + pack->source_hash() + " (game "));
  CHECK(second.ends_with(") with ruleset vanilla, mod packs [mods/overlay_fixture.json]"));

  PairedEval eval;
  eval.config = load_fight_config(source, *pack);
  eval.a = "bot:rush";
  eval.b = "bot:hold";
  eval.seeds = {3};
  const env::EvalReport paired = paired_eval(pack, eval);
  REQUIRE(paired.episodes.size() == 2u);
  CHECK(paired.episodes[1].mirrored);
}

TEST_CASE("tools pack set: a bench case runs on the pack set its scenario names") {
  const FixtureData data("tools_bench");
  PackSetCache packs(data.packs.vanilla_file());
  for (const BenchMode mode : {BenchMode::Sim, BenchMode::Env}) {
    BenchCase bench{"fixture", "fixture_duel", mode, {}, 1, 0};
    if (mode == BenchMode::Env) bench.controls = {"bot:rush", "bot:hold"};
    const std::shared_ptr<const DataPack> pack =
        packs.get(scenario::scenario_file_pack_set(bench_scenario_path(data.root(), bench)).mod_packs);
    CHECK(pack->pack_set() == data_test::fixture_set());
    const BenchResult result = run_bench_case(pack, data.root(), bench, 0, 1);
    REQUIRE(result.samples.size() == 1u);
    CHECK_EQ(result.samples[0].episodes, 1);
    CHECK(result.samples[0].ticks > 0);
  }
}

TEST_CASE("tools pack set: a Combat Extended library scenario by name runs its fights, an evaluation and a dump") {
  // ce_duel_cover names the Combat Extended pack set, which the programs load
  // from the repository's packs: rwsim_fight's runs, rwsim_eval's paired
  // fights and rwsim_replay_dump's header all name it.
  const TempDir replays("ce_library_replays");
  FightSource source;
  source.data_dir = data_dir();
  source.scenario = "ce_duel_cover";
  const PackSet ce_set{Ruleset::CombatExtended, {"mods/combat_extended.json"}};
  CHECK(source_pack_set(source) == ce_set);
  const std::shared_ptr<const DataPack> pack = load_source_pack(source);
  CHECK(pack->pack_set() == ce_set);
  FightRun run;
  run.config = load_fight_config(source, *pack);
  run.seeds = {1};
  run.replay_dir = replays.path();
  const env::EvalReport report = run_fights(pack, run);
  REQUIRE(report.episodes.size() == 1u);
  CHECK(report.episodes[0].outcome.state != env::EpisodeState::Running);
  const env::Replay replay =
      env::replay_from_json(Json::parse(io::read_file(replays.path() / "ce_duel_cover-s1.replay.json")));
  std::ostringstream out;
  dump_replay(replay, ReplayDumpOptions{}, out);
  CHECK(out.str().find("with ruleset combat_extended, mod packs [mods/combat_extended.json]") != std::string::npos);
  CHECK(out.str().find("actions of observation schema 3") != std::string::npos);

  PairedEval eval;
  eval.config = load_fight_config(source, *pack);
  eval.a = "vanilla";
  eval.b = "bot:rush";
  eval.seeds = {2};
  const env::EvalReport paired = paired_eval(pack, eval);
  REQUIRE(paired.episodes.size() == 2u);
  for (const env::EvalEpisode& episode : paired.episodes) CHECK(episode.outcome.state != env::EpisodeState::Running);
}
