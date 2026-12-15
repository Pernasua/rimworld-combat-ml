#pragma once

// The training environment (the env brief's "Env API"; DESIGN.md "The
// brain" and "Training"): one fight built from a scenario, its participants
// under the vanilla AI, the policy or scripted bots, decision points with the
// tier's knobs, observations and action masks written into the caller's flat
// buffers, raw reward events and the outcome.
//
// reset(seed) builds the scenario (scenario's make_simulation with the
// external control insert), fills the EpisodeView from the ScenarioInstance
// and the config, drafts the controlled colonists, and returns the first
// decisions. step(actions) applies the actions of the pending decisions,
// then runs Simulation::tick until a policy pawn must decide, the episode
// ends, or max_ticks ticks have run (max_ticks 1 runs one tick, also when no
// team has a policy); bot pawns decide inside step. Each returned decision
// names its pawn and the buffer slot holding its observation (slot k at
// k * schema size in each buffer).
//
// Turn order: the pawns due on a tick decide in rounds. Each round takes the
// next pawn of every team's shuffled order (decision.hpp), builds the policy
// pawns' observations and the bots' choices from the same state, then applies
// them all, so each team sees what its earlier pawns chose that tick and the
// teams decide independently. A step returns at most one decision per team
// (max_decisions slots).
//
// Policy actions pass the tier's execution noise, then its switch friction,
// before they set the intent; bots get the decision timing (events, reaction
// delay, floor) but no noise or friction. A Use ability leaves the intent as
// it is: the Env orders the use through the usable's use entry point
// (usable.hpp), the pawn runs it as one job and returns to its intent
// (switch friction does not apply to it, and it is no intent change). Determinism: the same config, seed
// and actions give the same state_hash() tick for tick and the same buffers.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/env/bots.hpp"
#include "rwsim/env/control_table.hpp"
#include "rwsim/env/decision.hpp"
#include "rwsim/env/env_config.hpp"
#include "rwsim/env/episode.hpp"
#include "rwsim/env/external_control.hpp"
#include "rwsim/env/observation.hpp"
#include "rwsim/env/observation_log.hpp"
#include "rwsim/env/outcome.hpp"
#include "rwsim/env/replay.hpp"
#include "rwsim/env/reward.hpp"
#include "rwsim/env/stats.hpp"
#include "rwsim/env/tier.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/scenario/scenario_spec.hpp"

namespace rwsim {
class DataPack;
}

namespace rwsim::env {

inline constexpr int kUnlimitedTicks = std::numeric_limits<int>::max();

// A pawn the policy must decide for, and the buffer slot of its observation.
struct DecisionRequest {
  ThingId pawn = kNoThing;
  int team = -1;
  int slot = -1;
};

// Why a pawn will decide: a decision event at the tick (decision.hpp). It
// reaches the pawn the tier's reaction_ticks later.
struct DecisionEventRecord {
  int tick = 0;
  ThingId pawn = kNoThing;
  DecisionEvent event = DecisionEvent::Arrived;
};

// A policy's or bot's command the Env applied that raised the game's
// NullReferenceException (GameNullReference): the tick, its pawn, what it
// ordered (the intent's kind, "idle", "move" or "attack", or the use's usable
// kind, usable.hpp's usable_kind_name) and the exception's message. The Env
// treats it as the game's UI treats an exception out of a player's command:
// what the command did stays, and the step goes on.
struct CommandError {
  int tick = 0;
  ThingId pawn = kNoThing;
  std::string command;
  std::string exception;
  friend bool operator==(const CommandError&, const CommandError&) = default;
};

struct StepResult {
  // The world's tick after the step, and the ticks the step ran.
  int tick = 0;
  int ticks_run = 0;
  // The policy pawns due now, at most one per team, in team order.
  std::vector<DecisionRequest> decisions;
  // Every participant's reward events since the last step, in the order
  // they happened.
  std::vector<RewardEvent> rewards;
  // Participants that became inactive (downed, dead, gone) or active again
  // (got up) since the last step, in the order it happened.
  std::vector<ThingId> became_inactive;
  std::vector<ThingId> became_active;
  // The decision events since the last step, in the order they happened.
  std::vector<DecisionEventRecord> decision_events;
  // The commands applied since the last step that raised the game's
  // NullReferenceException, in the order they were applied.
  std::vector<CommandError> command_errors;
  // The episode state, how it ended and each team's result.
  Outcome outcome;
};

// The caller's observation buffers: max_decisions() slots of the schema's
// feature, token mask and action mask sizes, slot after slot.
struct DecisionBuffers {
  std::span<float> features;
  std::span<std::uint8_t> token_mask;
  std::span<std::uint8_t> action_mask;
};

class Env {
 public:
  // Throws std::invalid_argument for a config whose pack set (its ruleset and
  // mod packs) is not the pack's, a scenario that names another pack set than
  // the config, an observation schema of another ruleset or no schema's
  // name, a squad control that names no known bot or kind, or more team
  // configs than teams.
  Env(std::shared_ptr<const DataPack> pack, EnvConfig config);
  ~Env();
  Env(const Env&) = delete;
  Env& operator=(const Env&) = delete;

