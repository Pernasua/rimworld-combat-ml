// rwsim-env-config-1 (env_config.hpp): EnvConfig read strictly from JSON and
// written back in canonical form, and an Env built from the JSON runs the
// fight an Env built in C++ runs.

#include <stdexcept>

#include "env_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

const DataPack& pack() { return *world_test::vanilla_pack(); }

// A canonical document: every member differs from its default and appears in
// to_json's order.
constexpr std::string_view kCanonical = R"({
  "format": "rwsim-env-config-1",
  "scenario_file": "scenarios/squad_2v2_walls.json",
  "data_dir": "/tmp/rwsim-data",
  "seed": 41,
  "teams": [
    {"tier": "unshackled", "control": "policy", "squad_control": ["", "bot:rush"], "value_of_lives": 0.5,
     "base_protection_weight": 0.25, "spite_weight": 0.125, "leash_radius": 12.5},
    {"tier": {"reaction_ticks": 3, "max_enemies": 4, "max_candidates": 8, "see_intents": false, "see_plans": true,
              "execution_noise": 0.05, "min_switch_ticks": 10}},
    {}
  ],
  "truncate_after_ticks": 900,
  "commitment_ticks": 20,
  "record_replay": true,
  "record_observations": true,
  "observation_cache": false
})";

Json with(std::string_view document, std::string_view key, Json value) {
  Json json = Json::parse(document);
  json.set(key, std::move(value));
  return json;
}

}  // namespace

TEST_CASE("env config: a canonical document reads into its fields and writes back member for member") {
  const Json json = Json::parse(kCanonical);
  const EnvConfig config = EnvConfig::from_json(json, pack());
  CHECK_EQ(config.scenario_file.generic_string(), "scenarios/squad_2v2_walls.json");
  CHECK_EQ(config.data_dir.generic_string(), "/tmp/rwsim-data");
  REQUIRE(config.seed.has_value());
  CHECK_EQ(*config.seed, 41u);
  REQUIRE(config.teams.size() == 3u);
  CHECK(config.teams[0].tier == TierSettings::unshackled());
  CHECK_EQ(config.teams[0].control, "policy");
  REQUIRE(config.teams[0].squad_control.size() == 2u);
  CHECK(config.teams[0].squad_control[0].empty());
  CHECK_EQ(config.teams[0].squad_control[1], "bot:rush");
  CHECK_EQ(config.teams[0].value_of_lives, 0.5f);
  CHECK_EQ(config.teams[0].base_protection_weight, 0.25f);
  CHECK_EQ(config.teams[0].spite_weight, 0.125f);
  CHECK_EQ(config.teams[0].leash_radius, 12.5f);
  const TierSettings& tier = config.teams[1].tier;
  CHECK_EQ(tier.reaction_ticks, 3);
  CHECK_EQ(tier.max_enemies, 4);
  CHECK_EQ(tier.max_candidates, 8);
  CHECK(!tier.see_intents);
  CHECK(tier.see_plans);
  CHECK_EQ(tier.execution_noise, 0.05f);
  CHECK_EQ(tier.min_switch_ticks, 10);
  CHECK(config.teams[2] == TeamConfig{});
  CHECK_EQ(config.truncate_after_ticks, 900);
  CHECK_EQ(config.commitment_ticks, 20);
  CHECK(config.record_replay);
  CHECK(config.record_observations);
  CHECK(!config.observation_cache);

  CHECK(config.to_json() == json);
  CHECK(EnvConfig::from_json(config.to_json(), pack()) == config);
  // The defaults write nothing but the format and the scenario.
  const EnvConfig minimal = EnvConfig::from_json(
      Json::parse(R"({"format": "rwsim-env-config-1", "scenario_file": "scenarios/duel_pistols.json"})"), pack());
  CHECK_EQ(minimal.to_json().size(), 2u);
  CHECK(minimal.teams.empty());
  CHECK(!minimal.seed.has_value());
  CHECK_EQ(minimal.commitment_ticks, 30);
  CHECK(minimal.observation_cache);
}

TEST_CASE("env config: an inline scenario round trips and a tier object starts from its preset") {
  Json json = Json::object();
  json.set("format", "rwsim-env-config-1");
  json.set("scenario", library_spec("duel_cover").to_json());
  Json teams = Json::array();
  teams.push_back(Json::parse(R"({"tier": {"preset": "low", "reaction_ticks": 30, "decision_floor_ticks": 55}, "control": "bot:hold"})"));
  json.set("teams", std::move(teams));
  const EnvConfig config = EnvConfig::from_json(json, pack());
  CHECK(config.scenario == library_spec("duel_cover"));
  TierSettings expected = TierSettings::low();
  expected.reaction_ticks = 30;
  expected.decision_floor_ticks = 55;
  CHECK(config.teams[0].tier == expected);
  // The object form writes every knob; reading it back gives the same tier.
  const Json written = config.to_json();
  CHECK(written.at("teams").at(0).at("tier").at("execution_noise").as_float() == expected.execution_noise);
  CHECK(EnvConfig::from_json(written, pack()) == config);
  CHECK(tier_to_json(TierSettings::medium()) == Json("medium"));
}

