#include "rwsim/tools/policy_soak.hpp"

#include <cmath>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "rwsim/core/hashing.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/ruleset.hpp"
#include "rwsim/env/env.hpp"
#include "rwsim/env/limits.hpp"
#include "rwsim/env/usable.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/scenario/soak.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::tools {

namespace {

bool any_set(std::span<const std::uint8_t> part) {
  for (const std::uint8_t byte : part) {
    if (byte != 0) return true;
  }
  return false;
}

// What is wrong with one decision's masks, empty when nothing is: a byte other
// than 0 and 1, no Continue, or a kind allowed with none of its arguments
// (sample_legal_action draws an argument of every kind it draws, so such a
// mask would leave it nothing to draw).
std::string mask_fault(std::span<const std::uint8_t> token_mask, std::span<const std::uint8_t> mask,
                       const env::ObservationSchema& s) {
  for (const std::uint8_t byte : token_mask) {
    if (byte > 1) return "a token mask byte of " + std::to_string(byte);
  }
  for (const std::uint8_t byte : mask) {
    if (byte > 1) return "an action mask byte of " + std::to_string(byte);
  }
  const auto kind = [&](env::ActionKind k) {
    return mask[static_cast<std::size_t>(s.kind_mask_offset) + static_cast<std::size_t>(k)] != 0;
  };
  const auto part = [&](int offset, int count) {
    return mask.subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(count));
  };
  if (!kind(env::ActionKind::Continue)) return "the mask forbids Continue";
  if (kind(env::ActionKind::Move) && !any_set(part(s.move_mask_offset, env::kMaxCandidates))) {
    return "Move allowed without a candidate";
  }
  if (kind(env::ActionKind::Attack) && !any_set(part(s.attack_mask_offset, s.attack_options()))) {
    return "Attack allowed without an option";
  }
  if (!s.has_abilities()) return {};
  bool row_with_target = false;
  for (int row = 0; row < env::kMaxAbilities; ++row) {
    if (mask[static_cast<std::size_t>(s.ability_mask_offset + row)] == 0) continue;
    if (!any_set(part(s.ability_target1_mask_offset + row * env::kAbilityTargets, env::kAbilityTargets))) {
      return "ability row " + std::to_string(row) + " allowed without a first target";
    }
    row_with_target = true;
  }
  if (kind(env::ActionKind::UseAbility) && !row_with_target) return "Use ability allowed without a row";
  return {};
}

bool finite(std::span<const float> values) {
  for (const float v : values) {
    if (!std::isfinite(v)) return false;
  }
  return true;
}

// The first reward event with a value that is not finite, as text; empty
// when every value is finite.
std::string reward_fault(const std::vector<env::RewardEvent>& events) {
  for (const env::RewardEvent& e : events) {
    if (!std::isfinite(e.value) || !std::isfinite(e.subject_value) || !std::isfinite(e.permanent_harm) ||
        !std::isfinite(e.bleed_rate)) {
      return "a reward event of pawn " + std::to_string(e.pawn) + " at tick " + std::to_string(e.tick) +
             " with a value that is not finite";
    }
  }
  return {};
}

// The attack option's target kind: an enemy row, a structure row or a cell
// row (limits.hpp's target slots).
const char* attack_target_kind(int target_slot) {
  if (target_slot < env::kMaxEnemies) return "pawn";
  if (target_slot < env::kMaxEnemies + env::kMaxStructureTargets) return "structure";
  return "cell";
}

void count_action(const env::Env& env, const env::DecisionRequest& d, const env::Action& action,
                  const env::ResolvedAction& resolved, PolicyActionCounts& counts) {
  ++counts.kinds[std::string(env::action_kind_name(action.kind))];
  const env::ObservationSchema& s = env.schema();
  if (action.kind == env::ActionKind::Attack) {
    const int verb_slot = action.argument % s.verb_slots;
    const int target_slot = action.argument / s.verb_slots;
    ++counts.attacks[std::string(env::verb_slot_name(s, verb_slot)) + " " + attack_target_kind(target_slot)];
  } else if (action.kind == env::ActionKind::UseAbility) {
    // A drafted order's or a pick-up's def reads its target: it counts by
    // its kind.
    std::string name(env::usable_kind_name(resolved.usable.kind));
    if (!env::usable_def_reads_target(resolved.usable.kind)) {
      const Pawn& pawn = *as_pawn(*env.simulation().world().find(d.pawn));
      name += " " + env::usable_def_name(pawn, resolved.usable);
    }
    ++counts.uses[name];
  }
}

}  // namespace

void PolicyActionCounts::add(const PolicyActionCounts& other) {
  for (const auto& [name, count] : other.kinds) kinds[name] += count;
  for (const auto& [name, count] : other.attacks) attacks[name] += count;
  for (const auto& [name, count] : other.uses) uses[name] += count;
}

