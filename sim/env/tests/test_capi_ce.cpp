// The C ABI on the Combat Extended pack set: an env of the Combat Extended
// ruleset gives schema v3_ce through rwsim_env_schema_json and its sizes
// through rwsim_env_sizes while rwsim_schema_json stays v2, a fight through
// the C functions gives the C++ Env's buffers and results byte for byte, and
// an Attack in each of the verb slots (an aim mode the Env sets on the gun,
// or melee; suppressive fire at a cell too) and the Reload and SwitchAmmo
// rows of Use ability go through rwsim_env_step, and a command that raises
// the game's NullReferenceException returns RWSIM_OK, logged in the replay.

#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "ce_env_fixture.hpp"
#include "ce_reload_exception_fixture.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim_c.h"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

const rwsim_pack* ce_c_pack() {
  static rwsim_pack* const loaded = [] {
    rwsim_pack* p = nullptr;
    char error[512];
    const char* mods[] = {"mods/combat_extended.json"};
    REQUIRE(rwsim_pack_load_with_mods(test::source_path("data").c_str(), mods, 1, &p, error, sizeof error) ==
            RWSIM_OK);
    return p;
  }();
  return loaded;
}

// An env config of the scenario with the policy on both sides.
Json ce_config(const scenario::ScenarioSpec& spec) {
  Json json = Json::object();
  json.set("format", "rwsim-env-config-1");
  json.set("ruleset", "combat_extended");
  json.set("mod_packs", Json::parse(R"(["mods/combat_extended.json"])"));
  json.set("scenario", spec.to_json());
  json.set("teams", Json::parse(R"([{"tier": "unshackled", "control": "policy"},
                                    {"tier": "unshackled", "control": "policy"}])"));
  return json;
}

Json ce_rifles_config() { return ce_config(ce_rifles()); }

rwsim_env* make(const Json& config) {
  rwsim_env* env = nullptr;
  char error[1024];
  const rwsim_status status = rwsim_env_create(ce_c_pack(), config.dump().c_str(), &env, error, sizeof error);
  REQUIRE(status == RWSIM_OK);
  CHECK_EQ(std::string(error), "");
  return env;
}

Env cpp_env(const Json& config) {
  EnvConfig c = EnvConfig::from_json(config, *ce_pack());
  c.data_dir = data_dir();
  return Env(ce_pack(), c);
}

struct CBuffers {
  std::vector<float> features;
  std::vector<std::uint8_t> token_mask;
  std::vector<std::uint8_t> action_mask;

  explicit CBuffers(const rwsim_sizes& sizes)
      : features(static_cast<std::size_t>(sizes.feature_size * sizes.max_decisions)),
        token_mask(static_cast<std::size_t>(sizes.token_mask_size * sizes.max_decisions)),
        action_mask(static_cast<std::size_t>(sizes.action_mask_size * sizes.max_decisions)) {}
  rwsim_buffers view() {
    return {features.data(), features.size(), token_mask.data(), token_mask.size(), action_mask.data(),
            action_mask.size()};
  }
};

rwsim_action c_action(const Action& a) { return {static_cast<int32_t>(a.kind), a.argument, a.target, a.destination}; }

}  // namespace

TEST_CASE("c api ce: an env of the Combat Extended ruleset gives schema v3_ce and its sizes, rwsim_schema_json v2") {
  rwsim_env* env = make(ce_rifles_config());
  const char* text = nullptr;
  size_t length = 0;
  REQUIRE(rwsim_env_schema_json(env, &text, &length) == RWSIM_OK);
  CHECK(std::string(text, length) == schema_json(ObservationSchema::v3_ce()).dump());
  CHECK_EQ(std::strlen(text), length);
  const char* v2 = nullptr;
  size_t v2_length = 0;
  REQUIRE(rwsim_schema_json(&v2, &v2_length) == RWSIM_OK);
  CHECK(std::string(v2, v2_length) == schema_json(ObservationSchema::v2()).dump());
  CHECK(text != v2);
  rwsim_sizes sizes{};
  REQUIRE(rwsim_env_sizes(env, &sizes) == RWSIM_OK);
  CHECK_EQ(sizes.feature_size, 6858);
  CHECK_EQ(sizes.token_mask_size, 141);
  CHECK_EQ(sizes.action_mask_size, 973);
  CHECK_EQ(sizes.max_decisions, 2);
  // Buffers of v2's sizes are too small for this env.
  std::vector<float> features(6256 * 2);
  std::vector<std::uint8_t> token_mask(139 * 2);
  std::vector<std::uint8_t> action_mask(893 * 2);
  rwsim_buffers small{features.data(), features.size(), token_mask.data(), token_mask.size(), action_mask.data(),
                      action_mask.size()};
  rwsim_step_result result{};
  CHECK(rwsim_env_reset(env, 1, 3, &small, &result) == RWSIM_ERROR_BUFFER);
  rwsim_env_destroy(env);
}

