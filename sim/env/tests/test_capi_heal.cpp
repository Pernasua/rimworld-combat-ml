// The C ABI with the opt-in schemas v4 and v4_ce: an env whose config names
// observation_schema gives that schema through rwsim_env_schema_json and its
// sizes through rwsim_env_sizes while rwsim_schema_json stays v2, a fight
// through the C functions gives the C++ Env's buffers and results byte for
// byte, and each healing usable goes through rwsim_env_step: a policy pawn
// tends its own cut with carried medicine and without, tends a downed ally,
// stabilizes one under Combat Extended, coagulates an ally, beats the fire on
// a downed ally and carries a downed ally to a cell, where it drops it. The
// fights set their cases up with the scenario's starting conditions
// (injuries, a fire) and a stranger in black, a pawn that joins the player
// with five industrial medicine and Caring (PawnKindDef StrangerInBlack's
// inventoryOptions and requiredWorkTags); a C++ twin taking the same actions
// shows the world the C env holds.

#include <cstring>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "ce_env_fixture.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/health/hemogen.hpp"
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

// A drill: the colonists listed under the policy on the west of an open 40 x
// 40 arena, a mercenary the hold bot keeps idle on the east.
std::string drill(std::string_view colonists, bool ce) {
  return std::string(R"({
    "format": "rwsim-scenario-1",
    "name": "heal_drill",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [)") + std::string(colonists) + R"(], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}
    ])" + (ce ? R"(, "ruleset": "combat_extended", "mod_packs": ["mods/combat_extended.json"])" : "") + "}";
}

constexpr std::string_view kCut = R"("injuries": [{"def": "Cut", "part": "Torso", "severity": 8}])";
constexpr std::string_view kDowned = R"("injuries": [{"def": "Cut", "part": "Torso", "severity": 30},
    {"def": "Cut", "part": "left leg", "severity": 20}, {"def": "Cut", "part": "right leg", "severity": 20}])";
std::string pawn_of_kind(std::string_view kind, std::initializer_list<std::string_view> members) {
  std::string out = R"({"kind": ")" + std::string(kind) + R"(", "weapon": "Gun_Revolver")";
  for (const std::string_view member : members) out += ", " + std::string(member);
  return out + "}";
}
std::string colonist(std::initializer_list<std::string_view> members) { return pawn_of_kind("Colonist", members); }
// The stranger in black carries five industrial medicine.
std::string stranger(std::initializer_list<std::string_view> members) { return pawn_of_kind("StrangerInBlack", members); }

