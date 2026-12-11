// The Combat Extended library (scenario_spec.hpp kCeLibraryScenarios) through
// the Env: each scenario file names its pack set, an env config built from it
// runs on that set and observes schema v3_ce, and each fight plays to its
// episode outcome under the vanilla AI on every squad, the same seed twice
// alike state hash for state hash, another seed another fight.

#include <string>
#include <string_view>

#include "ce_env_fixture.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

scenario::ScenarioSpec ce_library_file(std::string_view name) {
  return scenario::load_scenario_file(test::source_path("data/scenarios/" + std::string(name) + ".json"), *ce_pack());
}

RunLog play(const scenario::ScenarioSpec& spec, std::uint64_t seed) {
  EnvConfig config = ce_config_for(spec, std::vector<std::string>(spec.teams.size(), "vanilla"));
  config.data_dir = data_dir();
  Env env(ce_pack(), config);
  CHECK_EQ(env.schema().version, 3);
  return run_episode(env, seed);
}

}  // namespace

TEST_CASE("ce library env: every Combat Extended library scenario plays to its outcome, a seed twice alike") {
  for (const std::string_view name : scenario::kCeLibraryScenarios) {
    const std::string label(name);
    const std::filesystem::path path = test::source_path("data/scenarios/" + label + ".json");
    CHECK(scenario::scenario_file_pack_set(path) == (PackSet{Ruleset::CombatExtended, {"mods/combat_extended.json"}}));
    const scenario::ScenarioSpec spec = ce_library_file(name);
    const RunLog first = play(spec, 2);
    const RunLog again = play(spec, 2);
    const RunLog other = play(spec, 3);
    if (first.outcome.state == EpisodeState::Running) test::fail(__FILE__, __LINE__, label + " did not end");
    CHECK(first.hashes == again.hashes);
    CHECK(first.outcome.end_tick == again.outcome.end_tick);
    CHECK(first.hashes != other.hashes);
    std::printf("ce library env: %s seed 2 ended at tick %d after %d steps\n", label.c_str(), first.outcome.end_tick,
                first.steps);
  }
}
