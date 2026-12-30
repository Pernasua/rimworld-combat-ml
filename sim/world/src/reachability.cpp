#include "rwsim/world/reachability.hpp"

#include <algorithm>
#include <deque>
#include <stdexcept>
#include <vector>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/edifice_grid.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/lister_buildings.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/path_grid.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/region.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/region_traverser.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

Cell interaction_cell(const Thing& thing) {
  if (!thing.def->has_interaction_cell) return thing.position;
  return thing.position + thing.def->interaction_cell_offset.rotated_by(thing.rotation);
}

bool corner_touch_allowed(const Map& map, Cell side_x, Cell side_z, const Thing* target, const TraverseParms& parms) {
  if (target != nullptr &&
      ((target->def->is_edifice() && target->def->holds_roof) ||
       target->def->can_interact_through_corners)) {
    return true;
  }
  const Thing* x_thing = map.thing_grid().thing_at(side_x, ThingCategory::Building);
  const Thing* z_thing = map.thing_grid().thing_at(side_z, ThingCategory::Building);
  const Building* x_door = x_thing == nullptr ? nullptr : as_building(*x_thing);
  const Building* z_door = z_thing == nullptr ? nullptr : as_building(*z_thing);
  const bool x_is_door = x_door != nullptr && x_door->door.has_value();
  const bool z_is_door = z_door != nullptr && z_door->door.has_value();
  return (can_traverse_cell(map, side_x, parms) && !x_is_door) ||
         (can_traverse_cell(map, side_z, parms) && !z_is_door);
}

bool is_touch_cell_allowed(const Map& map, Cell cell, const LocalTarget& dest, const TraverseParms& parms) {
  const Thing* target = dest.thing;
  const CellRect rect = target != nullptr ? gen_adj::occupied_rect(*target) : CellRect(dest.cell.x, dest.cell.z, 1, 1);
  const int dx = cell.x < rect.min_x ? rect.min_x - cell.x : (cell.x > rect.max_x ? cell.x - rect.max_x : 0);
  const int dz = cell.z < rect.min_z ? rect.min_z - cell.z : (cell.z > rect.max_z ? cell.z - rect.max_z : 0);
  if (dx == 0 || dz == 0) return true;
  const bool bottom = cell.z < rect.min_z;
  const bool left = cell.x < rect.min_x;
  const Cell side_x(left ? cell + Cell(1, 0) : cell + Cell(-1, 0));
  const Cell side_z(bottom ? cell + Cell(0, 1) : cell + Cell(0, -1));
  return corner_touch_allowed(map, side_x, side_z, target, parms);
}

}  // namespace

std::vector<Cell> path_end_cells(const Map& map, Cell start, LocalTarget dest, PathEndMode& end_mode,
                                const TraverseParms& parms) {
  if (!dest.is_valid()) return {};
  if (dest.has_thing() && (!dest.thing->spawned || dest.thing->map != &map)) return {};
  if (end_mode == PathEndMode::InteractionCell) {
    if (!dest.has_thing()) return {};
    dest = LocalTarget(interaction_cell(*dest.thing));
    end_mode = PathEndMode::OnCell;
  }
  if (end_mode == PathEndMode::ClosestTouch) {
    const Cell cell = dest.cell_of();
    const PathGrid& grid = map.pathing().for_traverse_parms(parms).path_grid;
    const Building* door = as_building(*map.thing_grid().thing_at(cell, ThingCategory::Building));
    const bool door_is_openable = door == nullptr || !door->door.has_value() ||
                                  (parms.pawn != nullptr && pawn_can_open(map.world(), *door, *parms.pawn));
    if (grid.cost(cell) <= 30 && grid.walkable(cell) && door_is_openable) {
      end_mode = PathEndMode::OnCell;
    } else {
      end_mode = PathEndMode::Touch;
    }
  }

  if (end_mode == PathEndMode::Touch) {
    std::vector<Cell> cells;
    const CellRect target_rect = dest.has_thing()
                                     ? gen_adj::occupied_rect(*dest.thing)
                                     : CellRect(dest.cell.x, dest.cell.z, 1, 1);
    const CellRect touch_rect = target_rect.expanded_by(1);
    for (int z = touch_rect.min_z; z <= touch_rect.max_z; ++z) {
      for (int x = touch_rect.min_x; x <= touch_rect.max_x; ++x) {
        const Cell cell(x, z);
        if (cell.in_bounds(map.size()) && is_touch_cell_allowed(map, cell, dest, parms)) cells.push_back(cell);
      }
    }
    return cells;
  }

  if (end_mode == PathEndMode::OnCell || end_mode == PathEndMode::None) {
    if (dest.has_thing() && gen_adj::is_inside(start, *dest.thing)) return {start};
    return {dest.cell_of()};
  }
  return {};
}