TEST_CASE("c api ce: a Combat Extended fight through the C ABI equals the C++ Env byte for byte") {
  const Json config = ce_rifles_config();
  rwsim_env* c = make(config);
  Env cpp = cpp_env(config);
  rwsim_sizes sizes{};
  REQUIRE(rwsim_env_sizes(c, &sizes) == RWSIM_OK);
  CBuffers c_buffers(sizes);
  SlotBuffers cpp_buffers(cpp);
  rwsim_buffers view = c_buffers.view();
  rwsim_step_result c_result{};
  REQUIRE(rwsim_env_reset(c, 1, 4, &view, &c_result) == RWSIM_OK);
  const StepResult* cpp_result = &cpp.reset(4, cpp_buffers.view());
  SeededRand rand(4);
  int steps = 0;
  for (; steps < 150 && cpp_result->outcome.state == EpisodeState::Running; ++steps) {
    CHECK(c_buffers.features == cpp_buffers.features);
    CHECK(c_buffers.token_mask == cpp_buffers.token_mask);
    CHECK(c_buffers.action_mask == cpp_buffers.action_mask);
    REQUIRE(c_result.decision_count == static_cast<int32_t>(cpp_result->decisions.size()));
    std::vector<Action> actions;
    std::vector<rwsim_action> c_actions;
    for (const DecisionRequest& d : cpp_result->decisions) {
      actions.push_back(sample_legal_action(rand, cpp_buffers.mask(cpp, d.slot), cpp.schema()));
      c_actions.push_back(c_action(actions.back()));
    }
    REQUIRE(rwsim_env_step(c, c_actions.data(), static_cast<int32_t>(c_actions.size()), 0, &view, &c_result) ==
            RWSIM_OK);
    cpp_result = &cpp.step(actions, cpp_buffers.view());
    CHECK_EQ(c_result.tick, cpp_result->tick);
    uint64_t hash = 0;
    REQUIRE(rwsim_env_state_hash(c, &hash) == RWSIM_OK);
    CHECK_EQ(hash, cpp.simulation().state_hash());
  }
  CHECK(steps > 30);
  rwsim_env_destroy(c);
}

