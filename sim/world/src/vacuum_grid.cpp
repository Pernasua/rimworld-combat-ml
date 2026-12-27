#include "rwsim/world/vacuum_grid.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "rwsim/core/hashing.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
namespace {

constexpr int kOutdoor = 0;
constexpr int kUpdateInterval = 250;
constexpr float kSecondsPerUpdate = 4.1666665f;
constexpr std::array<Cell, 4> kCardinals{{{0, 1}, {1, 0}, {0, -1}, {-1, 0}}};

bool airtight(const Building& building) {
  const auto& props = *building.def->building;
  return props.is_airtight ||
         (props.is_stuffable_airtight && building.stuff != nullptr && building.stuff->stuff_props &&
          building.stuff->stuff_props->is_airtight);
}

bool exchanges_air(const Building& building) {
  if (building.def->thing_class == "Building_VacBarrier") return !building.power_on.value_or(false);
  if (building.door && building.door->open) return true;
  return !airtight(building) || building.def->building->always_exchange_vacuum;
}

void add_unique(std::vector<int>& entries, int value) {
  if (std::ranges::find(entries, value) == entries.end()) entries.push_back(value);
}

}  // namespace

bool vacuum_immune_race(const Pawn& pawn) {
  const auto& race = race_props(pawn);
  return race.is_mechanoid() || !race.is_flesh() || !breathes_air(pawn);
}

float vacuum_resistance(const Pawn& pawn) {
  if (vacuum_immune_race(pawn)) return 1.0f;
  const World& world = pawn.map->world();
  return world.stats->stat_value(pawn, world.pack().get<StatDef>("VacuumResistance"), true);
}

bool harmed_by_vacuum(const Pawn& pawn) { return vacuum_resistance(pawn) < 1.0f; }

bool concerned_by_vacuum(const Pawn& pawn) { return vacuum_resistance(pawn) < 0.75f; }

float vacuum_at(const Map& map, Cell cell) {
  return map.vacuum() == nullptr ? 0.0f : map.vacuum()->at(cell);
}

float VacuumGrid::at(Cell cell) const {
  if (!cell.in_bounds(map_->size()) || cells_.empty()) return 1.0f;
  const auto& room = rooms_[cells_[map_->cell_indices().cell_to_index(cell)]];
  return room.vacuum <= 0.01f ? 0.0f : room.vacuum;
}

void VacuumGrid::refresh() {
  const auto roof_version = map_->roof_grid().version();
  const auto terrain_version = map_->terrain_grid().version();
  const auto edifice_version = map_->edifice_grid().version();
  if (!cells_.empty() && roof_version == roof_version_ && terrain_version == terrain_version_ &&
      edifice_version == edifice_version_) return;
  roof_version_ = roof_version;
  terrain_version_ = terrain_version;
  edifice_version_ = edifice_version;
  rebuild();
}

void VacuumGrid::rebuild() {
  const std::vector<int> old_cells = std::move(cells_);
  const std::vector<RoomAir> old_rooms = std::move(rooms_);
  const auto& indices = map_->cell_indices();
  const auto& regions = map_->region_grid().direct_grid();
  cells_.assign(regions.size(), kOutdoor);
  rooms_ = {{0, 1.0f, true, false}};
  passages_.clear();

  // Room IDs are assigned in the simulation's deterministic creation order.
  int largest_id = -1;
  for (const Room* room : map_->region_grid().all_rooms()) largest_id = std::max(largest_id, room->id);
  std::vector<int> air_by_room(static_cast<std::size_t>(largest_id + 1), kOutdoor);
  for (const Room* room : map_->region_grid().all_rooms()) {
    air_by_room[room->id] = static_cast<int>(rooms_.size());
    rooms_.push_back({0, 0.0f, false, room->is_doorway()});
  }
  std::vector<int> previous_counts(rooms_.size(), 0);
  for (int i = 0; i < indices.num_grid_cells(); ++i) {
    const Region* region = regions[i];
    const Room* room = region != nullptr && region->valid ? region->room() : nullptr;
    if (room == nullptr || !passable(region->type)) continue;
    const int air_index = air_by_room[room->id];
    cells_[i] = air_index;
    auto& air = rooms_[air_index];
    ++air.cells;
    const Cell cell = indices.index_to_cell(i);
    air.exposed = air.exposed || !map_->roof_grid().roofed(i) ||
                  map_->terrain_grid().terrain_at(i)->exposes_to_vacuum || cell.x == 0 || cell.z == 0 ||
                  cell.x == map_->size().x - 1 || cell.z == map_->size().z - 1;
    // An impassable space tile has no passable region of its own. A missing
    // foundation can therefore expose a room through its border.
    if (!air.exposed) {
      for (Cell offset : kCardinals) {
        const Cell neighbor = cell + offset;
        if (!neighbor.in_bounds(map_->size())) continue;
        const int next = indices.cell_to_index(neighbor);
        const auto* wall = map_->edifice_grid()[next];
        if (map_->terrain_grid().terrain_at(next)->exposes_to_vacuum &&
            (wall == nullptr || (wall->def->passability != Traversability::Impassable && !wall->door))) {
          air.exposed = true;
          break;
        }
      }
    }
    if (!old_cells.empty() && old_cells[i] != kOutdoor) {
      air.vacuum += old_rooms[old_cells[i]].vacuum;
      ++previous_counts[air_index];
    }
  }
  // Preserve existing air across room splits and merges by cell volume.
  for (std::size_t i = 1; i < rooms_.size(); ++i) {
    auto& room = rooms_[i];
    if (room.exposed) room.vacuum = 1.0f;
    else if (previous_counts[i] != 0) room.vacuum /= static_cast<float>(previous_counts[i]);
  }

  for (const Thing* thing : map_->lister_things().things_in_group(ThingRequestGroup::BuildingArtificial)) {
    const Building* building = as_building(*thing);
    if (building == nullptr || !building->def->building || !building->def->building->is_edifice) continue;
    const auto& props = *building->def->building;
    if (!building->door && !props.can_exchange_vacuum && !props.always_exchange_vacuum &&
        (airtight(*building) || !props.is_wall)) continue;
    const CellRect rect = gen_adj::occupied_rect(*building);
    const int origin = cells_[indices.cell_to_index(building->position)];
    const int doorway = rooms_[origin].doorway ? origin : kOutdoor;
    Passage passage{building, doorway, {}};
    for (Cell part : rect.cells()) {
      for (Cell offset : kCardinals) {
        const Cell cell = part + offset;
        if (rect.contains(cell)) continue;
        if (!cell.in_bounds(map_->size())) {
          add_unique(passage.neighbors, kOutdoor);
          continue;
        }
        const int index = indices.cell_to_index(cell);
        const int next = cells_[index];
        if (next == doorway &&
            (next != kOutdoor || !map_->terrain_grid().terrain_at(index)->exposes_to_vacuum)) continue;
        add_unique(passage.neighbors, next);
      }
    }
    if (!passage.neighbors.empty()) passages_.push_back(std::move(passage));
  }
  adjacent_.resize(rooms_.size());
  previous_.resize(rooms_.size());
  vents_to_space_.resize(rooms_.size());
  frontier_.clear();
  update_doorways();
}

