#pragma once

// The map's region machinery: Verse.RegionGrid (the region of every cell,
// the districts and rooms), RegionLinkDatabase, RegionMaker (a region from a
// root cell, its links and its listers), RegionDirtyer (what a change
// discards), RegionAndRoomUpdater (the rebuild, with districts and rooms),
// RegionListersUpdater (things in region listers) and RegionAndRoomQuery.
//
// The game rebuilds dirty regions lazily: every RegionGrid lookup that may
// rebuild (GetValidRegionAt, DirectGrid, AllRegions) runs
// RegionAndRoomUpdater.TryRebuildDirtyRegionsAndRooms first, as do
// Map.FinalizeInit (RebuildAllRegionsAndRooms) and Map.MapUpdate. A query on
// a const Map can therefore rebuild, and a traversal marks the regions it
// visits, so Map hands these out mutable from const (docs/ARCHITECTURE.md,
// World, Decisions).

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/world/region.hpp"

namespace rwsim {

class Map;
struct Thing;

// Verse.RegionLinkDatabase: the links by EdgeSpan.UniqueHashCode. Looked up,
// never iterated. A link stays allocated after it leaves the database.
class RegionLinkDatabase {
 public:
  // RegionLinkDatabase.LinkFrom: the link of the span, made when missing.
  RegionLink& link_from(const EdgeSpan& span);
  // RegionLinkDatabase.Notify_LinkHasNoRegions.
  void notify_link_has_no_regions(const RegionLink& link);

 private:
  std::unordered_map<std::uint64_t, RegionLink*> links_;
  std::vector<std::unique_ptr<RegionLink>> all_links_;
};

class RegionGrid {
 public:
  explicit RegionGrid(Map& map);
  RegionGrid(const RegionGrid&) = delete;
  RegionGrid& operator=(const RegionGrid&) = delete;

  // RegionGrid.GetValidRegionAt: rebuilds dirty regions first; null for an
  // invalid region. A cell off the map throws std::out_of_range (the game
  // logs an error and returns null).
  Region* get_valid_region_at(Cell c);
  // RegionGrid.GetValidRegionAt_NoRebuild.
  Region* get_valid_region_at_no_rebuild(Cell c) const;
  // RegionGrid.GetRegionAt_NoRebuild_InvalidAllowed (no bounds check, as the
  // game's array read).
  Region* get_region_at_no_rebuild_invalid_allowed(Cell c) const;
  Region* get_region_at_no_rebuild_invalid_allowed(int index) const { return grid_[static_cast<std::size_t>(index)]; }
  // RegionGrid.DirectGrid: the grid after rebuilding dirty regions.
  const std::vector<Region*>& direct_grid();
  // RegionGrid.AllRegions: the valid regions after a rebuild, in the order of
  // their first cell; AllRegions_NoRebuild_InvalidAllowed: without the rebuild,
  // invalid ones included.
  std::vector<Region*> all_regions();
  std::vector<Region*> all_regions_no_rebuild_invalid_allowed() const;
  // RegionGrid.SetRegionAt.
  void set_region_at(Cell c, Region* region);
  // RegionGrid.allDistricts, in the order they gained their first region.
  const std::vector<District*>& all_districts() const { return all_districts_; }
  std::vector<District*>& all_districts_mutable() { return all_districts_; }
  // RegionGrid.AllRooms, in the order they gained their first district.
  const std::vector<Room*>& all_rooms() const { return all_rooms_; }
  // RegionGrid.RoomAdded and RoomRemoved.
  void room_added(Room& room) { all_rooms_.push_back(&room); }
  void room_removed(Room& room);
  // RegionGrid.UpdateClean (Map.MapUpdate): 16 cells a frame, round the map,
  // forget the invalid regions they still hold.
  void update_clean();

  // Region.MakeNewUnfilled, District.MakeNew and Room.MakeNew: a new object
  // with the next id of its kind, owned by the grid.
  Region& make_new_unfilled_region(Cell root);
  District& make_new_district();
  Room& make_new_room();