env::EnvConfig policy_soak_config(const scenario::ScenarioSpec& spec, const std::filesystem::path& data_dir,
                                  PolicySchema schema) {
  env::EnvConfig config;
  config.pack_set = spec.pack_set;
  config.scenario = spec;
  config.data_dir = data_dir;
  const bool ce = spec.pack_set.ruleset == Ruleset::CombatExtended;
  switch (schema) {
    case PolicySchema::Base: break;
    case PolicySchema::OptIn: config.observation_schema = ce ? "v4_ce" : "v4"; break;
    case PolicySchema::Power: config.observation_schema = ce ? "v4_ce_power" : "v4_power"; break;
    case PolicySchema::Space: config.observation_schema = ce ? "v4_ce_space" : "v4_space"; break;
    case PolicySchema::Mount: config.observation_schema = ce ? "v4_ce_mount" : "v4_mount"; break;
    case PolicySchema::Gear: config.observation_schema = ce ? "v4_ce_gear" : "v4_gear"; break;
    case PolicySchema::Dlc: config.observation_schema = ce ? "v4_ce_dlc" : "v4_dlc"; break;
  }
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    env::TeamConfig team;
    team.control = scenario::is_manhunter_team(spec.teams[t]) ? "vanilla" : "policy";
    config.teams.push_back(team);
  }
  return config;
}

void play_policy_fight(const std::shared_ptr<const DataPack>& pack, const env::EnvConfig& config,
                       std::uint64_t seed, bool hash_steps, PolicyFight& fight, bool check_path_requests) {
  fight = PolicyFight{};
  env::Env env(pack, config);
  const env::Env& view = env;
  const env::ObservationSchema& s = env.schema();
  const auto slots = static_cast<std::size_t>(env.max_decisions());
  const auto feature_size = static_cast<std::size_t>(s.feature_size);
  const auto token_size = static_cast<std::size_t>(s.token_mask_size);
  const auto mask_size = static_cast<std::size_t>(s.action_mask_size);
  std::vector<float> features(feature_size * slots);
  std::vector<std::uint8_t> token_mask(token_size * slots);
  std::vector<std::uint8_t> action_mask(mask_size * slots);
  const env::DecisionBuffers buffers{features, token_mask, action_mask};

  Fnv1a64 digest;
  SeededRand rand(static_cast<std::int32_t>(seed));
  const env::StepResult* result = &env.reset(seed, buffers);
  try {
    int next_check = scenario::kStateCheckInterval;
    scenario::PathRequestCheck path_requests;
    std::vector<env::Action> actions;
    while (true) {
      fight.command_errors.insert(fight.command_errors.end(), result->command_errors.begin(),
                                  result->command_errors.end());
      const int tick = result->tick;
      fight.ticks = tick;
      fight.outcome = result->outcome;
      if (hash_steps && (!s.holds(10) || !result->decisions.empty() ||
                          result->outcome.state != env::EpisodeState::Running)) {
        digest.u64(view.simulation().state_hash());
      }
      if (const std::string fault = reward_fault(result->rewards); !fault.empty()) fight.invalid.push_back(fault);
      if (tick >= next_check) {
        scenario::check_state(view.simulation());
        next_check = (tick / scenario::kStateCheckInterval + 1) * scenario::kStateCheckInterval;
      }
      if (result->outcome.state != env::EpisodeState::Running) break;
      actions.clear();
      for (const env::DecisionRequest& d : result->decisions) {
        const auto slot = static_cast<std::size_t>(d.slot);
        const std::span<const float> observed(features.data() + slot * feature_size, feature_size);
        const std::span<const std::uint8_t> tokens(token_mask.data() + slot * token_size, token_size);
        const std::span<const std::uint8_t> mask(action_mask.data() + slot * mask_size, mask_size);
        const std::string where = " at tick " + std::to_string(tick) + " for pawn " + std::to_string(d.pawn);
        if (hash_steps && s.holds(10)) {
          digest.i32(d.pawn);
          for (const float feature : observed) digest.f32(feature);
          digest.bytes(tokens.data(), tokens.size_bytes());
          digest.bytes(mask.data(), mask.size_bytes());
        }
        if (!finite(observed)) fight.invalid.push_back("an observation feature that is not finite" + where);
        // A faulty mask is answered with Continue, which leaves nothing to
        // draw from it; a mask without Continue ends the fight below.
        env::Action action;
        const std::string fault = mask_fault(tokens, mask, s);
        if (fault.empty()) {
          action = env::sample_legal_action(rand, mask, s);
        } else {
          fight.invalid.push_back(fault + where);
        }
        env::ResolvedAction resolved;
        try {
          resolved = env.resolve(d.slot, action);
        } catch (const std::invalid_argument& refusal) {
          if (fault.empty()) {
            fight.invalid.push_back(std::string("the Env refuses an action its mask allows (") + refusal.what() + ")" +
                                    where);
          }
          return;
        }
        count_action(view, d, action, resolved, fight.actions);
        actions.push_back(action);
      }
      fight.decisions += static_cast<std::int64_t>(actions.size());
      if (check_path_requests) {
        result = &env.step(actions, buffers, 1);
        if (result->ticks_run != 0) path_requests.after_tick(view.simulation());
      } else {
        result = &env.step(actions, buffers);
      }
      ++fight.steps;
    }
    scenario::check_state(view.simulation());
  } catch (...) {
    // The tick the fight threw at.
    fight.ticks = view.simulation().world().tick();
    throw;
  }
  fight.state_digest = hash_steps ? digest.value() : 0;
}

std::string policy_outcome_label(const env::Outcome& outcome, const std::vector<std::string>& team_factions) {
  std::string winners;
  for (std::size_t t = 0; t < outcome.teams.size(); ++t) {
    if (outcome.teams[t] != env::TeamResult::Win) continue;
    if (!winners.empty()) winners += "+";
    winners += t < team_factions.size() ? team_factions[t] : "team " + std::to_string(t);
  }
  const std::string reason(env::end_reason_name(outcome.reason));
  return (winners.empty() ? std::string("no winner") : winners + " win") + " by " + reason;
}

}  // namespace rwsim::tools
