#include "rwsim_c.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/env/env.hpp"
#include "rwsim/env/eval_report.hpp"
#include "rwsim/game/simulation.hpp"

namespace env = rwsim::env;

struct rwsim_pack {
  std::shared_ptr<const rwsim::DataPack> pack;
  std::filesystem::path data_dir;
};

struct rwsim_env {
  std::shared_ptr<const rwsim::DataPack> pack;
  std::unique_ptr<env::Env> env;
  std::string error;
  // An internal error left the episode unusable until the next reset.
  bool failed = false;
  // What the last rwsim_step_result points to.
  std::vector<int32_t> team_results;
  std::vector<rwsim_decision> decisions;
  std::vector<rwsim_reward_event> rewards;
  std::vector<int32_t> became_inactive;
  std::vector<int32_t> became_active;
  std::vector<rwsim_decision_event> decision_events;
  std::vector<env::Action> actions;
  // What the *_json functions last returned.
  std::string config_json;
  std::string episode_json;
  std::string stats_json;
  std::string replay_json;
  std::string observation_log;
};

static_assert(sizeof(rwsim_reward_event) == 36, "rwsim_reward_event is nine 4 byte fields");
static_assert(sizeof(rwsim_action) == 16 && sizeof(rwsim_decision) == 12 && sizeof(rwsim_decision_event) == 12);

