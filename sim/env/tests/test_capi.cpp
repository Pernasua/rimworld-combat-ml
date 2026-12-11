// The C ABI (sim/env/capi/rwsim_c.h), compiled into this program beside the
// C++ Env: a fight through the C functions gives the C++ Env's buffers,
// results and state hashes byte for byte; batched stepping equals stepping
// each env alone; every error path returns its status with a message and no
// exception escapes; recording, the JSON views and the observe call work
// through the boundary.

#include <cstring>
#include <string>

#include "env_run_fixture.hpp"
#include "rwsim/env/observation_log.hpp"
#include "rwsim/env/replay.hpp"
#include "rwsim_c.h"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

constexpr std::string_view kDuel = R"({
  "format": "rwsim-env-config-1",
  "scenario_file": "scenarios/duel_pistols.json",
  "teams": [{"tier": "unshackled", "control": "policy"}, {"tier": "unshackled", "control": "bot:rush"}]
})";

constexpr std::string_view kBothPolicy = R"({
  "format": "rwsim-env-config-1",
  "scenario_file": "scenarios/squad_2v2_walls.json",
  "teams": [{"tier": "high", "control": "policy"}, {"tier": "high", "control": "policy"}]
})";

const rwsim_pack* pack() {
  static rwsim_pack* const loaded = [] {
    rwsim_pack* p = nullptr;
    char error[256];
    REQUIRE(rwsim_pack_load(test::source_path("data").c_str(), &p, error, sizeof error) == RWSIM_OK);
    return p;
  }();
  return loaded;
}

rwsim_env* make(std::string_view config) {
  rwsim_env* env = nullptr;
  char error[512];
  const rwsim_status status = rwsim_env_create(pack(), std::string(config).c_str(), &env, error, sizeof error);
  REQUIRE(status == RWSIM_OK);
  CHECK_EQ(std::string(error), "");
  return env;
}

Env cpp_env(std::string_view config) {
  EnvConfig c = EnvConfig::from_json(Json::parse(config), *world_test::vanilla_pack());
  c.data_dir = data_dir();
  return Env(world_test::vanilla_pack(), c);
}

struct CBuffers {
  std::vector<float> features;
  std::vector<std::uint8_t> token_mask;
  std::vector<std::uint8_t> action_mask;

  explicit CBuffers(int slots)
      : features(static_cast<std::size_t>(ObservationSchema::v2().feature_size * slots)),
        token_mask(static_cast<std::size_t>(ObservationSchema::v2().token_mask_size * slots)),
        action_mask(static_cast<std::size_t>(ObservationSchema::v2().action_mask_size * slots)) {}
  rwsim_buffers view() {
    return {features.data(), features.size(), token_mask.data(), token_mask.size(), action_mask.data(),
            action_mask.size()};
  }
};

// The C result is the C++ one, field for field.
void check_same(const rwsim_step_result& c, const StepResult& r) {
  CHECK_EQ(c.tick, r.tick);
  CHECK_EQ(c.ticks_run, r.ticks_run);
  CHECK_EQ(c.state, static_cast<int32_t>(r.outcome.state));
  CHECK_EQ(c.end_reason, static_cast<int32_t>(r.outcome.reason));
  CHECK_EQ(c.end_tick, r.outcome.end_tick);
  REQUIRE(c.team_count == static_cast<int32_t>(r.outcome.teams.size()));
  for (int32_t t = 0; t < c.team_count; ++t) CHECK_EQ(c.team_results[t], static_cast<int32_t>(r.outcome.teams[t]));
  REQUIRE(c.decision_count == static_cast<int32_t>(r.decisions.size()));
  for (int32_t i = 0; i < c.decision_count; ++i) {
    CHECK_EQ(c.decisions[i].pawn, r.decisions[i].pawn);
    CHECK_EQ(c.decisions[i].team, r.decisions[i].team);
    CHECK_EQ(c.decisions[i].slot, r.decisions[i].slot);
  }
  REQUIRE(c.reward_count == static_cast<int32_t>(r.rewards.size()));
  for (int32_t i = 0; i < c.reward_count; ++i) {
    const rwsim_reward_event& a = c.rewards[i];
    const RewardEvent& b = r.rewards[static_cast<std::size_t>(i)];
    CHECK(a.tick == b.tick && a.pawn == b.pawn && a.component == static_cast<int32_t>(b.component) &&
          a.value == b.value && a.subject == b.subject && a.tags == b.tags && a.subject_value == b.subject_value &&
          a.permanent_harm == b.permanent_harm && a.bleed_rate == b.bleed_rate);
  }
  CHECK(std::vector<int32_t>(c.became_inactive, c.became_inactive + c.inactive_count) == r.became_inactive);
  CHECK(std::vector<int32_t>(c.became_active, c.became_active + c.active_count) == r.became_active);
  REQUIRE(c.decision_event_count == static_cast<int32_t>(r.decision_events.size()));
  for (int32_t i = 0; i < c.decision_event_count; ++i) {
    CHECK_EQ(c.decision_events[i].tick, r.decision_events[static_cast<std::size_t>(i)].tick);
    CHECK_EQ(c.decision_events[i].pawn, r.decision_events[static_cast<std::size_t>(i)].pawn);
    CHECK_EQ(c.decision_events[i].event, static_cast<int32_t>(r.decision_events[static_cast<std::size_t>(i)].event));
  }
}