  // The schema the observations follow: the config's observation_schema
  // (v4, or v4_ce under Combat Extended), else the pack set ruleset's
  // (ObservationSchema::of: v2, or v3_ce under Combat Extended).
  const ObservationSchema& schema() const { return *schema_; }
  const EnvConfig& config() const { return config_; }
  // The buffer slots a step can fill: the teams with a policy squad (at
  // least 1).
  int max_decisions() const { return slots_; }

  // A new fight with the seed (the config's, else the scenario's
  // options.seed, when nullopt); throws std::invalid_argument for buffers
  // smaller than max_decisions() slots.
  const StepResult& reset(std::optional<std::uint64_t> seed, const DecisionBuffers& out);
  // One action per pending decision, in the order reset or the last step
  // returned them. Throws std::invalid_argument for a wrong action count or
  // an action the mask forbids, std::logic_error before reset or after the
  // episode ended.
  const StepResult& step(std::span<const Action> actions, const DecisionBuffers& out, int max_ticks = kUnlimitedTicks);
  // What an action of the pending decision in the slot stands for, read from
  // the slot's observation as step reads it (ObservationBuilder::resolve): a
  // Move's cell, an Attack's target, verb and aim mode, a Use ability's
  // usable, target and destination. Throws std::invalid_argument for a slot
  // outside max_decisions() and for an action the slot's mask forbids. For a
  // tool that records what a policy chose (the policy soak); it changes
  // nothing.
  ResolvedAction resolve(int slot, const Action& action) const;

  // The participant's observation now, into one slot's buffers, outside the
  // decision schedule: the bootstrap observation of a truncated rollout, or a
  // tool's view. Throws std::invalid_argument for a pawn that takes no part or
  // is not on the map.
  void observe(ThingId pawn, const ObservationBuffers& out);

  // Turns the replay and the observation log on or off from the next reset
  // (EnvConfig::record_replay, record_observations).
  void set_recording(bool replay, bool observations);
  // The fight so far as an rwsim-replay-2 replay and the policy decisions as
  // an rwsim-obs-1 log; null when the episode is not recorded.
  const Replay* replay() const { return replay_ != nullptr ? &replay_->replay() : nullptr; }
  const ObservationLog* observation_log() const { return observation_log_.get(); }
  // The episode's measures so far (stats.hpp).
  const EpisodeStats& stats() const { return stats_; }

