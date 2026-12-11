// The speed bench (bench.hpp): small cases of each mode run, repeat their
// work exactly and print their table; the default cases name library files,
// the Combat Extended library's on its pack set; impossible cases are refused. No assertion on speed: the machine is
// shared and the numbers are the report's (docs/bench.md).

#include <cstdio>
#include <stdexcept>

#include "rwsim/data/pack_set.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/tools/bench.hpp"
#include "tools_fixture.hpp"

using namespace rwsim;
using namespace rwsim::tools;
using namespace rwsim::tools_test;

TEST_CASE("bench: a small case of each mode runs, repeats its work and prints its table") {
  const std::vector<BenchCase> cases = {
      {"1v1", "duel_pistols", BenchMode::Sim, {}, 1, 0},
      {"1v1", "duel_pistols", BenchMode::Env, {"bot:rush", "bot:range"}, 1, 0},
      {"1v1", "duel_pistols", BenchMode::Policy, {"policy", "bot:range"}, 1, 300},
  };
  std::vector<BenchResult> results;
  for (const BenchCase& bench : cases) {
    results.push_back(run_bench_case(pack(), data_dir(), bench, 1, 2));
    const BenchResult& r = results.back();
    REQUIRE(r.samples.size() == 2u);
    CHECK_EQ(r.warmup, 1);
    for (const BenchSample& s : r.samples) {
      CHECK_EQ(s.episodes, 1);
      CHECK(s.ticks > 0);
      CHECK_EQ(s.ticks, r.samples[0].ticks);
      CHECK(s.run_seconds > 0.0);
    }
    const BenchSpread ticks = r.ticks_per_second();
    CHECK(ticks.min <= ticks.median);
    CHECK(ticks.median <= ticks.max);
    CHECK(ticks.min > 0.0);
  }
  // The policy rollout ends by 300 ticks, truncated, having answered
  // decisions.
  CHECK(results[2].samples[0].ticks <= 300);
  CHECK(results[2].samples[0].steps > 0);
  CHECK(results[2].samples[0].decisions >= results[2].samples[0].steps);
  CHECK(results[2].steps_per_second().median > 0.0);
  CHECK_EQ(results[0].steps_per_second().median, 0.0);
  const std::string table = bench_table(results);
  std::printf("%s", table.c_str());
  CHECK(table.find("| 1v1 duel_pistols | sim | vanilla AI | 1 |") != std::string::npos);
  CHECK(table.find("| 1v1 duel_pistols | policy | policy vs bot:range, truncated at 300 | 1 |") != std::string::npos);
}

TEST_CASE("bench: the pure simulation and the Env under the vanilla AI run the same duel") {
  // The soak's stop rule and the env's outcome agree on a duel: the fight
  // ends the tick one gunner is down.
  const BenchResult sim = run_bench_case(pack(), data_dir(), {"1v1", "duel_pistols", BenchMode::Sim, {}, 2, 0}, 0, 1);
  const BenchResult env =
      run_bench_case(pack(), data_dir(), {"1v1", "duel_pistols", BenchMode::Env, {"vanilla", "vanilla"}, 2, 0}, 0, 1);
  CHECK_EQ(sim.samples[0].ticks, env.samples[0].ticks);
}

TEST_CASE("bench: a policy case plays the same rollouts with the observation cache off") {
  BenchCase bench{"5v5", "bench_5v5_open", BenchMode::Policy, {"policy", "bot:rush"}, 1, 400};
  const BenchResult on = run_bench_case(pack(), data_dir(), bench, 0, 1);
  bench.observation_cache = false;
  const BenchResult off = run_bench_case(pack(), data_dir(), bench, 0, 1);
  CHECK_EQ(on.samples[0].ticks, off.samples[0].ticks);
  CHECK_EQ(on.samples[0].steps, off.samples[0].steps);
  CHECK_EQ(on.samples[0].decisions, off.samples[0].decisions);
  CHECK(on.samples[0].steps > 10);
  const std::string row = "| policy vs bot:rush, truncated at 400, observation cache off | 1 |";
  CHECK(bench_table({off}).find(row) != std::string::npos);
}

