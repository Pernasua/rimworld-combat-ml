// Golden fights observed in schemas v4 and v4_ce: the squad_4v4_rooms and
// team_8v8_chokepoint library scenarios (every pawn on the game's trees)
// built through make_simulation, the second also moved onto the Combat
// Extended pack set. As in test_golden.cpp, every tick's
// Simulation::state_hash() is folded into one FNV-1a 64 digest and at each
// checkpoint every spawned participant's v4 (v4_ce) observation, byte for
// byte, into a second; each observation is also built through an
// observation cache kept for the whole run and must give the same bytes. A
// mismatch prints the digests this build gives: a change of a v4 field or
// usable, or of a rule they read, moves them, and its slice records them
// again with the reason.
//
// At each checkpoint the same pawn's observation in the base schema (v2,
// v3_ce) is built at the same state, and the v4 observation projected onto
// the base equals it: every family but the ability rows and cells, with the
// kinds, Move and Attack parts of the action mask (Use ability's kind
// aside); the whole observation where v4 lists none of its own usables for
// the pawn (its usable list is the base list), since v4 only adds usables.
// So a v4 observation's base
// columns are the base schema's values, which is what lets a policy of the
// base schema read a v4 env through the projection and the weight surgery
// start the v4 brain from the base one. The digests were recorded again when a
// downed or dead pawn came to drop its gear (Pawn.DropAndForbidEverything),
// which the sim had deferred. The vanilla fights' digests were recorded again
// when the game's damage workers came to follow the decompile; the v4_ce
// fight's did not move. The v4_ce fight's again when the pawns came to have
// the game's mood, which CE's suppression threshold and the state hash of a
// pawn with CompSuppressable read (golden ce's reason; its observations
// from tick 1000); the vanilla fights' did not move, as no vanilla rule of a
// fight reads the mood. Every digest again when the path follower came to
// follow the decompile (golden's reason): the states and observations of all
// three fights from tick 500.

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
  explicit Observers(const ObservationSchema& schema)
      : schema(schema), buffers(schema), cached(schema), base_buffers(*schema.base), projected(*schema.base) {}

  const ObservationSchema& schema;
  ObservationBuilder builder;
  Buffers buffers;
  ObservationCache cache;
  ObservationBuilder cached_builder;
  Buffers cached;
  ObservationBuilder base_builder;
  Buffers base_buffers;
  Buffers projected;
  // Observations compared with the base whole, and in part.
  int whole = 0;
  int partial = 0;
};

// Schema v4 lists a usable of its own for the pawn (Coagulate, a drafted
// order, a weapon order): its usable list is not the base schema's.
bool lists_v4_usable(World& world, const ObservationBuilder& builder, const Pawn& pawn) {
  std::vector<Usable> base;
  std::vector<Usable> v4;
  usable_things(world, pawn, base);
  usable_things(world, pawn, v4, UsableSet::V4);
  drafted_order_usables(pawn, builder.context().teammates, v4);
  weapon_order_usables(world, pawn, v4);
  return v4 != base;
}

// The v4 observation projected onto the base equals the base observation.
void check_projection(World& world, const Pawn& pawn, Observers& o) {
  const ObservationSchema& base = *o.schema.base;
  project_observation(o.schema, base, o.buffers.view(), o.projected.view());
  if (!lists_v4_usable(world, o.builder, pawn)) {
    ++o.whole;
    CHECK(o.projected.features == o.base_buffers.features);
    CHECK(o.projected.token_mask == o.base_buffers.token_mask);
    CHECK(o.projected.action_mask == o.base_buffers.action_mask);
    return;
  }
  ++o.partial;
  for (const TokenFamily& family : base.families) {
    if (family.name == "ability" || family.name == "ability_cell") continue;
    for (int i = 0; i < family.max_rows; ++i) {
      const std::size_t mask = static_cast<std::size_t>(family.mask_offset + i);
      CHECK_EQ(o.projected.token_mask[mask], o.base_buffers.token_mask[mask]);
    }
    for (int i = 0; i < family.max_rows * family.width; ++i) {
      const std::size_t at = static_cast<std::size_t>(family.feature_offset + i);
      CHECK_EQ(o.projected.features[at], o.base_buffers.features[at]);
    }
  }
  for (int i = 0; i < base.ability_mask_offset; ++i) {
    if (i == base.kind_mask_offset + static_cast<int>(ActionKind::UseAbility)) continue;
    CHECK_EQ(o.projected.action_mask[static_cast<std::size_t>(i)], o.base_buffers.action_mask[static_cast<std::size_t>(i)]);
  }
}

