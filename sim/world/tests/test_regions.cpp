// Regions, links, districts, rooms, the breadth-first traversal and
// Reachability with its cache (Verse.Region, RegionMaker, RegionLink,
// District, Room, RegionAndRoomUpdater, RegionDirtyer, RegionTraverser,
// Reachability, ReachabilityCache).

#include <deque>
#include <string>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/region_traverser.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using world_test::Scene;

namespace {

// A 30 x 20 map with a granite wall down x = 10 and a steel door of the
// colony at (10, 10), initialized as Map.FinalizeInit leaves a map.
//
// The 12 x 12 sections are x 0..11, 12..23 and 24..29 by z 0..11 and 12..19.
// The wall cuts the first column of sections into the cells left of it
// (L1 below z 12, L2 above) and the column x = 11 right of it (R1, R2); the
// door is a portal region of its own (D); the other sections are whole
// (B1, B2 at x 12..23, C1, C2 at x 24..29). Each region is named here by
// Region.AnyCell, its first cell in row order.
struct WalledMap {
  Scene s{IntVec2{30, 20}};
  Building* door = nullptr;

  WalledMap() {
    for (int z = 0; z < 20; ++z) {
      if (z == 10) {
        door = &s.spawn_building("Door", Cell(10, z), s.colony, "Steel");
      } else {
        s.spawn_building("Wall", Cell(10, z), nullptr, "BlocksGranite");
      }
    }
    s.map->finalize_init();
  }
  Region* at(Cell c, RegionTypeMask types = kRegionSetAll) const { return region_at(c, *s.map, types); }
};

std::string cell_name(Cell c) { return std::to_string(c.x) + "," + std::to_string(c.z); }

// The regions a traversal processes, by their first cell.
std::vector<std::string> walk(Region& root, int max_regions, RegionTypeMask types = kRegionSetPassable) {
  std::vector<std::string> order;
  breadth_first_traverse(
      root, pass_all,
      [&](Region& r) {
        order.push_back(cell_name(r.any_cell()));
        return false;
      },
      max_regions, types);
  return order;
}

}  // namespace

TEST_CASE("RegionMaker cuts a walled map into sections, a portal at the door and nothing on the wall") {
  WalledMap m;
  Region& l1 = *m.at(Cell(5, 5));
  CHECK(l1.type == RegionType::Normal);
  CHECK(l1.extents_close == CellRect::from_limits(0, 0, 9, 11));
  CHECK(l1.extents_limit == CellRect::from_limits(0, 0, 11, 11));
  CHECK_EQ(l1.cell_count(), 120);
  CHECK(l1.touches_map_edge);
  CHECK(!l1.is_doorway());
  Region& r1 = *m.at(Cell(11, 3));
  CHECK(r1.extents_close == CellRect::from_limits(11, 0, 11, 11));
  CHECK_EQ(r1.cell_count(), 12);
  CHECK(r1.touches_map_edge);  // (11, 0) is on the bottom edge
  Region& d = *m.at(Cell(10, 10));
  CHECK(d.type == RegionType::Portal);
  CHECK_EQ(d.door, m.door);
  CHECK(d.is_doorway());
  CHECK_EQ(d.cell_count(), 1);
  CHECK(!d.touches_map_edge);
  CHECK(m.at(Cell(10, 9)) == nullptr);  // a wall: RegionType.None
  CHECK(expected_region_type(Cell(10, 9), *m.s.map) == RegionType::None);
  Region& b1 = *m.at(Cell(20, 5));
  CHECK(b1.extents_close == CellRect::from_limits(12, 0, 23, 11));
  CHECK_EQ(b1.cell_count(), 144);
  CHECK(!b1.is_doorway());
  // The last column of sections is six cells wide (the limit is clipped to
  // the map) and eight high above z 12.
  Region& c2 = *m.at(Cell(29, 19));
  CHECK(c2.extents_limit == CellRect::from_limits(24, 12, 29, 19));
  CHECK_EQ(c2.cell_count(), 48);
  // Every passable cell has its region.
  for (int z = 0; z < 20; ++z) {
    for (int x = 0; x < 30; ++x) CHECK_EQ(m.at(Cell(x, z)) == nullptr, x == 10 && z != 10);
  }
  // An impassable thing short of full fillage (AncientMilitaryBarrier, 2 x 1,
  // fillPercent 0.3) lets air pass: its cells are a region of their own,
  // ImpassableFreeAirExchange, which a passable traversal does not enter.
  m.s.spawn_building("AncientMilitaryBarrier", Cell(20, 15));
  const CellRect barrier = gen_adj::occupied_rect(Cell(20, 15), Rot4::north(), IntVec2(2, 1));
  Region& air = *m.at(barrier.min());
  CHECK(air.type == RegionType::ImpassableFreeAirExchange);
  CHECK_EQ(air.cell_count(), 2);
  CHECK(m.at(barrier.min(), kRegionSetPassable) == nullptr);
}

