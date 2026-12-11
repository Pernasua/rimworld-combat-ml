/*
 * librwsim_c: the training environment (sim/env, docs/ARCHITECTURE.md "Env")
 * as a C ABI for the Python package and other hosts (docs/formats.md, "C
 * ABI").
 *
 * Conventions:
 *   - Every function that can fail returns an rwsim_status; nothing throws
 *     across the boundary. rwsim_env_last_error gives the message of an env's
 *     last failure; the functions that make a handle write theirs into the
 *     caller's error buffer.
 *   - Handles are opaque. A pack is immutable once loaded and may back any
 *     number of envs, which keep it alive. One env is used from one thread at
 *     a time; distinct envs are independent.
 *   - Observations go into caller buffers with explicit element counts: per
 *     decision slot schema feature_size floats, token_mask_size bytes and
 *     action_mask_size bytes, slot after slot (slot k at k * size), for
 *     max_decisions slots. The layout inside a slot is the env's schema
 *     (rwsim_env_schema_json: rwsim-obs-schema-2, or rwsim-obs-schema-3,
 *     v3_ce, for an env of the Combat Extended ruleset; opt-in
 *     rwsim-obs-schema-4 through -7 for v4, v4_ce, v4_power and v4_ce_power).
 *   - The arrays an rwsim_step_result points to, and the strings the *_json
 *     functions return, belong to the env and stay valid until the next call
 *     on that env that returns the same kind of data (or rwsim_env_destroy).
 *   - Pending decisions are answered in the order the last reset or step
 *     returned them, one rwsim_action each.
 *   - The simulation runs on the caller's thread; rwsim_step_batch steps its
 *     envs one after another.
 */
#ifndef RWSIM_C_H
#define RWSIM_C_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#if defined(RWSIM_C_BUILD)
#define RWSIM_C_API __declspec(dllexport)
#else
#define RWSIM_C_API __declspec(dllimport)
#endif
#else
#define RWSIM_C_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Bumped whenever a function, a struct layout or a code below changes:
   version 3 added rwsim_pack_load_with_mods and rwsim_env_schema_json. */
#define RWSIM_ABI_VERSION 3

typedef enum rwsim_status {
  RWSIM_OK = 0,
  /* A null pointer, a malformed config, an unknown pawn, a wrong action
     count or an action its mask forbids. The env is unchanged. */
  RWSIM_ERROR_ARGUMENT = 1,
  /* The call does not fit the env's state: step or observe before reset,
     step after the episode ended, any call but reset after an internal
     error. */
  RWSIM_ERROR_STATE = 2,
  /* A caller buffer holds fewer elements than the call writes. */
  RWSIM_ERROR_BUFFER = 3,
  /* A file could not be read. */
  RWSIM_ERROR_IO = 4,
  /* The simulator failed; the env needs a reset. */
  RWSIM_ERROR_INTERNAL = 5
} rwsim_status;

/* max_ticks of rwsim_env_step: run until a policy pawn must decide or the
   episode ends (the fast mode). A positive max_ticks also stops after that
   many ticks, with no decision pending when none came. */
#define RWSIM_UNTIL_DECISION 0

/* Episode states, end reasons and team results (env/outcome.hpp). */
enum { RWSIM_RUNNING = 0, RWSIM_TERMINATED = 1, RWSIM_TRUNCATED = 2 };
enum {
  RWSIM_END_NONE = 0,
  RWSIM_END_ELIMINATION = 1,
  RWSIM_END_COLONY_DAMAGE = 2,
  RWSIM_END_TIMEOUT = 3,
  RWSIM_END_TRUNCATED = 4
};
enum { RWSIM_UNDECIDED = 0, RWSIM_WIN = 1, RWSIM_LOSS = 2 };

/* Action kinds (env/mask.hpp). Move's arg1 is a candidate row, Attack's an
   attack option (target slot * verb slots + verb slot: 2 verb slots, under
   schemas v3_ce and v4_ce 4, the aim modes and melee), Use ability's an
   ability row (0 to 7) with arg2 its first target slot (0 the pawn itself, 1
   to 15 the teammate rows, 16 to 31 the enemy rows, 32 to 63 the ability cell
   rows) and arg3 its destination, an ability cell row for a dual-target
   ability such as Skip or a carry, else -1. Unused arguments are -1 (arg2
   and arg3 must be). */
