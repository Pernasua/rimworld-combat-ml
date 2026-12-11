#include "rwsim/world/region_grid.hpp"

#include <algorithm>
#include <deque>
#include <stdexcept>
#include <string>
#include <unordered_set>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/region_traverser.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// Sets a flag for the length of a scope, as the game's try/finally does.
struct FlagScope {
  bool& flag;
  explicit FlagScope(bool& f) : flag(f) { flag = true; }
  ~FlagScope() { flag = false; }
};

template <class T>
bool contains(const std::vector<T*>& list, const T* item) {
  return std::ranges::find(list, item) != list.end();
}

template <class T>
void add_unique(std::vector<T*>& list, T* item) {
  if (!contains(list, item)) list.push_back(item);
}

// RegionAndRoomUpdater.ShouldBeInTheSameRoom.
bool should_be_in_the_same_room(const District& a, const District& b) {
  const RegionType type_a = a.region_type();
  const RegionType type_b = b.region_type();
  if (type_a == RegionType::Normal || type_a == RegionType::ImpassableFreeAirExchange || type_a == RegionType::Fence) {
    if (type_b != RegionType::Normal && type_b != RegionType::ImpassableFreeAirExchange) {
      return type_b == RegionType::Fence;
    }
    return true;
  }
  return false;
}

// Thing.SpawnedParentOrMe: the thing when spawned, else its outermost spawned
// holder, else null.
const Thing* spawned_parent_or_me(const Thing& thing) {
  for (const Thing* current = &thing; current != nullptr; current = current->holder) {
    if (current->spawned) return current;
  }
  return nullptr;
}

}  // namespace

// ---- RegionLinkDatabase -------------------------------------------------------------------

RegionLink& RegionLinkDatabase::link_from(const EdgeSpan& span) {
  const std::uint64_t key = span.unique_hash_code();
  if (const auto it = links_.find(key); it != links_.end()) return *it->second;
  all_links_.push_back(std::make_unique<RegionLink>());
  RegionLink& link = *all_links_.back();
  link.span = span;
  links_.emplace(key, &link);
  return link;
}

void RegionLinkDatabase::notify_link_has_no_regions(const RegionLink& link) {
  links_.erase(link.span.unique_hash_code());
}

// ---- RegionGrid ---------------------------------------------------------------------------

RegionGrid::RegionGrid(Map& map)
    : map_(&map), grid_(static_cast<std::size_t>(map.cell_indices().num_grid_cells()), nullptr) {}

Region* RegionGrid::get_valid_region_at(Cell c) {
  if (!c.in_bounds(map_->size())) {
    throw std::out_of_range("Tried to get a valid region out of bounds at " + to_string(c));
  }
  map_->region_and_room_updater().try_rebuild_dirty_regions_and_rooms();
  Region* region = grid_[static_cast<std::size_t>(map_->cell_indices().cell_to_index(c))];
  return region != nullptr && region->valid ? region : nullptr;
}

Region* RegionGrid::get_valid_region_at_no_rebuild(Cell c) const {
  if (!c.in_bounds(map_->size())) {
    throw std::out_of_range("Tried to get a valid region out of bounds at " + to_string(c));
  }
  Region* region = grid_[static_cast<std::size_t>(map_->cell_indices().cell_to_index(c))];
  return region != nullptr && region->valid ? region : nullptr;
}

Region* RegionGrid::get_region_at_no_rebuild_invalid_allowed(Cell c) const {
  return grid_[static_cast<std::size_t>(map_->cell_indices().cell_to_index(c))];
}

const std::vector<Region*>& RegionGrid::direct_grid() {
  map_->region_and_room_updater().try_rebuild_dirty_regions_and_rooms();
  return grid_;
}

std::vector<Region*> RegionGrid::all_regions() {
  map_->region_and_room_updater().try_rebuild_dirty_regions_and_rooms();
  std::vector<Region*> result;
  std::unordered_set<const Region*> yielded;
  for (Region* region : grid_) {
    if (region != nullptr && region->valid && yielded.insert(region).second) result.push_back(region);
  }
  return result;
}