bool can_traverse_cell(const Map& map, Cell cell, const TraverseParms& parms) {
  if (!cell.in_bounds(map.size())) return false;
  const TerrainDef& terrain = *map.terrain_grid().terrain_at(cell);
  if (terrain.passability == Traversability::Impassable) return false;
  if ((parms.mode == TraverseMode::NoPassClosedDoorsOrWater ||
       parms.mode == TraverseMode::PassAllDestroyableThingsNotWater) && terrain.is_water()) {
    return false;
  }
  if (parms.fence_blocked && !parms.can_bash_fences && map.pathing().fence_blocked().path_grid.cost(cell) >= 10000) {
    return false;
  }

  for (const Thing* thing : map.thing_grid().things_list_at(cell)) {
    const Building* building = as_building(*thing);
    if (building != nullptr && building->door.has_value()) {
      switch (parms.mode) {
        case TraverseMode::NoPassClosedDoors:
        case TraverseMode::NoPassClosedDoorsOrWater:
          if (free_passage(map.world(), *building)) continue;
          return false;
        case TraverseMode::ByPawn:
          if (parms.pawn == nullptr) return false;
          if (free_passage(map.world(), *building) || pawn_can_open(map.world(), *building, *parms.pawn) ||
              can_physically_pass(map.world(), *building, *parms.pawn) || parms.can_bash_doors) {
            continue;
          }
          return false;
        case TraverseMode::PassDoors:
          continue;
        case TraverseMode::PassAllDestroyableThings:
        case TraverseMode::PassAllDestroyablePlayerOwnedThings:
        case TraverseMode::PassAllDestroyableThingsNotWater:
          if (parms.pawn != nullptr && (free_passage(map.world(), *building) ||
                                        pawn_can_open(map.world(), *building, *parms.pawn) ||
                                        can_physically_pass(map.world(), *building, *parms.pawn))) {
            continue;
          }
          if (parms.mode == TraverseMode::PassAllDestroyablePlayerOwnedThings &&
              building->faction != kNoFaction &&
              (map.world().find_faction(building->faction) == nullptr ||
               !map.world().find_faction(building->faction)->def->is_player)) {
            return false;
          }
          if (building->def->destroyable && building->def->use_hit_points) continue;
          return false;
      }
    }

    if (thing->def->passability != Traversability::Impassable) continue;
    const bool pass_all = parms.mode == TraverseMode::PassAllDestroyableThings ||
                          parms.mode == TraverseMode::PassAllDestroyablePlayerOwnedThings ||
                          parms.mode == TraverseMode::PassAllDestroyableThingsNotWater;
    if (pass_all && thing->def->destroyable && thing->def->use_hit_points) continue;
    return false;
  }
  return true;
}