std::vector<rwsim_action> c_actions(const std::vector<Action>& actions) {
  std::vector<rwsim_action> out;
  for (const Action& a : actions) out.push_back({static_cast<int32_t>(a.kind), a.argument, a.target, a.destination});
  return out;
}

std::string json_of(rwsim_status (*get)(rwsim_env*, const char**, size_t*), rwsim_env* env) {
  const char* text = nullptr;
  size_t length = 0;
  REQUIRE(get(env, &text, &length) == RWSIM_OK);
  REQUIRE(std::strlen(text) == length);
  return std::string(text, length);
}

uint64_t hash_of(rwsim_env* env) {
  uint64_t hash = 0;
  REQUIRE(rwsim_env_state_hash(env, &hash) == RWSIM_OK);
  return hash;
}

}  // namespace

TEST_CASE("c api: the version, the schema and a fight through the C ABI equal the C++ Env byte for byte") {
  CHECK_EQ(rwsim_abi_version(), static_cast<uint32_t>(RWSIM_ABI_VERSION));
  const char* schema = nullptr;
  size_t length = 0;
  REQUIRE(rwsim_schema_json(&schema, &length) == RWSIM_OK);
  CHECK(std::string(schema, length) == schema_json(ObservationSchema::v2()).dump());

  for (const std::string_view config : {kDuel, kBothPolicy}) {
    rwsim_env* c = make(config);
    Env cpp = cpp_env(config);
    rwsim_sizes sizes{};
    REQUIRE(rwsim_env_sizes(c, &sizes) == RWSIM_OK);
    CHECK_EQ(sizes.feature_size, 6256);
    CHECK_EQ(sizes.token_mask_size, 139);
    CHECK_EQ(sizes.action_mask_size, 893);
    CHECK_EQ(sizes.max_decisions, cpp.max_decisions());
    CHECK_EQ(sizes.participant_count, 0);
    CBuffers cb(sizes.max_decisions);
    SlotBuffers sb(cpp);
    rwsim_buffers view = cb.view();
    rwsim_step_result result{};
    REQUIRE(rwsim_env_reset(c, 1, 5, &view, &result) == RWSIM_OK);
    const StepResult* r = &cpp.reset(5, sb.view());
    REQUIRE(rwsim_env_sizes(c, &sizes) == RWSIM_OK);
    CHECK(sizes.participant_count > 1);
    int steps = 0;
    while (true) {
      check_same(result, *r);
      CHECK(cb.features == sb.features);
      CHECK(cb.token_mask == sb.token_mask);
      CHECK(cb.action_mask == sb.action_mask);
      CHECK_EQ(hash_of(c), cpp.simulation().state_hash());
      if (r->outcome.state != EpisodeState::Running || r->tick > 2500) break;
      std::vector<Action> actions;
      for (const DecisionRequest& d : r->decisions) actions.push_back(scripted_policy(cpp, d, sb));
      const std::vector<rwsim_action> ca = c_actions(actions);
      REQUIRE(rwsim_env_step(c, ca.data(), static_cast<int32_t>(ca.size()), RWSIM_UNTIL_DECISION, &view, &result) ==
              RWSIM_OK);
      r = &cpp.step(actions, sb.view());
      ++steps;
    }
    CHECK(steps > 10);
    // A participant observed on demand is the same in both.
    const ThingId pawn = team_pawns(cpp, 0)[0];
    CBuffers one(1);
    rwsim_buffers one_view = one.view();
    SlotBuffers mine(cpp);
    if (pawn_of(cpp, pawn).spawned) {
      REQUIRE(rwsim_env_observe(c, pawn, &one_view) == RWSIM_OK);
      cpp.observe(pawn, ObservationBuffers{mine.features, mine.token_mask, mine.action_mask});
      CHECK(std::equal(one.features.begin(), one.features.end(), mine.features.begin()));
    }
    rwsim_env_destroy(c);
  }
}