std::vector<Region*> RegionGrid::all_regions_no_rebuild_invalid_allowed() const {
  std::vector<Region*> result;
  std::unordered_set<const Region*> yielded;
  for (Region* region : grid_) {
    if (region != nullptr && yielded.insert(region).second) result.push_back(region);
  }
  return result;
}

void RegionGrid::set_region_at(Cell c, Region* region) {
  grid_[static_cast<std::size_t>(map_->cell_indices().cell_to_index(c))] = region;
}

void RegionGrid::room_removed(Room& room) {
  if (const auto it = std::ranges::find(all_rooms_, &room); it != all_rooms_.end()) all_rooms_.erase(it);
}

void RegionGrid::update_clean() {
  for (int i = 0; i < 16; ++i) {
    if (cur_clean_index_ >= static_cast<int>(grid_.size())) cur_clean_index_ = 0;
    Region*& region = grid_[static_cast<std::size_t>(cur_clean_index_)];
    if (region != nullptr && !region->valid) region = nullptr;
    ++cur_clean_index_;
  }
}

Region& RegionGrid::make_new_unfilled_region(Cell root) {
  regions_.push_back(std::make_unique<Region>());
  Region& region = *regions_.back();
  region.id = next_region_id_++;
  region.map = map_;
  region.extents_close = CellRect::from_limits(root.x, root.z, root.x, root.z);
  // The 12 x 12 section of the root: from the multiple of 12 at or below each
  // coordinate to the next one less one, clipped to the map.
  const int size = Region::kGridSize;
  region.extents_limit = CellRect::from_limits(root.x - root.x % size, root.z - root.z % size,
                                               root.x + size - (root.x + size) % size - 1,
                                               root.z + size - (root.z + size) % size - 1)
                             .clip_inside_map(map_->size());
  return region;
}

District& RegionGrid::make_new_district() {
  districts_.push_back(std::make_unique<District>());
  District& district = *districts_.back();
  district.id = next_district_id_++;
  district.map = map_;
  return district;
}

Room& RegionGrid::make_new_room() {
  rooms_.push_back(std::make_unique<Room>());
  Room& room = *rooms_.back();
  room.id = next_room_id_++;
  room.map = map_;
  return room;
}

// ---- RegionMaker --------------------------------------------------------------------------

Region* RegionMaker::try_generate_region_from(Cell root) {
  const RegionType type = expected_region_type(root, *map_);
  if (type == RegionType::None) return nullptr;
  if (working_) throw std::logic_error("RegionMaker: nested region generation");
  const FlagScope working(working_);
  Region& region = map_->region_grid().make_new_unfilled_region(root);
  region.type = type;
  if (type == RegionType::Portal) region.door = map_->edifice_grid()[root];
  flood_fill_and_add_cells(region, root);
  create_links(region);
  register_things_in_region_listers(region);
  return &region;
}

void RegionMaker::flood_fill_and_add_cells(Region& region, Cell root) {
  new_reg_cells_.clear();
  if (is_one_cell_region(region.type)) {
    add_cell(region, root);
    return;
  }
  // FloodFiller.FloodFill: the root passes (it is in its own section and of
  // its own type), then breadth first through GenAdj.CardinalDirectionsAround.
  const CellIndices& indices = map_->cell_indices();
  if (flood_visited_.size() != static_cast<std::size_t>(indices.num_grid_cells())) {
    flood_visited_.assign(static_cast<std::size_t>(indices.num_grid_cells()), 0);
  }
  const auto visit = [&](Cell c) {
    const int index = indices.cell_to_index(c);
    flood_visited_[static_cast<std::size_t>(index)] = 1;
    flood_touched_.push_back(index);
  };
  std::deque<Cell> open{root};
  visit(root);
  while (!open.empty()) {
    const Cell c = open.front();
    open.pop_front();
    add_cell(region, c);
    for (const Cell offset : gen_adj::kCardinalDirectionsAround) {
      const Cell next = c + offset;
      if (!next.in_bounds(map_->size()) || flood_visited_[static_cast<std::size_t>(indices.cell_to_index(next))] != 0 ||
          !region.extents_limit.contains(next) || expected_region_type(next, *map_) != region.type) {
        continue;
      }
      visit(next);
      open.push_back(next);
    }
  }
  for (const int index : flood_touched_) flood_visited_[static_cast<std::size_t>(index)] = 0;
  flood_touched_.clear();
}

