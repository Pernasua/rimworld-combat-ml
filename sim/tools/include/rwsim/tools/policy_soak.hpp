#pragma once

// The policy soak (docs/soak.md, "The policy soak"; rwsim_soak --control
// policy): a soak fight played through the Env with every squad of every
// team under a seeded random legal policy, each to its episode outcome
// (env/outcome.hpp). Every decision is answered by env's sample_legal_action
// with the fight's own stream (SeededRand of the seed): a legal kind
// uniformly, Use ability among them, then a legal argument (a Move's
// candidate, an Attack's target and verb slot, a Use ability's row, first
// target and destination), so every kind and argument the mask allows is
// drawn in time.
//
// Besides what the fight throws, it looks for invalid masks:
//   - an action the mask allows that the Env refuses (Env::resolve's
//     std::invalid_argument, the check Env::step makes, which also finds a
//     dual-target row allowed without a destination; the fight stops there);
//   - a non-finite observation feature or reward event value;
//   - a token or action mask byte other than 0 and 1, an action mask without
//     Continue, or a kind it allows with no argument of that kind allowed (a
//     Move without a candidate, an Attack without an option, a Use ability
//     without a row with a first target);
// and, for a fight played twice (the runner's sample), a state hash that
// differs between the two. Like the vanilla soak it checks the state
// (scenario::check_state) every kStateCheckInterval ticks and at the end.

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "rwsim/env/env.hpp"
#include "rwsim/env/env_config.hpp"
#include "rwsim/env/outcome.hpp"
#include "rwsim/scenario/scenario_spec.hpp"

namespace rwsim {
class DataPack;
}

namespace rwsim::tools {

// What the policy drew, keyed by name: each action kind
// (env::action_kind_name); each Attack by verb slot (env::verb_slot_name)
// and target, "<verb slot> pawn", "<verb slot> structure" or "<verb slot>
// cell"; each Use ability by its usable, "<kind> <def>"
// (env::usable_kind_name and usable_def_name: "reload Gun_AssaultRifle",
// "switch_ammo Ammo_556x45mmNATO_AP", "pack Apparel_SmokepopBelt",
// "ability Skip", "drug GoJuice").
struct PolicyActionCounts {
  std::map<std::string, std::int64_t> kinds;
  std::map<std::string, std::int64_t> attacks;
  std::map<std::string, std::int64_t> uses;

  void add(const PolicyActionCounts& other);
};

struct PolicyFight {
  env::Outcome outcome;
  // The ticks the fight ran (its end tick).
  int ticks = 0;
  std::int64_t steps = 0;
  std::int64_t decisions = 0;
  PolicyActionCounts actions;
  // One line per invalid mask: what, the tick and the pawn.
  std::vector<std::string> invalid;
  // The commands that raised the game's NullReferenceException, which the
  // Env logged and went on from (env.hpp CommandError), in order.
  std::vector<env::CommandError> command_errors;
  // FNV-1a over the state hash after the reset and after each step; 0 unless
  // the fight was played with hash_steps.
  std::uint64_t state_digest = 0;
};

// The observation schema a policy soak's fights follow: the pack set
// ruleset's default, its v4 layout, or v4 with the power, space, mount or
// gear appends.
enum class PolicySchema : std::uint8_t { Base, OptIn, Power, Space, Mount, Gear, Dlc };

// The scenario's fights with every squad of every team under the policy, on
// the scenario's pack set, at the default (high) tier, through the
// observation cache (the Env's default), in the schema asked for.
env::EnvConfig policy_soak_config(const scenario::ScenarioSpec& spec, const std::filesystem::path& data_dir,
                                  PolicySchema schema = PolicySchema::Base);

// Plays the seed's fight to its outcome into fight, which it fills as the
// fight runs (after a throw it holds the fight up to its last step, and the
// tick it threw at).
// hash_steps folds the state hash after every step into state_digest (the
// runner's determinism sample). Throws what the Env and the simulation
// throw, and check_state's std::logic_error.
void play_policy_fight(const std::shared_ptr<const DataPack>& pack, const env::EnvConfig& config,
                       std::uint64_t seed, bool hash_steps, PolicyFight& fight, bool check_path_requests = false);

// The outcome as the soak's summary groups it: "<faction> win by <reason>"
// for each winning team ("+" between two), else "no winner by <reason>"
// (env::end_reason_name).
std::string policy_outcome_label(const env::Outcome& outcome, const std::vector<std::string>& team_factions);

}  // namespace rwsim::tools
