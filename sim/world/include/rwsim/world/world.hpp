#pragma once

// The World: the thing table, the factions, the map, the tick lists, the
// current tick, the installed StatSource and WorldListener, and the RNG keyed
// by the fight seed. game owns the World and drives it.

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/data/ruleset.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/ids.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/tick_list.hpp"

namespace rwsim {

class Map;
struct Pawn;
struct ReplayLock;
struct StatSource;
struct WorldListener;

// A newborn generation request also fixes chronological age. A larva
// hatches with fixed biological age but follows the normal age generator.
enum class SpawnAge { Newborn, ZeroBiologicalAge };

// The defs the world area reads by name, the game's DefOf fields, looked up
// once when the World is made (null when the pack lacks one or there is no
// pack).
struct WorldDefs {
  // StatDefOf.MaxHitPoints, DoorOpenSpeed, MaxFlightTime, MoveSpeed and CrawlSpeed.
  const StatDef* max_hit_points = nullptr;
  const StatDef* door_open_speed = nullptr;
  const StatDef* max_flight_time = nullptr;
  const StatDef* move_speed = nullptr;
  const StatDef* crawl_speed = nullptr;
};

class World {
 public:
  // The pack may be null in unit tests that never read defs.
  World(std::shared_ptr<const DataPack> pack, std::uint64_t seed);
  ~World();
  World(const World&) = delete;
  World& operator=(const World&) = delete;

  const DataPack& pack() const { return *pack_; }
  std::uint64_t seed() const { return seed_; }
  const WorldDefs& defs() const { return defs_; }
  const ThingDef& corpse_def(const ThingDef& race);
  // The pack set's ruleset (DataPack::ruleset), Vanilla without a pack: what
  // a rule that differs under Combat Extended dispatches on.
  Ruleset ruleset() const { return ruleset_; }

  // The fight's one map (Find.CurrentMap). A second map, or a World without a
  // pack, throws std::logic_error; map() throws it before the map exists.
  Map& create_map(IntVec2 size);
  bool has_map() const { return map_ != nullptr; }
  Map& map();
  const Map& map() const;

  // Find.TickManager's tick lists; game ticks them in its loop.
  TickManager& tick_manager() { return tick_manager_; }
  const TickManager& tick_manager() const { return tick_manager_; }

  // Find.TickManager.TicksGame; game advances it.
  int tick() const { return tick_; }
  void set_tick(int tick) { tick_ = tick; }

  // Whether an observer reads the world now (the env's observations, masks
  // and bot senses, inside an ObserverReads): the game's rules that a read
  // sets off are left out then (TraverseParms.For's Job.GetCachedDriver,
  // traverse_parms.hpp), so observing never changes the fight.
  bool observer_reads() const { return observer_reads_ > 0; }
  // Marks the reads of its lifetime as an observer's; scopes nest.
  class ObserverReads {
   public:
    explicit ObserverReads(World& world) : world_(world) { ++world_.observer_reads_; }
    ~ObserverReads() { --world_.observer_reads_; }
    ObserverReads(const ObserverReads&) = delete;
    ObserverReads& operator=(const ObserverReads&) = delete;

   private:
    World& world_;
  };

  // A replay has sparse original ThingIDMaker ids. Reserve newly created
  // things above every id its input can provide, including later arrivals.
  void use_recorded_thing_ids(ThingId first_new_id);

  // Creates a thing with the next id (ThingIDMaker.GiveIDTo). Things live for
  // the life of the World in creation order; a destroyed thing keeps its slot.
  template <class T>
  T& make(ThingId recorded_id = kNoThing) {
    static_assert(std::is_base_of_v<Thing, T>);
    auto thing = std::make_unique<T>();
    if (recorded_things_) {
      assign_recorded_thing_id(*thing, recorded_id);
    } else {
      thing->id = static_cast<ThingId>(things_.size());
    }
    T& ref = *thing;
    things_.push_back(std::move(thing));
    if constexpr (std::is_same_v<T, Pawn>) pawns_.push_back(&ref);
    return ref;
  }
  Thing* find(ThingId id);
  const Thing* find(ThingId id) const;
  const std::vector<std::unique_ptr<Thing>>& things() const { return things_; }
  // The pawns among things(), in creation order.
  const std::vector<Pawn*>& pawns() const { return pawns_; }