Json config(const std::string& scenario, bool ce, std::string_view schema) {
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

rwsim_env* make(const Json& config, bool ce) {
  rwsim_env* env = nullptr;
  char error[1024];
  const rwsim_status status = rwsim_env_create(c_pack(ce), config.dump().c_str(), &env, error, sizeof error);
  REQUIRE(status == RWSIM_OK);
  CHECK_EQ(std::string(error), "");
  return env;
}

Env cpp_env(const Json& config, bool ce) {
  const std::shared_ptr<const DataPack> pack = ce ? ce_pack() : world_test::vanilla_pack();
  EnvConfig c = EnvConfig::from_json(config, *pack);
  c.data_dir = data_dir();
  return Env(pack, c);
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

// A C env and its C++ twin on one config, stepped together one tick at a
// time; every step's buffers and state hash must agree.
struct Twins {
  bool ce;
  rwsim_env* c;
  Env twin;
  rwsim_sizes sizes{};
  std::optional<CBuffers> c_buffers;
  SlotBuffers buffers;
  rwsim_step_result c_result{};
  const StepResult* result = nullptr;

  Twins(const Json& config, bool ce, std::uint64_t seed) : ce(ce), c(make(config, ce)), twin(cpp_env(config, ce)), buffers(twin) {
    REQUIRE(rwsim_env_sizes(c, &sizes) == RWSIM_OK);
    c_buffers.emplace(sizes);
    rwsim_buffers view = c_buffers->view();
    REQUIRE(rwsim_env_reset(c, 1, seed, &view, &c_result) == RWSIM_OK);
    result = &twin.reset(seed, buffers.view());
    check();
  }
  ~Twins() { rwsim_env_destroy(c); }

  void check() {
    CHECK(c_buffers->features == buffers.features);
    CHECK(c_buffers->token_mask == buffers.token_mask);
    CHECK(c_buffers->action_mask == buffers.action_mask);
    REQUIRE(c_result.decision_count == static_cast<int32_t>(result->decisions.size()));
    uint64_t hash = 0;
    REQUIRE(rwsim_env_state_hash(c, &hash) == RWSIM_OK);
    CHECK_EQ(hash, twin.simulation().state_hash());
  }

  void step(const std::vector<Action>& actions) {
    std::vector<rwsim_action> c_actions;
    for (const Action& a : actions) c_actions.push_back(c_action(a));
    rwsim_buffers view = c_buffers->view();
    REQUIRE(rwsim_env_step(c, c_actions.data(), static_cast<int32_t>(c_actions.size()), 1, &view, &c_result) ==
            RWSIM_OK);
    result = &twin.step(actions, buffers.view(), 1);
    check();
  }

  float feature(int slot, std::string_view family, int row, std::string_view field, int column = 0) const {
    return slot_feature(twin, buffers, slot, family, row, field, column);
  }
  std::uint8_t mask(int slot, int offset) const { return buffers.mask(twin, slot)[static_cast<std::size_t>(offset)]; }
};

// The first legal Use ability of a row showing the v4 effect family: the
// row, its first legal first target and, for a dual-target row, its first
// legal destination; nullopt for none.
std::optional<Action> use_of(const Twins& t, int slot, EffectFamily family) {
  const ObservationSchema& s = t.twin.schema();
  const TokenFamily& ability = s.family("ability");
  for (int row = 0; row < kMaxAbilities; ++row) {
    if (t.buffers.token_mask[static_cast<std::size_t>(slot * s.token_mask_size + ability.mask_offset + row)] == 0) {
      continue;
    }
    if (t.feature(slot, "ability", row, "effects_v4", static_cast<int>(family) - kV2EffectFamilies) == 0.0f) continue;
    if (t.mask(slot, s.ability_mask_offset + row) == 0) continue;
    int target = -1;
    for (int k = 0; k < kAbilityTargets && target < 0; ++k) {
      if (t.mask(slot, s.ability_target1_mask_offset + row * kAbilityTargets + k) != 0) target = k;
    }
    int destination = -1;
    for (int k = 0; k < kMaxAbilityCells && destination < 0; ++k) {
      if (t.mask(slot, s.ability_target2_mask_offset + row * kMaxAbilityCells + k) != 0) destination = k;
    }
    return Action{ActionKind::UseAbility, row, target, destination};
  }
  return std::nullopt;
}

// Plays the drill: the first colonist's first decision that offers a use of
// the family takes it (Continue otherwise), then the fight runs until the
// condition holds on the twin. Returns the use taken.
std::optional<Action> play(Twins& t, EffectFamily family, int ticks, const std::function<bool(Env&)>& done) {
  std::optional<Action> taken;
  const ThingId first = team_pawns(t.twin, 0).front();
  for (int step = 0; step < ticks && t.result->outcome.state == EpisodeState::Running; ++step) {
    std::vector<Action> actions;
    for (const DecisionRequest& d : t.result->decisions) {
      std::optional<Action> use;
      if (!taken && d.pawn == first) use = use_of(t, d.slot, family);
      if (use) taken = use;
      actions.push_back(use.value_or(Action{}));
    }
    t.step(actions);
    if (taken && done(t.twin)) break;
  }
  return taken;
}

Pawn& colonist_of(Env& env, std::size_t index) { return pawn_of(env, team_pawns(env, 0)[index]); }

bool tended(const Pawn& pawn) { return !health::has_hediffs_needing_tend(pawn); }

int medicine_of(const Pawn& pawn) {
  int count = 0;
  for (const Thing* item : pawn.inventory) count += item->def->is_medicine() ? item->stack_count : 0;
  return count;
}

}  // namespace

TEST_CASE("c api heal: an env naming v4 or v4_ce gives that schema and its sizes, rwsim_schema_json v2") {
  for (const bool ce : {false, true}) {
    const std::string scenario = drill(colonist({kCut}), ce);
    rwsim_env* env = make(config(scenario, ce, ce ? "v4_ce" : "v4"), ce);
    const ObservationSchema& schema = ce ? ObservationSchema::v4_ce() : ObservationSchema::v4();
    const char* text = nullptr;
    size_t length = 0;
    REQUIRE(rwsim_env_schema_json(env, &text, &length) == RWSIM_OK);
    CHECK(std::string(text, length) == schema_json(schema).dump());
    rwsim_sizes sizes{};
    REQUIRE(rwsim_env_sizes(env, &sizes) == RWSIM_OK);
    CHECK_EQ(sizes.feature_size, ce ? 7158 : 6556);
    CHECK_EQ(sizes.token_mask_size, ce ? 141 : 139);
    CHECK_EQ(sizes.action_mask_size, ce ? 973 : 893);
    // The base schema's buffers are too small for it.
    const ObservationSchema& base = *schema.base;
    std::vector<float> features(static_cast<std::size_t>(base.feature_size));
    std::vector<std::uint8_t> token_mask(static_cast<std::size_t>(base.token_mask_size));
    std::vector<std::uint8_t> action_mask(static_cast<std::size_t>(base.action_mask_size));
    rwsim_buffers small{features.data(), features.size(), token_mask.data(), token_mask.size(), action_mask.data(),
                        action_mask.size()};
    rwsim_step_result result{};
    CHECK(rwsim_env_reset(env, 1, 3, &small, &result) == RWSIM_ERROR_BUFFER);
    rwsim_env_destroy(env);
    // Without the member the env observes the ruleset's own schema.
    rwsim_env* plain = make(config(scenario, ce, ""), ce);
    REQUIRE(rwsim_env_schema_json(plain, &text, &length) == RWSIM_OK);
    CHECK(std::string(text, length) == schema_json(*schema.base).dump());
    rwsim_env_destroy(plain);
  }
  const char* v2 = nullptr;
  size_t v2_length = 0;
  REQUIRE(rwsim_schema_json(&v2, &v2_length) == RWSIM_OK);
  CHECK(std::string(v2, v2_length) == schema_json(ObservationSchema::v2()).dump());
  // A schema of the other ruleset is refused as the caller's error.
  rwsim_env* env = nullptr;
  char error[1024];
  CHECK(rwsim_env_create(c_pack(false), config(drill(colonist({kCut}), false), false, "v4_ce").dump().c_str(), &env,
                         error, sizeof error) == RWSIM_ERROR_ARGUMENT);
  CHECK(std::string(error).find("observation_schema") != std::string::npos);
  CHECK(env == nullptr);
}

TEST_CASE("c api heal: a v4 and a v4_ce fight through the C ABI equal the C++ Env byte for byte") {
  for (const bool ce : {false, true}) {
    const std::string scenario = drill(stranger({}) + "," + colonist({R"("genes": ["Hemogenic", "Coagulate"])"}) +
                                           "," + colonist({kDowned}) + "," + colonist({kCut, R"("fire_size": 0.4)"}),
                                       ce);
    Twins t(config(scenario, ce, ce ? "v4_ce" : "v4"), ce, 4);
    SeededRand rand(4);
    int steps = 0;
    for (; steps < 300 && t.result->outcome.state == EpisodeState::Running; ++steps) {
      std::vector<Action> actions;
      for (const DecisionRequest& d : t.result->decisions) {
        actions.push_back(sample_legal_action(rand, t.buffers.mask(t.twin, d.slot), t.twin.schema()));
      }
      t.step(actions);
    }
    CHECK(steps > 100);
  }
}

TEST_CASE("c api heal: a policy pawn tends its own cut with carried medicine and without") {
  {
    Twins t(config(drill(stranger({kCut}), false), false, "v4"), false, 3);
    REQUIRE(medicine_of(colonist_of(t.twin, 0)) == 5);
    const std::optional<Action> use =
        play(t, EffectFamily::HealOrTend, 2500, [](Env& env) { return tended(colonist_of(env, 0)); });
    REQUIRE(use.has_value());
    CHECK_EQ(use->target, kAbilityTargetSelf);
    CHECK(tended(colonist_of(t.twin, 0)));
    CHECK_EQ(medicine_of(colonist_of(t.twin, 0)), 4);
  }
  {
    Twins t(config(drill(colonist({kCut}), false), false, "v4"), false, 3);
    const std::optional<Action> use =
        play(t, EffectFamily::HealOrTend, 2500, [](Env& env) { return tended(colonist_of(env, 0)); });
    REQUIRE(use.has_value());
    CHECK(tended(colonist_of(t.twin, 0)));
    CHECK_EQ(medicine_of(colonist_of(t.twin, 0)), 0);
  }
}

TEST_CASE("c api heal: a policy pawn tends a downed ally, and under Combat Extended stabilizes it") {
  {
    Twins t(config(drill(stranger({}) + "," + colonist({kDowned}), false), false, "v4"), false, 3);
    REQUIRE(colonist_of(t.twin, 1).downed());
    const std::optional<Action> use =
        play(t, EffectFamily::HealOrTend, 6000, [](Env& env) { return tended(colonist_of(env, 1)); });
    REQUIRE(use.has_value());
    CHECK_EQ(use->target, kAbilityTargetTeammateBase);
    CHECK(tended(colonist_of(t.twin, 1)));
  }
  {
    Twins t(config(drill(stranger({}) + "," + colonist({kDowned}), true), true, "v4_ce"), true, 3);
    bool stabilizing = false;
    const std::optional<Action> use = play(t, EffectFamily::HealOrTend, 1500, [&](Env& env) {
      const Pawn& medic = colonist_of(env, 0);
      stabilizing = stabilizing || (medic.ai.cur_job.has_value() && medic.ai.cur_job->def->def_name == "Stabilize");
      const Pawn& ally = colonist_of(env, 1);
      return std::ranges::none_of(ally.health.hediffs,
                                  [&](const HediffRecord& h) { return health::can_be_stabilized(ally, h); });
    });
    REQUIRE(use.has_value());
    CHECK(stabilizing);
  }
}

TEST_CASE("c api heal: a sanguophage coagulates an ally's cut") {
  Twins t(config(drill(colonist({R"("genes": ["Hemogenic", "Coagulate"])"}) + "," + colonist({kCut}), false), false,
                 "v4"),
          false, 3);
  const float hemogen = health::hemogen_value(colonist_of(t.twin, 0));
  const std::optional<Action> use =
      play(t, EffectFamily::HealOrTend, 900, [](Env& env) { return tended(colonist_of(env, 1)); });
  REQUIRE(use.has_value());
  CHECK(tended(colonist_of(t.twin, 1)));
  // The cast's 0.2, and Gene_Hemogen's drain of 0.02 a day since the start,
  // which the gene tracker's interval ticks apply up to 250 ticks ahead.
  const float left = health::hemogen_value(colonist_of(t.twin, 0));
  CHECK(left <= hemogen - 0.2f);
  CHECK(left >= hemogen - 0.2f - 0.02f * static_cast<float>(t.twin.simulation().world().tick() + 250) / 60000.0f);
}

TEST_CASE("c api heal: a policy pawn beats out the fire on a downed ally") {
  Twins t(config(drill(colonist({}) + "," + colonist({kDowned, R"("fire_size": 0.4)"}), false), false, "v4"), false, 3);
  REQUIRE(combat::attached_fire(colonist_of(t.twin, 1)) != nullptr);
  const std::optional<Action> use = play(t, EffectFamily::ExtinguishFire, 900,
                                         [](Env& env) { return combat::attached_fire(colonist_of(env, 1)) == nullptr; });
  REQUIRE(use.has_value());
  CHECK(combat::attached_fire(colonist_of(t.twin, 1)) == nullptr);
}

TEST_CASE("c api heal: a policy pawn carries a downed ally to a cell and drops it there") {
  Twins t(config(drill(colonist({}) + "," + colonist({kDowned}), false), false, "v4"), false, 3);
  const std::optional<Action> use = play(t, EffectFamily::CarryDowned, 1500, [](Env& env) {
    const Pawn& carrier = colonist_of(env, 0);
    return colonist_of(env, 1).spawned && !carrier.ai.carry_order.has_value() && carrier.carried == nullptr;
  });
  REQUIRE(use.has_value());
  REQUIRE(use->destination >= 0);
  const Pawn& carrier = colonist_of(t.twin, 0);
  const Pawn& ally = colonist_of(t.twin, 1);
  CHECK(ally.spawned);
  CHECK(ally.downed());
  CHECK(ally.position.adjacent_to_8way_or_inside(carrier.position));
  CHECK(!carrier.ai.carry_order.has_value());
}

namespace {

// The first ability row of the decision in the slot whose flag field is set,
// -1 for none.
int flagged_row(const Twins& t, int slot, std::string_view flag) {
  const ObservationSchema& s = t.twin.schema();
  const TokenFamily& ability = s.family("ability");
  for (int row = 0; row < kMaxAbilities; ++row) {
    if (t.buffers.token_mask[static_cast<std::size_t>(slot * s.token_mask_size + ability.mask_offset + row)] == 0) {
      continue;
    }
    if (t.feature(slot, "ability", row, flag) != 0.0f) return row;
  }
  return -1;
}

}  // namespace

TEST_CASE("c api heal: a policy pawn switches to its sidearm and equips a dropped gun; masked uses are refused") {
  for (const bool ce : {false, true}) {
    const std::string armed = R"({"kind": "Colonist", "weapon": "Gun_Revolver", "sidearms": ["Gun_Autopistol"]})";
    Twins t(config(drill(armed + "," + colonist({kDowned}), ce), ce, ce ? "v4_ce" : "v4"), ce, 3);
    const ThingId first = team_pawns(t.twin, 0).front();
    REQUIRE(t.result->decisions.front().pawn == first);
    const int slot = t.result->decisions.front().slot;
    const int row = flagged_row(t, slot, "is_weapon_switch");
    REQUIRE(row >= 0);
    REQUIRE(t.mask(slot, t.twin.schema().ability_target1_mask_offset + row * kAbilityTargets + kAbilityTargetSelf) !=
            0);
    // The switch aimed at a teammate is masked: rwsim_env_step refuses it and
    // the decision stays pending, the twins still alike.
    std::vector<rwsim_action> wrong(t.result->decisions.size(), rwsim_action{RWSIM_CONTINUE, -1, -1, -1});
    wrong.front() = rwsim_action{RWSIM_USE_ABILITY, row, kAbilityTargetTeammateBase, -1};
    rwsim_buffers view = t.c_buffers->view();
    CHECK(rwsim_env_step(t.c, wrong.data(), static_cast<int32_t>(wrong.size()), 1, &view, &t.c_result) ==
          RWSIM_ERROR_ARGUMENT);
    CHECK_EQ(t.c_result.decision_count, static_cast<int32_t>(t.result->decisions.size()));

    std::vector<Action> actions(t.result->decisions.size(), Action{});
    actions.front() = Action{ActionKind::UseAbility, row, kAbilityTargetSelf, -1};
    t.step(actions);
    Pawn& me = colonist_of(t.twin, 0);
    REQUIRE(primary(me) != nullptr);
    CHECK_EQ(primary(me)->def->def_name, "Gun_Autopistol");

    // The downed ally's revolver lies on the map: the Equip order takes it
    // (or the colonist's own revolver, also on the ground under the vanilla
    // ruleset), the first legal pick-up on an ability cell.
    std::optional<Action> pick;
    for (int step = 0; step < 400 && !pick && t.result->outcome.state == EpisodeState::Running; ++step) {
      std::vector<Action> next(t.result->decisions.size(), Action{});
      for (std::size_t i = 0; i < t.result->decisions.size(); ++i) {
        const DecisionRequest& d = t.result->decisions[i];
        if (d.pawn != first) continue;
        const int pickup = flagged_row(t, d.slot, "is_weapon_pickup");
        if (pickup < 0 || t.mask(d.slot, t.twin.schema().ability_mask_offset + pickup) == 0) continue;
        for (int k = kAbilityTargetCellBase; k < kAbilityTargets && !pick; ++k) {
          if (t.mask(d.slot, t.twin.schema().ability_target1_mask_offset + pickup * kAbilityTargets + k) != 0) {
            pick = Action{ActionKind::UseAbility, pickup, k, -1};
          }
        }
        if (pick) next[i] = *pick;
      }
      t.step(next);
    }
    REQUIRE(pick.has_value());
    for (int step = 0; step < 600 && primary(me)->def->def_name == "Gun_Autopistol"; ++step) {
      t.step(std::vector<Action>(t.result->decisions.size(), Action{}));
    }
    CHECK_EQ(primary(me)->def->def_name, "Gun_Revolver");
  }
}
