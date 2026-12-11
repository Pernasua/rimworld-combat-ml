// The policy soak (tools/policy_soak.hpp; docs/soak.md, "The policy soak"),
// the short soak check.sh runs: two seeds of each Combat Extended library
// scenario played to their episode outcome with every squad under the seeded
// random legal policy, with no invalid mask and a sound state, the first seed
// of the two skirmishes twice alike state hash for state hash; the actions
// drawn cover every kind, the four attack verb slots and Use ability's Reload
// and SwitchAmmo. In the opt-in schemas (v4, v4_ce) a vanilla and a Combat
// Extended skirmish play two seeds each with the weapon orders drawn.

#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "../../world/tests/ce_pack_fixture.hpp"
#include "../../world/tests/world_fixture.hpp"
#include "rwsim/env/outcome.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/tools/policy_soak.hpp"

using namespace rwsim;
using namespace rwsim::tools;

namespace {

bool counted(const std::map<std::string, std::int64_t>& counts, std::string_view prefix) {
  for (const auto& [name, count] : counts) {
    if (name.starts_with(prefix) && count > 0) return true;
  }
  return false;
}

}  // namespace

TEST_CASE("policy soak: every Combat Extended library scenario plays two seeds to their outcome under the policy") {
  const std::shared_ptr<const DataPack> pack = world_test::combat_extended_pack();
  PolicyActionCounts total;
  for (const std::string_view name : scenario::kCeLibraryScenarios) {
    const std::string label(name);
    const scenario::ScenarioSpec spec =
        scenario::load_scenario_file(test::source_path("data/scenarios/" + label + ".json"), *pack);
    const env::EnvConfig config = policy_soak_config(spec, test::source_path("data"));
    for (std::uint64_t seed = 1; seed <= 2; ++seed) {
      const bool twice = seed == 1 && !spec.raid.has_value();
      PolicyFight fight;
      play_policy_fight(pack, config, seed, twice, fight);
      const std::string t0 = spec.teams[0].faction.empty() ? "Manhunter" : spec.teams[0].faction;
      const std::string t1 = spec.teams[1].faction.empty() ? "Manhunter" : spec.teams[1].faction;
      std::printf("policy soak: %s seed %llu: %d ticks, %lld decisions, %s\n", label.c_str(),
                  static_cast<unsigned long long>(seed), fight.ticks, static_cast<long long>(fight.decisions),
                  policy_outcome_label(fight.outcome, {t0, t1}).c_str());
      CHECK(fight.outcome.state == env::EpisodeState::Terminated);
      CHECK(fight.decisions > 0);
      for (const std::string& invalid : fight.invalid) test::fail(__FILE__, __LINE__, label + ": " + invalid);
      total.add(fight.actions);
      if (twice) {
        PolicyFight again;
        play_policy_fight(pack, config, seed, true, again);
        CHECK(again.state_digest != 0);
        CHECK_EQ(again.state_digest, fight.state_digest);
        CHECK(again.outcome == fight.outcome);
        CHECK_EQ(again.decisions, fight.decisions);
      }
    }
  }
  for (const char* kind : {"continue", "idle", "move", "attack", "use_ability"}) CHECK(total.kinds[kind] > 0);
  for (const char* slot : {"aimed_shot ", "snapshot ", "suppress_fire ", "melee "}) CHECK(counted(total.attacks, slot));
  CHECK(counted(total.uses, "reload "));
  CHECK(counted(total.uses, "switch_ammo "));
}

TEST_CASE("policy soak: in the opt-in schemas the policy draws the weapon orders without an invalid mask") {
  // Schema v4 (v4_ce) lists the weapon orders as usables: a switch to a
  // carried weapon (a Combat Extended grenadier's grenades), the Equip order
  // on a weapon a downing dropped and Combat Extended's pick-up of one.
  struct Case {
    const char* scenario;
    bool ce;
  };
  for (const Case& c : {Case{"team_8v8_chokepoint", false}, Case{"ce_squad_4v4_fireteam", true}}) {
    const std::shared_ptr<const DataPack> pack =
        c.ce ? world_test::combat_extended_pack() : world_test::vanilla_pack();
    const std::string label(c.scenario);
    const scenario::ScenarioSpec spec =
        scenario::load_scenario_file(test::source_path("data/scenarios/" + label + ".json"), *pack);
    const env::EnvConfig config = policy_soak_config(spec, test::source_path("data"), PolicySchema::OptIn);
    CHECK_EQ(config.observation_schema, std::string(c.ce ? "v4_ce" : "v4"));
    const env::EnvConfig power = policy_soak_config(spec, test::source_path("data"), PolicySchema::Power);
    CHECK_EQ(power.observation_schema, std::string(c.ce ? "v4_ce_power" : "v4_power"));
    PolicyActionCounts total;
    for (std::uint64_t seed = 1; seed <= 2; ++seed) {
      PolicyFight fight;
      play_policy_fight(pack, config, seed, false, fight);
      CHECK(fight.outcome.state == env::EpisodeState::Terminated);
      for (const std::string& invalid : fight.invalid) test::fail(__FILE__, __LINE__, label + ": " + invalid);
      total.add(fight.actions);
    }
    // A pick-up counts by its kind, its def read at its target.
    CHECK(total.uses["pickup"] > 0);
    if (c.ce) {
      CHECK(total.uses["pickup_inventory"] > 0);
      CHECK(counted(total.uses, "switch_weapon Weapon_GrenadeFrag"));
    }
  }
}

TEST_CASE("policy soak: the outcome label names the winning factions and the end reason") {
  env::Outcome outcome;
  outcome.state = env::EpisodeState::Terminated;
  outcome.reason = env::EndReason::Elimination;
  outcome.teams = {env::TeamResult::Loss, env::TeamResult::Win};
  CHECK_EQ(policy_outcome_label(outcome, {"Pirate", "CannibalPirate"}), "CannibalPirate win by elimination");
  outcome.reason = env::EndReason::Timeout;
  outcome.teams = {env::TeamResult::Loss, env::TeamResult::Loss};
  CHECK_EQ(policy_outcome_label(outcome, {"Pirate", "CannibalPirate"}), "no winner by timeout");
}