TEST_CASE("c api ce: an Attack in each verb slot sets the gun's aim mode, and Reload and SwitchAmmo use the rows") {
  // The C env and a C++ twin take the same actions; the twin shows the
  // world (the gun's modes, the jobs) the C env holds.
  const Json config = ce_rifles_config();
  rwsim_env* c = make(config);
  Env twin = cpp_env(config);
  rwsim_sizes sizes{};
  REQUIRE(rwsim_env_sizes(c, &sizes) == RWSIM_OK);
  CBuffers c_buffers(sizes);
  SlotBuffers buffers(twin);
  rwsim_buffers view = c_buffers.view();
  rwsim_step_result c_result{};
  REQUIRE(rwsim_env_reset(c, 1, 8, &view, &c_result) == RWSIM_OK);
  const StepResult* result = &twin.reset(8, buffers.view());
  const ObservationSchema& schema = twin.schema();
  // The colonists' first decisions: an Attack in each ranged slot in turn at
  // the first enemy the mask allows, then melee, each step running one tick.
  std::vector<int> slots_done;
  bool reloaded = false;
  bool switched = false;
  const DataPack& pack = *ce_pack();
  for (int step = 0; step < 200 && result->outcome.state == EpisodeState::Running; ++step) {
    std::vector<Action> actions;
    std::vector<std::optional<int>> attack_slots;
    for (const DecisionRequest& d : result->decisions) {
      const std::span<const std::uint8_t> mask = buffers.mask(twin, d.slot);
      Action action{ActionKind::Continue, -1};
      std::optional<int> used;
      if (d.team == 0) {
        for (int verb = 0; verb < kCeVerbSlots && !used; ++verb) {
          if (std::ranges::find(slots_done, verb) != slots_done.end()) continue;
          for (int target = 0; target < kAttackTargetSlots && !used; ++target) {
            const int option = attack_option(target, verb, kCeVerbSlots);
            if (mask[static_cast<std::size_t>(schema.attack_mask_offset + option)] != 0) {
              action = {ActionKind::Attack, option};
              used = verb;
            }
          }
        }
      }
      attack_slots.push_back(used);
      actions.push_back(action);
    }
    std::vector<rwsim_action> c_actions;
    for (const Action& a : actions) c_actions.push_back(c_action(a));
    REQUIRE(rwsim_env_step(c, c_actions.data(), static_cast<int32_t>(c_actions.size()), 1, &view, &c_result) ==
            RWSIM_OK);
    const std::vector<DecisionRequest> decided = result->decisions;
    result = &twin.step(actions, buffers.view(), 1);
    for (std::size_t i = 0; i < decided.size(); ++i) {
      if (!attack_slots[i]) continue;
      const int verb = *attack_slots[i];
      const Pawn& pawn = pawn_of(twin, decided[i].pawn);
      if (verb != kCeVerbSlotMelee) {
        // The Attack set the slot's aim mode on the rifle and attacks with
        // its primary verb.
        const AimMode wanted = verb == kCeVerbSlotAimedShot ? AimMode::AimedShot
                               : verb == kCeVerbSlotSnapshot ? AimMode::Snapshot
                                                             : AimMode::SuppressFire;
        CHECK(primary(pawn)->fire_modes->current_aim_mode == wanted);
      }
      CHECK(pawn.ai.intent.kind == IntentKind::Attack);
      slots_done.push_back(verb);
    }
    if (slots_done.size() == static_cast<std::size_t>(kCeVerbSlots)) break;
  }
  std::ranges::sort(slots_done);
  CHECK(slots_done == (std::vector<int>{kCeVerbSlotAimedShot, kCeVerbSlotSnapshot, kCeVerbSlotSuppressFire,
                                        kCeVerbSlotMelee}));
  // Then each colonist's Use ability rows: a switch to the armor-piercing
  // rounds, and a reload.
  const TokenFamily& ability = schema.family("ability");
  for (int step = 0; step < 200 && result->outcome.state == EpisodeState::Running && !(reloaded && switched); ++step) {
    std::vector<Action> actions;
    std::vector<int> uses;
    for (const DecisionRequest& d : result->decisions) {
      Action action{ActionKind::Continue, -1};
      int use = 0;
      if (d.team == 0) {
        const std::span<const std::uint8_t> mask = buffers.mask(twin, d.slot);
        for (int row = 0; row < kMaxAbilities && use == 0; ++row) {
          if (mask[static_cast<std::size_t>(schema.ability_mask_offset + row)] == 0) continue;
          const float* features = buffers.features.data() + d.slot * schema.feature_size + ability.feature_offset +
                                  row * ability.width;
          const bool reload = features[ability.field("is_reload").offset] == 1.0f;
          const bool switch_ammo = features[ability.field("is_ammo_switch").offset] == 1.0f;
          if ((switch_ammo && !switched) || (reload && switched && !reloaded)) {
            action = {ActionKind::UseAbility, row, kAbilityTargetSelf, -1};
            use = switch_ammo ? 1 : 2;
          }
        }
      }
      uses.push_back(use);
      actions.push_back(action);
    }
    std::vector<rwsim_action> c_actions;
    for (const Action& a : actions) c_actions.push_back(c_action(a));
    REQUIRE(rwsim_env_step(c, c_actions.data(), static_cast<int32_t>(c_actions.size()), 1, &view, &c_result) ==
            RWSIM_OK);
    const std::vector<DecisionRequest> decided = result->decisions;
    result = &twin.step(actions, buffers.view(), 1);
    for (std::size_t i = 0; i < decided.size(); ++i) {
      if (uses[i] == 0) continue;
      const Pawn& pawn = pawn_of(twin, decided[i].pawn);
      REQUIRE(pawn.ai.cur_job.has_value());
      CHECK_EQ(pawn.ai.cur_job->def->def_name, "ReloadWeapon");
      if (uses[i] == 1) {
        CHECK(combat::ce::selected_ammo(*primary(pawn)) == &pack.get<ThingDef>("Ammo_556x45mmNATO_AP"));
        switched = true;
      } else {
        reloaded = true;
      }
    }
  }
  CHECK(switched);
  CHECK(reloaded);
  uint64_t hash = 0;
  REQUIRE(rwsim_env_state_hash(c, &hash) == RWSIM_OK);
  CHECK_EQ(hash, twin.simulation().state_hash());
  rwsim_env_destroy(c);
}

