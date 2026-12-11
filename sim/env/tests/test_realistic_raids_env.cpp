// The library's realistic raids (raid_walls_outlanders, raid_killbox_tribals,
// raid_bunker_imperials) through the Env, on the vanilla pack set and schema
// v2 by default: each plays to its episode outcome under the vanilla AI on
// both sides, the same seed twice alike state hash for state hash and another
// seed another fight; and with the colonists under a policy answered from its
// mask, each plays alike twice.

#include <cstdio>
#include <string>
#include <string_view>

#include "env_run_fixture.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

constexpr std::string_view kRaids[] = {"raid_walls_outlanders", "raid_killbox_tribals", "raid_bunker_imperials"};

RunLog play(const scenario::ScenarioSpec& spec, const std::vector<std::string>& controls, std::uint64_t seed,
            const Policy& policy = continue_action) {
  Env env(world_test::vanilla_pack(), config_for(spec, controls));
  CHECK_EQ(env.schema().version, 2);
  return run_episode(env, seed, policy);
}

}  // namespace

TEST_CASE("realistic raids env: each raid plays to its outcome under the vanilla AI, a seed twice alike") {
  for (const std::string_view name : kRaids) {
    const std::string label(name);
    CHECK(scenario::scenario_file_pack_set(test::source_path("data/scenarios/" + label + ".json")) == PackSet{});
    const scenario::ScenarioSpec spec = library_spec(name);
    const RunLog first = play(spec, {"vanilla", "vanilla"}, 2);
    const RunLog again = play(spec, {"vanilla", "vanilla"}, 2);
    const RunLog other = play(spec, {"vanilla", "vanilla"}, 3);
    if (first.outcome.state == EpisodeState::Running) test::fail(__FILE__, __LINE__, label + " did not end");
    CHECK(first.hashes == again.hashes);
    CHECK(first.outcome.end_tick == again.outcome.end_tick);
    CHECK(first.hashes != other.hashes);
    std::printf("realistic raids env: %s seed 2 ended at tick %d after %d steps\n", label.c_str(),
                first.outcome.end_tick, first.steps);
  }
}

TEST_CASE("realistic raids env: the colonists under a policy play each raid alike twice") {
  for (const std::string_view name : kRaids) {
    const std::string label(name);
    const scenario::ScenarioSpec spec = library_spec(name);
    const RunLog first = play(spec, {"policy", "vanilla"}, 4, scripted_policy);
    const RunLog again = play(spec, {"policy", "vanilla"}, 4, scripted_policy);
    if (first.outcome.state == EpisodeState::Running) test::fail(__FILE__, __LINE__, label + " did not end");
    CHECK(!first.decisions.empty());
    CHECK(first.hashes == again.hashes);
    CHECK(first.decisions == again.decisions);
  }
}
