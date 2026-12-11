// Determinism (docs/adr/0001) and live observations through the Env: the
// same config, seed and actions give the same state hash after every step,
// the same reward events and the same observation bytes; another seed
// differs. The full-suite squad and raid repeat with a seeded random legal
// policy that uses abilities, packs and drugs on both sides. The enemy rows' stance, warmup, cooldown and stagger columns
// follow the enemy tick for tick as the Env steps one tick at a time.

#include <cmath>
#include <cstdint>
#include <string_view>
#include <utility>

#include "env_run_fixture.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/hashing.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

struct Trace {
  std::vector<std::uint64_t> hashes;
  std::vector<std::uint64_t> observations;
  std::vector<RewardEvent> rewards;
  Outcome outcome;
};

Env make_env() {
  return Env(world_test::vanilla_pack(),
             config_for(library_spec("squad_2v2_walls"), {"policy", "bot:focus"}, TierSettings::high()));
}

Trace trace(Env& env, std::uint64_t seed) {
  SlotBuffers buffers(env);
  Trace out;
  const StepResult* result = &env.reset(seed, buffers.view());
  while (result->outcome.state == EpisodeState::Running && result->tick < 2500) {
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) {
      Fnv1a64 hash;
      hash.bytes(buffers.features.data(), buffers.features.size() * sizeof(float));
      hash.bytes(buffers.token_mask.data(), buffers.token_mask.size());
      hash.bytes(buffers.action_mask.data(), buffers.action_mask.size());
      out.observations.push_back(hash.value());
      actions.push_back(scripted_policy(env, d, buffers));
    }
    result = &env.step(actions, buffers.view());
    out.hashes.push_back(env.simulation().state_hash());
    out.rewards.insert(out.rewards.end(), result->rewards.begin(), result->rewards.end());
  }
  out.outcome = result->outcome;
  return out;
}

bool same_rewards(const std::vector<RewardEvent>& a, const std::vector<RewardEvent>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    const RewardEvent& x = a[i];
    const RewardEvent& y = b[i];
    if (x.tick != y.tick || x.pawn != y.pawn || x.component != y.component || x.value != y.value ||
        x.subject != y.subject || x.tags != y.tags || x.subject_value != y.subject_value ||
        x.permanent_harm != y.permanent_harm || x.bleed_rate != y.bleed_rate) {
      return false;
    }
  }
  return true;
}

// The decoded ticks column (log1p(t / 60)).
int decoded_ticks(float encoded) { return static_cast<int>(std::lround(std::expm1(static_cast<double>(encoded)) * 60.0)); }

// A fight of the scenario with every squad under the policy, each decision
// a seeded random legal action (Use ability included), to its end or the
// tick cap.
Trace random_trace(std::string_view scenario, std::uint64_t seed, int* uses) {
  const scenario::ScenarioSpec spec = library_spec(scenario);
  EnvConfig config = config_for(spec, {"policy", "policy"}, TierSettings::high());
  config.truncate_after_ticks = 2500;
  Env env(world_test::vanilla_pack(), config);
  SlotBuffers buffers(env);
  const ObservationSchema& schema = env.schema();
  SeededRand rand(static_cast<std::int32_t>(seed));
  Trace out;
  const StepResult* result = &env.reset(seed, buffers.view());
  while (result->outcome.state == EpisodeState::Running) {
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) {
      Fnv1a64 hash;
      hash.bytes(buffers.features.data(), buffers.features.size() * sizeof(float));
      hash.bytes(buffers.token_mask.data(), buffers.token_mask.size());
      hash.bytes(buffers.action_mask.data(), buffers.action_mask.size());
      out.observations.push_back(hash.value());
      actions.push_back(env::sample_legal_action(rand, buffers.mask(env, d.slot), schema));
      if (actions.back().kind == ActionKind::UseAbility) ++*uses;
    }
    result = &env.step(actions, buffers.view());
    out.hashes.push_back(std::as_const(env).simulation().state_hash());
    out.rewards.insert(out.rewards.end(), result->rewards.begin(), result->rewards.end());
  }
  out.outcome = result->outcome;
  return out;
}

}  // namespace