TEST_CASE("c api ce: suppressive fire at a cell target goes through rwsim_env_step") {
  // The grenade launcher's verb takes locations: its colonist fires
  // suppressively at an enemy's cell row, which the C env and its C++ twin
  // both take.
  const Json config = ce_config(ce_grenadiers());
  rwsim_env* c = make(config);
  Env twin = cpp_env(config);
  rwsim_sizes sizes{};
  REQUIRE(rwsim_env_sizes(c, &sizes) == RWSIM_OK);
  CBuffers c_buffers(sizes);
  SlotBuffers buffers(twin);
  rwsim_buffers view = c_buffers.view();
  rwsim_step_result c_result{};
  REQUIRE(rwsim_env_reset(c, 1, 3, &view, &c_result) == RWSIM_OK);
  const StepResult* result = &twin.reset(3, buffers.view());
  const ObservationSchema& schema = twin.schema();
  const ThingDef& launcher = ce_pack()->get<ThingDef>("CE_GrenadeLauncher");
  bool fired = false;
  for (int step = 0; step < 100 && result->outcome.state == EpisodeState::Running && !fired; ++step) {
    std::vector<Action> actions;
    std::optional<std::size_t> shooter;
    for (const DecisionRequest& d : result->decisions) {
      Action action{ActionKind::Continue, -1};
      const Thing* weapon = primary(pawn_of(twin, d.pawn));
      if (d.team == 0 && weapon != nullptr && weapon->def == &launcher) {
        const std::span<const std::uint8_t> mask = buffers.mask(twin, d.slot);
        for (int row = 0; row < kMaxCellTargets && !shooter; ++row) {
          const int option = attack_option(kMaxEnemies + kMaxStructureTargets + row, kCeVerbSlotSuppressFire,
                                           kCeVerbSlots);
          if (mask[static_cast<std::size_t>(schema.attack_mask_offset + option)] != 0) {
            action = {ActionKind::Attack, option};
            shooter = actions.size();
          }
        }
      }
      actions.push_back(action);
    }
    std::vector<rwsim_action> c_actions;
    for (const Action& a : actions) c_actions.push_back(c_action(a));
    REQUIRE(rwsim_env_step(c, c_actions.data(), static_cast<int32_t>(c_actions.size()), 1, &view, &c_result) ==
            RWSIM_OK);
    const std::vector<DecisionRequest> decided = result->decisions;
    result = &twin.step(actions, buffers.view(), 1);
    if (!shooter) continue;
    const Pawn& pawn = pawn_of(twin, decided[*shooter].pawn);
    CHECK(primary(pawn)->fire_modes->current_aim_mode == AimMode::SuppressFire);
    CHECK(pawn.ai.intent.kind == IntentKind::Attack);
    CHECK(pawn.ai.intent.target.thing == nullptr);
    CHECK(pawn.ai.intent.target.cell.is_valid());
    fired = true;
  }
  CHECK(fired);
  uint64_t hash = 0;
  REQUIRE(rwsim_env_state_hash(c, &hash) == RWSIM_OK);
  CHECK_EQ(hash, twin.simulation().state_hash());
  rwsim_env_destroy(c);
}

TEST_CASE("c api ce: a reload logs the cancelled stance exception and steps past it") {
  Json config = ce_config(ce_reload_exception_spec());
  config.set("data_dir", data_dir());
  config.set("teams", Json::parse(R"([{"control": "policy"}, {"control": "policy"}])"));
  rwsim_env* env = make(config);
  REQUIRE(rwsim_env_set_recording(env, 1, 0) == RWSIM_OK);
  rwsim_sizes sizes{};
  REQUIRE(rwsim_env_sizes(env, &sizes) == RWSIM_OK);
  CBuffers buffers(sizes);
  rwsim_buffers view = buffers.view();
  rwsim_step_result result{};
  REQUIRE(rwsim_env_reset(env, 1, kCeReloadExceptionSeed, &view, &result) == RWSIM_OK);
  const ObservationSchema& schema = ObservationSchema::v3_ce();
  const auto mask_size = static_cast<std::size_t>(sizes.action_mask_size);
  while (result.state == RWSIM_RUNNING) {
    std::vector<rwsim_action> actions;
    for (int32_t i = 0; i < result.decision_count; ++i) {
      const auto slot = static_cast<std::size_t>(result.decisions[i].slot);
      const std::span<const std::uint8_t> mask(buffers.action_mask.data() + slot * mask_size, mask_size);
      actions.push_back(c_action(ce_reload_exception_action(result.decisions[i].team, result.tick, mask, schema)));
    }
    REQUIRE(rwsim_env_step(env, actions.data(), static_cast<int32_t>(actions.size()), 0, &view, &result) == RWSIM_OK);
  }
  CHECK(result.end_tick > kCeReloadExceptionTick);
  const char* text = nullptr;
  std::size_t length = 0;
  REQUIRE(rwsim_env_replay_json(env, &text, &length) == RWSIM_OK);
  const Json replay = Json::parse(std::string(text, length));
  int errors = 0;
  for (const Json& frame : replay.at("frames").as_array()) {
    for (const Json& event : frame.at("events").as_array()) {
      if (event.at("type").as_string() != "command_error") continue;
      ++errors;
      CHECK_EQ(frame.at("tick").as_int(), kCeReloadExceptionTick);
      CHECK_EQ(event.at("pawn").as_int(), kCeReloadExceptionPawn);
      CHECK_EQ(event.at("command").as_string(), "reload");
    }
  }
  CHECK_EQ(errors, 1);
  rwsim_env_destroy(env);
}