void observe_all(World& world, const EpisodeView& episode, const std::vector<Pawn*>& participants, Observers& o,
                 GoldenObservations& observations) {
  for (Pawn* pawn : participants) {
    observations.participant(*pawn);
    if (!pawn->spawned) continue;
    {
      const ObservationCache::StatScope stats(&o.cache, world);
      o.cached_builder.build(world, episode, *pawn, o.cached.view(), &o.cache, &o.schema);
    }
    o.builder.build(world, episode, *pawn, o.buffers.view(), nullptr, &o.schema);
    CHECK(o.cached.features == o.buffers.features);
    CHECK(o.cached.token_mask == o.buffers.token_mask);
    CHECK(o.cached.action_mask == o.buffers.action_mask);
    o.base_builder.build(world, episode, *pawn, o.base_buffers.view(), nullptr, o.schema.base);
    check_projection(world, *pawn, o);
    observations.observation(world.tick(), pawn->id, o.buffers);
  }
}

std::vector<std::uint64_t> run(scenario::BuiltScenario built, const ObservationSchema& schema,
                               GoldenObservations& observations) {
  game::Simulation& sim = *built.sim;
  const EpisodeView episode = episode_of(built.instance);
  const std::vector<Pawn*> participants = participants_of(built);
  Observers observers(schema);
  auto states = run_golden(sim, kTicks, observations, [&] {
    observe_all(sim.world(), episode, participants, observers, observations);
  });
  // The fights wound pawns, so the field tend shows.
  CHECK(observers.partial > 0);
  CHECK(observers.whole > 0);
  return states;
}

}  // namespace

TEST_CASE("golden v4: vanilla fights keep their state hashes and v4 observation bytes, v2's columns as v2") {
  for (const std::string_view name : {"squad_4v4_rooms", "team_8v8_chokepoint"}) {
    const auto run_fight = [name](GoldenObservations& observations) {
      return run(build_library_scenario(name, 21), ObservationSchema::v4(), observations);
    };
    if (name == "squad_4v4_rooms") {
      check_golden("v4 squad_4v4_rooms seed 21", run_fight,
                   {{0x871641091732eae5ull, 0x7cdad7016fdd9456ull, 0x13f0923e61ef3bebull, 0x8fcfd46a64e0a0ebull},
                    {0xbe018d17b6c2a3cbull, 0x1f55e1ffcc0f7b46ull, 0xf964afa6d27bc8a1ull, 0x44bbbd5f4a448683ull,
                     0x79d20e8975de64b2ull}});
    } else {
      check_golden("v4 team_8v8_chokepoint seed 21", run_fight,
                   {{0x7c00bd60eaeb85b1ull, 0x09124f3848d3483eull, 0x4fe0dc96cc63df31ull, 0x9f7e6e2eb4133e1eull},
                    {0x3df42bd4d6a6bf81ull, 0xacb89109f23e3f76ull, 0xa6be7eee74902cefull, 0xc1044c3d7e24452eull,
                     0x9c398f79a9630d36ull}});
    }
  }
}

TEST_CASE("golden v4_ce: a Combat Extended fight keeps its state hashes and v4_ce bytes, v3_ce's columns as v3_ce") {
  const auto run_fight = [](GoldenObservations& observations) {
    scenario::BuiltScenario built =
        scenario::make_simulation(ce_pack(), ce_library_spec("team_8v8_chokepoint"), 21, test::source_path("data"));
    REQUIRE(built.sim->world().ruleset() == Ruleset::CombatExtended);
    return run(std::move(built), ObservationSchema::v4_ce(), observations);
  };
  // The state digests are golden ce's for the same fight: observing changes nothing.
  // At tick 2000 pawn 449 can no longer draw its empty assault rifle
  // without compatible rounds. Only its usable rows and action mask changed.
  check_golden("v4_ce team_8v8_chokepoint seed 21", run_fight,
               {{0xa7bc80fcec375f54ull, 0x1891cab2aecc5525ull, 0x85b88c850d7cfa4full, 0x5a852aa316bf0657ull},
                {0xc357bcabf0d5c551ull, 0x97adacabe94cfb83ull, 0x4fb5b29c063de3cbull, 0xf92e62899a720964ull,
                 0x9d8c578233ccf502ull}}, Ruleset::CombatExtended);
}