enum { RWSIM_CONTINUE = 0, RWSIM_IDLE = 1, RWSIM_MOVE = 2, RWSIM_ATTACK = 3, RWSIM_USE_ABILITY = 4 };

typedef struct rwsim_pack rwsim_pack;
typedef struct rwsim_env rwsim_env;

typedef struct rwsim_action {
  int32_t kind;
  int32_t arg1;
  int32_t arg2;
  int32_t arg3;
} rwsim_action;

/* One env's buffers; the counts are elements (floats or bytes). */
typedef struct rwsim_buffers {
  float* features;
  size_t features_count;
  uint8_t* token_mask;
  size_t token_mask_count;
  uint8_t* action_mask;
  size_t action_mask_count;
} rwsim_buffers;

typedef struct rwsim_sizes {
  int32_t feature_size;
  int32_t token_mask_size;
  int32_t action_mask_size;
  /* Decision slots per step: the teams with a policy squad, at least 1. */
  int32_t max_decisions;
  int32_t team_count;
  /* The participants after the first reset, 0 before. */
  int32_t participant_count;
} rwsim_sizes;

/* A policy pawn that must decide, and the slot of its observation. */
typedef struct rwsim_decision {
  int32_t pawn;
  int32_t team;
  int32_t slot;
} rwsim_decision;

/* A raw reward event (env/reward.hpp), 36 bytes. component is 0 Outcome,
   1 TeammateDowned, 2 TeammateDied, 3 VipDowned, 4 VipDied, 5 DamageDealt,
   6 DamageTaken, 7 EnemyDowned, 8 EnemyKilled, 9 ColonyStructureDamaged,
   10 ColonyStructureDestroyed, 11 FireIgnitedOnColony, 12 CommitmentSwitch;
   tags are reward_tag bits; subject is -1 when there is none. */
typedef struct rwsim_reward_event {
  int32_t tick;
  int32_t pawn;
  int32_t component;
  float value;
  int32_t subject;
  uint32_t tags;
  float subject_value;
  float permanent_harm;
  float bleed_rate;
} rwsim_reward_event;

/* Why a pawn will decide (env/decision.hpp DecisionEvent, 0 arrived to 19
   gear done; 14 to 18 the turret events of schema v10). */
typedef struct rwsim_decision_event {
  int32_t tick;
  int32_t pawn;
  int32_t event;
} rwsim_decision_event;

typedef struct rwsim_step_result {
  /* The tick after the call and the ticks it ran. */
  int32_t tick;
  int32_t ticks_run;
  int32_t state;
  int32_t end_reason;
  int32_t end_tick;
  int32_t team_count;
  const int32_t* team_results;
  int32_t decision_count;
  const rwsim_decision* decisions;
  int32_t reward_count;
  const rwsim_reward_event* rewards;
  int32_t inactive_count;
  const int32_t* became_inactive;
  int32_t active_count;
  const int32_t* became_active;
  int32_t decision_event_count;
  const rwsim_decision_event* decision_events;
} rwsim_step_result;

RWSIM_C_API uint32_t rwsim_abi_version(void);

/* The observation schema (rwsim-obs-schema-2); the string is static. */
RWSIM_C_API rwsim_status rwsim_schema_json(const char** json, size_t* length);

/* Loads <data_dir>/packs/vanilla.json and remembers data_dir for the envs'
   scenario and map files. */
RWSIM_C_API rwsim_status rwsim_pack_load(const char* data_dir, rwsim_pack** pack, char* error, size_t error_size);
/* Loads the pack set of <data_dir>/packs/vanilla.json with the
   rwsim-mod-pack-1 overlay packs mod_packs[0] to mod_packs[count - 1] layered
   on it in that order, each named by its path relative to <data_dir>/packs
   ("mods/combat_extended.json"), and remembers data_dir. count 0 loads what
   rwsim_pack_load loads. An env on the pack takes only configs that name this
   pack set (their ruleset and mod_packs). RWSIM_ERROR_IO for a missing file,
   RWSIM_ERROR_ARGUMENT for a name that is empty or absolute and for an
   overlay that is not an rwsim-mod-pack-1 document or cannot layer on the
   vanilla pack (made against another, removing a def the lists lack). */
RWSIM_C_API rwsim_status rwsim_pack_load_with_mods(const char* data_dir, const char* const* mod_packs, int32_t count,
                                                   rwsim_pack** pack, char* error, size_t error_size);