TEST_CASE("bench: the default cases cover the vanilla fights in every mode on files that exist") {
  const std::vector<BenchCase> cases = default_bench_cases();
  for (const std::string fight : {"1v1", "5v5", "killbox", "full_suite", "raids"}) {
    for (const BenchMode mode : {BenchMode::Sim, BenchMode::Env, BenchMode::Policy}) {
      bool found = false;
      for (const BenchCase& c : cases) found = found || (c.fight == fight && c.mode == mode);
      CHECK(found);
    }
  }
  for (const BenchCase& c : cases) {
    CHECK(std::filesystem::is_regular_file(data_dir() / "scenarios" / (c.scenario + ".json")));
  }
}

TEST_CASE("bench: impossible cases are refused") {
  const auto run = [](BenchCase bench, int warmup, int repeats) {
    return run_bench_case(pack(), data_dir(), bench, warmup, repeats);
  };
  CHECK_THROWS_AS(run({"1v1", "duel_pistols", BenchMode::Sim, {"bot:rush", "bot:hold"}, 1, 0}, 0, 1),
                  std::invalid_argument);
  CHECK_THROWS_AS(run({"1v1", "duel_pistols", BenchMode::Env, {"policy", "bot:hold"}, 1, 0}, 0, 1),
                  std::invalid_argument);
  CHECK_THROWS_AS(run({"1v1", "duel_pistols", BenchMode::Policy, {"bot:rush", "bot:hold"}, 1, 0}, 0, 1),
                  std::invalid_argument);
  CHECK_THROWS_AS(run({"1v1", "duel_pistols", BenchMode::Sim, {}, 1, 0}, 0, 0), std::invalid_argument);
  CHECK_THROWS_AS(run({"1v1", "duel_pistols", BenchMode::Sim, {}, 0, 0}, 0, 1), std::invalid_argument);
  CHECK_THROWS_AS(parse_bench_mode("fast"), std::invalid_argument);
  CHECK(parse_bench_mode("policy") == BenchMode::Policy);
}

TEST_CASE("bench: the Combat Extended library's cases run on its pack set") {
  // The default cases' ce fight: each mode of each scenario of the library,
  // whose files name the Combat Extended pack set; a duel of each mode runs
  // on it and repeats its work.
  int ce_cases = 0;
  for (const BenchCase& c : default_bench_cases()) {
    if (c.fight != "ce") continue;
    ++ce_cases;
    CHECK(scenario::scenario_file_pack_set(bench_scenario_path(data_dir(), c)).ruleset == Ruleset::CombatExtended);
  }
  CHECK_EQ(ce_cases, 12);
  PackSetCache packs(data_dir() / "packs" / "vanilla.json");
  const std::shared_ptr<const DataPack> ce = packs.get({"mods/combat_extended.json"});
  for (const BenchCase& bench : {BenchCase{"ce", "ce_duel_cover", BenchMode::Sim, {}, 1, 0},
                                 BenchCase{"ce", "ce_duel_cover", BenchMode::Env, {"vanilla", "vanilla"}, 1, 0},
                                 BenchCase{"ce", "ce_duel_cover", BenchMode::Policy, {"policy", "vanilla"}, 1, 300}}) {
    const BenchResult r = run_bench_case(ce, data_dir(), bench, 0, 2);
    REQUIRE(r.samples.size() == 2u);
    CHECK(r.samples[0].ticks > 0);
    CHECK_EQ(r.samples[0].ticks, r.samples[1].ticks);
  }
}

TEST_CASE("bench: the realistic raids' cases run in each mode, the policy on the colonists") {
  int raids = 0;
  for (const BenchCase& c : default_bench_cases()) {
    if (c.fight != "raids") continue;
    ++raids;
    CHECK(scenario::scenario_file_pack_set(bench_scenario_path(data_dir(), c)) == PackSet{});
    if (c.mode == BenchMode::Policy) CHECK((c.controls == std::vector<std::string>{"policy", "vanilla"}));
  }
  CHECK_EQ(raids, 9);
  for (const BenchCase& bench :
       {BenchCase{"raids", "raid_bunker_imperials", BenchMode::Sim, {}, 1, 0},
        BenchCase{"raids", "raid_bunker_imperials", BenchMode::Env, {"vanilla", "vanilla"}, 1, 0},
        BenchCase{"raids", "raid_bunker_imperials", BenchMode::Policy, {"policy", "vanilla"}, 1, 300}}) {
    const BenchResult r = run_bench_case(pack(), data_dir(), bench, 0, 2);
    REQUIRE(r.samples.size() == 2u);
    CHECK(r.samples[0].ticks > 0);
    CHECK_EQ(r.samples[0].ticks, r.samples[1].ticks);
  }
}
