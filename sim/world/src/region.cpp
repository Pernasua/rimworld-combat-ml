#include "rwsim/world/region.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/avoid_grid.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/vacuum_grid.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

bool pass_all_destroyable(TraverseMode mode) {
  return mode == TraverseMode::PassAllDestroyableThings || mode == TraverseMode::PassAllDestroyablePlayerOwnedThings ||
         mode == TraverseMode::PassAllDestroyableThingsNotWater;
}

}  // namespace

RegionType expected_region_type(Cell c, const Map& map) {
  if (!c.in_bounds(map.size())) return RegionType::None;
  const Building* edifice = map.edifice_grid()[c];
  if (edifice != nullptr && edifice->door.has_value()) return RegionType::Portal;
  if (edifice != nullptr && edifice->def->building.has_value() && edifice->def->building->is_fence) {
    return RegionType::Fence;
  }
  if (gen_grid::walkable_by_normal(c, map)) return RegionType::Normal;
  for (const Thing* thing : map.thing_grid().things_list_at_fast(c)) {
    if (thing->def->fillage() == FillCategory::Full) return RegionType::None;
  }
  return RegionType::ImpassableFreeAirExchange;
}

std::uint64_t EdgeSpan::unique_hash_code() const {
  // IntVec3.UniqueHashCode of the root (x + 4096 z, y is 0), plus 2^44 for an
  // eastward span, plus 2^48 times the length.
  std::uint64_t hash = static_cast<std::uint64_t>(static_cast<std::int64_t>(root.x) + 4096LL * root.z);
  if (dir == SpanDirection::East) hash += 17592186044416ULL;
  return hash + 281474976710656ULL * static_cast<std::uint64_t>(length);
}

void RegionLink::register_region(Region& region) {
  if (regions[0] == &region || regions[1] == &region) {
    throw std::logic_error("RegionLink: tried to register region " + std::to_string(region.id) + " twice");
  }
  if (regions[0] == nullptr || !regions[0]->valid) {
    regions[0] = &region;
    return;
  }
  if (regions[1] == nullptr || !regions[1]->valid) {
    regions[1] = &region;
    return;
  }
  throw std::logic_error("RegionLink: a third region " + std::to_string(region.id) + " on one link");
}

void RegionLink::deregister(Region& region) {
  if (regions[0] == &region) {
    regions[0] = nullptr;
    if (regions[1] == nullptr) region.map->region_link_database().notify_link_has_no_regions(*this);
  } else if (regions[1] == &region) {
    regions[1] = nullptr;
    if (regions[0] == nullptr) region.map->region_link_database().notify_link_has_no_regions(*this);
  }
}

void Region::set_district(District* district) {
  if (district == district_) return;
  if (district_ != nullptr) district_->remove_region(*this);
  district_ = district;
  if (district_ != nullptr) district_->add_region(*this);
}

Room* Region::room() const { return district_ != nullptr ? district_->room() : nullptr; }

int Region::cell_count() const {
  if (cached_cell_count_ == -1) {
    cached_cell_count_ = 0;
    const RegionGrid& grid = map->region_grid();
    for (const Cell c : extents_close) {
      if (grid.get_region_at_no_rebuild_invalid_allowed(c) == this) ++cached_cell_count_;
    }
  }
  return cached_cell_count_;
}

std::vector<Cell> Region::cells() const {
  std::vector<Cell> result;
  const RegionGrid& grid = map->region_grid();
  for (const Cell c : extents_close) {
    if (grid.get_region_at_no_rebuild_invalid_allowed(c) == this) result.push_back(c);
  }
  return result;
}

Cell Region::random_cell(Rand& rand) const {
  const std::vector<Region*>& grid = map->region_grid().direct_grid();
  const CellIndices& indices = map->cell_indices();
  for (int i = 0; i < 1000; ++i) {
    // CellRect.RandomCell: x, then z.
    const int x = rand.range_inclusive(extents_close.min_x, extents_close.max_x);
    const int z = rand.range_inclusive(extents_close.min_z, extents_close.max_z);
    const Cell c(x, z);
    if (grid[static_cast<std::size_t>(indices.cell_to_index(c))] == this) return c;
  }
  return any_cell();
}

Cell Region::any_cell() const {
  const std::vector<Region*>& grid = map->region_grid().direct_grid();
  const CellIndices& indices = map->cell_indices();
  for (const Cell c : extents_close) {
    if (grid[static_cast<std::size_t>(indices.cell_to_index(c))] == this) return c;
  }
  throw std::logic_error("Couldn't find any cell in region " + std::to_string(id));
}

Danger Region::danger_for(const Pawn& pawn) const {
  const VacuumGrid* vacuum = map->vacuum();
  if (vacuum != nullptr && valid && vacuum->at(any_cell()) > kVacuumExposureThreshold && concerned_by_vacuum(pawn)) {
    return Danger::Deadly;
  }
  return Danger::None;
}