  Faction& make_faction(const FactionDef* def, std::string name);
  Faction* find_faction(FactionId id);
  const Faction* find_faction(FactionId id) const;
  const std::deque<Faction>& factions() const { return factions_; }
  std::deque<Faction>& factions() { return factions_; }

  // Installed by game; tests install fakes.
  const StatSource* stats = nullptr;
  WorldListener* listener = nullptr;
  // Scenario installs its pawn and weapon generators so reinforcements use
  // the same faction, weapon tags and ammunition rules as the starting squad.
  Pawn& (*generate_reinforcement)(World&, const PawnKindDef&, FactionId, SpawnAge, Rand&) = nullptr;
  void (*replace_mech_weapon)(World&, Pawn&, Rand&) = nullptr;
  // Optional stochastic combat lock installed only by `rw_live_replay --lock-stochastic`.
  ReplayLock* replay_lock = nullptr;
  // Simulations own power by default. An observed replay supplies PowerOn.
  bool simulate_power_nets = false;
  // Optional combat rules can be combined with either pack's ruleset.
  bool simple_sidearms = false;
  bool run_and_gun = false;
  // In live RimWorld, Pawn_PathFollower.StartPath does not refuse a cell already
  // reserved by a teammate; live replays set this so recorded Goto jobs succeed.
  bool allow_shared_destination_reservations = false;

  // Find.Storyteller.difficultyDef; the Simulation sets it from its settings.
  const DifficultyDef* difficulty = nullptr;
  // StorytellerUtilityPopulation.PopulationIntent: a setting here because the
  // colony population curve it reads lives outside a fight.
  float population_intent = 0.0f;

  // Faction.OfPlayer: the faction whose def isPlayer; null until one is made.
  Faction* player_faction();
  const Faction* player_faction() const;

  // Fire.fireCount and Fire.lastFireCountUpdateTick, statics of the game's
  // Fire class (combat/combat_state.hpp); combat writes them.
  FireCountCache fire_count_cache;
  // Combat Extended's static fields that its damage and melee rules read
  // (combat/combat_state.hpp); combat writes them.
  CeCombatStatics ce_combat;
  // CombatExtended.LightingTracker, the map component of the Combat Extended
  // ruleset (combat/combat_state.hpp); combat sizes it on first use and
  // writes it.
  LightingTrackerState lighting_tracker;
  // CombatExtended.DangerTracker, the Combat Extended ruleset's other map
  // component a fight reaches (combat/combat_state.hpp); combat sizes it at
  // its first mark and writes it.
  DangerTrackerState danger_tracker;
  // CombatExtended.TurretTracker's turret set (combat/combat_state.hpp),
  // under the Combat Extended ruleset; combat writes it.
  CeTurretTrackerState ce_turret_tracker;

  // RimWorld.DamageWatcher: Thing.TakeDamage reports the damage dealt to things
  // of the player faction and the raid lords read the running total.
  void notify_damage_taken(const Thing& damagee, float amount);
  float damage_taken_ever() const { return damage_taken_ever_; }

  // A stream for one purpose of one entity in the current tick (docs/adr/0001).
  Rand rand(RngStreamKey key) const { return Rand(seed_, key); }
  Rand rand(std::uint16_t purpose, ThingId entity, std::uint16_t sub = 0) const;

 private:
  void assign_recorded_thing_id(Thing& thing, ThingId recorded_id);
  std::optional<std::map<ThingId, Thing*>> recorded_things_;
  ThingId next_replay_thing_id_ = kNoThing;
  std::shared_ptr<const DataPack> pack_;
  std::uint64_t seed_;
  WorldDefs defs_;
  Ruleset ruleset_ = Ruleset::Vanilla;
  int tick_ = 0;
  int observer_reads_ = 0;
  std::map<const ThingDef*, std::unique_ptr<ThingDef>> corpse_defs_;
  std::vector<std::unique_ptr<Thing>> things_;
  std::vector<Pawn*> pawns_;
  std::deque<Faction> factions_;
  std::unique_ptr<Map> map_;
  TickManager tick_manager_;
  // DamageWatcher.everDamage.
  float damage_taken_ever_ = 0.0f;
};

}  // namespace rwsim
