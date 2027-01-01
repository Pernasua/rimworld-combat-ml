#pragma once

// The Simulation: one fight's World with the real StatSource, the think
// trees, the lords and the game's listener installed, advanced one
// Verse.TickManager.DoSingleTick at a time for its one map
// (docs/ARCHITECTURE.md, Time). It holds no game rule of its own: each step
// of a tick names the C# member it stands for and calls the area that ports
// it, and each step the game takes that the sim does not model is named where
// it would run.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/think_tree.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/game/listener.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

class DataPack;

namespace game {

struct SimulationSettings {
  // GenTicks.GetCameraUpdateRate as a setting (docs/ARCHITECTURE.md, "Update
  // rate"): 1 to 5 for a fight in view at a zoom level (CameraZoomRange + 1),
  // 15 for one out of view; any value from 1 to 15 is accepted.
  int update_rate_ticks = 1;
  // Find.Storyteller.difficultyDef by defName; Rough is
  // Page_SelectStoryteller's default.
  std::string difficulty = "Rough";
  // Trees joined to the pack's ThinkNode_SubtreesByTag nodes of their tag
  // when the think trees are built (the env's external control at
  // Humanlike_PostMentalState).
  std::vector<ThinkTreeInsert> think_tree_inserts;
  bool simulate_power_nets = true;
  bool simple_sidearms = false;
  bool run_and_gun = false;
};

// Recorded inputs at the things and map component boundaries of DoSingleTick.
struct TickInputs {
  std::function<void(Pawn&)> after_pawn;
  std::function<void()> map_components;
};

class Simulation {
 public:
  // Builds, in this order: the World with world.difficulty from the settings
  // (World::create_map is the scenario's), combat's melee verb source and the
  // StatWorkerSource installed as world.stats, the think trees
  // (build_think_trees with the settings' inserts), the AiContext (lords,
  // job and lord ids) pointing at them, and the GameListener installed as
  // world.listener. Throws std::invalid_argument for a null pack, an update
  // rate outside 1 to 15 or a difficulty the pack lacks, and whatever
  // build_think_trees throws for an insert.
  Simulation(std::shared_ptr<const DataPack> pack, std::uint64_t seed, SimulationSettings settings = {});
  Simulation(const Simulation&) = delete;
  Simulation& operator=(const Simulation&) = delete;

  World& world() { return world_; }
  const World& world() const { return world_; }
  AiContext& ai() { return ai_; }
  const AiContext& ai() const { return ai_; }
  const SimulationSettings& settings() const { return settings_; }
  const ThinkTrees& think_trees() const { return trees_; }

  // GenSpawn.Spawn on the world's map (world's spawn: Thing.SpawnSetup and
  // the overrides, the listener's spawn hooks, the tick list registration
  // that takes effect at the next tick). A pawn's and a turret's verbs are
  // made when first asked for, as VerbTracker.AllVerbs makes them in the
  // game, so a spawned pawn's try_get_attack_verb gives its primary weapon's
  // verb at once. Fires, projectiles and explosions come from combat's own
  // entry points (try_start_fire_in, launch, do_explosion), which make their
  // spawn draws; spawning one here throws std::invalid_argument.
  void spawn(Thing& thing, Cell cell, Rot4 rot = Rot4::north());
  // Thing.DeSpawn and Thing.Destroy, through world.
  void despawn(Thing& thing, DestroyMode mode = DestroyMode::Vanish);
  void destroy(Thing& thing, DestroyMode mode = DestroyMode::Vanish);

  // Once, after the initial spawns and the scenario's building state: the
  // world's part of Map.FinalizeInit, then the first Map.MapUpdate, which the
  // game renders before its first tick. Throws std::logic_error when called
  // twice or before the map exists.
  void start();
  bool started() const { return started_; }

  // One TickManager.DoSingleTick for the one map, then the frame's
  // Map.MapUpdate. The only place TicksGame advances. Throws
  // std::logic_error before start().
  void tick(const TickInputs* inputs = nullptr);
  // tick() the given number of times (none for 0; negative throws
  // std::invalid_argument).
  void run(int ticks);

  // The observer every listener event reaches after the game's own steps;
  // null removes it.
  void set_tap(WorldListener* tap) { listener_.set_tap(tap); }
  WorldListener* tap() const { return listener_.tap(); }

  // FNV-1a 64 over the simulation state, for determinism checks: two
  // Simulations with the same pack, seed, settings and inputs give the same
  // sequence of values tick for tick. It reads, in order: the tick; for each
  // thing in id order its def, stuff, position, rotation, stack count, hit
  // points, faction, spawned and destroyed flags, tick delta and the tick and
  // count of its combat streams; for a pawn its health (state, each hediff's
  // def, part, severity and age, the next hediff id and the health stream
  // counters), stance (kind, ticks left, verb, focus), stagger and stun ticks,
  // shield energy and reset ticks, each verb's state, burst shots left and
  // next burst tick, Combat Extended's CompSuppressable (suppression, flags,
  // ticks, suppressor cell and its amount, help request tick) when the pawn
  // has it, its path follower (moving, next cell, step costs), its
  // job (def, load id, targets, start tick, expiry, toil index), queued job
  // count, intent, lord, drafted flag, melee threat and the mind's attack and
  // harm ticks; for a projectile its origin, destination, ticks to impact,
  // lifetime and landed flag; for a fire its size, ticks since spawn and
  // since spread and parent; for an explosion its remaining cells; for a
  // building its door (open, ticks until close) and turret (target, warmup
  // and cooldown ticks) state and a wick's ticks left. Then the factions'
  // ids; each lord's id, toil class, ticks in toil, pawn count and losses;
  // the next job and lord ids; the DamageWatcher total and the fire count
  // cache.
  std::uint64_t state_hash() const;

 private:
  // Thing.DoTick: Tick, then TickInterval on the update rate for a Normal
  // ticker; the holder's contents after.
  void do_tick(Thing& thing);
  // The Tick and TickInterval overrides by class.
  void thing_tick(Thing& thing);
  void thing_tick_interval(Thing& thing, int delta);
  // Pawn.Tick and Pawn.TickInterval.
  void pawn_tick(Pawn& pawn);
  void pawn_tick_interval(Pawn& pawn, int delta);
  // The second half of Thing.DoTick for a pawn: the things its trackers hold.
  void tick_held_things(Pawn& pawn);
  // Mathf.Min(Mathf.Max(UpdateRateTicks, MinTickIntervalRate), MaxTickIntervalRate).
  int tick_interval_rate(const Thing& thing) const;

  SimulationSettings settings_;
  World world_;
  combat::CombatMeleeVerbSource melee_verbs_;
  stats::StatWorkerSource stats_;
  ThinkTrees trees_;
  AiContext ai_;
  GameListener listener_;
  bool started_ = false;
};

}  // namespace game
}  // namespace rwsim