TEST_CASE("c api: batched stepping equals stepping each env alone, and max_ticks 1 runs one tick") {
  rwsim_env* batch[2] = {make(kBothPolicy), make(kBothPolicy)};
  rwsim_env* alone[2] = {make(kBothPolicy), make(kBothPolicy)};
  std::vector<CBuffers> bb(2, CBuffers(2));
  std::vector<CBuffers> ab(2, CBuffers(2));
  rwsim_buffers bviews[2] = {bb[0].view(), bb[1].view()};
  rwsim_step_result bresults[2]{};
  rwsim_step_result aresults[2]{};
  for (int i = 0; i < 2; ++i) {
    rwsim_buffers view = ab[static_cast<std::size_t>(i)].view();
    REQUIRE(rwsim_env_reset(batch[i], 1, static_cast<uint64_t>(10 + i), &bviews[i], &bresults[i]) == RWSIM_OK);
    REQUIRE(rwsim_env_reset(alone[i], 1, static_cast<uint64_t>(10 + i), &view, &aresults[i]) == RWSIM_OK);
  }
  // Every decision answered Continue, one tick at a time for the first 40
  // calls, then to the next decision.
  for (int call = 0; call < 120; ++call) {
    const int32_t max_ticks = call < 40 ? 1 : RWSIM_UNTIL_DECISION;
    std::vector<rwsim_action> actions;
    int32_t counts[2];
    for (int i = 0; i < 2; ++i) {
      counts[i] = bresults[i].decision_count;
      for (int32_t d = 0; d < counts[i]; ++d) actions.push_back({RWSIM_CONTINUE, -1, -1, -1});
    }
    int32_t statuses[2] = {-1, -1};
    const int32_t before[2] = {bresults[0].tick, bresults[1].tick};
    const bool running = bresults[0].state == RWSIM_RUNNING && bresults[1].state == RWSIM_RUNNING;
    if (!running) break;
    REQUIRE(rwsim_step_batch(batch, 2, actions.data(), counts, max_ticks, bviews, bresults, statuses) == RWSIM_OK);
    for (int i = 0; i < 2; ++i) {
      CHECK_EQ(statuses[i], static_cast<int32_t>(RWSIM_OK));
      std::vector<rwsim_action> own(static_cast<std::size_t>(counts[i]), rwsim_action{RWSIM_CONTINUE, -1, -1, -1});
      rwsim_buffers view = ab[static_cast<std::size_t>(i)].view();
      REQUIRE(rwsim_env_step(alone[i], own.data(), counts[i], max_ticks, &view, &aresults[i]) == RWSIM_OK);
      CHECK_EQ(bresults[i].tick, aresults[i].tick);
      CHECK_EQ(bresults[i].decision_count, aresults[i].decision_count);
      CHECK_EQ(hash_of(batch[i]), hash_of(alone[i]));
      CHECK(bb[static_cast<std::size_t>(i)].features == ab[static_cast<std::size_t>(i)].features);
      if (max_ticks == 1) CHECK(bresults[i].ticks_run <= 1 && bresults[i].tick - before[i] == bresults[i].ticks_run);
    }
  }
  CHECK(hash_of(batch[0]) != hash_of(batch[1]));
  for (rwsim_env* env : batch) rwsim_env_destroy(env);
  for (rwsim_env* env : alone) rwsim_env_destroy(env);
}