bool Region::allows(const TraverseParms& parms, bool is_destination) const {
  if (!pass_all_destroyable(parms.mode) && !passable(type)) return false;
  if (parms.max_danger < Danger::Deadly && parms.pawn != nullptr) {
    const Danger danger = danger_for(*parms.pawn);
    if ((is_destination || danger == Danger::Deadly) && danger > parms.max_danger) {
      const Region* current = get_region(*parms.pawn, kRegionSetAll);
      if (current == nullptr || current->danger_for(*parms.pawn) < danger) return false;
    }
  }
  const bool fence_blocks = type == RegionType::Fence && parms.fence_blocked && !parms.can_bash_fences;
  const World& world = map->world();
  switch (parms.mode) {
    case TraverseMode::ByPawn: {
      if (door == nullptr) return !fence_blocks;
      if (parms.pawn == nullptr) {
        if (!free_passage(world, *door) && !door->door->open) return parms.can_bash_doors;
        return true;
      }
      if (try_get_avoid_grid(world, *parms.pawn)) {
        const std::vector<std::uint8_t>& weights = map->avoid_grid().grid();
        for (const Cell c : gen_adj::occupied_rect(*door)) {
          if (weights[static_cast<std::size_t>(map->cell_indices().cell_to_index(c))] == 255 &&
              region_at(c, *map) == this) {
            return false;
          }
        }
      }
      if (hostile_to(world, *parms.pawn, *door)) {
        if (!can_physically_pass(world, *door, *parms.pawn)) return parms.can_bash_doors;
        return true;
      }
      // Building_Door.IsForbiddenToPass is deferred with forbidding.
      return can_physically_pass(world, *door, *parms.pawn);
    }
    case TraverseMode::NoPassClosedDoors:
    case TraverseMode::NoPassClosedDoorsOrWater:
      if (door == nullptr || free_passage(world, *door)) return !fence_blocks;
      return false;
    case TraverseMode::PassDoors:
      return !fence_blocks;
    case TraverseMode::PassAllDestroyableThings:
    case TraverseMode::PassAllDestroyableThingsNotWater:
      return true;
    case TraverseMode::PassAllDestroyablePlayerOwnedThings: {
      if (door == nullptr) return true;
      const Faction* player = world.player_faction();
      return door->faction != (player != nullptr ? player->id : kNoFaction);
    }
  }
  throw std::logic_error("Region.Allows: unknown traverse mode");
}

int District::cell_count() {
  if (cached_cell_count_ == -1) {
    cached_cell_count_ = 0;
    for (const Region* region : regions_) cached_cell_count_ += region->cell_count();
  }
  return cached_cell_count_;
}

std::vector<District*> District::neighbors() const {
  std::vector<District*> result;
  std::vector<District*> seen;
  for (const Region* region : regions_) {
    region->for_each_neighbor([&](Region& neighbor) {
      District* other = neighbor.district();
      if (std::ranges::find(seen, other) != seen.end()) return;
      seen.push_back(other);
      if (other != this) result.push_back(other);
    });
  }
  return result;
}

void District::set_room(Room* room) {
  if (room == room_) return;
  if (room_ != nullptr) room_->remove_district(*this);
  room_ = room;
  if (room_ != nullptr) room_->add_district(*this);
}

void District::add_region(Region& region) {
  if (std::ranges::find(regions_, &region) != regions_.end()) {
    throw std::logic_error("District " + std::to_string(id) + ": region " + std::to_string(region.id) + " added twice");
  }
  regions_.push_back(&region);
  if (region.touches_map_edge) ++num_regions_touching_map_edge_;
  if (regions_.size() == 1) map->region_grid().all_districts_mutable().push_back(this);
}

void District::remove_region(Region& region) {
  const auto it = std::ranges::find(regions_, &region);
  if (it == regions_.end()) {
    throw std::logic_error("District " + std::to_string(id) + ": region " + std::to_string(region.id) + " is not in it");
  }
  regions_.erase(it);
  if (region.touches_map_edge) --num_regions_touching_map_edge_;
  if (regions_.empty()) {
    set_room(nullptr);
    std::vector<District*>& all = map->region_grid().all_districts_mutable();
    if (const auto at = std::ranges::find(all, this); at != all.end()) all.erase(at);
  }
}

void District::notify_room_shape_or_contained_beds_changed() {
  cached_cell_count_ = -1;
  last_change_tick = map->world().tick();
}

int Room::region_count() const {
  int count = 0;
  for (const District* district : districts_) count += district->region_count();
  return count;
}

int Room::cell_count() {
  if (cached_cell_count_ == -1) {
    cached_cell_count_ = 0;
    for (District* district : districts_) cached_cell_count_ += district->cell_count();
  }
  return cached_cell_count_;
}

void Room::add_district(District& district) {
  if (std::ranges::find(districts_, &district) != districts_.end()) {
    throw std::logic_error("Room " + std::to_string(id) + ": district " + std::to_string(district.id) + " added twice");
  }
  districts_.push_back(&district);
  if (districts_.size() == 1) map->region_grid().room_added(*this);
}

void Room::remove_district(District& district) {
  const auto it = std::ranges::find(districts_, &district);
  if (it == districts_.end()) {
    throw std::logic_error("Room " + std::to_string(id) + ": district " + std::to_string(district.id) +
                           " is not in it");
  }
  districts_.erase(it);
  if (districts_.empty()) map->region_grid().room_removed(*this);
}

}  // namespace rwsim
