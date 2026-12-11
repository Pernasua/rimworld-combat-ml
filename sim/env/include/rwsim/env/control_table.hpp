#pragma once

// The control table (DESIGN.md "Teams and squads"; the env brief's "Control
// table", review finding 3): who controls each participant (the game's own
// AI, the policy or a scripted bot), whether the brain takes over the pawn
// now, keyed by its lord duty, and where it may go. The game's Lords keep the
// strategy: the brain fights inside the current duty and leaves every other
// duty to the game.
//
// | Duty                                   | The brain                                             |
// | AssaultColony, HuntEnemiesIndividual,  | takes over, anywhere                                  |
// |   HuntDownColonists                    |                                                       |
// | Defend, DefendBase                     | takes over within duty.radius of duty.focus           |
// | Escort                                 | takes over within duty.radius of the escortee         |
// | the exit duties and every other duty   | leaves the pawn to the game (exit, flight, idling)    |
// | no lord, player faction                | takes over within the leash: leash_radius of the      |
// |   (drafted colonists)                  |   pawn's cell at reset, no limit for a radius of 0    |
// | no lord, any other faction             | leaves the pawn to the game                           |
//
// LordToil_Stage gives Defend at the staging cell with radius 28 and
// LordToil_DefendPoint Defend at its point with the kind's defendPointRadius
// or 28, so a staging or defending squad fights inside those circles. Above
// the table, the nodes the Humanlike tree runs before the insert (downed,
// burning, critical mental states, the melee reaction, the other mental
// states) always win, and so does a player order, current or queued.

#include <optional>
#include <string>
#include <vector>

#include "rwsim/env/episode.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {
class World;
struct Pawn;
}  // namespace rwsim

namespace rwsim::env {

struct ControlEntry {
  ThingId pawn = kNoThing;
  int team = -1;
  ControllerKind controller = ControllerKind::Vanilla;
  // The bot's name for a bot controller.
  std::string bot;
  // A player pawn's leash: the cell it stood on at reset and the team's
  // radius (0: no leash).
  Cell leash_anchor = Cell::invalid();
  float leash_radius = 0.0f;
  // Intent bookkeeping: the tick the intent last changed (-1 before the
  // first), whether it failed (it then holds as a wait until the pawn next
  // decides, never retrying by itself) and the load id of the job
  // JobGiver_ExternalIntent last issued that was current at the last refresh
  // (-1 when the pawn runs another node's job).
  int intent_tick = -1;
  bool intent_failed = false;
  int intent_job = -1;
  // The env has turned the failure into a decision event.
  bool failure_noticed = false;
  bool supports_manning = false;

  bool external() const { return controller != ControllerKind::Vanilla; }
};

// The table's answer for a pawn now: whether the brain drives it and the
// cells it may move to.
struct DutyControl {
  bool controlled = false;
  std::optional<AllowedArea> allowed_area;
};

// The row of the table for the pawn's lord duty, or the lordless rows. Reads
// only.
DutyControl duty_control(const World& world, const Pawn& pawn, const ControlEntry& entry);

class ControlTable {
 public:
  void clear();
  // Adds a participant; throws std::invalid_argument for a pawn already in
  // the table.
  ControlEntry& add(ControlEntry entry);
  ControlEntry* find(ThingId pawn);
  const ControlEntry* find(ThingId pawn) const;
  std::vector<ControlEntry>& entries() { return entries_; }
  const std::vector<ControlEntry>& entries() const { return entries_; }

  // ThinkNode_ConditionalExternallyControlled: the policy or a bot controls
  // the pawn, the table gives its duty to the brain, and neither its current
  // job nor a queued one is playerForced.
  bool externally_controlled(const World& world, const Pawn& pawn) const;
  // externally_controlled but for the current job: the order the pawn runs
  // holds it from the think tree, but its controller still gives the next
  // one (schema v12's gear jobs, decision.hpp).
  bool controlled_but_for_current_job(const World& world, const Pawn& pawn) const;

 private:
  std::vector<ControlEntry> entries_;
  // The entry index of each ThingId, -1 for none.
  std::vector<int> index_;
};

}  // namespace rwsim::env