TEST_CASE("a door's portal region links the regions on its two sides, and links follow the edge sweep") {
  WalledMap m;
  Region& l1 = *m.at(Cell(0, 0));
  Region& l2 = *m.at(Cell(0, 12));
  Region& d = *m.at(Cell(10, 10));
  Region& r1 = *m.at(Cell(11, 0));
  // RegionMaker sweeps each cell north, south, east, west in flood order from
  // the root (0, 0): the north edge (0..9, 11) comes first, its run of ten
  // cells one link; the door, met from (9, 10), is one cell.
  REQUIRE(l1.links.size() == 2u);
  CHECK_EQ(l1.links[0]->other_region(l1), &l2);
  CHECK(l1.links[0]->span.root == Cell(0, 12));
  CHECK(l1.links[0]->span.dir == SpanDirection::East);
  CHECK_EQ(l1.links[0]->span.length, 10);
  CHECK_EQ(l1.links[1]->other_region(l1), &d);
  // The door's links: east (to R1) before west (to L1); each a one-cell span
  // running north from the cell east of its western cell.
  REQUIRE(d.links.size() == 2u);
  CHECK_EQ(d.links[0]->other_region(d), &r1);
  CHECK(d.links[0]->span.root == Cell(11, 10));
  CHECK_EQ(d.links[1]->other_region(d), &l1);
  CHECK(d.links[1]->span.root == Cell(10, 10));
  // Both regions on a link share the one object (RegionLinkDatabase).
  CHECK_EQ(l1.links[1], d.links[1]);
  // EdgeSpan.UniqueHashCode: x + 4096 z, plus 2^44 for East, plus 2^48 times
  // the length.
  CHECK_EQ(l1.links[0]->span.unique_hash_code(), 0ULL + 4096ULL * 12 + 17592186044416ULL + 281474976710656ULL * 10);
}

TEST_CASE("districts join regions of a type and rooms join districts across fences, not doors") {
  WalledMap m;
  const District& left = *m.at(Cell(0, 0))->district();
  CHECK_EQ(m.at(Cell(0, 12))->district(), &left);
  CHECK_EQ(left.region_count(), 2);
  CHECK(left.touches_map_edge());
  const District& door = *m.at(Cell(10, 10))->district();
  CHECK(door.is_doorway());
  CHECK(&door != &left);
  const District& right = *m.at(Cell(11, 0))->district();
  CHECK_EQ(right.region_count(), 6);  // R1, R2, B1, B2, C1, C2
  // RegionGrid.allDistricts in the order districts gained their first
  // region: the groups of new regions in creation order (L1 first, then R1;
  // the door was made fifth, after C1).
  REQUIRE(m.s.map->region_grid().all_districts().size() == 3u);
  CHECK_EQ(m.s.map->region_grid().all_districts()[0], &left);
  CHECK_EQ(m.s.map->region_grid().all_districts()[1], &right);
  CHECK_EQ(m.s.map->region_grid().all_districts()[2], &door);
  // Rooms: a portal district is never in another's room.
  Room* left_room = room_at(Cell(0, 0), *m.s.map);
  Room* door_room = room_at(Cell(10, 10), *m.s.map);
  REQUIRE(left_room != nullptr);
  CHECK(left_room != room_at(Cell(20, 5), *m.s.map));
  CHECK(door_room->is_doorway());
  CHECK_EQ(door_room->cell_count(), 1);
  CHECK_EQ(left_room->cell_count(), 200);
  // A fence across the right side splits its district (a Fence region is a
  // district of its own type) but not its room.
  for (int z = 0; z < 20; ++z) m.s.spawn_building("Fence", Cell(20, z), nullptr, "WoodLog");
  CHECK(m.at(Cell(20, 4))->type == RegionType::Fence);
  CHECK(m.at(Cell(15, 4))->district() != m.at(Cell(25, 4))->district());
  CHECK(m.at(Cell(15, 4))->district() != m.at(Cell(20, 4))->district());
  CHECK_EQ(room_at(Cell(15, 4), *m.s.map), room_at(Cell(25, 4), *m.s.map));
  CHECK_EQ(room_at(Cell(15, 4), *m.s.map), room_at(Cell(20, 4), *m.s.map));
}