 private:
  Map* map_;
  std::vector<Region*> grid_;
  int cur_clean_index_ = 0;
  std::vector<District*> all_districts_;
  std::vector<Room*> all_rooms_;
  std::vector<std::unique_ptr<Region>> regions_;
  std::vector<std::unique_ptr<District>> districts_;
  std::vector<std::unique_ptr<Room>> rooms_;
  int next_region_id_ = 1;
  int next_district_id_ = 0;
  int next_room_id_ = 0;
};

// Verse.RegionMaker.
class RegionMaker {
 public:
  explicit RegionMaker(Map& map) : map_(&map) {}

  // RegionMaker.TryGenerateRegionFrom: null when the root's expected type is
  // None; otherwise a region of that type over the root's cell (a portal) or
  // the cells of that type a flood fill reaches inside the root's section
  // (FloodFiller.FloodFill: breadth first through
  // GenAdj.CardinalDirectionsAround), its links made by sweeping each cell's
  // four sides in turn (CreateLinks), and the things around it put in its
  // lister (RegisterThingsInRegionListers). A nested call throws
  // std::logic_error.
  Region* try_generate_region_from(Cell root);

 private:
  void flood_fill_and_add_cells(Region& region, Cell root);
  void add_cell(Region& region, Cell c);
  void create_links(Region& region);
  void sweep_in_two_directions_and_try_to_create_link(Region& region, Rot4 potential_other_region_dir, Cell c);
  void register_things_in_region_listers(Region& region);

  Map* map_;
  bool working_ = false;
  std::vector<Cell> new_reg_cells_;
  // FloodFiller's visited cells, cleared after each fill.
  std::vector<std::uint8_t> flood_visited_;
  std::vector<int> flood_touched_;
  // RegionMaker.linksProcessedAt: the cells swept toward each direction, as a
  // per-cell flag set and the cells set.
  std::array<std::vector<std::uint8_t>, 4> links_processed_at_;
  std::vector<int> links_processed_cells_;
};

// Verse.RegionDirtyer.
class RegionDirtyer {
 public:
  explicit RegionDirtyer(Map& map);

  // RegionDirtyer.AnyDirty and DirtyCells. The game keeps the cells in a
  // HashSet that only ever adds and clears, so it enumerates them in the order
  // of their first addition; the sim keeps that order.
  bool any_dirty() const { return !dirty_cells_.empty(); }
  const std::vector<Cell>& dirty_cells() const { return dirty_cells_; }

  // RegionDirtyer.Notify_WalkabilityChanged (PathGrid.NotifyCellDirtied):
  // the valid regions of the cell and the eight around it, in
  // GenAdj.AdjacentCellsAndInside order, are discarded, then the cell is
  // dirty when it became walkable.
  void notify_walkability_changed(Cell c, bool new_walkability);
  // RegionDirtyer.Notify_ThingAffectingRegionsSpawned and Despawned
  // (Thing.SpawnSetup and DeSpawn for a def that AffectsRegions): the valid
  // regions of the thing's occupied rect expanded by one, in rect order.
  void notify_thing_affecting_regions_spawned(const Thing& thing) { dirty_region_for_thing(thing); }
  void notify_thing_affecting_regions_despawned(const Thing& thing) { dirty_region_for_thing(thing); }
  // RegionDirtyer.SetAllClean and SetAllDirty. TemperatureVacuumCache's
  // steps are out of scope.
  void set_all_clean();
  void set_all_dirty();

 private:
  void dirty_region_for_thing(const Thing& thing);
  // RegionDirtyer.SetRegionDirty: an already invalid region is skipped; the
  // region leaves its district and links, its lister is cleared, and its
  // cells become dirty when asked.
  void set_region_dirty(Region& region, bool add_cells_to_dirty_cells = true);
  void add_dirty_cell(Cell c);

  Map* map_;
  std::vector<Cell> dirty_cells_;
  std::vector<std::uint8_t> dirty_flag_;
  std::vector<Region*> regions_to_dirty_;
};

// Verse.RegionAndRoomUpdater. The Enabled switch, which only map generation
// and gravship landing turn off, is out of scope: the updater is always on.
class RegionAndRoomUpdater {
 public:
  explicit RegionAndRoomUpdater(Map& map) : map_(&map) {}

