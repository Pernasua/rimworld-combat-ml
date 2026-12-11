#pragma once

// Decision points and turn order (DESIGN.md "When a pawn decides"; the env
// brief's "Decision points and turn order"). A pawn under the policy or a bot
// decides when something happens to it and otherwise at least every
// kDecisionFloorTicks:
//   - it arrived (Pawn_PathFollower.PatherArrived) or its path failed;
//   - its intent failed (external_control.hpp);
//   - its burst ended: its stance went from Stance_Cooldown to Stance_Mobile;
//   - it was hit: damage that harms health dealt it something;
//   - its intent's target went down, died or left the map;
//   - an enemy entered or left the map;
//   - its squad's plan changed: its lord moved to another toil;
//   - an effect on it started or ended: a hediff came or went;
//   - one of its usables became ready: a covered ability's cooldown ended
//     (Ability.OnCooldown went false; its charges come back with it);
//   - a melee threat appeared (Pawn_MindState.meleeThreat changed);
//   - a hazard appeared near it: a dangerous exploder the game warned it of
//     (GenExplosion.NotifyNearbyPawnsOfDangerousExplosive), a landed fused
//     explosive or lit wick it came within the blast radius plus
//     kHazardNearCells of, or a fire that started within kHazardNearCells;
//   - it got up after being downed;
//   - in schema v12, its gear job (a Wear or an outfit swap it was ordered)
//     ended, done or failed; the pawn decides at once. The job is a player's
//     order, which holds other pawns from their controller until it ends;
//     a pawn suiting up still decides, on events alone (no floor, and its
//     arrival is none), so a hit or a melee threat lets it drop the job for
//     a new order while Continue keeps it.
// Events reach the pawn the tier's reaction_ticks later: an event during tick
// t is due once tick t + reaction_ticks has run. Decisions are collected
// after each Simulation::tick; a pawn that is downed, dead, despawned or not
// under external control now (control_table.hpp) never decides, and its
// pending events are dropped.
//
// Teams decide independently. Within a team the pawns due on a tick take
// turns in an order shuffled from world.rand(rng_purpose::kEnvTurnOrder,
// ThingId{0}, team) (rng_purposes.hpp), each seeing the intents its
// teammates chose earlier that tick. The tier's execution_noise and
// min_switch_ticks then shape the policy's chosen action
// (apply_execution_noise, switch_refused).

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/env/mask.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {
class World;
struct Building;
struct Pawn;
}

namespace rwsim::env {

// DESIGN.md's floor: at least every 30 ticks since the last decision.
inline constexpr int kDecisionFloorTicks = 30;
// A landed explosive or a fire this many cells beyond its blast radius (0
// for fire) concerns the pawn.
inline constexpr int kHazardNearCells = 3;

enum class DecisionEvent : std::uint8_t {
  Arrived,
  PathFailed,
  IntentFailed,
  BurstEnded,
  Hit,
  TargetDown,
  EnemyEntered,
  EnemyLeft,
  PlanChanged,
  EffectChanged,
  MeleeThreat,
  Hazard,
  GotUp,
  AbilityReady,
  TurretFired,
  TurretReloading,
  TurretThreat,
  TurretDamaged,
  TurretLost,
  GearDone,
};
std::string_view decision_event_name(DecisionEvent event);
bool turret_crew_threatened(const World& world, const Pawn& crew, const Building& turret);

// When each participant slot decides next: the floor since its last decision
// or the earliest event that has reached it.
class DecisionScheduler {
 public:
  // Slots that have never decided are due at once.
  void reset(int slots);
  // An event at the tick reaches the slot reaction_ticks later.
  void notify(int slot, int tick, int reaction_ticks);
  bool due(int slot, int tick, int floor_ticks = kDecisionFloorTicks) const;
  // The slot decided at the tick: the events that reached it are used.
  // Returns the tick of the earliest of them, -1 when none had (a decision
  // at the floor).
  int decided(int slot, int tick);
  // The slot's pawn cannot decide (downed, dead, gone, released): its
  // pending events are dropped. The floor counts from its last decision.
  void drop_events(int slot);

 private:
  struct Slot {
    int last = -1;
    // The ticks pending events reach the pawn, ascending, each once, with
    // the tick of the earliest event arriving then.
    std::vector<std::pair<int, int>> arrivals;
  };
  std::vector<Slot> slots_;
};

// Shuffles the deciding pawns of a team in place (Fisher-Yates over
// world.rand(rng_purpose::kEnvTurnOrder, ThingId{0}, team) at the world's
// tick); the input order is the team's participant order.
void shuffle_turn_order(const World& world, int team, std::vector<int>& order);

// Execution: with the chance (Rand.Chance on world.rand(
// rng_purpose::kEnvExecutionNoise, pawn) at the world's tick), the chosen
// action is replaced by one drawn uniformly from every legal action of the
// mask (Continue, Idle, each Move row, each Attack option, in that order).
// A Use ability is never drawn: the noise models a sloppy move or shot, and
// a drawn use would spend a usable the policy did not choose; a chosen use
// that the noise replaces does not happen.
Action apply_execution_noise(const World& world, ThingId pawn, float noise, const ActionMask& mask, Action chosen);

// Discipline: a new intent within min_switch_ticks of the last change is
// refused and Continue applies.
constexpr bool switch_refused(int min_switch_ticks, int intent_tick, int tick) {
  return intent_tick >= 0 && tick - intent_tick < min_switch_ticks;
}

}  // namespace rwsim::env
