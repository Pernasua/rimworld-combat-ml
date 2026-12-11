#include "rwsim/world/map.hpp"

#include <stdexcept>
#include <utility>

#include "rwsim/core/gen_hash.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/world/glower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/rng_purposes.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/vacuum_grid.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

CellIndices checked_indices(IntVec2 size) {
  if (size.x <= 0 || size.z <= 0) throw std::invalid_argument("a map needs a positive size");
  return CellIndices(size);
}

}  // namespace

Map::Map(World& world, IntVec2 size)
    : world_(&world),
      cell_indices_(checked_indices(size)),
      pathing_(*this),
      reachability_(*this),
      region_grid_(*this),
      region_maker_(*this),
      region_dirtyer_(*this),
      region_and_room_updater_(*this),
      destination_reservations_(*this),
      thing_grid_(cell_indices_),
      glow_grid_(*this),
      terrain_grid_(cell_indices_, world.pack().get<TerrainDef>("Soil"),
                    world.pack().get<TerrainDef>("Sand"), thing_grid_, glow_grid_, pathing_),
      edifice_grid_(cell_indices_),
      cover_grid_(cell_indices_, thing_grid_),
      roof_grid_(cell_indices_, glow_grid_),
      lister_buildings_(world),
      map_pawns_(*this),
      attack_targets_cache_(*this),
      attack_target_reservations_(*this),
      avoid_grid_(*this),
      gas_grid_(*this),
      power_grid_(*this) {
  if (world.ruleset() == Ruleset::CombatExtended) {
    things_tracker_.emplace();
    // WeatherTracker's field initializer reads CE's fire values (half of
    // FireSpread.values.maxHumidity), so a pack set that declares the ruleset
    // without them (a test overlay) makes no tracker; the CE fire rules,
    // which need them, throw there.
    if (const FireSpreadExtension* values = find_fire_spread_values(world)) {
      weather_tracker_.emplace().humidity = values->max_humidity * 0.5f;
    }
  }
}

Map::~Map() = default;

void Map::enable_vacuum() { vacuum_ = std::make_unique<VacuumGrid>(*this); }

const std::vector<Cell>& Map::cells_in_random_order() const {
  if (!cells_in_random_order_.empty()) return cells_in_random_order_;
  const IntVec2 map_size = size();
  cells_in_random_order_.reserve(static_cast<std::size_t>(map_size.x * map_size.z));
  for (int z = 0; z < map_size.z; ++z) {
    for (int x = 0; x < map_size.x; ++x) cells_in_random_order_.emplace_back(x, z);
  }
  Rand rand = world_->rand(RngStreamKey{0, 0, rng_purpose::kWorldCellsInRandomOrder, 0});
  for (std::size_t n = cells_in_random_order_.size(); n > 1;) {
    --n;
    const int k = rand.range_inclusive(0, static_cast<int>(n));
    std::swap(cells_in_random_order_[static_cast<std::size_t>(k)], cells_in_random_order_[n]);
  }
  return cells_in_random_order_;
}

bool Map::is_hash_interval_tick(int interval) const {
  return gen::hash_offset_ticks(world_->tick(), kUniqueId) % interval == 0;
}

void Map::finalize_init() {
  for (const Pawn* pawn : map_pawns_.all_pawns_spawned()) {
    if (pawn->pather.moving) {
      throw std::logic_error("Map.FinalizeInit resumes the path of " + describe(*pawn) +
                             " (Pawn_PathFollower.TryResumePathingAfterLoading), which the sim has not ported");
    }
  }
  pathing_.recalculate_all_perceived_path_costs();
  region_and_room_updater_.rebuild_all_regions_and_rooms();
  if (vacuum_) vacuum_->refresh();
  power_grid_.update_connections();
  avoid_grid_.regenerate();
  gas_grid_.recalculate_ever_had_gas();
  for (const Thing* thing : lister_things_.all_things()) {
    if (has_glower(*thing) && !is_a(*thing, "Plant")) glower_update_lit(*this, *thing);
  }
}

void Map::map_update() {
  power_grid_.update_connections();
  region_grid_.update_clean();
  region_and_room_updater_.try_rebuild_dirty_regions_and_rooms();
  if (vacuum_) vacuum_->refresh();
  glow_grid_.glow_grid_update_first();
}

}  // namespace rwsim