TEST_CASE("RegionTraverser walks breadth first in link order and counts no doorway") {
  WalledMap m;
  Region& l1 = *m.at(Cell(0, 0));
  // From L1: its links north (L2) then east (the door); L2 has nothing new;
  // the door's east link reaches R1; R1's links in sweep order from (11, 0)
  // are east (B1), the door, north (R2); B1's are west (R1), north (B2) (the
  // flood reaches (12, 11) before (23, 0) at the same distance), east (C1);
  // R2 adds nothing; B2 reaches C2.
  CHECK((walk(l1, 999999) == std::vector<std::string>{"0,0", "0,12", "10,10", "11,0", "12,0", "11,12", "12,12",
                                                        "24,0", "24,12"}));
  // Three regions counted: the door does not count (ShouldCountRegion).
  CHECK((walk(l1, 3) == std::vector<std::string>{"0,0", "0,12", "10,10", "11,0"}));
  // A processor returning true stops the walk at once.
  std::vector<std::string> stopped;
  breadth_first_traverse(l1, pass_all, [&](Region& r) {
    stopped.push_back(cell_name(r.any_cell()));
    return r.is_doorway();
  });
  CHECK((stopped == std::vector<std::string>{"0,0", "0,12", "10,10"}));
  // A closed door keeps out a walk that admits regions through open doors.
  std::vector<std::string> closed;
  breadth_first_traverse(
      l1, [](const Region&, const Region& to) { return to.door == nullptr || to.door->door->open; },
      [&](Region& r) {
        closed.push_back(cell_name(r.any_cell()));
        return false;
      });
  CHECK((closed == std::vector<std::string>{"0,0", "0,12"}));
  // A walk nested in another's processor uses another worker.
  int inner_regions = 0;
  breadth_first_traverse(l1, pass_all, [&](Region& r) {
    if (r.is_doorway()) breadth_first_traverse(r, pass_all, [&](Region&) { return ++inner_regions == 0; });
    return false;
  });
  CHECK_EQ(inner_regions, 9);
}

TEST_CASE("CanReach answers through regions and districts and fills the reachability cache") {
  WalledMap m;
  const Reachability& reach = m.s.map->reachability();
  const TraverseParms pass_doors = TraverseParms::for_mode(TraverseMode::PassDoors);
  const TraverseParms closed_doors = TraverseParms::for_mode(TraverseMode::NoPassClosedDoors);
  // Within a district: true at once, nothing cached.
  CHECK(reach.can_reach(Cell(1, 1), LocalTarget(Cell(5, 18)), PathEndMode::OnCell, closed_doors));
  CHECK_EQ(reach.cache().count(), 0);
  // Across the closed door: no for NoPassClosedDoors, cached between the left
  // and right districts; yes through PassDoors, cached too.
  CHECK(!reach.can_reach(Cell(1, 1), LocalTarget(Cell(25, 5)), PathEndMode::OnCell, closed_doors));
  CHECK_EQ(reach.cache().count(), 1);
  const District& left = *m.at(Cell(1, 1))->district();
  const District& right = *m.at(Cell(25, 5))->district();
  CHECK(reach.cache().cached_result_for(left, right, closed_doors) == ReachabilityCache::Result::False);
  CHECK(reach.cache().cached_result_for(right, left, closed_doors) == ReachabilityCache::Result::False);
  CHECK(reach.can_reach(Cell(1, 1), LocalTarget(Cell(25, 5)), PathEndMode::OnCell, pass_doors));
  CHECK_EQ(reach.cache().count(), 2);
  CHECK(reach.cache().cached_result_for(left, right, pass_doors) == ReachabilityCache::Result::True);
  // The cache answers the next query between those districts.
  CHECK(!reach.can_reach(Cell(2, 15), LocalTarget(Cell(13, 1)), PathEndMode::OnCell, closed_doors));
  CHECK_EQ(reach.cache().count(), 2);
  // Touch reaches a wall cell from either side.
  CHECK(reach.can_reach(Cell(1, 1), LocalTarget(Cell(10, 4)), PathEndMode::Touch, closed_doors));
  // A non-walkable start uses the regions around it: from inside the wall.
  CHECK(reach.can_reach(Cell(10, 4), LocalTarget(Cell(1, 1)), PathEndMode::OnCell, closed_doors));
}

