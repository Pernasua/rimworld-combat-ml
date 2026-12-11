// Decision points, turn order and the tier's knobs through the Env (DESIGN.md
// "When a pawn decides", "Difficulty tiers"): the 30 tick floor, events
// reaching the pawn reaction_ticks later, the shuffled turn order in which a
// pawn sees its teammates' fresh intents, execution noise and switch
// friction, and the commitment reward event.

#include <algorithm>
#include <map>
#include <set>
#include <string>

#include "env_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

Action kind_action(ActionKind kind) { return {kind, -1}; }

TierSettings tier_with(int reaction, float noise = 0.0f, int min_switch = 0) {
  TierSettings tier = TierSettings::unshackled();
  tier.reaction_ticks = reaction;
  tier.execution_noise = noise;
  tier.min_switch_ticks = min_switch;
  return tier;
}

// The ticks the pawn decided at.
std::vector<int> decision_ticks(const RunLog& log, ThingId pawn) {
  std::vector<int> ticks;
  for (const auto& [tick, id] : log.decisions) {
    if (id == pawn) ticks.push_back(tick);
  }
  return ticks;
}

}  // namespace

TEST_CASE("decisions: a pawn nothing happens to decides every 30 ticks") {
  // Both sides Idle at their edges: no event concerns them.
  Env env(world_test::vanilla_pack(), config_for(library_spec("duel_pistols"), {"policy", "policy"}));
  const RunLog log = run_episode(
      env, 4, [](Env&, const DecisionRequest&, SlotBuffers&) { return kind_action(ActionKind::Idle); }, 40);
  for (int team = 0; team < 2; ++team) {
    const std::vector<int> ticks = decision_ticks(log, team_pawns(env, team)[0]);
    REQUIRE(ticks.size() >= 10);
    for (std::size_t i = 0; i < ticks.size(); ++i) CHECK_EQ(ticks[i], static_cast<int>(i) * kDecisionFloorTicks);
  }
  CHECK(log.events.empty());
}

TEST_CASE("decisions: every event reaches the pawn reaction_ticks later and makes it decide then") {
  for (const int reaction : {0, 6, 13}) {
    // The policy fights a vanilla raider: arrivals, hits, burst ends, the
    // target going down and intent failures all happen.
    Env env(world_test::vanilla_pack(),
            config_for(library_spec("duel_cover"), {"policy", "vanilla"}, tier_with(reaction)));
    const Policy policy = [](Env& e, const DecisionRequest& d, SlotBuffers& buffers) {
      const std::span<const std::uint8_t> mask = buffers.mask(e, d.slot);
      // A shot when one is legal (verb slot 0), never a melee charge.
      for (int target = 0; target < kAttackTargetSlots; ++target) {
        const int option = attack_option(target, kVerbSlotPrimary);
        if (mask[static_cast<std::size_t>(e.schema().attack_mask_offset + option)] != 0) {
          return Action{ActionKind::Attack, option};
        }
      }
      // A walk under way runs to its end; then the next legal candidate row.
      const Pawn& pawn = pawn_of(e, d.pawn);
      if (pawn.ai.intent.kind == IntentKind::Move && pawn.position != pawn.ai.intent.target.cell_of()) {
        return kind_action(ActionKind::Continue);
      }
      const int move = first_legal(mask, e.schema().move_mask_offset + 1, kMaxCandidates - 1);
      return move >= 0 ? Action{ActionKind::Move, move + 1} : kind_action(ActionKind::Idle);
    };
    const RunLog log = run_episode(env, 11, policy);
    const ThingId me = team_pawns(env, 0)[0];
    const std::vector<int> ticks = decision_ticks(log, me);
    std::set<DecisionEvent> kinds;
    int checked = 0;
    for (const DecisionEventRecord& event : log.events) {
      if (event.pawn != me) continue;
      kinds.insert(event.event);
      const int due = event.tick + reaction;
      // The pawn could still decide then (the fight went on, it stood).
      if (due >= log.outcome.end_tick) continue;
      const bool decided = std::ranges::find(ticks, due) != ticks.end();
      const bool fallen = std::ranges::any_of(log.rewards, [&](const RewardEvent& r) {
        return r.pawn == me && r.subject == me && r.tick <= due &&
               (r.component == RewardComponent::TeammateDowned || r.component == RewardComponent::TeammateDied);
      });
      if (fallen) continue;
      CHECK(decided);
      ++checked;
    }
    CHECK(checked > 3);
    CHECK(kinds.count(DecisionEvent::Arrived) == 1);
    CHECK(kinds.count(DecisionEvent::Hit) + kinds.count(DecisionEvent::BurstEnded) > 0);
    // Between events the floor still holds: no gap above 30 ticks.
    for (std::size_t i = 1; i < ticks.size(); ++i) CHECK(ticks[i] - ticks[i - 1] <= kDecisionFloorTicks);
  }
}

