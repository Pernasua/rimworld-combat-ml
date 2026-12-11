// The C ABI's pack sets (version 3): rwsim_pack_load_with_mods loads the
// vanilla pack with overlay packs named relative to <data_dir>/packs, an env
// on it runs the fight the C++ Env runs on the same pack set, a config or a
// scenario naming another pack set is an argument error, every failure of
// the load returns its status with a message, and rwsim_env_schema_json
// gives an env's schema.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "../../data/tests/mod_pack_fixture.hpp"
#include "env_run_fixture.hpp"
#include "rwsim_c.h"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

struct Loaded {
  rwsim_status status = RWSIM_OK;
  rwsim_pack* pack = nullptr;
  std::string error;
};

Loaded load(const std::filesystem::path& data, const std::vector<std::string>& names) {
  std::vector<const char*> pointers;
  for (const std::string& name : names) pointers.push_back(name.c_str());
  Loaded loaded;
  char error[512] = "unchanged";
  loaded.status = rwsim_pack_load_with_mods(data.c_str(), pointers.data(), static_cast<int32_t>(pointers.size()),
                                            &loaded.pack, error, sizeof error);
  loaded.error = error;
  return loaded;
}

struct Created {
  rwsim_status status = RWSIM_OK;
  rwsim_env* env = nullptr;
  std::string error;
};

Created create(const rwsim_pack* pack, const Json& config) {
  Created created;
  char error[1024];
  created.status = rwsim_env_create(pack, config.dump().c_str(), &created.env, error, sizeof error);
  created.error = error;
  return created;
}

// The fixture duel with a bot on each side.
Json fixture_config() {
  Json json = Json::object();
  json.set("format", "rwsim-env-config-1");
  json.set("mod_packs", Json::parse(R"(["mods/overlay_fixture.json"])"));
  json.set("scenario", data_test::fixture_duel_scenario());
  json.set("teams", Json::parse(R"([{"control": "bot:rush"}, {"control": "bot:hold"}])"));
  return json;
}

}  // namespace

TEST_CASE("c api pack set: an env on a pack set with an overlay runs the C++ Env's fight") {
  CHECK_EQ(rwsim_abi_version(), 3u);
  const data_test::FixturePacks packs("capi_fight");
  const Loaded loaded = load(packs.root(), {std::string(data_test::kFixtureName)});
  REQUIRE(loaded.status == RWSIM_OK);
  CHECK_EQ(loaded.error, "");
  const Created created = create(loaded.pack, fixture_config());
  REQUIRE(created.status == RWSIM_OK);

  rwsim_sizes sizes{};
  REQUIRE(rwsim_env_sizes(created.env, &sizes) == RWSIM_OK);
  std::vector<float> features(static_cast<std::size_t>(sizes.feature_size * sizes.max_decisions));
  std::vector<std::uint8_t> token_mask(static_cast<std::size_t>(sizes.token_mask_size * sizes.max_decisions));
  std::vector<std::uint8_t> action_mask(static_cast<std::size_t>(sizes.action_mask_size * sizes.max_decisions));
  const rwsim_buffers buffers{features.data(),   features.size(),   token_mask.data(),
                              token_mask.size(), action_mask.data(), action_mask.size()};
  rwsim_step_result result{};
  REQUIRE(rwsim_env_reset(created.env, 1, 4, &buffers, &result) == RWSIM_OK);
  REQUIRE(rwsim_env_step(created.env, nullptr, 0, RWSIM_UNTIL_DECISION, &buffers, &result) == RWSIM_OK);
  CHECK(result.state != RWSIM_RUNNING);
  std::uint64_t hash = 0;
  REQUIRE(rwsim_env_state_hash(created.env, &hash) == RWSIM_OK);

  // The C++ Env on the same pack set.
  const std::vector<std::string> names{std::string(data_test::kFixtureName)};
  const std::shared_ptr<const DataPack> pack = DataPack::load_set(packs.vanilla_file(), names);
  EnvConfig config = EnvConfig::from_json(fixture_config(), *pack);
  config.data_dir = packs.root();
  Env cpp(pack, config);
  const RunLog log = run_episode(cpp, 4);
  CHECK_EQ(log.outcome.end_tick, result.end_tick);
  CHECK_EQ(cpp.simulation().state_hash(), hash);

  // The canonical config names the pack set.
  const char* text = nullptr;
  size_t length = 0;
  REQUIRE(rwsim_env_config_json(created.env, &text, &length) == RWSIM_OK);
  CHECK(Json::parse(std::string(text, length)).at("mod_packs") == Json::parse(R"(["mods/overlay_fixture.json"])"));
  rwsim_env_destroy(created.env);
  rwsim_pack_free(loaded.pack);
}

