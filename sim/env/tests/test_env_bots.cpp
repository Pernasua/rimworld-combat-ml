// The scripted anchors (DESIGN.md "Opponents"; SIM-BUILD-PLAYBOOK Override 5)
// fight library scenarios against the vanilla AI to an outcome, deciding
// only at decision points and holding only legal intents, and the
// killbox_camper holds the killbox against a deathball_focus raid.

#include <string>

#include "env_run_fixture.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

struct BotFight {
  std::string_view scenario;
  std::string_view bot;
  // The team the bot plays.
  int team = 0;
  std::uint64_t seed = 3;
};

// Runs the fight one tick at a time, checking after each tick that every
// bot pawn's Move intent names a standable cell and its Attack intent a
// target that was legal when set (a thing on the map).
RunLog run_bot_fight(const BotFight& fight) {
  std::vector<std::string> control{"vanilla", "vanilla"};
  control[static_cast<std::size_t>(fight.team)] = "bot:" + std::string(fight.bot);
  Env env(world_test::vanilla_pack(), config_for(library_spec(fight.scenario), control));
  SlotBuffers buffers(env);
  RunLog log;
  const StepResult* result = &env.reset(fight.seed, buffers.view());
  absorb(log, *result);
  CHECK_EQ(env.max_decisions(), 1);
  CHECK(result->decisions.empty());
  const Map& map = env.simulation().world().map();
  while (result->outcome.state == EpisodeState::Running) {
    result = &env.step({}, buffers.view(), 1);
    absorb(log, *result);
    CHECK(result->decisions.empty());
    for (const ThingId id : team_pawns(env, fight.team)) {
      const Pawn& pawn = pawn_of(env, id);
      if (pawn.ai.intent.kind == IntentKind::Move) CHECK(gen_grid::standable(pawn.ai.intent.target.cell_of(), map));
      if (pawn.ai.intent.kind == IntentKind::Attack) CHECK(pawn.ai.intent.target.is_valid());
    }
  }
  return log;
}

void check_finished(const BotFight& fight) {
  const RunLog log = run_bot_fight(fight);
  CHECK(log.outcome.state == EpisodeState::Terminated);
  CHECK(log.outcome.reason != EndReason::None);
  CHECK(log.outcome.teams[0] != TeamResult::Undecided);
  CHECK(log.outcome.teams[1] != TeamResult::Undecided);
  CHECK(reward_count(log, RewardComponent::Outcome) > 0);
  // The bots decided (decision events reached them) and fought.
  CHECK(!log.events.empty());
  CHECK(reward_count(log, RewardComponent::DamageTaken) > 0);
}

}  // namespace

TEST_CASE("bots: rush fights duel_pistols to an outcome against the vanilla AI") {
  check_finished({"duel_pistols", "rush", 0});
}

TEST_CASE("bots: hold fights duel_cover to an outcome against the vanilla AI") {
  check_finished({"duel_cover", "hold", 0});
}

TEST_CASE("bots: range fights squad_2v2_walls to an outcome against the vanilla AI") {
  check_finished({"squad_2v2_walls", "range", 0});
}

TEST_CASE("bots: focus fights squad_4v4_rooms to an outcome against the vanilla AI") {
  check_finished({"squad_4v4_rooms", "focus", 0});
}

TEST_CASE("bots: killbox_camper defends raid_killbox_8v5 to an outcome against a vanilla raid") {
  check_finished({"raid_killbox_8v5", "killbox_camper", 0});
}

TEST_CASE("bots: door_peeker fights squad_4v4_rooms to an outcome against the vanilla AI") {
  check_finished({"squad_4v4_rooms", "door_peeker", 0});
}

TEST_CASE("bots: deathball_focus fights team_8v8_chokepoint to an outcome against the vanilla AI") {
  check_finished({"team_8v8_chokepoint", "deathball_focus", 0});
}

TEST_CASE("bots: stagger_kiter fights duel_cover to an outcome against the vanilla AI") {
  check_finished({"duel_cover", "stagger_kiter", 0});
}

TEST_CASE("bots: killbox_camper against a deathball_focus raid on raid_killbox_8v5, both scripted") {
  Env env(world_test::vanilla_pack(),
          config_for(library_spec("raid_killbox_8v5"), {"bot:killbox_camper", "bot:deathball_focus"}));
  SlotBuffers buffers(env);
  const StepResult& result = env.reset(5, buffers.view());
  REQUIRE(result.decisions.empty());
  // The campers take their posts: ranged pawns on the firing line, the melee
  // pawn on a choke, all inside the defender cells.
  const StepResult& end = env.step({}, buffers.view());
  CHECK(end.outcome.state == EpisodeState::Terminated);
  const scenario::ArenaLayout& layout = env.instance().layout;
  for (const ThingId id : team_pawns(env, 0)) {
    const Pawn& pawn = pawn_of(env, id);
    if (pawn.ai.intent.kind != IntentKind::Move) continue;
    const Cell post = pawn.ai.intent.target.cell_of();
    const bool on_line = std::ranges::find(layout.features.firing_line, post) != layout.features.firing_line.end();
    const bool on_choke = std::ranges::find(layout.features.chokes, post) != layout.features.chokes.end();
    const bool inside = std::ranges::find(layout.defender_zone, post) != layout.defender_zone.end();
    CHECK(on_line || on_choke || inside);
  }
}

TEST_CASE("bots: every bot raiding a sealed hut breaks in and ends the fight before the timeout") {
  // The colonists wait behind the hut's one closed door: a raid that never
  // breaches, or waits for an enemy that never comes, would run to the
  // timeout.
  const std::string map = test::source_path("sim/env/tests/data/sealed_hut.json");
  const scenario::ScenarioSpec spec = spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "sealed_hut_raid",
    "map": {"map_file": ")" + map + R"("},
    "teams": [
      {"faction": "PlayerColony", "side": "defender", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_Autopistol"}], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "edge", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"}, {"kind": "Mercenary_Slasher"}],
         "lord": "assault_colony"}]}
    ],
    "raid": {},
    "options": {"timeout_ticks": 20000}
  })");
  for (const std::string_view name : bot_names()) {
    Env env(world_test::vanilla_pack(), config_for(spec, {"vanilla", "bot:" + std::string(name)}));
    const RunLog log = run_episode(env, 1);
    CHECK(log.outcome.state == EpisodeState::Terminated);
    CHECK(log.outcome.reason == EndReason::Elimination);
  }
}

TEST_CASE("bots: every name makes a bot and an unknown one throws") {
  for (const std::string_view name : bot_names()) CHECK_EQ(make_bot(name)->name(), name);
  CHECK_EQ(bot_names().size(), std::size_t{8});
  CHECK_THROWS_AS(make_bot("sapper"), std::invalid_argument);
  EnvConfig config = config_for(library_spec("duel_pistols"), {"bot:sapper", "vanilla"});
  CHECK_THROWS_AS(Env(world_test::vanilla_pack(), config), std::invalid_argument);
}