namespace {

bool pass_all_destroyable(TraverseMode mode) {
  return mode == TraverseMode::PassAllDestroyableThings || mode == TraverseMode::PassAllDestroyablePlayerOwnedThings ||
         mode == TraverseMode::PassAllDestroyableThingsNotWater;
}

// Reachability.CanUseCache.
bool can_use_cache(const TraverseParms& parms, const Map& map) {
  // Pressure and pawn resistance can change without a path topology change.
  return parms.mode != TraverseMode::PassAllDestroyableThingsNotWater &&
         parms.mode != TraverseMode::NoPassClosedDoorsOrWater &&
         (parms.pawn == nullptr || parms.max_danger == Danger::Deadly || map.vacuum() == nullptr);
}

// Thing.SpawnedOrAnyParentSpawned and Thing.MapHeld: the outermost spawned
// thing of the holder chain.
const Thing* spawned_parent_or_me(const Thing& thing) {
  for (const Thing* current = &thing; current != nullptr; current = current->holder) {
    if (current->spawned) return current;
  }
  return nullptr;
}

const Map* map_held(const Thing& thing) {
  const Thing* parent = spawned_parent_or_me(thing);
  return parent != nullptr ? parent->map : nullptr;
}

// TouchPathEndModeUtility.IsConsideredEdificeForCornerTouch: an edifice that
// holds the roof, or a building that can be built in a corner (the sim makes
// no frames or blueprints, whose def would be the one to build).
bool is_considered_edifice_for_corner_touch(const Thing& thing) {
  const ThingDef& def = *thing.def;
  if (!def.is_edifice() || !def.holds_roof) return def.building.has_value() && def.building->can_construct_in_corner;
  return true;
}

// GenAdj.GetAdjacentCorners.
struct Corners {
  Cell bl, tl, tr, br;
};

Corners adjacent_corners(const LocalTarget& target) {
  const CellRect rect =
      target.has_thing() ? gen_adj::occupied_rect(*target.thing) : CellRect::single_cell(target.cell_of());
  return {Cell(rect.min_x - 1, rect.min_z - 1), Cell(rect.min_x - 1, rect.max_z + 1),
          Cell(rect.max_x + 1, rect.max_z + 1), Cell(rect.max_x + 1, rect.min_z - 1)};
}

bool is_adjacent_corner_and_not_allowed(Cell corner, const Corners& c, const PathingContext& pc,
                                        const Thing* for_thing) {
  const Cell x(1, 0);
  const Cell z(0, 1);
  if (corner == c.bl && !is_corner_touch_allowed(c.bl + z, c.bl + x, pc, for_thing)) return true;
  if (corner == c.tl && !is_corner_touch_allowed(c.tl - z, c.tl + x, pc, for_thing)) return true;
  if (corner == c.tr && !is_corner_touch_allowed(c.tr - z, c.tr - x, pc, for_thing)) return true;
  if (corner == c.br && !is_corner_touch_allowed(c.br + z, c.br - x, pc, for_thing)) return true;
  return false;
}

}  // namespace

PathEndMode resolve_closest_touch_path_mode(const Pawn* pawn, const Map& map, Cell target) {
  // GenPath.ShouldNotEnterCell.
  if (map.pathing().for_pawn(pawn).path_grid.cost(target) > 30) return PathEndMode::Touch;
  if (!gen_grid::walkable(target, map)) return PathEndMode::Touch;
  if (pawn != nullptr) {
    const World& world = map.world();
    if (world.listener != nullptr && world.listener->cell_is_forbidden(world, target, *pawn)) return PathEndMode::Touch;
    // Building_Door.IsForbidden is deferred with forbidding.
    const Building* door = gen_grid::get_door(target, map);
    if (door != nullptr && !pawn_can_open(world, *door, *pawn)) return PathEndMode::Touch;
  }
  return PathEndMode::OnCell;
}

LocalTarget resolve_path_mode(const Pawn* pawn, LocalTarget dest, PathEndMode& end_mode, const Map& map) {
  if (dest.has_thing() && !dest.thing->spawned) {
    end_mode = PathEndMode::Touch;
    return dest;
  }
  if (end_mode == PathEndMode::InteractionCell) {
    if (!dest.has_thing()) throw std::logic_error("Pathed to cell " + to_string(dest.cell) + " with InteractionCell");
    end_mode = PathEndMode::OnCell;
    return LocalTarget(interaction_cell(*dest.thing));
  }
  if (end_mode == PathEndMode::ClosestTouch) end_mode = resolve_closest_touch_path_mode(pawn, map, dest.cell_of());
  return dest;
}