void RegionMaker::add_cell(Region& region, Cell c) {
  map_->region_grid().set_region_at(c, &region);
  new_reg_cells_.push_back(c);
  CellRect& extents = region.extents_close;
  extents.min_x = std::min(extents.min_x, c.x);
  extents.max_x = std::max(extents.max_x, c.x);
  extents.min_z = std::min(extents.min_z, c.z);
  extents.max_z = std::max(extents.max_z, c.z);
  if (c.x == 0 || c.x == map_->size().x - 1 || c.z == 0 || c.z == map_->size().z - 1) region.touches_map_edge = true;
}

void RegionMaker::create_links(Region& region) {
  const int cells = map_->cell_indices().num_grid_cells();
  for (std::vector<std::uint8_t>& set : links_processed_at_) {
    if (set.size() != static_cast<std::size_t>(cells)) set.assign(static_cast<std::size_t>(cells), 0);
  }
  for (const int slot : links_processed_cells_) {
    links_processed_at_[static_cast<std::size_t>(slot % 4)][static_cast<std::size_t>(slot / 4)] = 0;
  }
  links_processed_cells_.clear();
  // new_reg_cells_ does not change while the links are made.
  for (const Cell c : new_reg_cells_) {
    sweep_in_two_directions_and_try_to_create_link(region, Rot4::north(), c);
    sweep_in_two_directions_and_try_to_create_link(region, Rot4::south(), c);
    sweep_in_two_directions_and_try_to_create_link(region, Rot4::east(), c);
    sweep_in_two_directions_and_try_to_create_link(region, Rot4::west(), c);
  }
}

void RegionMaker::sweep_in_two_directions_and_try_to_create_link(Region& region, Rot4 potential_other_region_dir,
                                                                  Cell c) {
  const CellIndices& indices = map_->cell_indices();
  const int dir = potential_other_region_dir.as_int();
  std::vector<std::uint8_t>& processed = links_processed_at_[static_cast<std::size_t>(dir)];
  const auto add_processed = [&](Cell cell) {
    const int index = indices.cell_to_index(cell);
    std::uint8_t& flag = processed[static_cast<std::size_t>(index)];
    if (flag != 0) throw std::logic_error("RegionMaker: we've processed the same cell twice");
    flag = 1;
    links_processed_cells_.push_back(index * 4 + dir);
  };
  if (processed[static_cast<std::size_t>(indices.cell_to_index(c))] != 0) return;
  const RegionGrid& grid = map_->region_grid();
  const Cell facing = potential_other_region_dir.facing_cell();
  const Cell c2 = c + facing;
  if (c2.in_bounds(map_->size()) && grid.get_region_at_no_rebuild_invalid_allowed(c2) == &region) return;
  const RegionType expected = expected_region_type(c2, *map_);
  if (expected == RegionType::None) return;
  const Rot4 rot = potential_other_region_dir.rotated(RotationDirection::Clockwise);
  const Cell along = rot.facing_cell();
  int num = 0;
  int num2 = 0;
  add_processed(c);
  if (!is_one_cell_region(expected)) {
    while (true) {
      const Cell cell = c + along * (num + 1);
      if (!cell.in_bounds(map_->size()) || grid.get_region_at_no_rebuild_invalid_allowed(cell) != &region ||
          expected_region_type(cell + facing, *map_) != expected) {
        break;
      }
      add_processed(cell);
      ++num;
    }
    while (true) {
      const Cell cell = c - along * (num2 + 1);
      if (!cell.in_bounds(map_->size()) || grid.get_region_at_no_rebuild_invalid_allowed(cell) != &region ||
          expected_region_type(cell + facing, *map_) != expected) {
        break;
      }
      add_processed(cell);
      ++num2;
    }
  }
  EdgeSpan span;
  span.length = num + num2 + 1;
  if (potential_other_region_dir == Rot4::north()) {
    span.dir = SpanDirection::East;
    span.root = c - along * num2;
    ++span.root.z;
  } else if (potential_other_region_dir == Rot4::south()) {
    span.dir = SpanDirection::East;
    span.root = c + along * num;
  } else if (potential_other_region_dir == Rot4::east()) {
    span.dir = SpanDirection::North;
    span.root = c + along * num;
    ++span.root.x;
  } else {
    span.dir = SpanDirection::North;
    span.root = c - along * num2;
  }
  RegionLink& link = map_->region_link_database().link_from(span);
  link.register_region(region);
  region.links.push_back(&link);
}

