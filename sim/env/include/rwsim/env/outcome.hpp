#pragma once

// How a fight ends (DESIGN.md "Reward"; the env brief's "Outcome, reward and
// episode end", review finding 4). Participants are the pawns spawned at
// reset. A participant is active while it is alive, not downed and on the
// map: spawned, or in flight over it (a jump's PawnFlyer holds it, off the
// map's grids, until it lands);
// it fights while it is active and not leaving: a lord in a leaving toil
// (LordToil_ExitMap and its subclasses, LordToil_PanicFlee) takes its pawns
// out of the fight, as does the PanicFlee mental state, and a pawn of a
// faction other than the player's that has no lord leaves the map (the
// control table leaves it to the game).
//   - Skirmish (no team defends): a team with no fighting pawn loses and the
//     others win; when every team is out on one tick, or at the timeout,
//     every team loses.
//   - Raid: the attackers win when no defender fights, or when one of their
//     lords leaves through Trigger_FractionColonyDamageTaken (the colony
//     damage that makes a real raid leave; ai's lord transition record names
//     the trigger). The defenders win when no attacker fights (every raid
//     lord out another way, or every raider inactive), and at the timeout, as
//     when a real raid gives up. An attacker win and a defender win on one
//     tick are a loss for both.
// The kidnap, theft and sapper branches are deferred in ai, so every raid is
// assault only. There is no draw: a mutual end is a loss for each team, as
// DESIGN.md scores a skirmish timeout.

#include <cstdint>
#include <string_view>
#include <vector>

#include "rwsim/env/episode.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {
class World;
struct AiContext;
struct Pawn;
}  // namespace rwsim

namespace rwsim::env {

enum class EpisodeState : std::uint8_t {
  Running,
  // An outcome is decided (the timeout included).
  Terminated,
  // EnvConfig::truncate_after_ticks ended the rollout first: no outcome, the
  // trainer bootstraps from its value.
  Truncated,
};
std::string_view episode_state_name(EpisodeState state);

enum class TeamResult : std::uint8_t { Undecided, Win, Loss };
std::string_view team_result_name(TeamResult result);

enum class EndReason : std::uint8_t {
  None,
  // A side has no fighting pawn left (downed, dead, gone or fleeing).
  Elimination,
  // An attacking lord left through Trigger_FractionColonyDamageTaken.
  ColonyDamage,
  Timeout,
  Truncated,
};
std::string_view end_reason_name(EndReason reason);

struct Outcome {
  EpisodeState state = EpisodeState::Running;
  EndReason reason = EndReason::None;
  int end_tick = -1;
  // Per team, in the episode's team order.
  std::vector<TeamResult> teams;
  friend bool operator==(const Outcome&, const Outcome&) = default;
};

// A fighter on the map, in flight or still recoverable from a devourer.
// A crawling attacker remains active. The Env requires a spawned pawn to act.
bool participant_active(const Pawn& pawn);
// Out of the fight while active: its lord leaves (exit or panic flight
// toil), it panics (MentalState_PanicFlee), or it is a lordless pawn of a
// faction other than the player's.
bool participant_leaving(const World& world, const AiContext& ctx, const Pawn& pawn);
// Active and not leaving, or waiting on automatic Death Refusal.
bool participant_fighting(const World& world, const AiContext& ctx, const Pawn& pawn);

// The lord toils that take a lord's pawns out of the fight.
bool leaving_toil(std::string_view toil_class);

// Judges the fight at the world's tick. team_lords lists, per team, the
// lords made for it at reset (ScenarioInstance squads' lords), which the
// colony damage rule reads; a lord removed since is looked up among the
// AiContext's removed lords. Returns Running until an end condition holds.
Outcome judge_outcome(const World& world, const AiContext& ctx, const EpisodeView& episode,
                      const std::vector<std::vector<LordId>>& team_lords, bool inactive_timeout = false);

}  // namespace rwsim::env