bool makes_occupied_cells_always_reachable_diagonally(const ThingDef& def) { return def.interacts_through_corners(); }

bool is_corner_touch_allowed(Cell adj_cardinal_x, Cell adj_cardinal_z, const PathingContext& pc, const Thing* target) {
  if (target != nullptr &&
      (is_considered_edifice_for_corner_touch(*target) || makes_occupied_cells_always_reachable_diagonally(*target->def))) {
    return true;
  }
  const Map& map = pc.path_grid.map();
  return (pc.path_grid.walkable(adj_cardinal_x) && gen_grid::get_door(adj_cardinal_x, map) == nullptr) ||
         (pc.path_grid.walkable(adj_cardinal_z) && gen_grid::get_door(adj_cardinal_z, map) == nullptr);
}

bool is_adjacent_corner_and_not_allowed(Cell corner, const LocalTarget& target, const PathingContext& pc) {
  return is_adjacent_corner_and_not_allowed(corner, adjacent_corners(target), pc, target.thing);
}

bool is_adjacent_or_inside_and_allowed_to_touch(Cell root, const LocalTarget& target, const PathingContext& pc) {
  if (!gen_adj::adjacent_to_8way_or_inside(root, target)) return false;
  return !is_adjacent_corner_and_not_allowed(root, adjacent_corners(target), pc, target.thing);
}

void add_allowed_adjacent_regions(const LocalTarget& dest, const TraverseParms& parms, const Map& map,
                                  std::vector<Region*>& regions) {
  const Corners corners = adjacent_corners(dest);
  const PathingContext& pc = map.pathing().for_traverse_parms(parms);
  const auto add = [&](Cell c) {
    if (!c.in_bounds(map.size()) || is_adjacent_corner_and_not_allowed(c, corners, pc, dest.thing)) return;
    Region* region = region_at(c, map);
    if (region != nullptr && region->allows(parms, true)) regions.push_back(region);
  };
  if (!dest.has_thing() || dest.thing->def->size == IntVec2(1, 1)) {
    const Cell cell = dest.cell_of();
    for (const Cell offset : gen_adj::kAdjacentCells) add(offset + cell);
    return;
  }
  for (const Cell c : gen_adj::cells_adjacent_8way(dest)) add(c);
}

bool can_reach_immediate(Cell start, LocalTarget target, const Map& map, PathEndMode end_mode, const Pawn* pawn) {
  if (!target.is_valid()) return false;
  target = resolve_path_mode(pawn, target, end_mode, map);
  if (target.has_thing()) {
    const Thing& thing = *target.thing;
    if (thing.spawned) {
      if (thing.map != &map) return false;
    } else {
      if (pawn != nullptr) {
        if (pawn->carried == &thing || std::ranges::find(pawn->inventory, &thing) != pawn->inventory.end() ||
            std::ranges::find(pawn->apparel, &thing) != pawn->apparel.end() ||
            std::ranges::find(pawn->equipment, &thing) != pawn->equipment.end()) {
          return true;
        }
      }
      if (spawned_parent_or_me(thing) == nullptr || map_held(thing) != &map) return false;
    }
  }
  if (!target.has_thing() || target.thing->def->size == IntVec2(1, 1)) {
    if (start == target.cell_of()) return true;
  } else if (gen_adj::is_inside(start, *target.thing)) {
    return true;
  }
  return end_mode == PathEndMode::Touch &&
         is_adjacent_or_inside_and_allowed_to_touch(start, target, map.pathing().for_pawn(pawn));
}

bool can_reach_immediate(const Pawn& pawn, LocalTarget target, PathEndMode end_mode) {
  if (!pawn.spawned) return false;
  return can_reach_immediate(pawn.position, target, *pawn.map, end_mode, &pawn);
}

// ---- ReachabilityCache ----------------------------------------------------------------------

ReachabilityCache::Key ReachabilityCache::make_key(const District& a, const District& b, const TraverseParms& parms) {
  Key key{a.id, b.id, parms};
  if (key.first_id > key.second_id) std::swap(key.first_id, key.second_id);
  return key;
}

