// The Env's pack set: rwsim-env-config-1's optional "ruleset" and
// "mod_packs", read after the format and written only when they differ from
// the vanilla pack set; the Env refuses a config whose pack set is not its
// pack's and a scenario that names another than the config, and runs a fight
// of an overlay pack set whose World carries its ruleset.

#include <stdexcept>
#include <string>
#include <vector>

#include "../../data/tests/mod_pack_fixture.hpp"
#include "env_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// A config on the fixture's pack set: its duel inline, a bot on each side.
Json fixture_config() {
  Json json = Json::object();
  json.set("format", "rwsim-env-config-1");
  json.set("mod_packs", Json::parse(R"(["mods/overlay_fixture.json"])"));
  json.set("scenario", data_test::fixture_duel_scenario());
  json.set("teams", Json::parse(R"([{"control": "bot:rush"}, {"control": "bot:hold"}])"));
  return json;
}

std::string refusal(const std::shared_ptr<const DataPack>& pack, EnvConfig config) {
  try {
    const Env env(pack, std::move(config));
  } catch (const std::invalid_argument& error) {
    return error.what();
  }
  return {};
}

}  // namespace

TEST_CASE("env pack set: the config names its pack set after the format and the vanilla one not at all") {
  const Json json = fixture_config();
  const EnvConfig config = EnvConfig::from_json(json, *data_test::fixture_pack_set());
  CHECK(config.pack_set == data_test::fixture_set());
  CHECK(config.scenario.pack_set == data_test::fixture_set());
  const Json written = config.to_json();
  CHECK(written == json);
  CHECK_EQ(written.as_object()[1].key, "mod_packs");
  CHECK(EnvConfig::from_json(written, *data_test::fixture_pack_set()) == config);

  // Both members, the ruleset first.
  Json ce = Json::parse(R"({"format": "rwsim-env-config-1", "ruleset": "combat_extended",
    "mod_packs": ["mods/combat_extended.json"], "scenario_file": "scenarios/ce_duel.json"})");
  const EnvConfig named = EnvConfig::from_json(ce, *world_test::vanilla_pack());
  CHECK(named.pack_set == (PackSet{Ruleset::CombatExtended, {"mods/combat_extended.json"}}));
  CHECK(named.to_json() == ce);

  // The defaults, spelled out, read the same and write nothing.
  const Json spelled = Json::parse(R"({"format": "rwsim-env-config-1", "ruleset": "vanilla", "mod_packs": [],
    "scenario_file": "scenarios/duel_pistols.json"})");
  const EnvConfig plain = EnvConfig::from_json(spelled, *world_test::vanilla_pack());
  CHECK(plain.pack_set == PackSet{});
  CHECK(plain.to_json() ==
        Json::parse(R"({"format": "rwsim-env-config-1", "scenario_file": "scenarios/duel_pistols.json"})"));

  const auto message = [](const std::string& text) {
    try {
      static_cast<void>(EnvConfig::from_json(Json::parse(text), *world_test::vanilla_pack()));
    } catch (const std::invalid_argument& error) {
      return std::string(error.what());
    }
    return std::string();
  };
  CHECK_EQ(message(R"({"format": "rwsim-env-config-1", "ruleset": "CE", "scenario_file": "x.json"})"),
           "rwsim-env-config-1: ruleset: expected vanilla or combat_extended");
  CHECK_EQ(message(R"({"format": "rwsim-env-config-1", "mod_packs": [7], "scenario_file": "x.json"})"),
           "rwsim-env-config-1: mod_packs[0]: expected a string");
  // An inline scenario must be the pack set the config is read with.
  CHECK_EQ(message(fixture_config().dump()),
           "rwsim-env-config-1: scenario: rwsim-scenario-1: mod_packs: the scenario runs on the pack set ruleset "
           "vanilla, mod packs [mods/overlay_fixture.json], not the loaded ruleset vanilla, mod packs []");
}

