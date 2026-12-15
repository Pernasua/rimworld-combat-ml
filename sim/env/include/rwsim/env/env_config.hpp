#pragma once

// The Env's configuration (env.hpp) and its JSON form, rwsim-env-config-1
// (docs/formats.md): the pack set it runs on, the scenario (inline or a file
// under the data directory), per team the tier, the control of its squads,
// the reward dials the observation shows and the leash, the rollout's
// truncation, the commitment window, the recording switches, the
// observation cache switch and the observation schema.
//
// from_json reads strictly: unknown keys, wrong types, values out of range,
// a squad control naming no known controller and both or neither of scenario
// and scenario_file throw std::invalid_argument naming the path of the value.
// to_json writes the canonical form, which omits every field equal to its
// default, so to_json(from_json(x)) reproduces a canonical document member
// for member and from_json(to_json(c)) == c.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/env/episode.hpp"
#include "rwsim/env/tier.hpp"
#include "rwsim/scenario/scenario_spec.hpp"

namespace rwsim {
class DataPack;
}

namespace rwsim::env {

inline constexpr std::string_view kEnvConfigFormat = "rwsim-env-config-1";

struct TeamConfig {
  // The team's tier (TierSettings::high() by default).
  TierSettings tier;
  // The control of every squad of the team that squad_control does not
  // name: "vanilla", "policy" or "bot:<name>"; empty keeps the scenario's.
  std::string control;
  // Per squad in the scenario's order, overriding control; a squad without
  // an entry (or with an empty one) takes control, else the scenario's.
  std::vector<std::string> squad_control;
  // The reward dials the observation shows (context family).
  float value_of_lives = 0.0f;
  float base_protection_weight = 0.0f;
  float spite_weight = 0.0f;
  // The leash of the team's lordless player pawns: this radius around the
  // cell each stands on at reset; 0 for none.
  float leash_radius = 0.0f;

  friend bool operator==(const TeamConfig&, const TeamConfig&) = default;
};

struct EnvConfig {
  // The pack set the Env runs on ("ruleset" and "mod_packs"): the Env refuses
  // a pack set or a scenario that names another (env.hpp).
  PackSet pack_set;
  scenario::ScenarioSpec scenario;
  // A scenario file to load instead (relative to data_dir when relative).
  std::filesystem::path scenario_file;
  // The repository's data directory (map files, scenario files).
  std::filesystem::path data_dir;
  // The seed reset uses when it is given none; the scenario's options.seed
  // when unset.
  std::optional<std::uint64_t> seed;
  // Per team in the scenario's order; teams beyond the list take the
  // defaults.
  std::vector<TeamConfig> teams;
  // Ends the rollout as truncated after this many ticks (0: never).
  int truncate_after_ticks = 0;
  // Ends the fight as a timeout after this many ticks without combat or
  // tactical activity (0: never).
  int inactivity_timeout_ticks = 0;
  // CommitmentSwitch: an intent change within this many ticks of the last.
  int commitment_ticks = 30;
  // Record the fight as an rwsim-replay-2 replay (replay.hpp) and the policy
  // decisions as an rwsim-obs-1 observation log (observation_log.hpp), from
  // the next reset.
  bool record_replay = false;
  bool record_observations = false;
  // Share work between the observations and bot senses built at one world
  // state (observation_cache.hpp). Off gives the same observations, masks,
  // rewards and fight, only slower; the env tests and the bench compare.
  bool observation_cache = true;
  // The schema the observations follow, by name (ObservationSchema::named):
  // empty for the pack set ruleset's own (v2, or v3_ce under Combat
  // Extended); v4 or v4_ce for the opt-in schema of the ruleset, which adds
  // the healing fields and usables. A schema of the other ruleset is refused
  // (from_json and the Env).
  std::string observation_schema;
  // Humanlike decisions in v4 and v4_ce use each pawn's combat skill and traits.
  bool scale_human_skill_with_stats = true;

  // Parses and validates an rwsim-env-config-1 document; an inline scenario
  // is validated against the pack, which must be the pack set the scenario
  // names. The Env checks the config's own pack set against its pack.
  static EnvConfig from_json(const Json& json, const DataPack& pack);
  Json to_json() const;

  friend bool operator==(const EnvConfig&, const EnvConfig&) = default;
};

// A squad's controller: "vanilla", "policy" or "bot:<name>" for a bot of
// bot_names() or ce_bot_names(). Throws std::invalid_argument for anything
// else.
struct SquadControl {
  ControllerKind kind = ControllerKind::Vanilla;
  std::string bot;
};
SquadControl parse_squad_control(std::string_view control);

// The control string of a squad: the team config's squad entry, else its
// team control, else the scenario's (config.scenario must hold the team).
const std::string& squad_control(const EnvConfig& config, std::size_t team, std::size_t squad);

// The tier as rwsim-env-config-1 writes it: the preset's name when it equals
// one, else an object with every knob. from_json reads either form; an
// object starts from its "preset" (high when absent) and overrides the knobs
// it names.
Json tier_to_json(const TierSettings& tier);

}  // namespace rwsim::env