void VacuumGrid::update_doorways() {
  // Room.Vacuum reads the neighbors when a pawn stands in a doorway.
  for (const auto& passage : passages_) {
    if (passage.doorway == kOutdoor) continue;
    RoomAir& doorway = rooms_[passage.doorway];
    if (doorway.exposed) continue;
    float total = 0.0f;
    for (int neighbor : passage.neighbors) total += rooms_[neighbor].vacuum;
    doorway.vacuum = total / static_cast<float>(passage.neighbors.size());
  }
}

void VacuumGrid::tick() {
  if (!map_->is_hash_interval_tick(kUpdateInterval)) return;
  refresh();
  for (std::size_t i = 0; i < rooms_.size(); ++i) {
    previous_[i] = rooms_[i].vacuum;
    adjacent_[i].clear();
    vents_to_space_[i] = rooms_[i].exposed;
  }
  frontier_.clear();
  for (std::size_t i = 0; i < rooms_.size(); ++i) {
    if (rooms_[i].exposed) frontier_.push_back(static_cast<int>(i));
  }
  for (const auto& passage : passages_) {
    if (!passage.building->spawned || !exchanges_air(*passage.building)) continue;
    for (int room : passage.neighbors) {
      for (int neighbor : passage.neighbors) {
        if (room != neighbor) add_unique(adjacent_[room], neighbor);
      }
    }
  }
  // One walk from the exposed rooms replaces per-room searches for a vent path.
  for (std::size_t i = 0; i < frontier_.size(); ++i) {
    for (int neighbor : adjacent_[frontier_[i]]) {
      if (vents_to_space_[neighbor]) continue;
      vents_to_space_[neighbor] = true;
      frontier_.push_back(neighbor);
    }
  }
  for (std::size_t i = 1; i < rooms_.size(); ++i) {
    RoomAir& room = rooms_[i];
    if (room.doorway || room.exposed || adjacent_[i].empty()) continue;
    float total = previous_[i] * static_cast<float>(room.cells);
    int volume = room.cells;
    int interior_volume = room.cells;
    for (int neighbor : adjacent_[i]) {
      const RoomAir& other = rooms_[neighbor];
      const int cells = std::max(other.cells, 1);
      total += previous_[neighbor] * static_cast<float>(cells);
      volume += cells;
      if (!other.exposed) interior_volume += cells;
    }
    // VacuumComponent.ExchangeRoomVacuum. Exposed volume is an inexhaustible
    // sink, so a direct path keeps bleeding air after neighbors equalize.
    const float hundreds = static_cast<float>(interior_volume) / 100.0f;
    const float leak = vents_to_space_[i] ? std::min(0.1f / hundreds, 1.0f) : 0.0f;
    const float equilibrium = mathf::clamp(total / static_cast<float>(volume) + leak, -0.1f, 1.0f);
    const float exchange = (equilibrium - previous_[i]) * 1.0416666f * std::min(0.5f / hundreds, 1.0f);
    room.vacuum = mathf::clamp(previous_[i] + exchange, -0.1f, 1.0f);
  }
  update_doorways();
}

void VacuumGrid::push_oxygen(const Building& pump) {
  const auto* props = pump.def->comp_properties<CompProperties_OxygenPusher>();
  if (props == nullptr || (props->requires_power && !pump.power_on.value_or(false))) return;
  refresh();
  auto& room = rooms_[cells_[map_->cell_indices().cell_to_index(pump.position)]];
  if (room.exposed || room.cells == 0) return;
  const float air = 100.0f / static_cast<float>(room.cells) * props->air_per_second_per_hundred_cells;
  room.vacuum = std::max(-0.1f, room.vacuum - air * kSecondsPerUpdate);
}

void VacuumGrid::hash_into(Fnv1a64& hash) const {
  for (const auto& room : rooms_) hash.f32(room.vacuum);
  for (int room : cells_) hash.i32(room);
}

}  // namespace rwsim
