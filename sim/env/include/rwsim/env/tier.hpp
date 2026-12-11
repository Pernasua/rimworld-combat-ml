#pragma once

// Difficulty tiers (DESIGN.md "Difficulty tiers"; SIM-BUILD-PLAYBOOK Override
// 1): human-like limits on the one strong brain. Awareness is the same on
// every tier (full map awareness): a tier limits how many enemies and cells
// the brain considers and how fast and how cleanly it acts, never what it can
// know. Every value is a guess to tune on the measured ladder in phase 9.
//
// The observation builder applies max_enemies, max_candidates and
// see_intents; the decision scheduler applies reaction_ticks,
// execution_noise and min_switch_ticks. see_plans gates squad plans, which
// arrive with the squad plan head (phase 5): v1 observations carry none.

#include <string_view>

#include "rwsim/env/limits.hpp"

namespace rwsim::env {

struct TierSettings {
  // Reaction: ticks between an event and the first decision that can use it.
  int reaction_ticks = 6;
  // Attention: how many enemies and candidate cells the pawn considers
  // (capped by kMaxEnemies and kMaxCandidates; row 0, the current cell,
  // always counts).
  int max_enemies = kMaxEnemies;
  int max_candidates = kMaxCandidates;
  // Coordination: whether teammates' intents and squad plans are visible.
  bool see_intents = true;
  bool see_plans = true;
  // Execution: the chance per decision that the chosen action is replaced by
  // a uniformly random legal one.
  float execution_noise = 0.02f;
  // Discipline: a new intent within this many ticks of the last change is
  // refused and Continue applies.
  int min_switch_ticks = 20;
  int decision_floor_ticks = 30;

  // The readable ladder, lowest first (the table's Low and High columns and
  // a step between). The default-constructed settings are high().
  static TierSettings low();
  static TierSettings medium();
  static TierSettings high();
  // Above the readable ladder: no reaction delay, no attention limits, no
  // execution noise, no switching friction.
  static TierSettings unshackled();

  friend bool operator==(const TierSettings&, const TierSettings&) = default;
};

// The preset of a name: "low", "medium", "high" or "unshackled"; throws
// std::invalid_argument for any other name.
TierSettings tier_preset(std::string_view name);

}  // namespace rwsim::env