TEST_CASE("env pack set: the Env refuses a config or a scenario that names another pack set than its pack") {
  // The fixture's config on the vanilla pack, and a vanilla config on the
  // fixture's pack set.
  EnvConfig config = EnvConfig::from_json(fixture_config(), *data_test::fixture_pack_set());
  CHECK_EQ(refusal(world_test::vanilla_pack(), config),
           "rwsim-env-config-1: the config runs on the pack set ruleset vanilla, mod packs "
           "[mods/overlay_fixture.json], not the env's ruleset vanilla, mod packs []");
  EnvConfig vanilla = config_for(library_spec("duel_pistols"), {"bot:rush", "bot:hold"});
  CHECK_EQ(refusal(data_test::fixture_pack_set(), vanilla),
           "rwsim-env-config-1: the config runs on the pack set ruleset vanilla, mod packs [], not the env's "
           "ruleset vanilla, mod packs [mods/overlay_fixture.json]");
  // The right pack set under another ruleset.
  config.pack_set.ruleset = Ruleset::CombatExtended;
  CHECK(refusal(data_test::fixture_pack_set(), config)
            .starts_with("rwsim-env-config-1: the config runs on the pack set ruleset combat_extended"));
  // A config that names the env's pack set with a scenario that names
  // another: built in C++, and read from a file.
  vanilla.pack_set = data_test::fixture_set();
  CHECK_EQ(refusal(data_test::fixture_pack_set(), vanilla),
           "rwsim-env-config-1: scenario: the scenario runs on the pack set ruleset vanilla, mod packs [], not the "
           "config's ruleset vanilla, mod packs [mods/overlay_fixture.json]");
  EnvConfig from_file;
  from_file.pack_set = data_test::fixture_set();
  from_file.scenario_file = "scenarios/duel_pistols.json";
  from_file.data_dir = data_dir();
  CHECK(refusal(data_test::fixture_pack_set(), from_file)
            .ends_with("duel_pistols.json: rwsim-scenario-1: mod_packs: the scenario runs on the pack set ruleset "
                       "vanilla, mod packs [], not the loaded ruleset vanilla, mod packs [mods/overlay_fixture.json]"));
}

TEST_CASE("env pack set: an Env on an overlay pack set runs its fight, its World carrying the set's ruleset") {
  const std::shared_ptr<const DataPack> pack = data_test::fixture_pack_set();
  EnvConfig config = EnvConfig::from_json(fixture_config(), *pack);
  config.data_dir = data_dir();
  Env env(pack, config);
  const RunLog log = run_episode(env, 3);
  CHECK(log.outcome.state != EpisodeState::Running);
  CHECK(env.simulation().world().ruleset() == Ruleset::Vanilla);
  const Pawn& gunner = pawn_of(env, env.instance().teams[0].squads[0].pawns[0].pawn);
  REQUIRE(primary(gunner) != nullptr);
  CHECK_EQ(primary(gunner)->def->def_name, "Gun_FixtureCarbine");
  CHECK(env.config().to_json().at("mod_packs") == Json::parse(R"(["mods/overlay_fixture.json"])"));

  // The same overlay declaring combat_extended: the pack set, the config and
  // the scenario name that ruleset, and the World of a reset carries it.
  Json overlay = data_test::overlay_fixture(pack->source_hash());
  overlay.set("ruleset", "combat_extended");
  const std::vector<ModPack> mod_packs{{std::string(data_test::kFixtureName), overlay}};
  const std::shared_ptr<const DataPack> ce =
      DataPack::load(Json::parse(io::read_file(data_test::vanilla_pack_path())), mod_packs);
  Json ce_json = fixture_config();
  ce_json.set("ruleset", "combat_extended");
  Json scenario = data_test::fixture_duel_scenario();
  scenario.set("ruleset", "combat_extended");
  ce_json.set("scenario", scenario);
  EnvConfig ce_config = EnvConfig::from_json(ce_json, *ce);
  ce_config.data_dir = data_dir();
  Env ce_env(ce, ce_config);
  SlotBuffers buffers(ce_env);
  static_cast<void>(ce_env.reset(3, buffers.view()));
  CHECK(ce_env.simulation().world().ruleset() == Ruleset::CombatExtended);
  CHECK(ce_env.config().to_json().at("ruleset") == Json("combat_extended"));
}