std::size_t ReachabilityCache::KeyHash::operator()(const Key& key) const {
  // The fields TraverseParms equality compares; the pawn by its id. The order
  // of the table is never read.
  std::uint64_t h = static_cast<std::uint32_t>(key.first_id);
  h = h * 0x9E3779B97F4A7C15ULL + static_cast<std::uint32_t>(key.second_id);
  h = h * 0x9E3779B97F4A7C15ULL + static_cast<std::uint32_t>(key.parms.pawn != nullptr ? key.parms.pawn->id : -1);
  h = h * 0x9E3779B97F4A7C15ULL + static_cast<std::uint32_t>(key.parms.mode);
  h = h * 0x9E3779B97F4A7C15ULL + static_cast<std::uint32_t>(key.parms.max_danger);
  const std::uint32_t flags = (key.parms.can_bash_doors ? 1u : 0u) | (key.parms.can_bash_fences ? 2u : 0u) |
                              (key.parms.always_use_avoid_grid ? 4u : 0u) | (key.parms.fence_blocked ? 8u : 0u) |
                              (key.parms.avoid_persistent_danger ? 16u : 0u);
  h = h * 0x9E3779B97F4A7C15ULL + flags;
  return static_cast<std::size_t>(h ^ (h >> 29));
}

ReachabilityCache::Result ReachabilityCache::cached_result_for(const District& a, const District& b,
                                                               const TraverseParms& parms) const {
  const auto it = cache_.find(make_key(a, b, parms));
  if (it == cache_.end()) return Result::Unknown;
  return it->second ? Result::True : Result::False;
}

void ReachabilityCache::add_cached_result(const District& a, const District& b, const TraverseParms& parms,
                                          bool reachable) {
  cache_.try_emplace(make_key(a, b, parms), reachable);
}

void ReachabilityCache::clear_for(const Pawn& pawn) {
  std::erase_if(cache_, [&](const auto& entry) { return entry.first.parms.pawn == &pawn; });
}

void ReachabilityCache::clear_for_hostile(const World& world, const Thing& hostile_to_thing) {
  std::erase_if(cache_, [&](const auto& entry) {
    const Pawn* pawn = entry.first.parms.pawn;
    return pawn != nullptr && hostile_to(world, *pawn, hostile_to_thing);
  });
}

// ---- Reachability ---------------------------------------------------------------------------

void Reachability::clear_cache() const {
  if (cache_.count() > 0) cache_.clear();
}

void Reachability::clear_cache_for_hostile(const Thing& hostile_to) const {
  cache_.clear_for_hostile(map_->world(), hostile_to);
}

bool Reachability::can_reach_immediate(Cell start, LocalTarget dest, PathEndMode end_mode, const Pawn* pawn) const {
  return rwsim::can_reach_immediate(start, dest, *map_, end_mode, pawn);
}

void Reachability::queue_new_open_region(Region& region) const {
  if (region.reached_index == reached_index_) {
    throw std::logic_error("Reachability: region " + std::to_string(region.id) + " is already reached");
  }
  open_queue_.push_back(&region);
  region.reached_index = reached_index_;
}

bool Reachability::can_reach(Cell start, LocalTarget dest, PathEndMode end_mode, TraverseMode mode,
                             Danger max_danger) const {
  return can_reach(start, dest, end_mode, TraverseParms::for_mode(mode, max_danger));
}

