#pragma once

// External control (the env brief's "Control"; DESIGN.md "In the real game",
// the Hook bullet; SIM-BUILD-PLAYBOOK Override 2): the policy and the
// scripted bots drive their pawns through the game's own plug-in mechanism, a
// think tree inserted at the Humanlike_PostMentalState tag, so the nodes above
// it (downed, burning, critical mental states, the close melee reaction, the
// other mental states) and the constant tree's FleePotentialExplosion keep
// their precedence, and the queued job, drafted order and lord duty nodes
// below it run only when the insert gives nothing. Vanilla participants have
// no entry and run the game's trees.
//
// The insert is ThinkNode_ConditionalExternallyControlled (the control
// table's externally_controlled) over a priority list of the duty's own
// combat drug step and JobGiver_ExternalIntent:
//   - The drug step, for a bot's pawn, is the first
//     JobGiver_TakeCombatEnhancingDrug of the pawn's duty's think tree in the
//     pack, built through ai's make_think_node with the duty's settings
//     (onlyIfInDanger false for AssaultColony, true for Defend). A duty
//     without one, and a drafted colonist, get no step. A policy pawn gets
//     none: it takes its carried combat drugs when it chooses, through Use
//     ability (usable.hpp), while a vanilla participant keeps its duty's
//     own step in the game's trees.
//   - JobGiver_ExternalIntent turns the pawn's intent (ai's PawnIntent, which
//     the controller records through ai's set_intent) into the job the game
//     would use:
//       Idle: Wait_Combat; JobDriver_Wait.CheckForAutoAttack does nothing for
//         an Idle intent, so the pawn waits without attacking.
//       Move(cell): the Goto JobGiver_AIFightEnemy makes for its cast
//         position (Jog, no pawn collision, no door or fence bashing); a pawn
//         on the cell gets Wait_Combat and holds there.
//       Attack(target, verb): the job Verb.OrderForceTarget builds, without
//         playerForced (AttackStatic with the verb, a frag grenade's
//         included, or AttackMelee for a melee verb).
//     Every intent job has expiryInterval kIntentJobExpiryTicks with
//     checkOverrideOnExpire, so the expiry check runs the tree again and a
//     duty change or a higher node takes over within it.
//   - An intent that cannot run is marked failed and gives Wait_Combat until
//     the pawn next decides: an Attack on a target that is gone, dead or
//     downed or whose verb is no longer available, an attack the game's order
//     would refuse, a Move or melee Attack whose path failed. A pawn with no
//     intent yet waits the same way. A failed intent never retries by itself.

#include <memory>
#include <vector>

#include "rwsim/ai/ai_state.hpp"
#include "rwsim/ai/think_tree.hpp"
#include "rwsim/env/control_table.hpp"

namespace rwsim {
class DataPack;
class World;
struct AiContext;
struct Pawn;
}  // namespace rwsim

namespace rwsim::env {

// The expiry of every intent job (the game adapter uses the same constant).
inline constexpr int kIntentJobExpiryTicks = 30;

class ExternalController {
 public:
  // Builds the insert; the controller reads the table for its whole life,
  // which must outlast every Simulation built with the insert.
  ExternalController(const DataPack& pack, ControlTable& table);
  ExternalController(const ExternalController&) = delete;
  ExternalController& operator=(const ExternalController&) = delete;

  // The tree for SimulationSettings::think_tree_inserts.
  const ThinkTreeInsert& insert() const { return insert_; }
  // JobGiver_ExternalIntent, the source node of every intent job.
  const ThinkNode& intent_giver() const { return *giver_; }
  // Whether the pawn's current job came from JobGiver_ExternalIntent.
  bool runs_intent_job(const Pawn& pawn) const;
  // Whether the pawn's current job came from a node of the insert:
  // JobGiver_ExternalIntent or its duty's combat drug step.
  bool runs_insert_job(const Pawn& pawn) const;

  // A new intent for a controlled pawn, following Pawn_JobTracker:
  //   - an intent equal to the current one that has not failed changes
  //     nothing, as TryTakeOrderedJob keeps a job that JobIsSameAs the
  //     current one;
  //   - otherwise the intent is recorded (ai's set_intent), its failure
  //     cleared, and, when the current job is an intent job,
  //     end_current_job(InterruptForced) cleans it up (CancelBusyStanceSoft
  //     ends only a warmup, never a burst or cooldown) and the tree starts the
  //     new intent's job at once. A current job from another node (a melee
  //     reaction, a drug, a flight, the tracker's own waits) runs on and the
  //     intent starts when it ends, as the tree would start it.
  // A player-faction pawn that is not drafted is drafted first (ai's
  // set_drafted), as a player would. Returns whether the intent changed.
  // Throws std::invalid_argument for a pawn without an external entry or a
  // Native intent.
  bool set_intent(World& world, AiContext& ctx, Pawn& pawn, const PawnIntent& intent);
  // Marks the pawn's intent failed (the env's checks after a tick: a path
  // failure, a target that went down or away) and, when the pawn runs the
  // intent's job, ends it (InterruptForced) so the tree gives the wait at
  // once; returns whether it was not failed before.
  bool fail_intent(World& world, AiContext& ctx, Pawn& pawn);
  // Hands a pawn whose duty left the brain back to the game's AI: its
  // intent becomes Native.
  void release(World& world, AiContext& ctx, Pawn& pawn);

  ControlTable& table() { return table_; }
  const ControlTable& table() const { return table_; }

 private:
  ControlTable& table_;
  ThinkTreeInsert insert_;
  const ThinkNode* giver_ = nullptr;
  // The drug step's JobGiver_TakeCombatEnhancingDrug of each duty.
  std::vector<const ThinkNode*> drug_givers_;
};

}  // namespace rwsim::env