namespace {

void copy_message(char* error, size_t error_size, const std::string& message) {
  if (error == nullptr || error_size == 0) return;
  const std::size_t n = std::min(message.size(), error_size - 1);
  std::memcpy(error, message.data(), n);
  error[n] = '\0';
}

rwsim_status fail(rwsim_env* handle, rwsim_status status, const std::string& message) {
  handle->error = message;
  return status;
}

// Runs a call on an env: clears the last error and turns every exception
// into a status. A std::invalid_argument is the caller's (the Env checks
// arguments before it changes anything); anything else leaves the episode
// unusable until a reset.
template <class Body>
rwsim_status guarded(rwsim_env* handle, Body&& body) {
  if (handle == nullptr) return RWSIM_ERROR_ARGUMENT;
  handle->error.clear();
  try {
    return body();
  } catch (const std::invalid_argument& e) {
    return fail(handle, RWSIM_ERROR_ARGUMENT, e.what());
  } catch (const rwsim::JsonParseError& e) {
    return fail(handle, RWSIM_ERROR_ARGUMENT, e.what());
  } catch (const rwsim::JsonTypeError& e) {
    return fail(handle, RWSIM_ERROR_ARGUMENT, e.what());
  } catch (const std::exception& e) {
    handle->failed = true;
    return fail(handle, RWSIM_ERROR_INTERNAL, e.what());
  } catch (...) {
    handle->failed = true;
    return fail(handle, RWSIM_ERROR_INTERNAL, "unknown exception");
  }
}

rwsim_status set_string(const std::string& text, const char** out, size_t* length) {
  *out = text.c_str();
  if (length != nullptr) *length = text.size();
  return RWSIM_OK;
}

// The buffers hold slots of the schema's sizes.
rwsim_status check_buffers(rwsim_env* handle, const rwsim_buffers* out, int slots) {
  if (out == nullptr) return fail(handle, RWSIM_ERROR_ARGUMENT, "no buffers");
  const env::ObservationSchema& schema = handle->env->schema();
  const auto enough = [&](const void* data, size_t count, int per_slot) {
    const size_t need = static_cast<size_t>(per_slot) * static_cast<size_t>(slots);
    return count >= need && (data != nullptr || need == 0);
  };
  if (!enough(out->features, out->features_count, schema.feature_size) ||
      !enough(out->token_mask, out->token_mask_count, schema.token_mask_size) ||
      !enough(out->action_mask, out->action_mask_count, schema.action_mask_size)) {
    return fail(handle, RWSIM_ERROR_BUFFER,
                "buffers hold fewer than " + std::to_string(slots) + " slots of " +
                    std::to_string(schema.feature_size) + " floats, " + std::to_string(schema.token_mask_size) +
                    " and " + std::to_string(schema.action_mask_size) + " bytes");
  }
  return RWSIM_OK;
}

env::DecisionBuffers decision_buffers(const rwsim_buffers& out) {
  return {std::span<float>(out.features, out.features_count),
          std::span<std::uint8_t>(out.token_mask, out.token_mask_count),
          std::span<std::uint8_t>(out.action_mask, out.action_mask_count)};
}

void fill_result(rwsim_env* handle, const env::StepResult& r, rwsim_step_result* out) {
  handle->team_results.clear();
  for (const env::TeamResult result : r.outcome.teams) handle->team_results.push_back(static_cast<int32_t>(result));
  handle->decisions.clear();
  for (const env::DecisionRequest& d : r.decisions) handle->decisions.push_back({d.pawn, d.team, d.slot});
  handle->rewards.clear();
  for (const env::RewardEvent& e : r.rewards) {
    handle->rewards.push_back({e.tick, e.pawn, static_cast<int32_t>(e.component), e.value, e.subject, e.tags,
                               e.subject_value, e.permanent_harm, e.bleed_rate});
  }
  handle->became_inactive.assign(r.became_inactive.begin(), r.became_inactive.end());
  handle->became_active.assign(r.became_active.begin(), r.became_active.end());
  handle->decision_events.clear();
  for (const env::DecisionEventRecord& e : r.decision_events) {
    handle->decision_events.push_back({e.tick, e.pawn, static_cast<int32_t>(e.event)});
  }
  rwsim_step_result result{};
  result.tick = r.tick;
  result.ticks_run = r.ticks_run;
  result.state = static_cast<int32_t>(r.outcome.state);
  result.end_reason = static_cast<int32_t>(r.outcome.reason);
  result.end_tick = r.outcome.end_tick;
  result.team_count = static_cast<int32_t>(handle->team_results.size());
  result.team_results = handle->team_results.data();
  result.decision_count = static_cast<int32_t>(handle->decisions.size());
  result.decisions = handle->decisions.data();
  result.reward_count = static_cast<int32_t>(handle->rewards.size());
  result.rewards = handle->rewards.data();
  result.inactive_count = static_cast<int32_t>(handle->became_inactive.size());
  result.became_inactive = handle->became_inactive.data();
  result.active_count = static_cast<int32_t>(handle->became_active.size());
  result.became_active = handle->became_active.data();
  result.decision_event_count = static_cast<int32_t>(handle->decision_events.size());
  result.decision_events = handle->decision_events.data();
  *out = result;
}

// The episode is live: reset ran and no internal error followed.
rwsim_status check_started(rwsim_env* handle) {
  if (!handle->env->started()) return fail(handle, RWSIM_ERROR_STATE, "the env has not been reset");
  if (handle->failed) return fail(handle, RWSIM_ERROR_STATE, "the env failed; reset it");
  return RWSIM_OK;
}

// The JSON of a schema an env observes, made once, so the string is static:
// schema v2, or v3_ce for an env of the Combat Extended ruleset, or the v4 or
// v4_ce its config asks for.
const std::string& schema_text(const env::ObservationSchema& schema) {
  static const std::string v2 = env::schema_json(env::ObservationSchema::v2()).dump();
  static const std::string v3_ce = env::schema_json(env::ObservationSchema::v3_ce()).dump();
  static const std::string v4 = env::schema_json(env::ObservationSchema::v4()).dump();
  static const std::string v4_ce = env::schema_json(env::ObservationSchema::v4_ce()).dump();
  static const std::string v4_power = env::schema_json(env::ObservationSchema::v4_power()).dump();
  static const std::string v4_ce_power = env::schema_json(env::ObservationSchema::v4_ce_power()).dump();
  if (&schema == &env::ObservationSchema::v2()) return v2;
  if (&schema == &env::ObservationSchema::v3_ce()) return v3_ce;
  if (&schema == &env::ObservationSchema::v4()) return v4;
  if (&schema == &env::ObservationSchema::v4_ce()) return v4_ce;
  if (&schema == &env::ObservationSchema::v4_power()) return v4_power;
  if (&schema == &env::ObservationSchema::v4_ce_power()) return v4_ce_power;
  if (&schema == &env::ObservationSchema::v4_space()) {
    static const std::string text = env::schema_json(env::ObservationSchema::v4_space()).dump();
    return text;
  }
  if (&schema == &env::ObservationSchema::v4_ce_space()) {
    static const std::string text = env::schema_json(env::ObservationSchema::v4_ce_space()).dump();
    return text;
  }
  if (&schema == &env::ObservationSchema::v4_mount()) {
    static const std::string text = env::schema_json(env::ObservationSchema::v4_mount()).dump();
    return text;
  }
  if (&schema == &env::ObservationSchema::v4_ce_mount()) {
    static const std::string text = env::schema_json(env::ObservationSchema::v4_ce_mount()).dump();
    return text;
  }
  if (&schema == &env::ObservationSchema::v4_gear()) {
    static const std::string text = env::schema_json(env::ObservationSchema::v4_gear()).dump();
    return text;
  }
  if (&schema == &env::ObservationSchema::v4_ce_gear()) {
    static const std::string text = env::schema_json(env::ObservationSchema::v4_ce_gear()).dump();
    return text;
  }
  if (&schema == &env::ObservationSchema::v4_dlc()) {
    static const std::string text = env::schema_json(env::ObservationSchema::v4_dlc()).dump();
    return text;
  }
  if (&schema == &env::ObservationSchema::v4_ce_dlc()) {
    static const std::string text = env::schema_json(env::ObservationSchema::v4_ce_dlc()).dump();
    return text;
  }
  throw std::logic_error("no schema text for observation schema " + schema.name);
}

// The pack set of <data_dir>/packs/vanilla.json with the overlay packs named
// relative to <data_dir>/packs.
rwsim_status load_pack_set(const char* data_dir, const std::vector<std::string>& mod_packs, rwsim_pack** pack,
                           char* error, size_t error_size) {
  try {
    const std::filesystem::path packs = std::filesystem::path(data_dir) / "packs";
    const std::filesystem::path file = packs / "vanilla.json";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
      copy_message(error, error_size, "no pack at " + file.string());
      return RWSIM_ERROR_IO;
    }
    for (const std::string& name : mod_packs) {
      if (!std::filesystem::is_regular_file(packs / name, ec)) {
        copy_message(error, error_size, "no mod pack at " + (packs / name).string());
        return RWSIM_ERROR_IO;
      }
    }
    auto loaded = std::make_unique<rwsim_pack>();
    loaded->pack = rwsim::DataPack::load_set(file, mod_packs);
    loaded->data_dir = data_dir;
    *pack = loaded.release();
    copy_message(error, error_size, "");
    return RWSIM_OK;
  } catch (const std::invalid_argument& e) {
    copy_message(error, error_size, e.what());
    return RWSIM_ERROR_ARGUMENT;
  } catch (const std::exception& e) {
    copy_message(error, error_size, e.what());
    return RWSIM_ERROR_INTERNAL;
  } catch (...) {
    copy_message(error, error_size, "unknown exception");
    return RWSIM_ERROR_INTERNAL;
  }
}

}  // namespace

