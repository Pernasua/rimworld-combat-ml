// A psycast held above the psylink level is never cast. The psytrainer
// teaches a psylinked pawn any psycast after a warning
// (CompUseEffect_GainAbility.ConfirmMessage), so a level 3 psylink can hold
// the level 4 Skip. The cast
// asks for the level (Psycast.GizmoDisabled's
// CommandPsycastHigherLevelPsylinkRequired and Psycast.CanCast: combat's
// cast_refusal PsylinkLevelTooLow and can_cast). In every schema (v2,
// v3_ce, v4, v4_ce) the row shows the psycast held but not available, and
// the masks and the step refuse its use, through the Env and the C ABI alike,
// while the level 1 Stun beside it stays castable.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ce_env_fixture.hpp"
#include "env_run_fixture.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim_c.h"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

const rwsim_pack* c_pack(bool ce) {
  static rwsim_pack* const vanilla = [] {
    rwsim_pack* p = nullptr;
    char error[512];
    REQUIRE(rwsim_pack_load(test::source_path("data").c_str(), &p, error, sizeof error) == RWSIM_OK);
    return p;
  }();
  static rwsim_pack* const combat_extended = [] {
    rwsim_pack* p = nullptr;
    char error[512];
    const char* mods[] = {"mods/combat_extended.json"};
    REQUIRE(rwsim_pack_load_with_mods(test::source_path("data").c_str(), mods, 1, &p, error, sizeof error) ==
            RWSIM_OK);
    return p;
  }();
  return ce ? combat_extended : vanilla;
}

// A drafted colonist under the policy with a level 3 psylink holding Stun
// (level 1) and Skip (level 4), on the west of an open 40 x 40 arena; a
// mercenary the hold bot keeps idle on the east.
Json config(bool ce, std::string_view schema) {
  const std::string scenario = std::string(R"({
    "format": "rwsim-scenario-1",
    "name": "psycast_gate",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_Revolver",
                    "psycasts": {"psylink_level": 3, "abilities": ["Stun", "Skip"]}}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}
    ])") + (ce ? R"(, "ruleset": "combat_extended", "mod_packs": ["mods/combat_extended.json"])" : "") + "}";
  Json json = Json::object();
  json.set("format", "rwsim-env-config-1");
  if (ce) {
    json.set("ruleset", "combat_extended");
    json.set("mod_packs", Json::parse(R"(["mods/combat_extended.json"])"));
  }
  json.set("scenario", Json::parse(scenario));
  json.set("teams", Json::parse(R"([{"tier": "unshackled", "control": "policy"},
                                    {"tier": "unshackled", "control": "bot:hold"}])"));
  if (!schema.empty()) json.set("observation_schema", std::string(schema));
  return json;
}

rwsim_action c_action(const Action& a) { return {static_cast<int32_t>(a.kind), a.argument, a.target, a.destination}; }

// The C env and its C++ twin on one config, at the colonist's first decision.
struct Gate {
  bool ce;
  rwsim_env* c = nullptr;
  std::shared_ptr<const DataPack> pack;
  Env twin;
  SlotBuffers buffers;
  rwsim_sizes sizes{};
  std::vector<float> c_features;
  std::vector<std::uint8_t> c_token_mask;
  std::vector<std::uint8_t> c_action_mask;
  rwsim_step_result c_result{};
  const StepResult* result = nullptr;

  static EnvConfig cpp_config(const Json& json, const DataPack& pack) {
    EnvConfig c = EnvConfig::from_json(json, pack);
    c.data_dir = data_dir();
    return c;
  }

  Gate(bool ce, std::string_view schema)
      : ce(ce),
        pack(ce ? ce_pack() : world_test::vanilla_pack()),
        twin(pack, cpp_config(config(ce, schema), *pack)),
        buffers(twin) {
    char error[1024];
    REQUIRE(rwsim_env_create(c_pack(ce), config(ce, schema).dump().c_str(), &c, error, sizeof error) == RWSIM_OK);
    REQUIRE(rwsim_env_sizes(c, &sizes) == RWSIM_OK);
    c_features.resize(static_cast<std::size_t>(sizes.feature_size * sizes.max_decisions));
    c_token_mask.resize(static_cast<std::size_t>(sizes.token_mask_size * sizes.max_decisions));
    c_action_mask.resize(static_cast<std::size_t>(sizes.action_mask_size * sizes.max_decisions));
    rwsim_buffers view = c_view();
    REQUIRE(rwsim_env_reset(c, 1, 3, &view, &c_result) == RWSIM_OK);
    result = &twin.reset(3, buffers.view());
    // Continue until the colonist decides.
    const ThingId colonist = team_pawns(twin, 0).front();
    for (int i = 0; i < 200 && (result->decisions.empty() || result->decisions.front().pawn != colonist); ++i) {
      step(std::vector<Action>(result->decisions.size(), Action{}));
    }
    REQUIRE(!result->decisions.empty());
    REQUIRE(result->decisions.front().pawn == colonist);
  }
  ~Gate() { rwsim_env_destroy(c); }