TEST_CASE("a wall built or destroyed dirties the regions around it and clears the cache") {
  Scene s({24, 12});
  s.map->finalize_init();
  const Reachability& reach = s.map->reachability();
  const TraverseParms pass_doors = TraverseParms::for_mode(TraverseMode::PassDoors);
  // Two whole sections: x 0..11 and 12..23.
  Region& west = *region_at(Cell(0, 0), *s.map);
  CHECK(reach.can_reach(Cell(0, 0), LocalTarget(Cell(23, 11)), PathEndMode::OnCell, pass_doors));
  // The district shortcut caches nothing; force a search by walling each
  // section in turn.
  std::vector<Building*> walls;
  for (int z = 0; z < 12; ++z) walls.push_back(&s.spawn_building("Wall", Cell(5, z), nullptr, "BlocksGranite"));
  // Thing.SpawnSetup: the regions of the occupied rect expanded by one are
  // dirty (invalid) until the next query rebuilds them.
  CHECK(!west.valid);
  CHECK(!reach.can_reach(Cell(0, 0), LocalTarget(Cell(23, 11)), PathEndMode::OnCell, pass_doors));
  CHECK_EQ(reach.cache().count(), 1);
  Region& left = *region_at(Cell(0, 0), *s.map);
  CHECK(left.extents_close == CellRect::from_limits(0, 0, 4, 11));
  // Destroying one wall cell clears the cache (Thing.DeSpawn, AffectsReachability)
  // and joins the two sides again.
  destroy(s.world, *walls[6]);
  CHECK_EQ(reach.cache().count(), 0);
  CHECK(!left.valid);
  CHECK(reach.can_reach(Cell(0, 0), LocalTarget(Cell(23, 11)), PathEndMode::OnCell, pass_doors));
  // Thing.DeSpawn's dirtyer discarded the regions of the rect around the wall
  // in rect order (the part left of the wall, then the part right of it) and
  // added their cells; PathGrid.NotifyCellDirtied added the cell that became
  // walkable. The rebuild grows one region from the first dirty cell, (0, 0),
  // through the gap: the whole section but the eleven walls.
  const Region& joined = *region_at(Cell(5, 6), *s.map);
  CHECK(joined.extents_close == CellRect::from_limits(0, 0, 11, 11));
  CHECK_EQ(joined.cell_count(), 144 - 11);
  CHECK_EQ(region_at(Cell(0, 0), *s.map), &joined);
}

TEST_CASE("opening a door clears the cache of the pawns hostile to it, and FreePassage clears it all") {
  WalledMap m;
  const Reachability& reach = m.s.map->reachability();
  Pawn& raider = m.s.spawn_pawn("Colonist", m.s.pirates, Cell(2, 2));
  Pawn& colonist = m.s.spawn_pawn("Colonist", m.s.colony, Cell(3, 3));
  const TraverseParms raider_parms = TraverseParms::for_pawn(m.s.world, raider);
  const TraverseParms colonist_parms = TraverseParms::for_pawn(m.s.world, colonist);
  const TraverseParms closed_doors = TraverseParms::for_mode(TraverseMode::NoPassClosedDoors);
  // The raider cannot open the colony's closed door; the colonist can.
  CHECK(!reach.can_reach(raider.position, LocalTarget(Cell(25, 5)), PathEndMode::OnCell, raider_parms));
  CHECK(reach.can_reach(colonist.position, LocalTarget(Cell(25, 5)), PathEndMode::OnCell, colonist_parms));
  CHECK(!reach.can_reach(Cell(1, 1), LocalTarget(Cell(25, 5)), PathEndMode::OnCell, closed_doors));
  CHECK_EQ(reach.cache().count(), 3);
  // Building_Door.DoorOpen: CheckClearReachabilityCacheBecauseOpenedOrClosed
  // drops the entries of pawns hostile to the door, the raider's.
  start_manual_open_by(m.s.world, *m.door);
  CHECK(m.door->door->open);
  CHECK_EQ(reach.cache().count(), 2);
  // An open door that will close soon gives no free passage, so the stale
  // NoPassClosedDoors entry stays until the door's tick sees FreePassage
  // change. Held open, it gives free passage, and the next Building_Door.Tick
  // clears the whole cache (ClearReachabilityCache).
  m.door->door->hold_open = true;
  CHECK(free_passage(m.s.world, *m.door));
  CHECK(!reach.can_reach(Cell(1, 1), LocalTarget(Cell(25, 5)), PathEndMode::OnCell, closed_doors));
  door_tick(m.s.world, *m.door);
  CHECK_EQ(reach.cache().count(), 0);
  CHECK(reach.can_reach(Cell(1, 1), LocalTarget(Cell(25, 5)), PathEndMode::OnCell, closed_doors));
}

