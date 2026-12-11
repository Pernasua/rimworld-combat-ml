#pragma once

// The observation cache: work that the observations and bot senses built
// while the world stands still share (docs/ARCHITECTURE.md, Env, "The
// observation cache"). Several pawns often decide on one tick; between two of
// them the world changes only through what the Env applies in between (an
// intent starts a job and maybe a stance; an instant melee blow can strike),
// so the cache keeps two partitions, each with its own key:
//
//   - Sight tables, kept across ticks while the map's sight version
//     (Map::sight_version) holds: from a source cell, whether it sees a cell
//     (ShootLeanUtility.CellCanSeeCell) and the cover a cell has against a
//     shot from it (CoverUtility.CalculateOverallBlockChance of a cell
//     target); and per turret, whether its attack verb can hit a cell from
//     the turret (Verb.CanHitTargetFrom), keyed also by the turret's cell,
//     rotation, verb and effective range. These read only the edifice grid,
//     the doors' open states and the cover grid.
//   - The per-state partition, kept while the world's tick and the cache's
//     epoch hold: stat values (StatExtension.GetStatValue, answered by the
//     memo a StatScope installs as World::stats) and each pawn's weapon
//     summary and overall armor. invalidate() starts a new epoch. The Env
//     calls it for every event its tap hears that changes a thing (damage,
//     stuns, downs, deaths, mental states, spawns and despawns) and clears the
//     whole cache at a reset and whenever a caller takes the Simulation for
//     writing.
//
// Every entry is what the uncached call returns at that state, so an
// observation built with the cache equals one built without, byte for byte
// (EnvConfig::observation_cache turns it off; the env tests play fights both
// ways and compare). Values that read the deciding pawn, jobs, stances,
// intents, reservations, projectiles or gas are never cached: the builders
// compute them per observation.

#include <cstdint>
#include <memory>

namespace rwsim {
class World;
struct StatSource;
}  // namespace rwsim

namespace rwsim::env {

namespace detail {
class SharedWork;
}

class ObservationCache {
 public:
  ObservationCache();
  ~ObservationCache();
  ObservationCache(const ObservationCache&) = delete;
  ObservationCache& operator=(const ObservationCache&) = delete;

  // Drops everything: a new fight, or a world the caller changed directly.
  void clear();
  // The world changed outside Simulation::tick: drops the per-state partition
  // at the next use. The sight tables follow the map's sight version.
  void invalidate();

  // While a scope lives, World::stats answers through the cache's stat memo
  // (forwarding what it has not seen to the source it replaced); the
  // destructor puts the source back. Open it around the builds of one world
  // state only: the world must not change while it lives. A null cache, or a
  // world without a stat source, leaves World::stats alone.
  class StatScope {
   public:
    StatScope(ObservationCache* cache, World& world);
    ~StatScope();
    StatScope(const StatScope&) = delete;
    StatScope& operator=(const StatScope&) = delete;

   private:
    World* world_ = nullptr;
    const StatSource* replaced_ = nullptr;
  };

  // How often each partition answered from what it held and how often it
  // computed, since construction: the tests read them.
  struct Counters {
    std::int64_t sight_hits = 0;
    std::int64_t sight_misses = 0;
    std::int64_t turret_arc_hits = 0;
    std::int64_t turret_arc_misses = 0;
    std::int64_t stat_hits = 0;
    std::int64_t stat_misses = 0;
    std::int64_t summary_hits = 0;
    std::int64_t summary_misses = 0;
  };
  const Counters& counters() const;

  // The partitions themselves, which the builders read through
  // (src/shared_work.hpp).
  detail::SharedWork& work() { return *work_; }

 private:
  std::unique_ptr<detail::SharedWork> work_;
};

}  // namespace rwsim::env