void RegionMaker::register_things_in_region_listers(Region& region) {
  const CellRect rect = region.extents_close.expanded_by(1).clip_inside_map(map_->size());
  const RegionGrid& grid = map_->region_grid();
  std::unordered_set<ThingId> processed;
  for (const Cell item : rect) {
    bool touches = false;
    for (const Cell offset : gen_adj::kAdjacentCellsAndInside) {
      const Cell c = item + offset;
      // GetValidRegionAt, whose rebuild does nothing while one runs.
      if (c.in_bounds(map_->size()) && grid.get_valid_region_at_no_rebuild(c) == &region) {
        touches = true;
        break;
      }
    }
    if (!touches) continue;
    // RegionListersUpdater.RegisterAllAt with the processed things.
    for (Thing* thing : map_->thing_grid().things_list_at(item)) {
      if (processed.insert(thing->id).second) register_in_regions(*thing, *map_);
    }
  }
}

// ---- RegionDirtyer ------------------------------------------------------------------------

RegionDirtyer::RegionDirtyer(Map& map)
    : map_(&map), dirty_flag_(static_cast<std::size_t>(map.cell_indices().num_grid_cells()), 0) {}

void RegionDirtyer::add_dirty_cell(Cell c) {
  std::uint8_t& flag = dirty_flag_[static_cast<std::size_t>(map_->cell_indices().cell_to_index(c))];
  if (flag != 0) return;
  flag = 1;
  dirty_cells_.push_back(c);
}

void RegionDirtyer::notify_walkability_changed(Cell c, bool new_walkability) {
  regions_to_dirty_.clear();
  const RegionGrid& grid = map_->region_grid();
  for (const Cell offset : gen_adj::kAdjacentCellsAndInside) {
    const Cell c2 = c + offset;
    if (!c2.in_bounds(map_->size())) continue;
    Region* region = grid.get_region_at_no_rebuild_invalid_allowed(c2);
    if (region != nullptr && region->valid) regions_to_dirty_.push_back(region);
  }
  const std::vector<Region*> regions = regions_to_dirty_;
  regions_to_dirty_.clear();
  for (Region* region : regions) set_region_dirty(*region);
  if (new_walkability) add_dirty_cell(c);
}

void RegionDirtyer::dirty_region_for_thing(const Thing& thing) {
  regions_to_dirty_.clear();
  const RegionGrid& grid = thing.map->region_grid();
  for (const Cell c : gen_adj::occupied_rect(thing).expanded_by(1).clip_inside_map(thing.map->size())) {
    Region* region = grid.get_valid_region_at_no_rebuild(c);
    if (region != nullptr) regions_to_dirty_.push_back(region);
  }
  const std::vector<Region*> regions = regions_to_dirty_;
  regions_to_dirty_.clear();
  for (Region* region : regions) set_region_dirty(*region);
}

void RegionDirtyer::set_all_clean() {
  for (const Cell c : dirty_cells_) dirty_flag_[static_cast<std::size_t>(map_->cell_indices().cell_to_index(c))] = 0;
  dirty_cells_.clear();
}