  rwsim_buffers c_view() {
    return {c_features.data(), c_features.size(), c_token_mask.data(), c_token_mask.size(), c_action_mask.data(),
            c_action_mask.size()};
  }
  void step(const std::vector<Action>& actions) {
    std::vector<rwsim_action> c_actions;
    for (const Action& a : actions) c_actions.push_back(c_action(a));
    rwsim_buffers view = c_view();
    REQUIRE(rwsim_env_step(c, c_actions.data(), static_cast<int32_t>(c_actions.size()), 1, &view, &c_result) ==
            RWSIM_OK);
    result = &twin.step(actions, buffers.view(), 1);
    CHECK(c_features == buffers.features);
    CHECK(c_action_mask == buffers.action_mask);
  }

  const ObservationSchema& schema() const { return twin.schema(); }
  float feature(int row, std::string_view field, int column = 0) const {
    return slot_feature(twin, buffers, 0, "ability", row, field, column);
  }
  bool row_present(int row) const {
    const TokenFamily& ability = schema().family("ability");
    return buffers.token_mask[static_cast<std::size_t>(ability.mask_offset + row)] != 0;
  }
  // The ability row with the target mode, -1 for none.
  int row_with(TargetMode mode) const {
    for (int row = 0; row < kMaxAbilities; ++row) {
      if (row_present(row) && feature(row, "target_mode", static_cast<int>(mode)) == 1.0f) return row;
    }
    return -1;
  }
  std::uint8_t mask(int offset) const { return buffers.mask(twin, 0)[static_cast<std::size_t>(offset)]; }
};

}  // namespace

TEST_CASE("psycast gate: a psycast above the psylink level is held but not castable in every schema and the C ABI") {
  for (const auto& [ce, schema] : {std::pair{false, ""}, std::pair{true, ""}, std::pair{false, "v4"},
                                   std::pair{true, "v4_ce"}}) {
    Gate gate(ce, schema);
    const Pawn& colonist = pawn_of(gate.twin, team_pawns(gate.twin, 0).front());
    CHECK_EQ(health::psylink_level(colonist), 3);
    // Skip takes a pawn and a destination cell; Stun an enemy pawn.
    const int skip = gate.row_with(TargetMode::DualPawnToCell);
    const int stun = gate.row_with(TargetMode::PawnEnemy);
    REQUIRE(skip >= 0);
    REQUIRE(stun >= 0);
    // Held: the row is there; not available: no legal use, and every mask of
    // the row refuses it.
    CHECK_EQ(gate.feature(skip, "available_now"), 0.0f);
    CHECK_EQ(gate.feature(skip, "has_legal_use"), 0.0f);
    CHECK_EQ(gate.mask(gate.schema().ability_mask_offset + skip), 0);
    for (int k = 0; k < kAbilityTargets; ++k) {
      CHECK_EQ(gate.mask(gate.schema().ability_target1_mask_offset + skip * kAbilityTargets + k), 0);
    }
    // The level 1 psycast beside it is castable.
    CHECK_EQ(gate.feature(stun, "available_now"), 1.0f);
    // The step refuses the use before anything changes: the C ABI with an
    // error, the Env with std::invalid_argument.
    std::vector<Action> actions(gate.result->decisions.size(), Action{});
    actions.front() = Action{ActionKind::UseAbility, skip, kAbilityTargetEnemyBase, 0};
    std::vector<rwsim_action> c_actions;
    for (const Action& a : actions) c_actions.push_back(c_action(a));
    rwsim_buffers view = gate.c_view();
    CHECK(rwsim_env_step(gate.c, c_actions.data(), static_cast<int32_t>(c_actions.size()), 1, &view,
                         &gate.c_result) != RWSIM_OK);
    CHECK_THROWS_AS(gate.twin.step(actions, gate.buffers.view(), 1), std::invalid_argument);
  }
}
