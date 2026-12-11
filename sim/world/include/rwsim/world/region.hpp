#pragma once

// Verse.Region, RegionType, EdgeSpan, RegionLink, District and Room: the map
// cut into regions (cardinally connected cells of one type inside a 12 x 12
// section), the links on their shared edges, the districts (regions of one
// type joined across links) and the rooms (districts joined across walls'
// free air exchange and fences). region_grid.hpp builds them and keeps them
// current; region_traverser.hpp walks them; reachability.hpp answers
// connectivity over them.
//
// Every object lives as long as the map: a region that is dirtied becomes
// invalid and stays allocated (the game's garbage collector keeps it while
// a grid cell or a search refers to it), so a pointer a search holds never
// dangles.

#include <array>
#include <cstdint>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/world/lister_things.hpp"

namespace rwsim {

class Map;
class Rand;
struct Building;
struct District;
struct Pawn;
struct Region;
struct Room;
struct TraverseParms;

// Verse.RegionType, a flags enum; a mask of types is a RegionTypeMask.
enum class RegionType : std::uint8_t { None = 0, ImpassableFreeAirExchange = 1, Normal = 2, Portal = 4, Fence = 8 };
using RegionTypeMask = std::uint8_t;
// RegionType.Set_Passable, Set_Impassable and Set_All.
inline constexpr RegionTypeMask kRegionSetPassable = 0xE;
inline constexpr RegionTypeMask kRegionSetImpassable = 0x1;
inline constexpr RegionTypeMask kRegionSetAll = 0xF;

constexpr bool region_type_in(RegionType type, RegionTypeMask mask) {
  return (static_cast<RegionTypeMask>(type) & mask) != 0;
}
// RegionTypeUtility.Passable, IsOneCellRegion and AllowsMultipleRegionsPerDistrict.
constexpr bool passable(RegionType type) { return region_type_in(type, kRegionSetPassable); }
constexpr bool is_one_cell_region(RegionType type) { return type == RegionType::Portal; }
constexpr bool allows_multiple_regions_per_district(RegionType type) { return type != RegionType::Portal; }

// RegionTypeUtility.GetExpectedRegionType: None off the map; Portal for a
// door edifice, Fence for a fence edifice, Normal where the Normal path grid
// is walkable; None under a thing of full fillage, ImpassableFreeAirExchange
// otherwise (an impassable cell air crosses).
RegionType expected_region_type(Cell c, const Map& map);

// Verse.SpanDirection and Verse.EdgeSpan: a run of cells along a region edge,
// north (z up) or east (x up) from its root.
enum class SpanDirection : std::uint8_t { North, East };

struct EdgeSpan {
  Cell root;
  SpanDirection dir = SpanDirection::North;
  int length = 0;

  // EdgeSpan.UniqueHashCode, the RegionLinkDatabase key.
  std::uint64_t unique_hash_code() const;
};

// Verse.RegionLink: the edge two regions share, at most one on each side.
struct RegionLink {
  std::array<Region*, 2> regions{};
  EdgeSpan span;

  // RegionLink.Register: into the first slot that is empty or holds an
  // invalid region, else the second. A double registration or a third region
  // throws std::logic_error (the game logs an error).
  void register_region(Region& region);
  // RegionLink.Deregister: the slot that holds the region empties; a link left
  // with no region leaves the map's RegionLinkDatabase.
  void deregister(Region& region);
  // RegionLink.GetOtherRegion.
  Region* other_region(const Region& region) const { return regions[0] != &region ? regions[0] : regions[1]; }
};

struct Region {
  // Region.GridSize.
  static constexpr int kGridSize = 12;
  // RegionTraverser.NumWorkers: the traversals that can run nested.
  static constexpr int kNumTraversalWorkers = 8;

  RegionType type = RegionType::Normal;
  // Region.id, from the map's counter (the game's static nextId starts at 1).
  int id = -1;
  Map* map = nullptr;
  // Region.links, in the order RegionMaker's edge sweep made them.
  std::vector<RegionLink*> links;
  CellRect extents_close;
  // The 12 x 12 section the region grew in, clipped to the map.
  CellRect extents_limit;
  // Region.door: the door of a portal region.
  Building* door = nullptr;
  bool touches_map_edge = false;
  // Region.valid: false once the region dirtyer has discarded it.
  bool valid = true;
  // Region.closedIndex (one per traversal worker), reachedIndex
  // (Reachability's), newRegionGroupIndex (RegionAndRoomUpdater's) and mark
  // (RegionTraverser.MarkRegionsBFS, CastPositionFinder).
  std::array<std::uint32_t, kNumTraversalWorkers> closed_index{};
  std::uint32_t reached_index = 0;
  int new_region_group_index = -1;
  int mark = 0;

  Region() : lister_things_(ListerThingsUse::Region) {}
  Region(const Region&) = delete;
  Region& operator=(const Region&) = delete;