namespace {

// A brute-force answer for OnCell: a cardinal flood of cells from the start,
// entering walkable cells and, at a door, what the mode allows (Region.Allows
// for the door's portal region); a cell flood with GenAdj.CardinalDirections
// and no regions.
bool flood_reaches(const Map& map, Cell start, Cell dest, TraverseMode mode) {
  const IntVec2 size = map.size();
  const auto passes = [&](Cell c) {
    if (!gen_grid::walkable_by_normal(c, map)) return false;
    const Building* door = gen_grid::get_door(c, map);
    if (door == nullptr) return true;
    return mode == TraverseMode::PassDoors || free_passage(map.world(), *door);
  };
  if (start == dest) return true;
  if (!passes(dest)) return false;
  std::vector<char> seen(static_cast<std::size_t>(size.x * size.z), 0);
  std::deque<Cell> open{start};
  seen[static_cast<std::size_t>(start.z * size.x + start.x)] = 1;
  while (!open.empty()) {
    const Cell c = open.front();
    open.pop_front();
    if (c == dest) return true;
    for (const Cell offset : gen_adj::kCardinalDirections) {
      const Cell n = c + offset;
      if (!n.in_bounds(size) || seen[static_cast<std::size_t>(n.z * size.x + n.x)] != 0 || !passes(n)) continue;
      seen[static_cast<std::size_t>(n.z * size.x + n.x)] = 1;
      open.push_back(n);
    }
  }
  return false;
}

}  // namespace

TEST_CASE("CanReach agrees with a brute-force flood over randomized maps") {
  int checked = 0;
  for (std::uint16_t seed = 0; seed < 60; ++seed) {
    Scene s({30, 26});
    Rand rand = s.world.rand(rng_purpose::kWorld + 0x41, ThingId{0}, seed);
    // Wall segments, some broken by doors, a few doors held open.
    const int segments = rand.range_inclusive(6, 18);
    for (int i = 0; i < segments; ++i) {
      const bool horizontal = rand.value() < 0.5f;
      const Cell from(rand.range(0, 30), rand.range(0, 26));
      const int length = rand.range_inclusive(3, 14);
      for (int k = 0; k < length; ++k) {
        const Cell c = horizontal ? Cell(from.x + k, from.z) : Cell(from.x, from.z + k);
        if (!c.in_bounds(s.map->size()) || !s.map->thing_grid().things_list_at(c).empty()) continue;
        if (rand.value() < 0.12f) {
          Building& door = s.spawn_building("Door", c, s.colony, "Steel");
          if (rand.value() < 0.3f) {
            door.door->open = true;
            door.door->hold_open = true;
          }
        } else {
          s.spawn_building("Wall", c, nullptr, "BlocksGranite");
        }
      }
    }
    s.map->finalize_init();
    for (int q = 0; q < 40; ++q) {
      const Cell start(rand.range(0, 30), rand.range(0, 26));
      const Cell dest(rand.range(0, 30), rand.range(0, 26));
      if (!gen_grid::walkable_by_normal(start, *s.map)) continue;
      for (const TraverseMode mode : {TraverseMode::PassDoors, TraverseMode::NoPassClosedDoors}) {
        const bool expected = flood_reaches(*s.map, start, dest, mode);
        const bool actual =
            s.map->reachability().can_reach(start, LocalTarget(dest), PathEndMode::OnCell, TraverseParms::for_mode(mode));
        if (expected != actual) {
          test::fail(__FILE__, __LINE__,
                     "seed " + std::to_string(seed) + " " + cell_name(start) + " to " + cell_name(dest) + " mode " +
                         std::to_string(static_cast<int>(mode)));
        }
        // The same query again, answered from the cache or a district, agrees.
        CHECK_EQ(s.map->reachability().can_reach(start, LocalTarget(dest), PathEndMode::OnCell,
                                                 TraverseParms::for_mode(mode)),
                 expected);
        ++checked;
      }
    }
  }
  CHECK(checked > 2000);
}
