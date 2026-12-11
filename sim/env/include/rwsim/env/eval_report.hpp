#pragma once

// rwsim-eval-1 (docs/formats.md): an evaluation of controllers on one
// scenario. The scenario, the seeds, the team roles, the assault_only label,
// per episode the seed, whether the controllers swapped sides (the mirrored
// half of a paired evaluation), each team's controller identity, the
// outcome, the start tick and the measured stats (stats.hpp); then a summary
// derived from the episodes: the timeout rate, the mean length, the mean
// ticks to the first shot, and per controller its win rate with a Wilson 95
// percent interval overall and per team it played, the engagement measures
// (shots and damage per pawn minute) and the tier metrics (decisions per
// pawn, Continue rate, intent changes per pawn, mean reaction).
//
// eval_report_from_json checks the stored summary against the episodes.
// Older reports can use the former denominator that included undecided teams.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/env/outcome.hpp"
#include "rwsim/env/stats.hpp"

namespace rwsim::env {

class Env;

inline constexpr std::string_view kEvalReportFormat = "rwsim-eval-1";

struct EvalEpisode {
  std::uint64_t seed = 0;
  // The controllers swapped sides: the second ordering of a paired
  // evaluation.
  bool mirrored = false;
  // Per team, its controller's identity: "vanilla", "bot:<name>", or a
  // policy's name ("policy:<checkpoint>").
  std::vector<std::string> controllers;
  Outcome outcome;
  int start_tick = 0;
  EpisodeStats stats;
  friend bool operator==(const EvalEpisode&, const EvalEpisode&) = default;
};

struct EvalReport {
  // The scenario's rwsim-scenario-1 document.
  Json scenario;
  // Per team: attacker, defender or skirmisher.
  std::vector<std::string> team_roles;
  // A raid: its kidnap, theft and sapper branches are deferred (outcome.hpp),
  // so every raid is an assault.
  bool assault_only = false;
  std::vector<std::uint64_t> seeds;
  std::vector<EvalEpisode> episodes;
  friend bool operator==(const EvalReport&, const EvalReport&) = default;
};

// Wins over decided results with the Wilson score interval at 95 percent
// (z = 1.959963984540054).
struct WinRate {
  int episodes = 0;
  int wins = 0;
  double rate = 0.0;
  double low = 0.0;
  double high = 0.0;
};
WinRate win_rate(int wins, int episodes);

struct ControllerSummary {
  std::string controller;
  WinRate overall;
  // Per team index, the episodes the controller played that team.
  std::vector<WinRate> by_team;
  double shots_per_pawn_minute = 0.0;
  double damage_per_pawn_minute = 0.0;
  double decisions_per_pawn = 0.0;
  double continue_rate = 0.0;
  double intent_changes_per_pawn = 0.0;
  double mean_reaction_ticks = 0.0;
};

struct EvalSummary {
  int episodes = 0;
  double timeout_rate = 0.0;
  double mean_length_ticks = 0.0;
  // Over the episodes with a shot.
  double mean_ticks_to_first_shot = 0.0;
  // In order of first appearance.
  std::vector<ControllerSummary> controllers;
};
EvalSummary summarize(const EvalReport& report);

// An episode's stats as the report writes them: one object per team.
Json episode_stats_json(const EpisodeStats& stats);

Json eval_report_to_json(const EvalReport& report);
// Throws std::invalid_argument for a value outside the format or a summary
// that disagrees with the episodes.
EvalReport eval_report_from_json(const Json& json);

// A report for the Env's scenario (reset at least once): the scenario, the
// team roles and the assault_only label, no episodes.
EvalReport eval_report_for(const Env& env);
// The Env's finished episode as a record.
EvalEpisode eval_episode(const Env& env, std::uint64_t seed, bool mirrored, std::vector<std::string> controllers);

}  // namespace rwsim::env