extern "C" {

uint32_t rwsim_abi_version(void) { return RWSIM_ABI_VERSION; }

rwsim_status rwsim_schema_json(const char** json, size_t* length) {
  if (json == nullptr) return RWSIM_ERROR_ARGUMENT;
  try {
    return set_string(schema_text(env::ObservationSchema::v2()), json, length);
  } catch (...) {
    return RWSIM_ERROR_INTERNAL;
  }
}

rwsim_status rwsim_pack_load(const char* data_dir, rwsim_pack** pack, char* error, size_t error_size) {
  if (pack != nullptr) *pack = nullptr;
  if (data_dir == nullptr || pack == nullptr) {
    copy_message(error, error_size, "rwsim_pack_load needs a data directory and a pack pointer");
    return RWSIM_ERROR_ARGUMENT;
  }
  return load_pack_set(data_dir, {}, pack, error, error_size);
}

rwsim_status rwsim_pack_load_with_mods(const char* data_dir, const char* const* mod_packs, int32_t count,
                                       rwsim_pack** pack, char* error, size_t error_size) {
  if (pack != nullptr) *pack = nullptr;
  if (data_dir == nullptr || pack == nullptr || count < 0 || (count > 0 && mod_packs == nullptr)) {
    copy_message(error, error_size,
                 "rwsim_pack_load_with_mods needs a data directory, a pack pointer and count mod pack names");
    return RWSIM_ERROR_ARGUMENT;
  }
  std::vector<std::string> names;
  for (int32_t i = 0; i < count; ++i) {
    const std::string problem =
        mod_packs[i] == nullptr ? std::string("the name is null") : rwsim::mod_pack_name_problem(mod_packs[i]);
    if (!problem.empty()) {
      copy_message(error, error_size, "mod pack " + std::to_string(i) + ": " + problem);
      return RWSIM_ERROR_ARGUMENT;
    }
    names.emplace_back(mod_packs[i]);
  }
  return load_pack_set(data_dir, names, pack, error, error_size);
}

void rwsim_pack_free(rwsim_pack* pack) { delete pack; }

rwsim_status rwsim_env_create(const rwsim_pack* pack, const char* config_json, rwsim_env** out, char* error,
                              size_t error_size) {
  if (out != nullptr) *out = nullptr;
  if (pack == nullptr || config_json == nullptr || out == nullptr) {
    copy_message(error, error_size, "rwsim_env_create needs a pack, a config and an env pointer");
    return RWSIM_ERROR_ARGUMENT;
  }
  auto handle = std::make_unique<rwsim_env>();
  handle->pack = pack->pack;
  const rwsim_status status = guarded(handle.get(), [&] {
    env::EnvConfig config = env::EnvConfig::from_json(rwsim::Json::parse(config_json), *pack->pack);
    if (config.data_dir.empty()) config.data_dir = pack->data_dir;
    if (!config.scenario_file.empty()) {
      const std::filesystem::path file =
          config.scenario_file.is_relative() ? config.data_dir / config.scenario_file : config.scenario_file;
      std::error_code ec;
      if (!std::filesystem::is_regular_file(file, ec)) {
        return fail(handle.get(), RWSIM_ERROR_IO, "no scenario file at " + file.string());
      }
    }
    handle->env = std::make_unique<env::Env>(pack->pack, std::move(config));
    return RWSIM_OK;
  });
  if (status != RWSIM_OK) {
    copy_message(error, error_size, handle->error);
    return status;
  }
  copy_message(error, error_size, "");
  *out = handle.release();
  return RWSIM_OK;
}

void rwsim_env_destroy(rwsim_env* handle) { delete handle; }

const char* rwsim_env_last_error(const rwsim_env* handle) { return handle != nullptr ? handle->error.c_str() : ""; }

rwsim_status rwsim_env_schema_json(const rwsim_env* handle, const char** json, size_t* length) {
  if (handle == nullptr || json == nullptr) return RWSIM_ERROR_ARGUMENT;
  try {
    return set_string(schema_text(handle->env->schema()), json, length);
  } catch (...) {
    return RWSIM_ERROR_INTERNAL;
  }
}

rwsim_status rwsim_env_sizes(rwsim_env* handle, rwsim_sizes* sizes) {
  return guarded(handle, [&] {
    if (sizes == nullptr) return fail(handle, RWSIM_ERROR_ARGUMENT, "no sizes");
    const env::Env& e = *handle->env;
    rwsim_sizes s{};
    s.feature_size = e.schema().feature_size;
    s.token_mask_size = e.schema().token_mask_size;
    s.action_mask_size = e.schema().action_mask_size;
    s.max_decisions = e.max_decisions();
    s.team_count = static_cast<int32_t>(e.config().scenario.teams.size());
    if (e.started()) {
      for (const env::Team& team : e.episode().teams) s.participant_count += static_cast<int32_t>(team.participants.size());
    }
    *sizes = s;
    return RWSIM_OK;
  });
}

rwsim_status rwsim_env_config_json(rwsim_env* handle, const char** json, size_t* length) {
  return guarded(handle, [&] {
    if (json == nullptr) return fail(handle, RWSIM_ERROR_ARGUMENT, "no string pointer");
    handle->config_json = handle->env->config().to_json().dump();
    return set_string(handle->config_json, json, length);
  });
}

rwsim_status rwsim_env_episode_json(rwsim_env* handle, const char** json, size_t* length) {
  return guarded(handle, [&] {
    if (json == nullptr) return fail(handle, RWSIM_ERROR_ARGUMENT, "no string pointer");
    if (!handle->env->started()) return fail(handle, RWSIM_ERROR_STATE, "the env has not been reset");
    const env::EpisodeView& episode = handle->env->episode();
    const rwsim::scenario::ScenarioInstance& instance = handle->env->instance();
    rwsim::Json out = rwsim::Json::object();
    rwsim::Json teams = rwsim::Json::array();
    for (std::size_t t = 0; t < episode.teams.size(); ++t) {
      const env::Team& team = episode.teams[t];
      rwsim::Json entry = rwsim::Json::object();
      entry.set("name", team.name);
      entry.set("faction", instance.teams[t].faction);
      entry.set("role", env::team_role_name(team.role));
      entry.set("seat", env::seat_name(team.seat));
      rwsim::Json participants = rwsim::Json::array();
      for (const env::Participant& p : team.participants) {
        rwsim::Json participant = rwsim::Json::object();
        participant.set("pawn", p.pawn);
        participant.set("controller", env::controller_name(p));
        participant.set("vip_value", p.vip_value);
        participants.push_back(std::move(participant));
      }
      entry.set("participants", std::move(participants));
      teams.push_back(std::move(entry));
    }
    out.set("teams", std::move(teams));
    out.set("start_tick", episode.start_tick);
    out.set("timeout_ticks", episode.timeout_ticks);
    out.set("seed", instance.seed);
    handle->episode_json = out.dump();
    return set_string(handle->episode_json, json, length);
  });
}

rwsim_status rwsim_env_reset(rwsim_env* handle, int32_t has_seed, uint64_t seed, const rwsim_buffers* out,
                             rwsim_step_result* result) {
  return guarded(handle, [&] {
    if (result == nullptr) return fail(handle, RWSIM_ERROR_ARGUMENT, "no result");
    if (has_seed != 0 && seed > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
      return fail(handle, RWSIM_ERROR_ARGUMENT, "a seed is at most 2^63 - 1");
    }
    if (const rwsim_status buffers = check_buffers(handle, out, handle->env->max_decisions()); buffers != RWSIM_OK) {
      return buffers;
    }
    handle->failed = true;
    const env::StepResult& r =
        handle->env->reset(has_seed != 0 ? std::optional<uint64_t>(seed) : std::nullopt, decision_buffers(*out));
    handle->failed = false;
    fill_result(handle, r, result);
    return RWSIM_OK;
  });
}

rwsim_status rwsim_env_step(rwsim_env* handle, const rwsim_action* actions, int32_t action_count, int32_t max_ticks,
                            const rwsim_buffers* out, rwsim_step_result* result) {
  return guarded(handle, [&] {
    if (result == nullptr) return fail(handle, RWSIM_ERROR_ARGUMENT, "no result");
    if (action_count < 0 || (action_count > 0 && actions == nullptr)) {
      return fail(handle, RWSIM_ERROR_ARGUMENT, "no actions");
    }
    if (max_ticks < 0) return fail(handle, RWSIM_ERROR_ARGUMENT, "max_ticks is negative");
    if (const rwsim_status started = check_started(handle); started != RWSIM_OK) return started;
    if (handle->env->last().outcome.state != env::EpisodeState::Running) {
      return fail(handle, RWSIM_ERROR_STATE, "the episode has ended; reset the env");
    }
    if (const rwsim_status buffers = check_buffers(handle, out, handle->env->max_decisions()); buffers != RWSIM_OK) {
      return buffers;
    }
    handle->actions.clear();
    for (int32_t i = 0; i < action_count; ++i) {
      if (actions[i].kind < 0 || actions[i].kind >= env::kActionKinds) {
        return fail(handle, RWSIM_ERROR_ARGUMENT, "action " + std::to_string(i) + " has no kind " +
                                                      std::to_string(actions[i].kind));
      }
      handle->actions.push_back(
          {static_cast<env::ActionKind>(actions[i].kind), actions[i].arg1, actions[i].arg2, actions[i].arg3});
    }
    const env::StepResult& r = handle->env->step(handle->actions, decision_buffers(*out),
                                                 max_ticks == RWSIM_UNTIL_DECISION ? env::kUnlimitedTicks : max_ticks);
    fill_result(handle, r, result);
    return RWSIM_OK;
  });
}

rwsim_status rwsim_env_observe(rwsim_env* handle, int32_t pawn, const rwsim_buffers* out) {
  return guarded(handle, [&] {
    if (const rwsim_status started = check_started(handle); started != RWSIM_OK) return started;
    if (const rwsim_status buffers = check_buffers(handle, out, 1); buffers != RWSIM_OK) return buffers;
    const env::DecisionBuffers b = decision_buffers(*out);
    handle->env->observe(pawn, env::ObservationBuffers{b.features, b.token_mask, b.action_mask});
    return RWSIM_OK;
  });
}

rwsim_status rwsim_step_batch(rwsim_env* const* envs, int32_t env_count, const rwsim_action* actions,
                              const int32_t* action_counts, int32_t max_ticks, const rwsim_buffers* outs,
                              rwsim_step_result* results, int32_t* statuses) {
  if (env_count < 0) return RWSIM_ERROR_ARGUMENT;
  if (env_count > 0 && (envs == nullptr || action_counts == nullptr || outs == nullptr || results == nullptr ||
                        statuses == nullptr)) {
    return RWSIM_ERROR_ARGUMENT;
  }
  rwsim_status first = RWSIM_OK;
  std::size_t offset = 0;
  for (int32_t i = 0; i < env_count; ++i) {
    const int32_t count = action_counts[i];
    const rwsim_action* own = count > 0 && actions != nullptr ? actions + offset : nullptr;
    const rwsim_status status = rwsim_env_step(envs[i], own, count, max_ticks, &outs[i], &results[i]);
    statuses[i] = status;
    if (status != RWSIM_OK && first == RWSIM_OK) first = status;
    offset += static_cast<std::size_t>(std::max(count, 0));
  }
  return first;
}

rwsim_status rwsim_env_state_hash(rwsim_env* handle, uint64_t* hash) {
  return guarded(handle, [&] {
    if (hash == nullptr) return fail(handle, RWSIM_ERROR_ARGUMENT, "no hash pointer");
    if (const rwsim_status started = check_started(handle); started != RWSIM_OK) return started;
    *hash = std::as_const(*handle->env).simulation().state_hash();
    return RWSIM_OK;
  });
}

rwsim_status rwsim_env_stats_json(rwsim_env* handle, const char** json, size_t* length) {
  return guarded(handle, [&] {
    if (json == nullptr) return fail(handle, RWSIM_ERROR_ARGUMENT, "no string pointer");
    if (!handle->env->started()) return fail(handle, RWSIM_ERROR_STATE, "the env has not been reset");
    rwsim::Json out = rwsim::Json::object();
    out.set("teams", env::episode_stats_json(handle->env->stats()));
    handle->stats_json = out.dump();
    return set_string(handle->stats_json, json, length);
  });
}

rwsim_status rwsim_env_set_recording(rwsim_env* handle, int32_t replay, int32_t observations) {
  return guarded(handle, [&] {
    handle->env->set_recording(replay != 0, observations != 0);
    return RWSIM_OK;
  });
}

rwsim_status rwsim_env_replay_json(rwsim_env* handle, const char** json, size_t* length) {
  return guarded(handle, [&] {
    if (json == nullptr) return fail(handle, RWSIM_ERROR_ARGUMENT, "no string pointer");
    const env::Replay* replay = handle->env->replay();
    if (replay == nullptr) return fail(handle, RWSIM_ERROR_STATE, "the episode is not recorded");
    handle->replay_json = env::replay_to_json(*replay).dump();
    return set_string(handle->replay_json, json, length);
  });
}

rwsim_status rwsim_env_observation_log(rwsim_env* handle, const char** text, size_t* length) {
  return guarded(handle, [&] {
    if (text == nullptr) return fail(handle, RWSIM_ERROR_ARGUMENT, "no string pointer");
    const env::ObservationLog* log = handle->env->observation_log();
    if (log == nullptr) return fail(handle, RWSIM_ERROR_STATE, "the episode's observations are not recorded");
    handle->observation_log = env::write_observation_log(*log);
    return set_string(handle->observation_log, text, length);
  });
}

}  // extern "C"
