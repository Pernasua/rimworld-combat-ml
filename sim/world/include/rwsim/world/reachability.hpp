#pragma once

// Verse.Reachability with its ReachabilityCache, ReachabilityImmediate,
// TouchPathEndModeUtility and GenPath.ResolvePathMode: whether a traverser can
// get from a cell to a destination, answered over regions and districts.

#include <cstdint>
#include <deque>
#include <unordered_map>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/target.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim {

class Map;
class PathGrid;
class World;
struct District;
struct Faction;
struct Pawn;
struct PathingContext;
struct Region;
struct Thing;

// GenPath.ResolvePathMode: Touch for an unspawned thing; the thing's
// interaction cell, OnCell, for InteractionCell (a cell throws
// std::logic_error, where the game logs an error and reads a null thing);
// ClosestTouch resolved by GenPath.ResolveClosestTouchPathMode: Touch when the
// pawn should not enter the cell (a path cost above 30 in the pawn's grid,
// not walkable, forbidden to the pawn, or a door edifice the pawn may not
// open or that is forbidden to it), OnCell otherwise.
LocalTarget resolve_path_mode(const Pawn* pawn, LocalTarget dest, PathEndMode& end_mode, const Map& map);
PathEndMode resolve_closest_touch_path_mode(const Pawn* pawn, const Map& map, Cell target);

// ReachabilityImmediate.CanReachImmediate(start, target, map, peMode, pawn):
// false for an invalid target; after ResolvePathMode, a thing spawned
// elsewhere fails, an unspawned thing the pawn carries, holds in its inventory,
// wears or wields succeeds, another unspawned thing must have a holder spawned
// on the map; then the start is the target's cell (a single-cell target) or
// inside the thing, or, for Touch, next to it and allowed to touch it
// (TouchPathEndModeUtility.IsAdjacentOrInsideAndAllowedToTouch with the
// pawn's path grid).
bool can_reach_immediate(Cell start, LocalTarget target, const Map& map, PathEndMode end_mode, const Pawn* pawn);
// ReachabilityImmediate.CanReachImmediate(pawn, target, peMode): false for an
// unspawned pawn, otherwise from its cell on its map.
bool can_reach_immediate(const Pawn& pawn, LocalTarget target, PathEndMode end_mode);

// TouchPathEndModeUtility.IsCornerTouchAllowed_NewTemp: a target that counts as
// an edifice for corner touch (an edifice that holds the roof, or a building
// that canConstructInCorner) or whose def can be interacted with through
// corners allows it, else either cardinal side cell must be walkable in the
// context's grid and not a door.
bool is_corner_touch_allowed(Cell adj_cardinal_x, Cell adj_cardinal_z, const PathingContext& pc,
                             const Thing* target = nullptr);
// TouchPathEndModeUtility.MakesOccupiedCellsAlwaysReachableDiagonally.
bool makes_occupied_cells_always_reachable_diagonally(const ThingDef& def);
// TouchPathEndModeUtility.IsAdjacentCornerAndNotAllowed for the target's
// adjacent corners (GenAdj.GetAdjacentCorners).
bool is_adjacent_corner_and_not_allowed(Cell corner, const LocalTarget& target, const PathingContext& pc);
// TouchPathEndModeUtility.IsAdjacentOrInsideAndAllowedToTouch.
bool is_adjacent_or_inside_and_allowed_to_touch(Cell root, const LocalTarget& target, const PathingContext& pc);
// TouchPathEndModeUtility.AddAllowedAdjacentRegions: the regions of the cells
// around the target (GenAdj.AdjacentCells for a cell or a 1x1 thing, the ring
// walk otherwise) that are not disallowed corners and allow the parameters as
// a destination, in that order, duplicates kept.
void add_allowed_adjacent_regions(const LocalTarget& dest, const TraverseParms& parms, const Map& map,
                                  std::vector<Region*>& regions);

// Verse.ReachabilityCache: the result of a search between two districts for
// one set of traverse parameters (equal by TraverseParms ==, which ignores
// avoidDarknessDanger). Looked up and cleared, never iterated for a result.
class ReachabilityCache {
 public:
  enum class Result : std::uint8_t { Unknown, True, False };

  int count() const { return static_cast<int>(cache_.size()); }
  // ReachabilityCache.CachedResultFor and AddCachedResult (the first result
  // for a key stays).
  Result cached_result_for(const District& a, const District& b, const TraverseParms& parms) const;
  void add_cached_result(const District& a, const District& b, const TraverseParms& parms, bool reachable);
  // ReachabilityCache.Clear, ClearFor (the entries of the pawn) and
  // ClearForHostile (the entries of pawns hostile to the thing).
  void clear() { cache_.clear(); }
  void clear_for(const Pawn& pawn);
  void clear_for_hostile(const World& world, const Thing& hostile_to);

 private:
  struct Key {
    int first_id;
    int second_id;
    TraverseParms parms;
    bool operator==(const Key& other) const {
      return first_id == other.first_id && second_id == other.second_id && parms == other.parms;
    }
  };
  struct KeyHash {
    std::size_t operator()(const Key& key) const;
  };
  static Key make_key(const District& a, const District& b, const TraverseParms& parms);