bool Reachability::can_reach(Cell start, LocalTarget dest, PathEndMode end_mode, const TraverseParms& parms) const {
  if (working_) throw std::logic_error("Reachability.CanReach called while working");
  if (parms.pawn != nullptr) {
    if (!parms.pawn->spawned) return false;
    if (parms.pawn->map != map_) {
      throw std::logic_error("Reachability.CanReach with " + describe(*parms.pawn) + ", who is spawned on another map");
    }
  }
  if (rwsim::can_reach_immediate(start, dest, *map_, end_mode, parms.pawn)) return true;
  if (!dest.is_valid()) return false;
  if (dest.has_thing() && map_held(*dest.thing) != map_) return false;
  if (!start.in_bounds(map_->size()) || !dest.cell_of().in_bounds(map_->size())) return false;
  if ((end_mode == PathEndMode::OnCell || end_mode == PathEndMode::Touch || end_mode == PathEndMode::ClosestTouch) &&
      parms.mode != TraverseMode::NoPassClosedDoorsOrWater &&
      parms.mode != TraverseMode::PassAllDestroyableThingsNotWater) {
    const District* district = district_at_fast(start, *map_);
    if (district != nullptr && district == district_at_fast(dest.cell_of(), *map_)) return true;
  }
  if (parms.mode == TraverseMode::PassAllDestroyableThings ||
      parms.mode == TraverseMode::PassAllDestroyablePlayerOwnedThings) {
    TraverseParms pass_doors = parms;
    pass_doors.mode = TraverseMode::PassDoors;
    if (can_reach(start, dest, end_mode, pass_doors)) return true;
  }
  dest = resolve_path_mode(parms.pawn, dest, end_mode, *map_);
  struct Working {
    bool& flag;
    explicit Working(bool& f) : flag(f) { flag = true; }
    ~Working() { flag = false; }
  } working(working_);
  path_grid_ = &map_->pathing().for_traverse_parms(parms).path_grid;
  ++reached_index_;
  if (reached_index_ == 0u) [[unlikely]] {
    for (Region* region : map_->region_grid().all_regions_no_rebuild_invalid_allowed()) {
      region->reached_index = 0u;
    }
    reached_index_ = 1u;
  }
  dest_regions_.clear();
  if (end_mode == PathEndMode::OnCell) {
    Region* region = region_at(dest.cell_of(), *map_);
    if (region != nullptr && region->allows(parms, true)) dest_regions_.push_back(region);
  } else if (end_mode == PathEndMode::Touch) {
    add_allowed_adjacent_regions(dest, parms, *map_, dest_regions_);
  }
  if (dest_regions_.empty() && !pass_all_destroyable(parms.mode)) return false;
  // GenList.RemoveDuplicates: from the end, a region seen earlier goes.
  for (int i = static_cast<int>(dest_regions_.size()) - 1; i >= 0; --i) {
    for (int j = 0; j < i; ++j) {
      if (dest_regions_[static_cast<std::size_t>(i)] == dest_regions_[static_cast<std::size_t>(j)]) {
        dest_regions_.erase(dest_regions_.begin() + i);
        break;
      }
    }
  }
  open_queue_.clear();
  determine_start_regions(start);
  if (open_queue_.empty() && !pass_all_destroyable(parms.mode)) return false;
  if (!starting_regions_.empty() && !dest_regions_.empty() && can_use_cache(parms, *map_)) {
    switch (get_cached_result(parms)) {
      case ReachabilityCache::Result::True:
        return true;
      case ReachabilityCache::Result::False:
        return false;
      case ReachabilityCache::Result::Unknown:
        break;
    }
  }
  if (pass_all_destroyable(parms.mode) || parms.mode == TraverseMode::NoPassClosedDoorsOrWater) {
    return check_cell_based_reachability(start, dest, end_mode, parms);
  }
  return check_region_based_reachability(parms);
}

void Reachability::determine_start_regions(Cell start) const {
  starting_regions_.clear();
  RegionGrid& grid = map_->region_grid();
  if (path_grid_->walkable_fast(start)) {
    Region* region = grid.get_valid_region_at(start);
    if (region == nullptr) throw std::logic_error("Reachability: a walkable start cell without a region");
    queue_new_open_region(*region);
    starting_regions_.push_back(region);
    return;
  }
  for (const Cell offset : gen_adj::kAdjacentCells) {
    const Cell c = start + offset;
    if (!c.in_bounds(map_->size()) || !path_grid_->walkable_fast(c)) continue;
    Region* region = grid.get_valid_region_at(c);
    if (region != nullptr && region->reached_index != reached_index_) {
      queue_new_open_region(*region);
      starting_regions_.push_back(region);
    }
  }
}