void RegionDirtyer::set_region_dirty(Region& region, bool add_cells_to_dirty_cells) {
  if (!region.valid) return;
  region.valid = false;
  region.set_district(nullptr);
  for (RegionLink* link : region.links) link->deregister(region);
  region.links.clear();
  region.lister_things().clear();
  if (!add_cells_to_dirty_cells) return;
  for (const Cell c : region.cells()) add_dirty_cell(c);
}

void RegionDirtyer::set_all_dirty() {
  set_all_clean();
  const IntVec2 size = map_->size();
  for (int z = 0; z < size.z; ++z) {
    for (int x = 0; x < size.x; ++x) add_dirty_cell(Cell(x, z));
  }
  for (Region* region : map_->region_grid().all_regions_no_rebuild_invalid_allowed()) {
    set_region_dirty(*region, false);
  }
}

// ---- RegionAndRoomUpdater -----------------------------------------------------------------

bool RegionAndRoomUpdater::anything_to_rebuild() const {
  return map_->region_dirtyer().any_dirty() || !initialized_;
}

void RegionAndRoomUpdater::rebuild_all_regions_and_rooms() {
  map_->region_dirtyer().set_all_dirty();
  try_rebuild_dirty_regions_and_rooms();
}

void RegionAndRoomUpdater::try_rebuild_dirty_regions_and_rooms() {
  // Every region lookup asks: a clean, initialized grid has nothing to do.
  if (working_ || (initialized_ && !map_->region_dirtyer().any_dirty())) return;
  const FlagScope working(working_);
  if (!initialized_) rebuild_all_regions_and_rooms();
  if (!map_->region_dirtyer().any_dirty()) return;
  regenerate_new_regions_from_dirty_cells();
  create_or_update_rooms();
  new_regions_.clear();
  map_->region_dirtyer().set_all_clean();
  initialized_ = true;
}

void RegionAndRoomUpdater::regenerate_new_regions_from_dirty_cells() {
  new_regions_.clear();
  const std::vector<Cell>& dirty = map_->region_dirtyer().dirty_cells();
  for (std::size_t i = 0; i < dirty.size(); ++i) {
    const Cell c = dirty[i];
    if (region_at(c, *map_, kRegionSetAll) != nullptr) continue;
    if (Region* region = map_->region_maker().try_generate_region_from(c)) new_regions_.push_back(region);
  }
}

void RegionAndRoomUpdater::create_or_update_rooms() {
  new_districts_.clear();
  reused_old_districts_.clear();
  new_rooms_.clear();
  reused_old_rooms_.clear();
  const int num_region_groups = combine_new_regions_into_contiguous_groups();
  create_or_attach_to_existing_districts(num_region_groups);
  const int num_rooms = combine_new_and_reused_districts_into_contiguous_rooms();
  create_or_attach_to_existing_rooms(num_rooms);
  notify_affected_districts_and_rooms();
  new_districts_.clear();
  reused_old_districts_.clear();
  new_rooms_.clear();
  reused_old_rooms_.clear();
}

int RegionAndRoomUpdater::combine_new_regions_into_contiguous_groups() {
  int num = 0;
  for (Region* region : new_regions_) {
    if (region->new_region_group_index < 0) flood_and_set_new_region_index(*region, num++);
  }
  return num;
}

void RegionAndRoomUpdater::create_or_attach_to_existing_districts(int num_region_groups) {
  for (int i = 0; i < num_region_groups; ++i) {
    current_region_group_.clear();
    for (Region* region : new_regions_) {
      if (region->new_region_group_index == i) current_region_group_.push_back(region);
    }
    if (!allows_multiple_regions_per_district(current_region_group_.front()->type)) {
      if (current_region_group_.size() != 1) {
        throw std::logic_error("Region type doesn't allow multiple regions per district but the group has several");
      }
      District& district = map_->region_grid().make_new_district();
      current_region_group_.front()->set_district(&district);
      new_districts_.push_back(&district);
      continue;
    }
    bool multiple_old_neighbor_districts = false;
    District* existing = find_current_region_group_neighbor_with_most_regions(multiple_old_neighbor_districts);
    if (existing == nullptr) {
      new_districts_.push_back(&flood_and_set_districts(*current_region_group_.front(), *map_, nullptr));
    } else if (!multiple_old_neighbor_districts) {
      for (Region* region : current_region_group_) region->set_district(existing);
      add_unique(reused_old_districts_, existing);
    } else {
      flood_and_set_districts(*current_region_group_.front(), *map_, existing);
      add_unique(reused_old_districts_, existing);
    }
  }
}

