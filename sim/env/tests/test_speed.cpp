// Speed: ticks per second of the raid_killbox_8v5 library scenario under the
// game's AI (make_simulation, seed 21, 2000 ticks), and the time one
// observation of a pawn takes to build on it, at the first tick and after the
// run, without and with an observation cache (every participant observed at
// one tick: the cache's best case). One thread, no assertion: the numbers are
// for the reports. The game
// area's speed test measures the rifle fights; the playbook's target is
// 60,000 ticks a second for a scripted 5 against 5.

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <vector>

#include "env_fixture.hpp"
#include "library_scenario.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

double seconds_since(std::chrono::steady_clock::time_point begin) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
}

}  // namespace

TEST_CASE("speed: the raid_killbox_8v5 library scenario for 2000 ticks and its observations per pawn") {
  scenario::BuiltScenario built = build_library_scenario("raid_killbox_8v5", 21);
  World& world = built.sim->world();
  const EpisodeView episode = episode_of(built.instance);
  const std::vector<Pawn*> participants = participants_of(built);
  ObservationBuilder builder;
  Buffers buffers{ObservationSchema::v2()};

  // Every spawned participant observed five times over, each round through a
  // fresh cache when one is asked for.
  const auto observe = [&](const char* when, bool cached) {
    constexpr int kRounds = 5;
    int builds = 0;
    const auto begin = std::chrono::steady_clock::now();
    for (int round = 0; round < kRounds; ++round) {
      ObservationCache cache;
      const ObservationCache::StatScope stats(cached ? &cache : nullptr, world);
      for (Pawn* pawn : participants) {
        if (!pawn->spawned) continue;
        builder.build(world, episode, *pawn, buffers.view(), cached ? &cache : nullptr);
        ++builds;
      }
    }
    const double seconds = seconds_since(begin);
    std::printf("speed: raid_killbox_8v5 observation %s%s: %d builds, %.3f ms per pawn\n", when,
                cached ? " with a cache" : "", builds, builds > 0 ? 1000.0 * seconds / builds : 0.0);
  };

  observe("at tick 0", false);
  observe("at tick 0", true);
  constexpr int kTicks = 2000;
  const auto begin = std::chrono::steady_clock::now();
  built.sim->run(kTicks);
  const double seconds = seconds_since(begin);
  std::size_t standing = 0;
  for (const Pawn* pawn : participants) standing += pawn->spawned && !pawn->dead() && !pawn->downed() ? 1 : 0;
  std::printf("speed: raid_killbox_8v5 under the game's AI: %d ticks in %.3f s, %.0f ticks/s (%zu of %zu pawns "
              "standing at the end)\n",
              kTicks, seconds, kTicks / seconds, standing, participants.size());
  observe("after 2000 ticks", false);
  observe("after 2000 ticks", true);
  CHECK_EQ(world.tick(), kTicks);
}