ReachabilityCache::Result Reachability::get_cached_result(const TraverseParms& parms) const {
  bool unknown = false;
  for (const Region* start : starting_regions_) {
    for (const Region* dest : dest_regions_) {
      if (dest == start) return ReachabilityCache::Result::True;
      switch (cache_.cached_result_for(*start->district(), *dest->district(), parms)) {
        case ReachabilityCache::Result::True:
          return ReachabilityCache::Result::True;
        case ReachabilityCache::Result::Unknown:
          unknown = true;
          break;
        case ReachabilityCache::Result::False:
          break;
      }
    }
  }
  return unknown ? ReachabilityCache::Result::Unknown : ReachabilityCache::Result::False;
}

bool Reachability::check_region_based_reachability(const TraverseParms& parms) const {
  while (!open_queue_.empty()) {
    const Region* region = open_queue_.front();
    open_queue_.pop_front();
    for (const RegionLink* link : region->links) {
      for (Region* other : link->regions) {
        if (other == nullptr || other->reached_index == reached_index_ || !passable(other->type) ||
            !other->allows(parms, false)) {
          continue;
        }
        if (std::ranges::find(dest_regions_, other) != dest_regions_.end()) {
          for (const Region* start : starting_regions_) {
            cache_.add_cached_result(*start->district(), *other->district(), parms, true);
          }
          return true;
        }
        queue_new_open_region(*other);
      }
    }
  }
  for (const Region* start : starting_regions_) {
    for (const Region* dest : dest_regions_) cache_.add_cached_result(*start->district(), *dest->district(), parms, false);
  }
  return false;
}

bool Reachability::check_cell_based_reachability(Cell start, LocalTarget dest, PathEndMode end_mode,
                                                  const TraverseParms& parms) const {
  Cell found = Cell::invalid();
  const std::vector<Region*>& direct = map_->region_grid().direct_grid();
  const PathGrid& path_grid = map_->pathing().for_traverse_parms(parms).path_grid;
  const CellIndices& indices = map_->cell_indices();
  const World& world = map_->world();
  const Faction* player = world.player_faction();
  const auto pass_check = [&](Cell c) {
    const int index = indices.cell_to_index(c);
    if ((parms.mode == TraverseMode::PassAllDestroyableThingsNotWater ||
         parms.mode == TraverseMode::NoPassClosedDoorsOrWater) &&
        gen_grid::get_terrain(c, *map_).is_water()) {
      return false;
    }
    if (pass_all_destroyable(parms.mode)) {
      if (!path_grid.walkable_fast(index)) {
        const Building* edifice = gen_grid::get_edifice(c, *map_);
        // PathUtility.IsDestroyable.
        if (edifice == nullptr || !(edifice->def->use_hit_points && edifice->def->destroyable)) return false;
        if (parms.mode == TraverseMode::PassAllDestroyablePlayerOwnedThings &&
            edifice->faction != (player != nullptr ? player->id : kNoFaction)) {
          return false;
        }
      }
    } else if (!path_grid.walkable_fast(index)) {
      return false;
    }
    const Region* region = direct[static_cast<std::size_t>(index)];
    return region == nullptr || region->allows(parms, false);
  };
  // FloodFiller.FloodFill from the start: nothing when the start fails its
  // check, then breadth first through GenAdj.CardinalDirectionsAround, each
  // cell processed as it is dequeued.
  if (pass_check(start)) {
    std::vector<std::uint8_t> visited(static_cast<std::size_t>(indices.num_grid_cells()), 0);
    std::deque<Cell> open{start};
    visited[static_cast<std::size_t>(indices.cell_to_index(start))] = 1;
    while (!open.empty()) {
      const Cell c = open.front();
      open.pop_front();
      if (rwsim::can_reach_immediate(c, dest, *map_, end_mode, parms.pawn)) {
        found = c;
        break;
      }
      for (const Cell offset : gen_adj::kCardinalDirectionsAround) {
        const Cell next = c + offset;
        if (!next.in_bounds(map_->size())) continue;
        std::uint8_t& seen = visited[static_cast<std::size_t>(indices.cell_to_index(next))];
        if (seen != 0 || !pass_check(next)) continue;
        seen = 1;
        open.push_back(next);
      }
    }
  }
  if (found.is_valid()) {
    if (can_use_cache(parms, *map_)) {
      if (Region* region = map_->region_grid().get_valid_region_at(found)) {
        for (const Region* start_region : starting_regions_) {
          cache_.add_cached_result(*start_region->district(), *region->district(), parms, true);
        }
      }
    }
    return true;
  }
  if (can_use_cache(parms, *map_)) {
    for (const Region* start_region : starting_regions_) {
      for (const Region* dest_region : dest_regions_) {
        cache_.add_cached_result(*start_region->district(), *dest_region->district(), parms, false);
      }
    }
  }
  return false;
}