int RegionAndRoomUpdater::combine_new_and_reused_districts_into_contiguous_rooms() {
  int num = 0;
  for (District* district : reused_old_districts_) district->new_or_reused_room_index = -1;
  std::vector<District*> all = reused_old_districts_;
  all.insert(all.end(), new_districts_.begin(), new_districts_.end());
  std::vector<District*> stack;
  for (District* item : all) {
    if (item->new_or_reused_room_index >= 0) continue;
    stack.clear();
    stack.push_back(item);
    item->new_or_reused_room_index = num;
    while (!stack.empty()) {
      District* district = stack.back();
      stack.pop_back();
      for (District* neighbor : district->neighbors()) {
        if (neighbor->new_or_reused_room_index < 0 && should_be_in_the_same_room(*district, *neighbor)) {
          neighbor->new_or_reused_room_index = num;
          stack.push_back(neighbor);
        }
      }
    }
    ++num;
  }
  return num;
}

void RegionAndRoomUpdater::create_or_attach_to_existing_rooms(int num_rooms) {
  for (int i = 0; i < num_rooms; ++i) {
    current_district_group_.clear();
    for (District* district : reused_old_districts_) {
      if (district->new_or_reused_room_index == i) current_district_group_.push_back(district);
    }
    for (District* district : new_districts_) {
      if (district->new_or_reused_room_index == i) current_district_group_.push_back(district);
    }
    bool multiple_old_neighbor_rooms = false;
    Room* room = find_current_room_neighbor_with_most_regions(multiple_old_neighbor_rooms);
    if (room == nullptr) {
      Room& made = map_->region_grid().make_new_room();
      flood_and_set_rooms(*current_district_group_.front(), made);
      new_rooms_.push_back(&made);
    } else if (!multiple_old_neighbor_rooms) {
      for (District* district : current_district_group_) district->set_room(room);
      add_unique(reused_old_rooms_, room);
    } else {
      flood_and_set_rooms(*current_district_group_.front(), *room);
      add_unique(reused_old_rooms_, room);
    }
  }
}

void RegionAndRoomUpdater::flood_and_set_rooms(District& start, Room& room) {
  std::vector<District*> stack{&start};
  std::vector<District*> visited{&start};
  while (!stack.empty()) {
    District* district = stack.back();
    stack.pop_back();
    district->set_room(&room);
    for (District* neighbor : district->neighbors()) {
      if (!contains(visited, neighbor) && should_be_in_the_same_room(*district, *neighbor)) {
        stack.push_back(neighbor);
        visited.push_back(neighbor);
      }
    }
  }
}

void RegionAndRoomUpdater::notify_affected_districts_and_rooms() {
  for (District* district : reused_old_districts_) district->notify_room_shape_or_contained_beds_changed();
  for (District* district : new_districts_) district->notify_room_shape_or_contained_beds_changed();
  for (Room* room : reused_old_rooms_) room->notify_room_shape_changed();
  for (Room* room : new_rooms_) room->notify_room_shape_changed();
}

District* RegionAndRoomUpdater::find_current_region_group_neighbor_with_most_regions(
    bool& multiple_old_neighbor_districts) {
  multiple_old_neighbor_districts = false;
  District* district = nullptr;
  for (const Region* region : current_region_group_) {
    // Region.NeighborsOfSameType.
    region->for_each_neighbor([&](Region& neighbor) {
      if (neighbor.type != region->type) return;
      District* other = neighbor.district();
      if (other == nullptr || contains(reused_old_districts_, other)) return;
      if (district == nullptr) {
        district = other;
      } else if (other != district) {
        multiple_old_neighbor_districts = true;
        if (other->region_count() > district->region_count()) district = other;
      }
    });
  }
  return district;
}