TEST_CASE("c api: every error path returns its status with a message, and the env stays usable") {
  char error[512] = "unchanged";
  rwsim_pack* missing = nullptr;
  CHECK(rwsim_pack_load("/nonexistent/rwsim-data", &missing, error, sizeof error) == RWSIM_ERROR_IO);
  CHECK(missing == nullptr);
  CHECK(std::string(error).find("no pack at") == 0);
  CHECK(rwsim_pack_load(nullptr, &missing, error, sizeof error) == RWSIM_ERROR_ARGUMENT);

  rwsim_env* env = nullptr;
  CHECK(rwsim_env_create(pack(), "{not json", &env, error, sizeof error) == RWSIM_ERROR_ARGUMENT);
  CHECK(env == nullptr);
  CHECK(!std::string(error).empty());
  CHECK(rwsim_env_create(pack(), R"({"format": "rwsim-env-config-1", "scenario_file": "scenarios/nope.json"})", &env,
                         error, sizeof error) == RWSIM_ERROR_IO);
  CHECK(rwsim_env_create(pack(),
                         R"({"format": "rwsim-env-config-1", "scenario_file": "scenarios/duel_pistols.json",
                             "teams": [{"control": "bot:nobody"}]})",
                         &env, error, sizeof error) == RWSIM_ERROR_ARGUMENT);
  CHECK(std::string(error).find("bot:nobody") != std::string::npos || std::string(error).find("nobody") != std::string::npos);
  CHECK(rwsim_env_create(nullptr, std::string(kDuel).c_str(), &env, error, sizeof error) == RWSIM_ERROR_ARGUMENT);
  // A tiny error buffer still gets a terminated message.
  char tiny[4] = "xyz";
  CHECK(rwsim_env_create(pack(), "[]", &env, tiny, sizeof tiny) == RWSIM_ERROR_ARGUMENT);
  CHECK_EQ(std::strlen(tiny), 3u);

  env = make(kDuel);
  CBuffers buffers(1);
  rwsim_buffers view = buffers.view();
  rwsim_step_result result{};
  rwsim_action attack{RWSIM_ATTACK, 0, -1, -1};
  CHECK(rwsim_env_step(env, nullptr, 0, 0, &view, &result) == RWSIM_ERROR_STATE);
  CHECK(std::string(rwsim_env_last_error(env)).find("reset") != std::string::npos);
  CHECK(rwsim_env_observe(env, 0, &view) == RWSIM_ERROR_STATE);
  uint64_t hash = 0;
  CHECK(rwsim_env_state_hash(env, &hash) == RWSIM_ERROR_STATE);
  const char* text = nullptr;
  CHECK(rwsim_env_episode_json(env, &text, nullptr) == RWSIM_ERROR_STATE);
  CHECK(rwsim_env_replay_json(env, &text, nullptr) == RWSIM_ERROR_STATE);

  CBuffers small(0);
  rwsim_buffers small_view = small.view();
  CHECK(rwsim_env_reset(env, 1, 3, &small_view, &result) == RWSIM_ERROR_BUFFER);
  CHECK(rwsim_env_reset(env, 1, 3, nullptr, &result) == RWSIM_ERROR_ARGUMENT);
  CHECK(rwsim_env_reset(env, 1, ~uint64_t{0}, &view, &result) == RWSIM_ERROR_ARGUMENT);
  REQUIRE(rwsim_env_reset(env, 1, 3, &view, &result) == RWSIM_OK);
  CHECK_EQ(std::string(rwsim_env_last_error(env)), "");
  REQUIRE(result.decision_count == 1);

  // Wrong count, unknown kind, a forbidden action, negative max_ticks: each
  // refused, and the pending decision is still there.
  CHECK(rwsim_env_step(env, nullptr, 0, 0, &view, &result) == RWSIM_ERROR_ARGUMENT);
  CHECK(std::string(rwsim_env_last_error(env)).find("actions for 1 decisions") != std::string::npos);
  rwsim_action weird{9, 0, -1, -1};
  CHECK(rwsim_env_step(env, &weird, 1, 0, &view, &result) == RWSIM_ERROR_ARGUMENT);
  rwsim_action far_move{RWSIM_MOVE, 40, -1, -1};
  CHECK(rwsim_env_step(env, &far_move, 1, 0, &view, &result) == RWSIM_ERROR_ARGUMENT);
  // arg2 and arg3 belong to Use ability; no usable thing: Use ability masked.
  rwsim_action targeted_idle{RWSIM_IDLE, -1, 0, -1};
  CHECK(rwsim_env_step(env, &targeted_idle, 1, 0, &view, &result) == RWSIM_ERROR_ARGUMENT);
  rwsim_action no_ability{RWSIM_USE_ABILITY, 0, 0, -1};
  CHECK(rwsim_env_step(env, &no_ability, 1, 0, &view, &result) == RWSIM_ERROR_ARGUMENT);
  CHECK_EQ(result.decision_count, 1);
  const bool attack_legal = buffers.action_mask[static_cast<std::size_t>(37)] != 0;
  if (!attack_legal) CHECK(rwsim_env_step(env, &attack, 1, 0, &view, &result) == RWSIM_ERROR_ARGUMENT);
  rwsim_action idle{RWSIM_IDLE, -1, -1, -1};
  CHECK(rwsim_env_step(env, &idle, 1, -1, &view, &result) == RWSIM_ERROR_ARGUMENT);
  CHECK(rwsim_env_step(env, &idle, 1, 0, &small_view, &result) == RWSIM_ERROR_BUFFER);
  CHECK(rwsim_env_observe(env, 99999, &view) == RWSIM_ERROR_ARGUMENT);
  CHECK(rwsim_env_step(env, &idle, 1, 0, &view, nullptr) == RWSIM_ERROR_ARGUMENT);
  REQUIRE(rwsim_env_step(env, &idle, 1, RWSIM_UNTIL_DECISION, &view, &result) == RWSIM_OK);

  // Run to the end; a step after it is refused until the next reset.
  while (result.state == RWSIM_RUNNING) {
    std::vector<rwsim_action> actions(static_cast<std::size_t>(result.decision_count),
                                      rwsim_action{RWSIM_CONTINUE, -1, -1, -1});
    REQUIRE(rwsim_env_step(env, actions.data(), result.decision_count, 0, &view, &result) == RWSIM_OK);
  }
  CHECK(rwsim_env_step(env, nullptr, 0, 0, &view, &result) == RWSIM_ERROR_STATE);
  CHECK(rwsim_env_reset(env, 0, 0, &view, &result) == RWSIM_OK);

  // Null handles and pointers.
  CHECK(rwsim_env_step(nullptr, nullptr, 0, 0, &view, &result) == RWSIM_ERROR_ARGUMENT);
  CHECK(rwsim_env_sizes(env, nullptr) == RWSIM_ERROR_ARGUMENT);
  CHECK(rwsim_schema_json(nullptr, nullptr) == RWSIM_ERROR_ARGUMENT);
  CHECK(rwsim_step_batch(nullptr, 2, nullptr, nullptr, 0, nullptr, nullptr, nullptr) == RWSIM_ERROR_ARGUMENT);
  CHECK_EQ(std::string(rwsim_env_last_error(nullptr)), "");
  rwsim_env_destroy(env);
  rwsim_env_destroy(nullptr);
  rwsim_pack_free(nullptr);
}