TEST_CASE("env config: the reader refuses what the format does not hold") {
  const auto refuses = [](const Json& json) { CHECK_THROWS_AS(EnvConfig::from_json(json, pack()), std::invalid_argument); };
  const std::string_view base = R"({"format": "rwsim-env-config-1", "scenario_file": "scenarios/duel_pistols.json"})";
  refuses(with(base, "format", "rwsim-env-config-2"));
  refuses(with(base, "unknown", 1));
  refuses(with(base, "scenario", library_spec("duel_pistols").to_json()));
  refuses(Json::parse(R"({"format": "rwsim-env-config-1"})"));
  refuses(with(base, "seed", -1));
  refuses(with(base, "seed", 1.5));
  refuses(with(base, "truncate_after_ticks", -5));
  refuses(with(base, "record_replay", 1));
  refuses(with(base, "observation_cache", "off"));
  refuses(with(base, "teams", Json::parse(R"([{"control": "bot:nobody"}])")));
  refuses(with(base, "teams", Json::parse(R"([{"control": "scripted"}])")));
  refuses(with(base, "teams", Json::parse(R"([{"squad_control": ["policy", "vanilla:x"]}])")));
  refuses(with(base, "teams", Json::parse(R"([{"tier": "nightmare"}])")));
  refuses(with(base, "teams", Json::parse(R"([{"tier": {"max_candidates": 0}}])")));
  refuses(with(base, "teams", Json::parse(R"([{"tier": {"max_enemies": 17}}])")));
  refuses(with(base, "teams", Json::parse(R"([{"tier": {"execution_noise": 1.5}}])")));
  refuses(with(base, "teams", Json::parse(R"([{"tier": {"preset": {"reaction_ticks": 1}}}])")));
  refuses(with(base, "teams", Json::parse(R"([{"value_of_lives": -1}])")));
  refuses(with(base, "teams", Json::parse(R"([{"colour": "red"}])")));
  // An inline scenario bounds the teams and their squads.
  Json inline_scenario = Json::object();
  inline_scenario.set("format", "rwsim-env-config-1");
  inline_scenario.set("scenario", library_spec("duel_pistols").to_json());
  refuses(with(inline_scenario.dump(), "teams", Json::parse("[{}, {}, {}]")));
  refuses(with(inline_scenario.dump(), "teams", Json::parse(R"([{"squad_control": ["policy", "policy"]}])")));
  // A scenario the scenario format refuses is refused with its path.
  Json bad = library_spec("duel_pistols").to_json();
  bad.set("teams", Json::array());
  try {
    static_cast<void>(EnvConfig::from_json(with(inline_scenario.dump(), "scenario", bad), pack()));
    CHECK(false);
  } catch (const std::invalid_argument& error) {
    CHECK(std::string(error.what()).starts_with("rwsim-env-config-1: scenario: rwsim-scenario-1"));
  }
}

TEST_CASE("env config: an Env built from the JSON runs the fight the C++ config runs") {
  const Json json = Json::parse(R"({
    "format": "rwsim-env-config-1",
    "scenario_file": "scenarios/duel_pistols.json",
    "teams": [{"tier": "unshackled", "control": "bot:rush"}, {"tier": "unshackled", "control": "bot:hold"}]
  })");
  EnvConfig from_json = EnvConfig::from_json(json, pack());
  from_json.data_dir = data_dir();
  Env a(world_test::vanilla_pack(), from_json);
  Env b(world_test::vanilla_pack(), config_for(library_spec("duel_pistols"), {"bot:rush", "bot:hold"}));
  const RunLog first = run_episode(a, 9);
  const RunLog second = run_episode(b, 9);
  CHECK(first.hashes == second.hashes);
  CHECK(first.rewards == second.rewards);
  CHECK(first.outcome == second.outcome);
  CHECK(first.outcome.state == EpisodeState::Terminated);
}

TEST_CASE("env config: observation_schema names a schema of the config's ruleset, written back only when set") {
  const std::string_view base = R"({"format": "rwsim-env-config-1", "scenario_file": "scenarios/duel_pistols.json"})";
  for (const char* name : {"v4", "v2"}) {
    const Json json = with(base, "observation_schema", name);
    const EnvConfig config = EnvConfig::from_json(json, pack());
    CHECK_EQ(config.observation_schema, name);
    CHECK(config.to_json() == json);
    CHECK(EnvConfig::from_json(config.to_json(), pack()) == config);
  }
  // Without the member the config observes its ruleset's schema and writes
  // nothing for it.
  const EnvConfig plain = EnvConfig::from_json(Json::parse(base), pack());
  CHECK(plain.observation_schema.empty());
  CHECK(plain.to_json().find("observation_schema") == nullptr);
  const auto refused = [&](Json value, std::string_view reason) {
    try {
      static_cast<void>(EnvConfig::from_json(with(base, "observation_schema", std::move(value)), pack()));
      CHECK(false);
    } catch (const std::invalid_argument& error) {
      const std::string what = error.what();
      CHECK(what.starts_with("rwsim-env-config-1: observation_schema: "));
      CHECK(what.find(reason) != std::string::npos);
    }
  };
  refused(Json("v1"), "unknown observation schema \"v1\"");
  refused(Json("v5"), "unknown observation schema \"v5\"");
  refused(Json("v4_ce"), "schema v4_ce observes the combat_extended ruleset, not the config's vanilla");
  refused(Json("v3_ce"), "schema v3_ce observes the combat_extended ruleset");
  refused(Json(4), "expected a string");
}