TEST_CASE("decisions: teammates take turns in a shuffled order and see the intents chosen before them") {
  const auto first_movers = [](std::uint64_t seed) {
    Env env(world_test::vanilla_pack(), config_for(library_spec("squad_2v2_walls"), {"policy", "policy"}));
    SlotBuffers buffers(env);
    const StepResult* result = &env.reset(seed, buffers.view());
    const std::vector<ThingId> team0 = team_pawns(env, 0);
    std::vector<ThingId> order;
    while (result->outcome.state == EpisodeState::Running && result->tick < 300) {
      if (result->decisions.empty()) {
        result = &env.step({}, buffers.view());
        continue;
      }
      std::vector<Action> actions;
      const int tick = result->tick;
      for (const DecisionRequest& d : result->decisions) {
        if (d.team == 0 && tick % kDecisionFloorTicks == 0) {
          // The second of the two to decide on a tick sees the first's
          // fresh Idle intent in its teammate row.
          const bool second = !order.empty() && order.back() != d.pawn && order.size() % 2 == 1;
          if (second) {
            CHECK_EQ(slot_feature(env, buffers, d.slot, "teammate", 0, "intent_known"), 1.0f);
            CHECK_EQ(slot_feature(env, buffers, d.slot, "teammate", 0, "intent", 1), 1.0f);
          }
          order.push_back(d.pawn);
        }
        actions.push_back(kind_action(ActionKind::Idle));
      }
      result = &env.step(actions, buffers.view());
    }
    // Every floor tick both decided, one after the other.
    std::vector<ThingId> first;
    for (std::size_t i = 0; i + 1 < order.size(); i += 2) {
      CHECK(order[i] != order[i + 1]);
      first.push_back(order[i]);
    }
    return first;
  };
  const std::vector<ThingId> a = first_movers(21);
  const std::vector<ThingId> b = first_movers(21);
  CHECK(a == b);
  REQUIRE(a.size() >= 8);
  // A shuffle, not a fixed slot: each pawn goes first on some tick.
  CHECK(std::ranges::count(a, a.front()) < static_cast<std::ptrdiff_t>(a.size()));
}

TEST_CASE("tier: execution noise replaces the chosen action with a random legal one, the same way each run") {
  const auto run = [](float noise) {
    Env env(world_test::vanilla_pack(),
            config_for(library_spec("duel_pistols"), {"policy", "vanilla"}, tier_with(0, noise)));
    const RunLog log = run_episode(env, 8, continue_action, 30);
    return std::make_pair(pawn_of(env, team_pawns(env, 0)[0]).ai.intent.kind, log.hashes);
  };
  // Without noise Continue keeps the pawn without an intent.
  CHECK(run(0.0f).first == IntentKind::Native);
  // With certain noise every Continue becomes a drawn legal action.
  const auto [kind, hashes] = run(1.0f);
  CHECK(kind != IntentKind::Native);
  CHECK(run(1.0f).second == hashes);
  CHECK(run(0.0f).second != hashes);
}

TEST_CASE("tier: switch friction refuses a new intent inside min_switch_ticks; a switch inside the commitment window costs") {
  const auto run = [](int min_switch) {
    EnvConfig config = config_for(library_spec("duel_pistols"), {"policy", "policy"}, tier_with(0, 0.0f, min_switch));
    config.commitment_ticks = 45;
    Env env(world_test::vanilla_pack(), config);
    SlotBuffers buffers(env);
    const StepResult* result = &env.reset(3, buffers.view());
    const ThingId me = team_pawns(env, 0)[0];
    std::vector<std::pair<int, IntentKind>> seen;
    std::vector<RewardEvent> rewards;
    while (result->tick <= 60 && result->outcome.state == EpisodeState::Running) {
      std::vector<Action> actions;
      for (const DecisionRequest& d : result->decisions) {
        // Idle first, then Move to the second candidate row until the Move
        // is taken; Continue after it.
        Action action = kind_action(ActionKind::Idle);
        if (d.pawn == me && result->tick > 0) {
          action = pawn_of(env, me).ai.intent.kind == IntentKind::Idle ? Action{ActionKind::Move, 1}
                                                                        : kind_action(ActionKind::Continue);
        }
        actions.push_back(action);
      }
      const int tick = result->tick;
      const bool decided = !result->decisions.empty();
      result = &env.step(actions, buffers.view(), 0);
      rewards.insert(rewards.end(), result->rewards.begin(), result->rewards.end());
      if (decided) seen.emplace_back(tick, pawn_of(env, me).ai.intent.kind);
      if (result->decisions.empty()) result = &env.step({}, buffers.view());
      rewards.insert(rewards.end(), result->rewards.begin(), result->rewards.end());
    }
    return std::make_pair(seen, rewards);
  };
  // min_switch 40: the Move at tick 30 is refused, the one at 60 taken.
  const auto [friction, friction_rewards] = run(40);
  std::map<int, IntentKind> at;
  for (const auto& [tick, kind] : friction) at[tick] = kind;
  CHECK(at.at(0) == IntentKind::Idle);
  CHECK(at.at(30) == IntentKind::Idle);
  CHECK(at.at(60) == IntentKind::Move);
  // The change at 60 comes 60 ticks after the last (0): outside the
  // commitment window of 45.
  CHECK(std::ranges::none_of(friction_rewards,
                             [](const RewardEvent& r) { return r.component == RewardComponent::CommitmentSwitch; }));
  // Without friction the Move at 30 is taken, 30 ticks after Idle: inside
  // the window, one CommitmentSwitch of 1 at tick 30.
  const auto [free, free_rewards] = run(0);
  std::map<int, IntentKind> free_at;
  for (const auto& [tick, kind] : free) free_at[tick] = kind;
  CHECK(free_at.at(30) == IntentKind::Move);
  int switches = 0;
  for (const RewardEvent& r : free_rewards) {
    if (r.component != RewardComponent::CommitmentSwitch) continue;
    ++switches;
    CHECK_EQ(r.tick, 30);
    CHECK_EQ(r.value, 1.0f);
  }
  CHECK_EQ(switches, 1);
}