TEST_CASE("c api: recording, the config, episode and stats views, and a truncated rollout's bootstrap observation") {
  rwsim_env* env = make(R"({
    "format": "rwsim-env-config-1",
    "scenario_file": "scenarios/duel_cover.json",
    "teams": [{"tier": "unshackled", "control": "policy"}, {"tier": "unshackled", "control": "bot:rush"}],
    "truncate_after_ticks": 120
  })");
  const Json config = Json::parse(json_of(&rwsim_env_config_json, env));
  CHECK_EQ(config.at("truncate_after_ticks").as_int(), 120);
  CHECK(config.at("data_dir").as_string().ends_with("data"));
  REQUIRE(rwsim_env_set_recording(env, 1, 1) == RWSIM_OK);
  CBuffers buffers(1);
  rwsim_buffers view = buffers.view();
  rwsim_step_result result{};
  REQUIRE(rwsim_env_reset(env, 1, 8, &view, &result) == RWSIM_OK);
  const Json episode = Json::parse(json_of(&rwsim_env_episode_json, env));
  REQUIRE(episode.at("teams").size() == 2u);
  CHECK_EQ(episode.at("teams").at(0).at("participants").at(0).at("controller").as_string(), "policy");
  CHECK_EQ(episode.at("seed").as_int(), 8);
  int decisions = 0;
  while (result.state == RWSIM_RUNNING) {
    decisions += result.decision_count;
    std::vector<rwsim_action> actions(static_cast<std::size_t>(result.decision_count),
                                      rwsim_action{RWSIM_CONTINUE, -1, -1, -1});
    REQUIRE(rwsim_env_step(env, actions.data(), result.decision_count, 0, &view, &result) == RWSIM_OK);
  }
  CHECK_EQ(result.state, static_cast<int32_t>(RWSIM_TRUNCATED));
  CHECK_EQ(result.end_reason, static_cast<int32_t>(RWSIM_END_TRUNCATED));
  CHECK_EQ(result.end_tick, 120);
  // The bootstrap observation of the truncated rollout.
  const int32_t pawn = static_cast<int32_t>(episode.at("teams").at(0).at("participants").at(0).at("pawn").as_int());
  CHECK(rwsim_env_observe(env, pawn, &view) == RWSIM_OK);
  CHECK(buffers.token_mask[0] == 1);

  const Replay replay = replay_from_json(Json::parse(json_of(&rwsim_env_replay_json, env)));
  CHECK_EQ(replay.outcome.end_tick, 120);
  CHECK_EQ(replay.seed, 8u);
  const ObservationLog log = read_observation_log(json_of(&rwsim_env_observation_log, env), ObservationSchema::v2());
  CHECK_EQ(log.records.size(), static_cast<std::size_t>(decisions));
  const Json stats = Json::parse(json_of(&rwsim_env_stats_json, env));
  REQUIRE(stats.at("teams").size() == 2u);
  CHECK_EQ(stats.at("teams").at(0).at("decisions").as_int(), decisions);
  rwsim_env_destroy(env);
}