  bool started() const { return sim_ != nullptr; }
  const game::Simulation& simulation() const { return *sim_; }
  // Tests and tools reach the live fight through it (fixtures that down a
  // pawn through health); a change made here is not an action. Taking it
  // clears the observation cache, since the caller may change the world in
  // ways no event reports.
  game::Simulation& simulation();
  // The work the observations and bot senses share (observation_cache.hpp),
  // null when EnvConfig::observation_cache is off.
  const ObservationCache* observation_cache() const { return config_.observation_cache ? &cache_ : nullptr; }
  const scenario::ScenarioInstance& instance() const { return instance_; }
  const EpisodeView& episode() const { return episode_; }
  const ControlTable& control() const { return table_; }
  const ExternalController& controller() const { return controller_; }
  const StepResult& last() const { return result_; }

 private:
  class Tap;
  struct Member;
  struct Pending;

  void build_episode();
  // The control table's entries for the instance's participants (the pawns
  // made and placed, at the reset cells the leashes keep).
  void fill_control_table(const World& world, const scenario::ScenarioInstance& instance);
  void refresh_episode();
  void after_tick();
  void collect_due();
  // Forms the next round of the current tick; returns whether one was formed.
  bool next_round(const DecisionBuffers& out);
  void apply_round(std::span<const Action> actions);
  // Applies one command of a decision; one that raises the game's
  // NullReferenceException is recorded (CommandError) and the round goes on.
  void run_command(const Member& member, std::string_view command, const std::function<void()>& apply);
  void apply_intent(Member& member, const PawnIntent& intent, bool policy, std::optional<AimMode> aim_mode);
  void run(const DecisionBuffers& out, int max_ticks);
  void end_episode(const Outcome& outcome);
  void notify(int member, DecisionEvent event);
  void refresh_manning(Member& member);
  void count_damage(const World& world, const Thing& victim, const DamageInfo& dinfo, float total);
  void notify_enemies_of(const Thing& pawn, DecisionEvent event);
  void note_incoming_fire();
  void note_activity(int tick);
  bool can_decide(const Member& member) const;
  int member_of(ThingId id) const;
  void check_buffers(const DecisionBuffers& out) const;
  ObservationCache* cache() { return config_.observation_cache ? &cache_ : nullptr; }

  std::shared_ptr<const DataPack> pack_;
  EnvConfig config_;
  const ObservationSchema* schema_ = nullptr;
  int slots_ = 1;
  // The policy team of each slot, and the slot of each team (-1 for none).
  std::vector<int> slot_team_;
  std::vector<int> team_slot_;
  ControlTable table_;
  ExternalController controller_;
  std::unique_ptr<Tap> tap_;
  std::unique_ptr<game::Simulation> sim_;
  scenario::ScenarioInstance instance_;
  EpisodeView episode_;
  std::vector<FactionId> team_factions_;
  std::vector<std::vector<LordId>> team_lords_;
  std::vector<Member> members_;
  std::vector<int> member_index_;
  // A bot instance per team and bot name.
  std::vector<std::vector<std::pair<std::string, std::unique_ptr<Bot>>>> bots_;
  DecisionScheduler scheduler_;
  RewardTracker rewards_;
  std::vector<ObservationBuilder> builders_;
  ObservationBuilder observer_;
  // Cleared at each reset; the tap invalidates its per-state partition.
  ObservationCache cache_;
  // The pawns due this tick per team, in turn order, and how far each has
  // gone.
  std::vector<std::vector<int>> due_;
  std::vector<std::size_t> due_pos_;
  std::vector<Pending> pending_;
  // Landed fused explosives and lit wicks the game warned pawns of, and the
  // participants each has already concerned.
  std::vector<std::pair<ThingId, std::vector<int>>> hazards_;
  // Members whose path failed during the tick.
  std::vector<int> path_failures_;
  // Projectiles spawned since the last check; their launch fills their
  // target after the spawn (note_incoming_fire reads them).
  std::vector<ThingId> launched_;
  Outcome outcome_;
  int last_activity_tick_ = 0;
  StepResult result_;
  EpisodeStats stats_;
  std::unique_ptr<ReplayRecorder> replay_;
  std::unique_ptr<ObservationLog> observation_log_;
};

}  // namespace rwsim::env