Room* RegionAndRoomUpdater::find_current_room_neighbor_with_most_regions(bool& multiple_old_neighbor_rooms) {
  multiple_old_neighbor_rooms = false;
  Room* room = nullptr;
  for (const District* district : current_district_group_) {
    for (const District* neighbor : district->neighbors()) {
      Room* other = neighbor->room();
      if (other == nullptr || !should_be_in_the_same_room(*district, *neighbor) || contains(reused_old_rooms_, other)) {
        continue;
      }
      if (room == nullptr) {
        room = other;
      } else if (other != room) {
        multiple_old_neighbor_rooms = true;
        if (other->region_count() > room->region_count()) room = other;
      }
    }
  }
  return room;
}

// ---- RegionAndRoomQuery -------------------------------------------------------------------

Region* region_at(Cell c, const Map& map, RegionTypeMask allowed) {
  if (!c.in_bounds(map.size())) return nullptr;
  Region* region = map.region_grid().get_valid_region_at(c);
  return region != nullptr && region_type_in(region->type, allowed) ? region : nullptr;
}

Region* get_region(const Thing& thing, RegionTypeMask allowed) {
  if (!thing.spawned) return nullptr;
  return region_at(thing.position, *thing.map, allowed);
}

District* district_at(Cell c, const Map& map, RegionTypeMask allowed) {
  Region* region = region_at(c, map, allowed);
  return region != nullptr ? region->district() : nullptr;
}

District* district_at_fast(Cell c, const Map& map, RegionTypeMask allowed) {
  Region* region = map.region_grid().get_valid_region_at(c);
  return region != nullptr && region_type_in(region->type, allowed) ? region->district() : nullptr;
}

Room* room_at(Cell c, const Map& map, RegionTypeMask allowed) {
  District* district = district_at(c, map, allowed);
  return district != nullptr ? district->room() : nullptr;
}

Room* get_room(const Thing& thing, RegionTypeMask allowed) {
  const Thing* parent = spawned_parent_or_me(thing);
  return parent != nullptr ? room_at(parent->position, *parent->map, allowed) : nullptr;
}

// ---- RegionListersUpdater -----------------------------------------------------------------

void get_touchable_regions(const Thing& thing, const Map& map, std::vector<Region*>& out,
                           bool allow_adjacent_even_if_cant_touch) {
  out.clear();
  const CellRect rect = gen_adj::occupied_rect(thing);
  const RegionGrid& grid = map.region_grid();
  // RegionListersUpdater.CanRegisterInAdjacentRegions is always true.
  for (const Cell c : rect.expanded_by(1)) {
    if (!c.in_bounds(map.size())) continue;
    Region* region = grid.get_valid_region_at_no_rebuild(c);
    if (region == nullptr || !passable(region->type) || contains(out, region)) continue;
    if (rect.contains(c) || allow_adjacent_even_if_cant_touch ||
        can_reach_immediate(c, LocalTarget(const_cast<Thing*>(&thing)), map, PathEndMode::Touch, nullptr)) {
      out.push_back(region);
    }
  }
}

void register_in_regions(Thing& thing, const Map& map) {
  if (thing.def->category == ThingCategory::Projectile) return;
  std::vector<Region*> regions;
  get_touchable_regions(thing, map, regions);
  for (Region* region : regions) {
    if (!region->lister_things().contains(thing)) region->lister_things().add(thing);
  }
}

void deregister_in_regions(Thing& thing, const Map& map) {
  if (thing.def->category == ThingCategory::Projectile) return;
  std::vector<Region*> regions;
  get_touchable_regions(thing, map, regions, true);
  for (Region* region : regions) {
    if (region->lister_things().contains(thing)) region->lister_things().remove(thing);
  }
}

}  // namespace rwsim