TEST_CASE("c api pack set: a config or a scenario naming another pack set than the env's is an argument error") {
  const data_test::FixturePacks packs("capi_mismatch");
  const Loaded fixture = load(packs.root(), {std::string(data_test::kFixtureName)});
  const Loaded vanilla = load(packs.root(), {});
  REQUIRE(fixture.status == RWSIM_OK);
  REQUIRE(vanilla.status == RWSIM_OK);
  // A vanilla config of a library scenario on the fixture's pack set.
  Json library = Json::parse(R"({"format": "rwsim-env-config-1", "scenario_file": "scenarios/duel_pistols.json"})");
  library.set("data_dir", data_dir());
  Created created = create(fixture.pack, library);
  CHECK(created.status == RWSIM_ERROR_ARGUMENT);
  CHECK(created.env == nullptr);
  CHECK_EQ(created.error,
           "rwsim-env-config-1: the config runs on the pack set ruleset vanilla, mod packs [], not the env's "
           "ruleset vanilla, mod packs [mods/overlay_fixture.json]");
  // The same config naming the pack set, its scenario file not.
  library.set("mod_packs", Json::parse(R"(["mods/overlay_fixture.json"])"));
  created = create(fixture.pack, library);
  CHECK(created.status == RWSIM_ERROR_ARGUMENT);
  CHECK(created.error.ends_with(": rwsim-scenario-1: mod_packs: the scenario runs on the pack set ruleset vanilla, "
                                "mod packs [], not the loaded ruleset vanilla, mod packs [mods/overlay_fixture.json]"));
  // The fixture's config on the vanilla pack set.
  created = create(vanilla.pack, fixture_config());
  CHECK(created.status == RWSIM_ERROR_ARGUMENT);
  CHECK(created.error.starts_with("rwsim-env-config-1: scenario: rwsim-scenario-1: mod_packs: "));
  rwsim_pack_free(fixture.pack);
  rwsim_pack_free(vanilla.pack);
}

TEST_CASE("c api pack set: every failure of the load returns its status and message and no pack") {
  const data_test::FixturePacks packs("capi_failures");
  const auto fails = [&](const std::vector<std::string>& names, rwsim_status status, std::string_view part) {
    const Loaded loaded = load(packs.root(), names);
    CHECK(loaded.status == status);
    CHECK(loaded.pack == nullptr);
    if (loaded.error.find(part) == std::string::npos) std::printf("unexpected message: %s\n", loaded.error.c_str());
    CHECK(loaded.error.find(part) != std::string::npos);
  };
  fails({"mods/none.json"}, RWSIM_ERROR_IO, "no mod pack at ");
  fails({""}, RWSIM_ERROR_ARGUMENT, "mod pack 0: expected the path of an overlay pack relative to data/packs");
  fails({std::string(data_test::kFixtureName), "/abs/x.json"}, RWSIM_ERROR_ARGUMENT,
        "mod pack 1: expected a path relative to data/packs");
  io::write_file(packs.packs() / "mods" / "broken.json", "[1, ");
  fails({"mods/broken.json"}, RWSIM_ERROR_ARGUMENT, "rwsim-mod-pack-1 mods/broken.json: ");
  Json stale = data_test::committed_overlay_fixture();
  io::write_file(packs.packs() / "mods" / "stale.json", stale.dump());
  fails({"mods/stale.json"}, RWSIM_ERROR_ARGUMENT, "base_source_hash: the overlay was made against the vanilla pack");
  fails({std::string(data_test::kFixtureName), std::string(data_test::kFixtureName)}, RWSIM_ERROR_ARGUMENT,
        "mod_id: overlay_fixture is also the mod id of mods/overlay_fixture.json");
  // A data directory without a pack, and the arguments themselves.
  const Loaded missing = load(packs.root() / "nowhere", {});
  CHECK(missing.status == RWSIM_ERROR_IO);
  CHECK(missing.error.starts_with("no pack at "));
  char error[256];
  rwsim_pack* pack = reinterpret_cast<rwsim_pack*>(&error);
  CHECK(rwsim_pack_load_with_mods(nullptr, nullptr, 0, &pack, error, sizeof error) == RWSIM_ERROR_ARGUMENT);
  CHECK(pack == nullptr);
  CHECK(rwsim_pack_load_with_mods(packs.root().c_str(), nullptr, 1, &pack, error, sizeof error) ==
        RWSIM_ERROR_ARGUMENT);
  CHECK(rwsim_pack_load_with_mods(packs.root().c_str(), nullptr, -1, &pack, error, sizeof error) ==
        RWSIM_ERROR_ARGUMENT);
  const char* null_name[] = {nullptr};
  CHECK(rwsim_pack_load_with_mods(packs.root().c_str(), null_name, 1, &pack, error, sizeof error) ==
        RWSIM_ERROR_ARGUMENT);
  CHECK_EQ(std::string(error), "mod pack 0: the name is null");
  CHECK(rwsim_pack_load_with_mods(packs.root().c_str(), nullptr, 0, nullptr, error, sizeof error) ==
        RWSIM_ERROR_ARGUMENT);
}

TEST_CASE("c api pack set: rwsim_env_schema_json is the env's schema, the static v2 text") {
  const data_test::FixturePacks packs("capi_schema");
  const Loaded loaded = load(packs.root(), {std::string(data_test::kFixtureName)});
  REQUIRE(loaded.status == RWSIM_OK);
  const Created created = create(loaded.pack, fixture_config());
  REQUIRE(created.status == RWSIM_OK);
  const char* env_schema = nullptr;
  size_t env_length = 0;
  REQUIRE(rwsim_env_schema_json(created.env, &env_schema, &env_length) == RWSIM_OK);
  const char* schema = nullptr;
  size_t length = 0;
  REQUIRE(rwsim_schema_json(&schema, &length) == RWSIM_OK);
  CHECK(env_schema == schema);
  CHECK_EQ(env_length, length);
  CHECK(std::string(env_schema, env_length) == schema_json(ObservationSchema::v2()).dump());
  CHECK_EQ(std::strlen(env_schema), env_length);
  // The length is optional; the env and the string pointer are not.
  REQUIRE(rwsim_env_schema_json(created.env, &env_schema, nullptr) == RWSIM_OK);
  CHECK(rwsim_env_schema_json(nullptr, &env_schema, &env_length) == RWSIM_ERROR_ARGUMENT);
  CHECK(rwsim_env_schema_json(created.env, nullptr, &env_length) == RWSIM_ERROR_ARGUMENT);
  rwsim_env_destroy(created.env);
  rwsim_pack_free(loaded.pack);
}