  // Region.District, whose setter moves the region from its old district to
  // the new one (District.RemoveRegion, AddRegion).
  District* district() const { return district_; }
  void set_district(District* district);
  // Region.Room: the district's room.
  Room* room() const;
  // Region.ListerThings.
  ListerThings& lister_things() { return lister_things_; }
  const ListerThings& lister_things() const { return lister_things_; }
  // Region.IsDoorway.
  bool is_doorway() const { return door != nullptr; }
  // Region.CellCount: the cells of extentsClose the grid gives this region,
  // counted on the first call.
  int cell_count() const;
  // Region.Cells: the cells of extentsClose the grid gives this region, rows
  // bottom to top, each left to right.
  std::vector<Cell> cells() const;
  // Region.RandomCell: CellRect.RandomCell of extentsClose (RangeInclusive for
  // x, then z) until a cell of the region comes up, at most 1000 draws, then
  // AnyCell. Reads RegionGrid.DirectGrid, which rebuilds dirty regions first.
  Cell random_cell(Rand& rand) const;
  // Region.AnyCell: the first cell of extentsClose the grid gives this region.
  // A region without a cell throws std::logic_error (the game logs an error).
  Cell any_cell() const;
  // Region.DangerFor accounts for room vacuum and the pawn's resistance.
  Danger danger_for(const Pawn& pawn) const;
  // Region.Allows.
  // ForbidUtility.IsForbiddenToPass is deferred with forbidding, so no door
  // is forbidden.
  bool allows(const TraverseParms& parms, bool is_destination) const;
  // Region.Neighbors: the valid regions across its links, in link order, the
  // two slots of each link in order.
  template <class F>
  void for_each_neighbor(F&& f) const {
    for (const RegionLink* link : links) {
      for (Region* other : link->regions) {
        if (other != nullptr && other != this && other->valid) f(*other);
      }
    }
  }

 private:
  District* district_ = nullptr;
  mutable int cached_cell_count_ = -1;
  ListerThings lister_things_;
};

// Verse.District: the regions of one type joined across their links (a
// portal region is a district of its own).
struct District {
  // District.ID, from the map's counter.
  int id = -1;
  Map* map = nullptr;
  // District.lastChangeTick and newOrReusedRoomIndex (RegionAndRoomUpdater's).
  int last_change_tick = -1;
  int new_or_reused_room_index = -1;

  District() = default;
  District(const District&) = delete;
  District& operator=(const District&) = delete;

  // District.Regions, in the order they joined.
  const std::vector<Region*>& regions() const { return regions_; }
  int region_count() const { return static_cast<int>(regions_.size()); }
  // District.RegionType: its first region's type, None without one.
  RegionType region_type() const { return regions_.empty() ? RegionType::None : regions_.front()->type; }
  bool touches_map_edge() const { return num_regions_touching_map_edge_ > 0; }
  bool passable() const { return rwsim::passable(region_type()); }
  // District.IsDoorway: one region, a doorway.
  bool is_doorway() const { return regions_.size() == 1 && regions_.front()->is_doorway(); }
  // District.CellCount, cached until the room shape changes.
  int cell_count();
  // District.Neighbors: the other districts of its regions' neighbours, each
  // once, in the order they are met.
  std::vector<District*> neighbors() const;
  // District.Room, whose setter moves the district between rooms.
  Room* room() const { return room_; }
  void set_room(Room* room);

  // District.AddRegion and RemoveRegion. The first region puts the district in
  // RegionGrid.allDistricts and the last one out; a district left empty leaves
  // its room. A double add or a missing region throws std::logic_error.
  void add_region(Region& region);
  void remove_region(Region& region);
  // District.Notify_RoomShapeOrContainedBedsChanged: the cell count is counted
  // again and lastChangeTick is the current tick. Its other caches (roof,
  // vacuum exposure, animal pens, facilities) are out of scope.
  void notify_room_shape_or_contained_beds_changed();

 private:
  std::vector<Region*> regions_;
  int num_regions_touching_map_edge_ = 0;
  int cached_cell_count_ = -1;
  Room* room_ = nullptr;
};

// Verse.Room: the districts joined across walls air crosses and fences. Only
// its membership and the counts the modelled rules read are kept; its
// temperature, vacuum, roof, stats and roles are out of scope.
struct Room {
  // Room.ID, from the map's counter.
  int id = -1;

  Room() = default;
  Room(const Room&) = delete;
  Room& operator=(const Room&) = delete;

  // Room.Districts, in the order they joined.
  const std::vector<District*>& districts() const { return districts_; }
  int district_count() const { return static_cast<int>(districts_.size()); }
  // Room.RegionCount: the regions of its districts.
  int region_count() const;
  // Room.CellCount: its districts' cell counts, cached until the room's shape
  // changes (Notify_RoomShapeChanged).
  int cell_count();
  // Room.IsDoorway: one district, a doorway.
  bool is_doorway() const { return districts_.size() == 1 && districts_.front()->is_doorway(); }

  // Room.AddDistrict and RemoveDistrict: the first district puts the room in
  // the map's room list and the last one takes it out. A double add or a
  // missing district throws std::logic_error.
  void add_district(District& district);
  void remove_district(District& district);
  // Room.Notify_RoomShapeChanged: the cell count is counted again. The stats,
  // roles, temperature and vacuum it also refreshes are out of scope.
  void notify_room_shape_changed() { cached_cell_count_ = -1; }

  Map* map = nullptr;

 private:
  std::vector<District*> districts_;
  int cached_cell_count_ = -1;
};

}  // namespace rwsim
