#pragma once

// The replay dump (app rwsim_replay_dump): an rwsim-replay-4 replay as text
// for debugging without Python. The header (pack, seed, scenario, run
// options, map, teams with their participants, the things at the start by
// type, the reward event count and the outcome), then each frame in the
// tick window as a summary line (its event counts by type) followed by one
// line per event. With pawns given, a frame keeps the events that concern
// one of them: its state, its decisions, the shots it fired and their
// impacts, damage it dealt, took or wore, blows and beams it struck or took,
// explosions (with their cells) and fires (with their sizes) it caused or
// that burn on it, its death and a death it caused, its spawn and despawn,
// the abilities it cast or was the target of, its flights and timed effects;
// a selected turret's or shield's state.

#include <climits>
#include <ostream>
#include <string>
#include <vector>

#include "rwsim/env/replay.hpp"

namespace rwsim::tools {

struct ReplayDumpOptions {
  // The frames from `from` to `to`, both included.
  int from = INT_MIN;
  int to = INT_MAX;
  // Keep only the events concerning these pawns (all when empty).
  std::vector<ThingId> pawns;
  // The frame summary lines without the events.
  bool summary_only = false;
};

// One event as its dump line, without the indent ("shot 41 Bullet_Revolver
// by 12 at 13 from (10.5, 20.5) to (30.5, 20.5) in 9 ticks").
std::string format_replay_event(const env::ReplayEvent& event);

void dump_replay(const env::Replay& replay, const ReplayDumpOptions& options, std::ostream& out);

}  // namespace rwsim::tools
