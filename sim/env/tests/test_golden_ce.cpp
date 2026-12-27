// Golden Combat Extended fights with observations: the team_8v8_chokepoint
// and squad_4v4_rooms library scenarios moved onto the Combat Extended pack
// set (every pawn on the game's trees, the fight on CE's rules) and built
// through make_simulation. As in test_golden.cpp, every tick's
// Simulation::state_hash() is folded into one FNV-1a 64 digest and at each
// checkpoint every spawned participant's schema v3_ce observation (the
// feature, token mask and action mask buffers, byte for byte, unprojected)
// into a second; each observation is also built through an observation
// cache kept for the whole run and must give the same bytes. A mismatch
// prints the digests this build gives: a change of a CE rule or of a v3_ce
// field moves them, and its slice records them again with the reason. Both
// fights engage (suppression, crouching, spent magazines, a reload, downs and
// deaths by tick 2000). The digests were recorded at ce-schema's v3_ce with
// CE's tactical AI (ce-firemodes-ai) running for the game's AI; the state
// digests again once CE's unguarded cooldowns started long ago (the
// fight-start convention), fields the state hash reads, while the
// observations stayed the same. team_8v8_chokepoint's both again at
// ce-scenarios: its gunners given a two-handed gun no longer keep the
// ballistic shield they were generated with (CE's GenerateGearFor postfix
// after the loadout overrides), which barred their shots. Both fights' digests
// again when a downed or dead pawn came to drop its gear
// (Pawn.DropAndForbidEverything, with CE's TryDropEquipment postfix), which
// the sim had deferred. Both again when the pawns came to have the game's
// mood: CE's suppression threshold reads it (CompSuppressable
// .CurrentMoodCached, the constant 0.5 before) and the state hash reads it
// for every pawn with CompSuppressable, so the state digests move from the
// first checkpoint, and the observations from tick 1000 in
// team_8v8_chokepoint and from tick 500 in squad_4v4_rooms, as the raiders'
// moods rise toward their expectations and the suppressions part. Both again
// when the path follower came to follow the decompile (Pawn_PathFollower's
// last-node TrySetNewPathRequest, blocked cells, NeedNewPath and collision
// branch, PawnUtility.PawnBlockingPathAt and the path finder's blocked
// pawns): team_8v8_chokepoint's states from the first checkpoint,
// squad_4v4_rooms's from tick 1500, and both fights' observations from tick
// 500.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "ce_env_fixture.hpp"
#include "env_fixture.hpp"
#include "library_scenario.hpp"
#include "golden_observations.hpp"
#include "rwsim/game/simulation.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

constexpr int kTicks = 2000;

struct Observers {
  ObservationBuilder builder;
  Buffers buffers{ObservationSchema::v3_ce()};
  ObservationCache cache;
  ObservationBuilder cached_builder;
  Buffers cached{ObservationSchema::v3_ce()};
};

void observe_all(World& world, const EpisodeView& episode, const std::vector<Pawn*>& participants, Observers& o,
                 GoldenObservations& observations) {
  for (Pawn* pawn : participants) {
    observations.participant(*pawn);
    if (!pawn->spawned) continue;
    {
      const ObservationCache::StatScope stats(&o.cache, world);
      o.cached_builder.build(world, episode, *pawn, o.cached.view(), &o.cache);
    }
    o.builder.build(world, episode, *pawn, o.buffers.view());
    CHECK(o.cached.features == o.buffers.features);
    CHECK(o.cached.token_mask == o.buffers.token_mask);
    CHECK(o.cached.action_mask == o.buffers.action_mask);
    observations.observation(world.tick(), pawn->id, o.buffers);
  }
}

std::vector<std::uint64_t> ce_library(std::string_view name, std::uint64_t seed,
                                      GoldenObservations& observations) {
  scenario::BuiltScenario built =
      scenario::make_simulation(ce_pack(), ce_library_spec(name), seed, test::source_path("data"));
  game::Simulation& sim = *built.sim;
  REQUIRE(sim.world().ruleset() == Ruleset::CombatExtended);
  const EpisodeView episode = episode_of(built.instance);
  const std::vector<Pawn*> participants = participants_of(built);
  Observers observers;
  return run_golden(sim, kTicks, observations, [&] {
    observe_all(sim.world(), episode, participants, observers, observations);
  });
}

}  // namespace

TEST_CASE("golden ce: Combat Extended fights keep their state hashes and v3_ce observation bytes") {
  // Close allies in the chokepoint trigger ally_in_line_of_fire even within five cells.
  check_golden("v3_ce team_8v8_chokepoint seed 21",
               [](GoldenObservations& obs) { return ce_library("team_8v8_chokepoint", 21, obs); },
               {{0xa7bc80fcec375f54ull, 0x1891cab2aecc5525ull, 0x85b88c850d7cfa4full, 0x5a852aa316bf0657ull},
                {0x668a58968a14f93cull, 0x8af975e5b2836337ull, 0x70c74f30fa0da766ull, 0x3e630b49c333682dull,
                 0xb9fe77cac990a338ull}}, Ruleset::CombatExtended);
  check_golden("v3_ce squad_4v4_rooms seed 21",
               [](GoldenObservations& obs) { return ce_library("squad_4v4_rooms", 21, obs); },
               {{0xe0a02c4a45830ae0ull, 0x08f6698ddb55c850ull, 0x0e7fd0382397fe21ull, 0x781a25544ad931c1ull},
                {0x38d7c45ae43ea857ull, 0x8d5fd243ac88ed67ull, 0x3b87f0b6dbe4dc29ull, 0xc93cf0f3af5e4d39ull,
                 0xa35af235099efd9full}}, Ruleset::CombatExtended);
}
