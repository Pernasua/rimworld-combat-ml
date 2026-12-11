#pragma once

// What a fight measured, per team (the env brief's engagement measures and
// the DESIGN.md "Difficulty tiers" metrics the env can measure now). The Env
// counts them as the fight runs, reading the game's tap; nothing here feeds
// back into the fight. The evaluation report (eval_report.hpp) aggregates
// them.

#include <cstdint>
#include <vector>

namespace rwsim::env {

struct TeamStats {
  int pawns = 0;
  // Shots and melee blows that hit, made by the team's pawns
  // (Verb.TryCastNextBurstShot after a TryCastShot that held; a missed or
  // dodged blow returns false), and the tick of the first (-1 for none).
  int shots = 0;
  int first_shot_tick = -1;
  // DamageResult.totalDamageDealt from the team's pawns to the pawns of
  // teams whose faction is hostile to the team's, and the reverse.
  float damage_dealt = 0.0f;
  float damage_taken = 0.0f;
  // The team's active participants summed over the ticks run: pawn ticks
  // (3600 make a pawn minute).
  std::int64_t active_pawn_ticks = 0;
  // Decisions of the team's policy and bot pawns, those that kept the
  // intent (Continue), and the intents set.
  int decisions = 0;
  int continues = 0;
  int intent_changes = 0;
  // Decisions an event caused, and the ticks from the earliest such event to
  // the decision, summed (the tier's reaction delay as measured).
  int reactions = 0;
  std::int64_t reaction_ticks = 0;

  friend bool operator==(const TeamStats&, const TeamStats&) = default;
};

struct EpisodeStats {
  // Per team in the episode's order.
  std::vector<TeamStats> teams;
  friend bool operator==(const EpisodeStats&, const EpisodeStats&) = default;
};

}  // namespace rwsim::env