RWSIM_C_API void rwsim_pack_free(rwsim_pack* pack);

/* An env from an rwsim-env-config-1 document; its data_dir defaults to the
   pack's. RWSIM_ERROR_ARGUMENT for a config, or a scenario, that names
   another pack set than the pack's. */
RWSIM_C_API rwsim_status rwsim_env_create(const rwsim_pack* pack, const char* config_json, rwsim_env** env,
                                          char* error, size_t error_size);
RWSIM_C_API void rwsim_env_destroy(rwsim_env* env);
/* The message of the env's last failure, "" after a success. */
RWSIM_C_API const char* rwsim_env_last_error(const rwsim_env* env);

/* The schema the env's observations follow: the rwsim-obs-schema-2 document
   rwsim_schema_json returns, or for an env of the Combat Extended ruleset the
   rwsim-obs-schema-3 document (v3_ce); for an env whose config names
   observation_schema v4, v4_ce, v4_power or v4_ce_power the corresponding
   rwsim-obs-schema-4 through -7 document. Its
   sizes are rwsim_env_sizes'. The string is static. RWSIM_ERROR_ARGUMENT for
   a null env or string pointer. */
RWSIM_C_API rwsim_status rwsim_env_schema_json(const rwsim_env* env, const char** json, size_t* length);
RWSIM_C_API rwsim_status rwsim_env_sizes(rwsim_env* env, rwsim_sizes* sizes);
/* The env's config in canonical rwsim-env-config-1 form. */
RWSIM_C_API rwsim_status rwsim_env_config_json(rwsim_env* env, const char** json, size_t* length);
/* After a reset: the teams (name, faction, role, seat) and their
   participants (pawn, controller, vip_value), the start tick, the timeout
   and the seed. */
RWSIM_C_API rwsim_status rwsim_env_episode_json(rwsim_env* env, const char** json, size_t* length);

/* A new episode with the seed, or the config's (else the scenario's) when
   has_seed is 0. */
RWSIM_C_API rwsim_status rwsim_env_reset(rwsim_env* env, int32_t has_seed, uint64_t seed, const rwsim_buffers* out,
                                         rwsim_step_result* result);
RWSIM_C_API rwsim_status rwsim_env_step(rwsim_env* env, const rwsim_action* actions, int32_t action_count,
                                        int32_t max_ticks, const rwsim_buffers* out, rwsim_step_result* result);
/* A participant's observation now into one slot's worth of buffers (the
   bootstrap observation of a truncated rollout). */
RWSIM_C_API rwsim_status rwsim_env_observe(rwsim_env* env, int32_t pawn, const rwsim_buffers* out);
/* Steps env_count envs in order on the caller's thread: env i answers
   action_counts[i] actions taken in turn from actions, writes into outs[i]
   and results[i], and its status goes to statuses[i]. Returns RWSIM_OK when
   every env stepped, else the first failure's status; the others still
   step. */
RWSIM_C_API rwsim_status rwsim_step_batch(rwsim_env* const* envs, int32_t env_count, const rwsim_action* actions,
                                          const int32_t* action_counts, int32_t max_ticks, const rwsim_buffers* outs,
                                          rwsim_step_result* results, int32_t* statuses);

/* FNV-1a 64 over the simulation state (game/simulation.hpp state_hash). */
RWSIM_C_API rwsim_status rwsim_env_state_hash(rwsim_env* env, uint64_t* hash);
/* The env's measures so far: one stats object per team (env/stats.hpp). */
RWSIM_C_API rwsim_status rwsim_env_stats_json(rwsim_env* env, const char** json, size_t* length);

/* Records the replay and the observation log from the next reset (0 off,
   anything else on). */
RWSIM_C_API rwsim_status rwsim_env_set_recording(rwsim_env* env, int32_t replay, int32_t observations);
/* The episode so far as rwsim-replay-4 JSON, or rwsim-obs-2 JSON Lines;
   RWSIM_ERROR_STATE when it is not recorded. */
RWSIM_C_API rwsim_status rwsim_env_replay_json(rwsim_env* env, const char** json, size_t* length);
RWSIM_C_API rwsim_status rwsim_env_observation_log(rwsim_env* env, const char** text, size_t* length);

#ifdef __cplusplus
}
#endif

#endif /* RWSIM_C_H */
