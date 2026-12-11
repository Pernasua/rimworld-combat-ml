// The Combat Extended anchors (bots.hpp ce_bot_names) on every scenario of
// the Combat Extended library (scenario_spec.hpp kCeLibraryScenarios): each
// fights the other from both seats to the episode's outcome; each intent a
// bot sets is legal (a Move to a standable cell, an Attack at a valid target
// with a verb of the pawn's own, in an aim mode its gun offers), and a twin
// Env stepped alongside holds the same state hash after every tick. The
// anchors refuse the vanilla ruleset.

#include <algorithm>
#include <cstdio>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "ce_env_fixture.hpp"
#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/env/bots.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

scenario::ScenarioSpec ce_library_file(std::string_view name) {
  return scenario::load_scenario_file(test::source_path("data/scenarios/" + std::string(name) + ".json"), *ce_pack());
}

bool same_intent(const PawnIntent& a, const PawnIntent& b) {
  return a.kind == b.kind && a.target.thing == b.target.thing && a.target.cell_of() == b.target.cell_of() &&
         a.verb == b.verb;
}

// The thing is the pawn or a piece of its gear (equipment, apparel or
// inventory: CE's out-of-ammo switch puts an empty gun away).
bool own_gear(const Pawn& pawn, const Thing* thing) {
  const auto holds = [&](const std::vector<Thing*>& list) { return std::ranges::find(list, thing) != list.end(); };
  return thing == &pawn || holds(pawn.equipment) || holds(pawn.apparel) || holds(pawn.inventory);
}

// Why the intent the bot just set is not legal, empty when it is.
std::string illegal_intent(const World& world, const Pawn& pawn) {
  const PawnIntent& intent = pawn.ai.intent;
  if (intent.kind == IntentKind::Move && !gen_grid::standable(intent.target.cell_of(), world.map())) {
    return "a Move to an unstandable cell";
  }
  if (intent.kind != IntentKind::Attack) return {};
  if (!intent.target.is_valid()) return "an Attack at an invalid target";
  const Thing* owner = world.find(intent.verb.owner);
  if (owner == nullptr) return "an Attack with a verb of no thing";
  if (!own_gear(pawn, owner)) return "an Attack with another's verb";
  if (owner->fire_modes.has_value()) {
    const std::vector<AimMode> modes = combat::ce::available_aim_modes(*owner);
    if (std::ranges::find(modes, owner->fire_modes->current_aim_mode) == modes.end()) {
      return "an aim mode the gun lacks";
    }
  }
  return {};
}

struct CeBotFight {
  int end_tick = 0;
  Outcome outcome;
};

// The scenario's fight with the controls, one tick at a time beside a twin.
CeBotFight run_ce_bot_fight(std::string_view name, const std::vector<std::string>& control, std::uint64_t seed) {
  EnvConfig config = ce_config_for(ce_library_file(name), control);
  config.data_dir = data_dir();
  Env env(ce_pack(), config);
  Env twin(ce_pack(), config);
  SlotBuffers buffers(env);
  SlotBuffers twin_buffers(twin);
  const StepResult* result = &env.reset(seed, buffers.view());
  twin.reset(seed, twin_buffers.view());
  const std::string label = std::string(name) + " " + control[0] + " against " + control[1];
  std::map<ThingId, PawnIntent> held;
  while (result->outcome.state == EpisodeState::Running) {
    result = &env.step({}, buffers.view(), 1);
    twin.step({}, twin_buffers.view(), 1);
    CHECK(result->decisions.empty());
    if (env.simulation().state_hash() != twin.simulation().state_hash()) {
      test::fail(__FILE__, __LINE__, label + ": the twin's state differs at tick " + std::to_string(result->tick));
      break;
    }
    const World& world = env.simulation().world();
    for (int team = 0; team < 2; ++team) {
      for (const ThingId id : team_pawns(env, team)) {
        const Pawn& pawn = pawn_of(env, id);
        const auto [last, fresh] = held.try_emplace(id, pawn.ai.intent);
        if (!fresh && same_intent(last->second, pawn.ai.intent)) continue;
        last->second = pawn.ai.intent;
        const std::string why = illegal_intent(world, pawn);
        if (!why.empty()) {
          test::fail(__FILE__, __LINE__,
                     label + ": pawn " + std::to_string(id) + " holds " + why + " at tick " + std::to_string(result->tick));
        }
      }
    }
  }
  return {result->tick, result->outcome};
}

}  // namespace

TEST_CASE("ce bots: each anchor fights every Combat Extended library scenario from both seats, legal and alike twice") {
  const std::span<const std::string_view> names = ce_bot_names();
  REQUIRE(names.size() == 2);
  for (const std::string_view scenario : scenario::kCeLibraryScenarios) {
    for (int seat = 0; seat < 2; ++seat) {
      std::vector<std::string> control{"bot:" + std::string(names[static_cast<std::size_t>(seat)]),
                                       "bot:" + std::string(names[static_cast<std::size_t>(1 - seat)])};
      const CeBotFight fight = run_ce_bot_fight(scenario, control, 1);
      CHECK(fight.outcome.state == EpisodeState::Terminated);
      CHECK(fight.outcome.reason != EndReason::None);
      CHECK(fight.outcome.teams[0] != TeamResult::Undecided);
      CHECK(fight.outcome.teams[1] != TeamResult::Undecided);
      std::printf("ce bots: %s, %s against %s, ended at tick %d\n", std::string(scenario).c_str(), control[0].c_str(),
                  control[1].c_str(), fight.end_tick);
    }
  }
}

TEST_CASE("ce bots: the anchors play the Combat Extended ruleset only, and every name makes its bot") {
  for (const std::string_view name : ce_bot_names()) {
    CHECK_EQ(make_bot(name)->name(), name);
    CHECK(bot_needs_combat_extended(name));
    CHECK(std::ranges::find(bot_names(), name) == bot_names().end());
    EnvConfig config = config_for(library_spec("duel_cover"), {"bot:" + std::string(name), "vanilla"});
    CHECK_THROWS_AS(Env(world_test::vanilla_pack(), config), std::invalid_argument);
  }
  for (const std::string_view name : bot_names()) CHECK(!bot_needs_combat_extended(name));
}