  // RegionAndRoomUpdater.AnythingToRebuild, and whether the first rebuild
  // (of every region) has run.
  bool anything_to_rebuild() const;
  bool initialized() const { return initialized_; }
  // RegionAndRoomUpdater.RebuildAllRegionsAndRooms: every cell dirty (and
  // every region discarded), then the rebuild.
  void rebuild_all_regions_and_rooms();
  // RegionAndRoomUpdater.TryRebuildDirtyRegionsAndRooms: nothing while a
  // rebuild runs; the first call rebuilds everything; otherwise, when a cell
  // is dirty, a region from each dirty cell without a valid one (in dirty
  // order), then the districts and rooms, then every cell clean.
  void try_rebuild_dirty_regions_and_rooms();

 private:
  void regenerate_new_regions_from_dirty_cells();
  void create_or_update_rooms();
  int combine_new_regions_into_contiguous_groups();
  void create_or_attach_to_existing_districts(int num_region_groups);
  int combine_new_and_reused_districts_into_contiguous_rooms();
  void create_or_attach_to_existing_rooms(int num_rooms);
  void flood_and_set_rooms(District& start, Room& room);
  void notify_affected_districts_and_rooms();
  District* find_current_region_group_neighbor_with_most_regions(bool& multiple_old_neighbor_districts);
  Room* find_current_room_neighbor_with_most_regions(bool& multiple_old_neighbor_rooms);

  Map* map_;
  bool initialized_ = false;
  bool working_ = false;
  std::vector<Region*> new_regions_;
  std::vector<District*> new_districts_;
  // The game's HashSets of reused districts and rooms only add and clear, so
  // they enumerate in the order of first addition, as these vectors do.
  std::vector<District*> reused_old_districts_;
  std::vector<Room*> new_rooms_;
  std::vector<Room*> reused_old_rooms_;
  std::vector<Region*> current_region_group_;
  std::vector<District*> current_district_group_;
};

// RegionAndRoomQuery.RegionAt (Cell.GetRegion): null off the map, for an
// invalid region or a type outside the mask. Rebuilds dirty regions first.
Region* region_at(Cell c, const Map& map, RegionTypeMask allowed = kRegionSetPassable);
// RegionAndRoomQuery.GetRegion (Thing.GetRegion): null for an unspawned thing.
Region* get_region(const Thing& thing, RegionTypeMask allowed = kRegionSetPassable);
// RegionAndRoomQuery.DistrictAt (Cell.GetDistrict) and DistirctAtFast (the
// same without the bounds check).
District* district_at(Cell c, const Map& map, RegionTypeMask allowed = kRegionSetPassable);
District* district_at_fast(Cell c, const Map& map, RegionTypeMask allowed = kRegionSetPassable);
// RegionAndRoomQuery.RoomAt (Cell.GetRoom, every type) and GetRoom
// (Thing.GetRoom, of the thing's outermost spawned holder).
Room* room_at(Cell c, const Map& map, RegionTypeMask allowed = kRegionSetAll);
Room* get_room(const Thing& thing, RegionTypeMask allowed = kRegionSetAll);

// RegionListersUpdater.RegisterInRegions and DeregisterInRegions: the thing
// enters the lister of each region it touches (GetTouchableRegions) and
// leaves those of the regions around it. Nothing for a projectile
// (ListerThings.EverListable).
void register_in_regions(Thing& thing, const Map& map);
void deregister_in_regions(Thing& thing, const Map& map);
// RegionListersUpdater.GetTouchableRegions: the valid passable regions of the
// thing's occupied rect expanded by one, in rect order, each once: those of
// its own cells, and those of the ring cells from which a Touch reaches it
// (ReachabilityImmediate.CanReachImmediate with no pawn) unless
// allow_adjacent_even_if_cant_touch.
void get_touchable_regions(const Thing& thing, const Map& map, std::vector<Region*>& out,
                           bool allow_adjacent_even_if_cant_touch = false);

}  // namespace rwsim