  std::unordered_map<Key, bool, KeyHash> cache_;
};

// Verse.Reachability. Its searches mark regions and fill the cache, so the
// queries are const on the map and mutate this state (docs/ARCHITECTURE.md,
// World, Decisions).
class Reachability {
 public:
  explicit Reachability(const Map& map) : map_(&map) {}

  // Reachability.ClearCache, ClearCacheFor and ClearCacheForHostile.
  void clear_cache() const;
  void clear_cache_for(const Pawn& pawn) const { cache_.clear_for(pawn); }
  void clear_cache_for_hostile(const Thing& hostile_to) const;
  const ReachabilityCache& cache() const { return cache_; }

  // Reachability.CanReach. A pawn in the parameters must be spawned (else
  // false) on this map (else std::logic_error, where the game logs an error).
  // Then: CanReachImmediate; the destination valid, held on this map and both
  // cells in bounds; the same district at both cells (OnCell, Touch and
  // ClosestTouch, except the water modes); for PassAllDestroyableThings and
  // its player-owned form, the same search with PassDoors first; then
  // ResolvePathMode, the destination regions (the cell's region for OnCell,
  // AddAllowedAdjacentRegions for Touch) and the start regions (the start's
  // region, or those of its walkable neighbours when it is not walkable in
  // the parameters' grid), the cache between their districts, and a
  // breadth-first search over the regions that allow the parameters (or, for
  // the destroyable and water modes, a flood fill of cells,
  // CheckCellBasedReachability), whose results enter the cache. A nested call
  // from inside a search throws std::logic_error (the game logs an error and
  // answers false).
  bool can_reach(Cell start, LocalTarget dest, PathEndMode end_mode, const TraverseParms& parms) const;
  bool can_reach(Cell start, LocalTarget dest, PathEndMode end_mode, TraverseMode mode, Danger max_danger) const;
  // ReachabilityImmediate.CanReachImmediate on this map.
  bool can_reach_immediate(Cell start, LocalTarget dest, PathEndMode end_mode, const Pawn* pawn) const;

  // Reachability.CanReachColony: CanReachFactionBase with Faction.OfPlayer
  // (the fight's map is the colony's, so Map.ParentFaction is the player).
  // Throws std::logic_error when the world has no player faction.
  bool can_reach_colony(Cell c) const;
  // Reachability.CanReachFactionBase while playing: the cell is walkable, and a
  // spawned pawn of the faction reaches it (Pawn.CanReach, OnCell,
  // Danger.Deadly), or the cell touches a building of the faction through
  // PassDoors (for the player ListerBuildings.allBuildingsColonist, otherwise
  // the faction's things of ThingRequestGroup.BuildingArtificial), or else it
  // reaches the biggest district on the map edge.
  bool can_reach_faction_base(Cell c, const Faction& faction) const;
  // Reachability.CanReachBiggestMapEdgeDistrict: the district touching the map
  // edge with the most regions (the first in RegionGrid.allDistricts order on
  // a tie), reached through PassDoors at the AnyCell of its first region.
  bool can_reach_biggest_map_edge_district(Cell c) const;
  // Reachability.CanReachMapEdge: a pawn in the parameters must be spawned on
  // this map; the cell's region, then its district touching the edge or a
  // walk admitting the regions that allow the parameters to a district that
  // does.
  bool can_reach_map_edge(Cell c, const TraverseParms& parms) const;

 private:
  void queue_new_open_region(Region& region) const;
  void determine_start_regions(Cell start) const;
  ReachabilityCache::Result get_cached_result(const TraverseParms& parms) const;
  bool check_region_based_reachability(const TraverseParms& parms) const;
  bool check_cell_based_reachability(Cell start, LocalTarget dest, PathEndMode end_mode,
                                     const TraverseParms& parms) const;

  const Map* map_;
  mutable std::deque<Region*> open_queue_;
  mutable std::vector<Region*> starting_regions_;
  mutable std::vector<Region*> dest_regions_;
  mutable std::uint32_t reached_index_ = 1;
  mutable bool working_ = false;
  mutable ReachabilityCache cache_;
  mutable const PathGrid* path_grid_ = nullptr;
};

// PathEndMode.ResolvePathMode and the destination cells world's path finder
// searches for (path_finder.hpp; the game's path finder uses regions and
// PathFinderMapData, deferred). For ClosestTouch this resolves to OnCell when
// the destination is a cheap, walkable cell and Touch otherwise.
std::vector<Cell> path_end_cells(const Map& map, Cell start, LocalTarget dest, PathEndMode& end_mode,
                                 const TraverseParms& parms);

// Whether the path finder's movement mode allows a pawn to enter the cell.
// Pawn occupancy is handled by the path follower.
bool can_traverse_cell(const Map& map, Cell cell, const TraverseParms& parms);

}  // namespace rwsim
