#include "rwsim/env/env_config.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>

#include "rwsim/core/json_fields.hpp"
#include "rwsim/env/bots.hpp"
#include "rwsim/env/observation.hpp"

namespace rwsim::env {

namespace {

using json_fields::Field;

constexpr std::array<std::string_view, 4> kPresetNames{"high", "unshackled", "medium", "low"};

TierSettings read_preset(const Field& field) {
  const std::string name = field.string();
  if (std::ranges::find(kPresetNames, name) == kPresetNames.end()) {
    field.fail("unknown tier preset \"" + name + "\"; expected high, unshackled, medium or low");
  }
  return tier_preset(name);
}

TierSettings read_tier(const Field& field) {
  if (field.json().is_string()) return read_preset(field);
  field.expect_object({"preset", "reaction_ticks", "max_enemies", "max_candidates", "see_intents", "see_plans",
                       "execution_noise", "min_switch_ticks", "decision_floor_ticks"});
  TierSettings tier = field.has("preset") ? read_preset(field.at("preset")) : TierSettings::high();
  const auto ranged = [&](std::string_view key, int low, int high, int& out) {
    if (!field.has(key)) return;
    const Field value = field.at(key);
    out = value.integer();
    if (out < low || out > high) {
      value.fail("expected " + std::to_string(low) + " to " + std::to_string(high));
    }
  };
  ranged("reaction_ticks", 0, INT32_MAX, tier.reaction_ticks);
  ranged("max_enemies", 0, kMaxEnemies, tier.max_enemies);
  ranged("max_candidates", 1, kMaxCandidates, tier.max_candidates);
  ranged("min_switch_ticks", 0, INT32_MAX, tier.min_switch_ticks);
  ranged("decision_floor_ticks", 1, INT32_MAX, tier.decision_floor_ticks);
  if (field.has("see_intents")) tier.see_intents = field.at("see_intents").boolean();
  if (field.has("see_plans")) tier.see_plans = field.at("see_plans").boolean();
  if (field.has("execution_noise")) {
    const Field noise = field.at("execution_noise");
    tier.execution_noise = noise.number();
    if (!(tier.execution_noise >= 0.0f && tier.execution_noise <= 1.0f)) noise.fail("expected 0 to 1");
  }
  return tier;
}

std::string read_control(const Field& field) {
  const std::string control = field.string();
  try {
    static_cast<void>(parse_squad_control(control));
  } catch (const std::invalid_argument& error) {
    field.fail(error.what());
  }
  return control;
}

float read_dial(const Field& field) {
  const float value = field.number();
  if (!(value >= 0.0f)) field.fail("expected a number of at least 0");
  return value;
}

TeamConfig read_team(const Field& field) {
  field.expect_object({"tier", "control", "squad_control", "value_of_lives", "base_protection_weight", "spite_weight",
                       "leash_radius"});
  TeamConfig team;
  if (field.has("tier")) team.tier = read_tier(field.at("tier"));
  if (field.has("control")) team.control = read_control(field.at("control"));
  if (field.has("squad_control")) {
    const Field squads = field.at("squad_control");
    for (std::size_t i = 0; i < squads.size(); ++i) {
      // An empty entry keeps the team's control for that squad.
      team.squad_control.push_back(squads[i].string().empty() ? std::string() : read_control(squads[i]));
    }
  }
  if (field.has("value_of_lives")) team.value_of_lives = read_dial(field.at("value_of_lives"));
  if (field.has("base_protection_weight")) team.base_protection_weight = read_dial(field.at("base_protection_weight"));
  if (field.has("spite_weight")) team.spite_weight = read_dial(field.at("spite_weight"));
  if (field.has("leash_radius")) team.leash_radius = read_dial(field.at("leash_radius"));
  return team;
}

int read_count(const Field& field) {
  const int value = field.integer();
  if (value < 0) field.fail("expected an integer of at least 0");
  return value;
}

// A schema an env of the ruleset observes in, by name.
std::string read_observation_schema(const Field& field, Ruleset ruleset) {
  const std::string name = field.string();
  const ObservationSchema* schema = ObservationSchema::named(name);
  if (schema == nullptr) {
    field.fail("unknown observation schema \"" + name + "\"");
  }
  if (schema->ruleset != ruleset) {
    field.fail("schema " + name + " observes the " + std::string(ruleset_name(schema->ruleset)) +
               " ruleset, not the config's " + std::string(ruleset_name(ruleset)));
  }
  return name;
}

}  // namespace

SquadControl parse_squad_control(std::string_view control) {
  if (control == "vanilla") return {};
  if (control == "policy") return {ControllerKind::Policy, {}};
  constexpr std::string_view kBot = "bot:";
  if (control.starts_with(kBot)) {
    const std::string_view name = control.substr(kBot.size());
    if (std::ranges::find(bot_names(), name) == bot_names().end() && !bot_needs_combat_extended(name)) {
      throw std::invalid_argument("unknown bot \"" + std::string(name) + "\"");
    }
    return {ControllerKind::Bot, std::string(name)};
  }
  throw std::invalid_argument("unknown squad control \"" + std::string(control) +
                              "\"; expected vanilla, policy or bot:<name>");
}

const std::string& squad_control(const EnvConfig& config, std::size_t team, std::size_t squad) {
  if (team < config.teams.size()) {
    const TeamConfig& tc = config.teams[team];
    if (squad < tc.squad_control.size() && !tc.squad_control[squad].empty()) return tc.squad_control[squad];
    if (!tc.control.empty()) return tc.control;
  }
  return config.scenario.teams[team].squads[squad].control;
}

Json tier_to_json(const TierSettings& tier) {
  for (const std::string_view name : kPresetNames) {
    if (tier == tier_preset(name)) return Json(name);
  }
  Json out = Json::object();
  out.set("reaction_ticks", tier.reaction_ticks);
  out.set("max_enemies", tier.max_enemies);
  out.set("max_candidates", tier.max_candidates);
  out.set("see_intents", tier.see_intents);
  out.set("see_plans", tier.see_plans);
  out.set("execution_noise", tier.execution_noise);
  out.set("min_switch_ticks", tier.min_switch_ticks);
  if (tier.decision_floor_ticks != TierSettings{}.decision_floor_ticks) {
    out.set("decision_floor_ticks", tier.decision_floor_ticks);
  }
  return out;
}

EnvConfig EnvConfig::from_json(const Json& json, const DataPack& pack) {
  const Field root(kEnvConfigFormat, "", json);
  root.expect_object({"format", "ruleset", "mod_packs", "scenario", "scenario_file", "data_dir", "seed", "teams",
                      "truncate_after_ticks", "inactivity_timeout_ticks", "commitment_ticks", "record_replay",
                      "record_observations", "observation_cache", "observation_schema",
                      "scale_human_skill_with_stats"});
  if (root.at("format").string() != kEnvConfigFormat) {
    root.at("format").fail("expected \"" + std::string(kEnvConfigFormat) + "\"");
  }
  EnvConfig config;
  config.pack_set = read_pack_set(root);
  if (root.has("scenario") == root.has("scenario_file")) root.fail("give exactly one of scenario and scenario_file");
  if (root.has("scenario")) {
    try {
      config.scenario = scenario::ScenarioSpec::from_json(json.at("scenario"), pack);
    } catch (const std::invalid_argument& error) {
      root.at("scenario").fail(error.what());
    }
  } else {
    const Field file = root.at("scenario_file");
    config.scenario_file = file.string();
    if (config.scenario_file.empty()) file.fail("expected a path");
  }
  if (root.has("data_dir")) config.data_dir = root.at("data_dir").string();
  if (root.has("seed")) {
    const Field seed = root.at("seed");
    const std::int64_t value = seed.int64();
    if (value < 0) seed.fail("a seed is at least 0");
    config.seed = static_cast<std::uint64_t>(value);
  }
  if (root.has("teams")) {
    const Field teams = root.at("teams");
    if (root.has("scenario") && teams.size() > config.scenario.teams.size()) {
      teams.fail("more team configs than the scenario's " + std::to_string(config.scenario.teams.size()) + " teams");
    }
    for (std::size_t t = 0; t < teams.size(); ++t) {
      config.teams.push_back(read_team(teams[t]));
      if (root.has("scenario") &&
          config.teams.back().squad_control.size() > config.scenario.teams[t].squads.size()) {
        teams[t].at("squad_control").fail("more entries than the team's squads");
      }
    }
  }
  if (root.has("truncate_after_ticks")) config.truncate_after_ticks = read_count(root.at("truncate_after_ticks"));
  if (root.has("inactivity_timeout_ticks")) {
    config.inactivity_timeout_ticks = read_count(root.at("inactivity_timeout_ticks"));
  }
  if (root.has("commitment_ticks")) config.commitment_ticks = read_count(root.at("commitment_ticks"));
  if (root.has("record_replay")) config.record_replay = root.at("record_replay").boolean();
  if (root.has("record_observations")) config.record_observations = root.at("record_observations").boolean();
  if (root.has("observation_cache")) config.observation_cache = root.at("observation_cache").boolean();
  if (root.has("scale_human_skill_with_stats")) {
    config.scale_human_skill_with_stats = root.at("scale_human_skill_with_stats").boolean();
  }
  if (root.has("observation_schema")) {
    config.observation_schema = read_observation_schema(root.at("observation_schema"), config.pack_set.ruleset);
  }
  return config;
}

Json EnvConfig::to_json() const {
  const EnvConfig defaults;
  const TeamConfig team_defaults;
  Json out = Json::object();
  out.set("format", kEnvConfigFormat);
  write_pack_set(out, pack_set);
  if (scenario_file.empty()) {
    out.set("scenario", scenario.to_json());
  } else {
    out.set("scenario_file", scenario_file.generic_string());
  }
  if (!data_dir.empty()) out.set("data_dir", data_dir.generic_string());
  if (seed.has_value()) out.set("seed", *seed);
  if (!teams.empty()) {
    Json list = Json::array();
    for (const TeamConfig& team : teams) {
      Json entry = Json::object();
      if (team.tier != team_defaults.tier) entry.set("tier", tier_to_json(team.tier));
      if (!team.control.empty()) entry.set("control", team.control);
      if (!team.squad_control.empty()) {
        Json squads = Json::array();
        for (const std::string& control : team.squad_control) squads.push_back(control);
        entry.set("squad_control", std::move(squads));
      }
      if (team.value_of_lives != team_defaults.value_of_lives) entry.set("value_of_lives", team.value_of_lives);
      if (team.base_protection_weight != team_defaults.base_protection_weight) {
        entry.set("base_protection_weight", team.base_protection_weight);
      }
      if (team.spite_weight != team_defaults.spite_weight) entry.set("spite_weight", team.spite_weight);
      if (team.leash_radius != team_defaults.leash_radius) entry.set("leash_radius", team.leash_radius);
      list.push_back(std::move(entry));
    }
    out.set("teams", std::move(list));
  }
  if (truncate_after_ticks != defaults.truncate_after_ticks) out.set("truncate_after_ticks", truncate_after_ticks);
  if (inactivity_timeout_ticks != defaults.inactivity_timeout_ticks) {
    out.set("inactivity_timeout_ticks", inactivity_timeout_ticks);
  }
  if (commitment_ticks != defaults.commitment_ticks) out.set("commitment_ticks", commitment_ticks);
  if (record_replay) out.set("record_replay", true);
  if (record_observations) out.set("record_observations", true);
  if (!observation_cache) out.set("observation_cache", false);
  if (!scale_human_skill_with_stats) out.set("scale_human_skill_with_stats", false);
  if (!observation_schema.empty()) out.set("observation_schema", observation_schema);
  return out;
}

}  // namespace rwsim::env