TEST_CASE("determinism: the full-suite squad and raid repeat their hashes, rewards and observations with uses") {
  for (const std::string_view scenario : {"squad_4v4_full_suite", "raid_killbox_full_suite"}) {
    int uses = 0;
    int twin_uses = 0;
    const Trace first = random_trace(scenario, 3, &uses);
    const Trace second = random_trace(scenario, 3, &twin_uses);
    REQUIRE(first.hashes.size() > 20);
    CHECK(uses > 0);
    CHECK_EQ(uses, twin_uses);
    CHECK(first.hashes == second.hashes);
    CHECK(first.observations == second.observations);
    CHECK(same_rewards(first.rewards, second.rewards));
    CHECK(first.outcome == second.outcome);
    int other_uses = 0;
    CHECK(random_trace(scenario, 4, &other_uses).hashes != first.hashes);
  }
}

TEST_CASE("determinism: the same seed and actions give the same hashes, rewards and observation bytes") {
  Env env = make_env();
  Env twin = make_env();
  const Trace first = trace(env, 17);
  const Trace second = trace(twin, 17);
  REQUIRE(first.hashes.size() > 20);
  CHECK(first.hashes == second.hashes);
  CHECK(first.observations == second.observations);
  CHECK(same_rewards(first.rewards, second.rewards));
  CHECK_EQ(first.outcome.end_tick, second.outcome.end_tick);
  const Trace other = trace(env, 18);
  CHECK(other.hashes != first.hashes);
  // A reset starts afresh: the same Env replays the first fight exactly.
  const Trace again = trace(env, 17);
  CHECK(again.hashes == first.hashes);
  CHECK(again.observations == first.observations);
  CHECK(same_rewards(again.rewards, first.rewards));
}

TEST_CASE("observation: an enemy's stance, warmup, cooldown and stagger follow it tick for tick through Env steps") {
  // The policy colonist shoots the vanilla pirate, who shoots back: both
  // aim, fire and cool down, and the revolver's bullets stagger.
  Env env(world_test::vanilla_pack(), config_for(library_spec("duel_pistols"), {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult* result = &env.reset(6, buffers.view());
  const ThingId me = team_pawns(env, 0)[0];
  const Pawn& pirate = pawn_of(env, team_pawns(env, 1)[0]);
  ObservationBuilder builder;
  SlotBuffers mine(env);
  const auto observe = [&] {
    builder.build(env.simulation().world(), env.episode(), pawn_of(env, me),
                  ObservationBuffers{mine.features, mine.token_mask, mine.action_mask});
  };
  const auto feature = [&](std::string_view field, int column = 0) {
    return slot_feature(env, mine, 0, "enemy", 0, field, column);
  };
  int prev_kind = -1;
  int prev_warmup = 0;
  int prev_cooldown = 0;
  int prev_stagger = 0;
  int warmup_steps = 0;
  int cooldown_steps = 0;
  int stagger_steps = 0;
  while (result->outcome.state == EpisodeState::Running && result->tick < 1500) {
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) actions.push_back(scripted_policy(env, d, buffers));
    result = &env.step(actions, buffers.view(), 1);
    if (!pirate.spawned || pirate.downed()) break;
    observe();
    const int kind = static_cast<int>(pirate.combat.stance.kind);
    for (int k = 0; k < 3; ++k) CHECK_EQ(feature("stance", k), k == kind ? 1.0f : 0.0f);
    const int warmup = decoded_ticks(feature("warmup_ticks_left"));
    const int cooldown = decoded_ticks(feature("cooldown_ticks_left"));
    const int stagger = decoded_ticks(feature("stagger_ticks_left"));
    CHECK_EQ(stagger, pirate.combat.stagger_ticks_left);
    CHECK_EQ(feature("stagger_ticks_left", 1), pirate.combat.stagger_ticks_left > 0 ? 1.0f : 0.0f);
    // One tick later the same stance has one tick less.
    if (kind == prev_kind && kind == static_cast<int>(StanceKind::Warmup) && prev_warmup > 0) {
      CHECK_EQ(warmup, prev_warmup - 1);
      ++warmup_steps;
    }
    if (kind == prev_kind && kind == static_cast<int>(StanceKind::Cooldown) && prev_cooldown > 1) {
      CHECK_EQ(cooldown, prev_cooldown - 1);
      ++cooldown_steps;
    }
    if (prev_stagger > 1 && stagger > 0 && stagger < prev_stagger) {
      CHECK_EQ(stagger, prev_stagger - 1);
      ++stagger_steps;
    }
    prev_kind = kind;
    prev_warmup = warmup;
    prev_cooldown = cooldown;
    prev_stagger = stagger;
  }
  CHECK(warmup_steps > 10);
  CHECK(cooldown_steps > 10);
  CHECK(stagger_steps > 0);
}