bool Reachability::can_reach_colony(Cell c) const {
  const Faction* player = map_->world().player_faction();
  if (player == nullptr) throw std::logic_error("Reachability.CanReachColony needs the player faction");
  return can_reach_faction_base(c, *player);
}

bool Reachability::can_reach_faction_base(Cell c, const Faction& faction) const {
  if (!gen_grid::walkable(c, *map_)) return false;
  for (const Pawn* pawn : map_->map_pawns().spawned_pawns_in_faction(faction.id)) {
    if (!pawn->spawned) continue;
    const TraverseParms parms = TraverseParms::for_pawn(map_->world(), *pawn, Danger::Deadly);
    if (can_reach(pawn->position, LocalTarget(c), PathEndMode::OnCell, parms)) return true;
  }
  const TraverseParms pass_doors = TraverseParms::for_mode(TraverseMode::PassDoors);
  if (is_player(faction)) {
    for (Building* building : map_->lister_buildings().all_buildings_colonist()) {
      if (can_reach(c, LocalTarget(building), PathEndMode::Touch, pass_doors)) return true;
    }
  } else {
    for (Thing* thing : map_->lister_things().things_in_group(ThingRequestGroup::BuildingArtificial)) {
      if (thing->faction == faction.id && can_reach(c, LocalTarget(thing), PathEndMode::Touch, pass_doors)) {
        return true;
      }
    }
  }
  return can_reach_biggest_map_edge_district(c);
}

bool Reachability::can_reach_biggest_map_edge_district(Cell c) const {
  // RegionGrid.allDistricts is read without a rebuild, after Map.FinalizeInit
  // built the regions; the scenario's raid arrival asks before
  // Simulation::start, so regions never built are built first (the first
  // TryRebuildDirtyRegionsAndRooms).
  RegionAndRoomUpdater& updater = map_->region_and_room_updater();
  if (!updater.initialized()) updater.try_rebuild_dirty_regions_and_rooms();
  const District* biggest = nullptr;
  for (const District* district : map_->region_grid().all_districts()) {
    if (district->touches_map_edge() && (biggest == nullptr || district->region_count() > biggest->region_count())) {
      biggest = district;
    }
  }
  if (biggest == nullptr) return false;
  return can_reach(c, LocalTarget(biggest->regions().front()->any_cell()), PathEndMode::OnCell,
                   TraverseParms::for_mode(TraverseMode::PassDoors));
}

bool Reachability::can_reach_map_edge(Cell c, const TraverseParms& parms) const {
  if (parms.pawn != nullptr) {
    if (!parms.pawn->spawned) return false;
    if (parms.pawn->map != map_) {
      throw std::logic_error("Reachability.CanReachMapEdge with " + describe(*parms.pawn) +
                             ", who is spawned on another map");
    }
  }
  Region* region = region_at(c, *map_);
  if (region == nullptr) return false;
  if (region->district()->touches_map_edge()) return true;
  bool found = false;
  breadth_first_traverse(
      *region, [&](const Region&, const Region& r) { return r.allows(parms, false); },
      [&](Region& r) {
        if (!r.district()->touches_map_edge()) return false;
        found = true;
        return true;
      },
      9999);
  return found;
}

}  // namespace rwsim
