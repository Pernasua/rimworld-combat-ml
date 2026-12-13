#include "rwsim/world/gas_grid.hpp"

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <stdexcept>
#include <string>

#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/vacuum_grid.hpp"
#include "rwsim/world/rng_purposes.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// GasGrid's dissipation amounts per visit, before the roof factor (blind
// smoke's is GasGrid::kDissipationBlindSmoke).
constexpr int kDissipationToxGas = 3;
constexpr int kDissipationRotStink = 4;
constexpr int kDissipationDeadlifeDust = 3;
// GasGrid.MinDiffusion.
constexpr int kMinDiffusion = 17;
// GasGrid.AnyGasCheckIntervalTicks.
constexpr int kAnyGasCheckIntervalTicks = 600;
// GasGrid.MaxOverflowFloodfillRadius.
constexpr float kMaxOverflowFloodfillRadius = 40.0f;

// GasGrid.AdjustedDensity: a density above 255 keeps 255 and returns the rest
// as overflow; one below 0 is 0.
std::uint8_t adjusted_density(int density, int& overflow) {
  if (density > GasGrid::kMaxGasPerCell) {
    overflow = density - GasGrid::kMaxGasPerCell;
    return static_cast<std::uint8_t>(GasGrid::kMaxGasPerCell);
  }
  overflow = 0;
  return static_cast<std::uint8_t>(std::max(density, 0));
}

// GasGrid.TryDiffuseIndividualGas: a cell holding at least 17 gives half the
// difference to a neighbour holding less, when that half is at least 17.
bool try_diffuse_individual_gas(int& gas_a, int& gas_b) {
  if (gas_a < kMinDiffusion) return false;
  const int half = std::abs(gas_a - gas_b) / 2;
  if (gas_a > gas_b && half >= kMinDiffusion) {
    gas_a -= half;
    gas_b += half;
    return true;
  }
  return false;
}

// One dissipation step of a gas: the amount scaled by the cell's factor and
// rounded (Mathf.RoundToInt), the density floored at 0.
int dissipated(int density, int amount, float factor) {
  if (density <= 0) return density;
  return std::max(density - mathf::round_to_int(static_cast<float>(amount) * factor), 0);
}

}  // namespace

GasGrid::GasGrid(Map& map)
    : map_(&map),
      indices_(map.cell_indices()),
      density_(static_cast<std::size_t>(map.cell_indices().num_grid_cells()), 0u),
      cardinal_directions_(gen_adj::kCardinalDirections),
      flood_visited_(static_cast<std::size_t>(map.cell_indices().num_grid_cells()), 0u) {
  const int area = map.cell_indices().num_grid_cells();
  Rand rand = map.world().rand(rng_purpose::kWorldGasGridCycleStart, ThingId{0});
  cycle_index_diffusion_ = rand.range(0, area / 2);
}

void GasGrid::throw_off_map(Cell c) { throw std::out_of_range("gas grid cell " + to_string(c) + " is off the map"); }

float GasGrid::density_percent_at(Cell c, GasType gas) const {
  return static_cast<float>(density_at(c, gas)) / 255.0f;
}

void GasGrid::recalculate_ever_had_gas() {
  any_gas_ever_added_ = std::ranges::any_of(density_, [](std::uint32_t packed) { return packed != 0u; });
}

void GasGrid::set_direct(int index, std::uint8_t smoke, std::uint8_t toxic, std::uint8_t rot_stink,
                         std::uint8_t deadlife) {
  const std::size_t at = static_cast<std::size_t>(index);
  const bool had_smoke = (density_[at] & 0xFFu) != 0u;
  const bool has_smoke = smoke != 0u;
  if (had_smoke != has_smoke) blind_smoke_cells_ += has_smoke ? 1 : -1;
  density_[at] = (static_cast<std::uint32_t>(rot_stink) << 16) | (static_cast<std::uint32_t>(toxic) << 8) |
                 static_cast<std::uint32_t>(smoke) | (static_cast<std::uint32_t>(deadlife) << 24);
}

void GasGrid::tick() {
  if (!calculate_gas_effects()) return;
  const int area = map_->cell_indices().num_grid_cells();
  const std::vector<Cell>& cells = map_->cells_in_random_order();
  int count = mathf::ceil_to_int(static_cast<float>(area) * (1.0f / 64.0f));
  for (int i = 0; i < count; ++i) {
    if (cycle_index_dissipation_ >= area) cycle_index_dissipation_ = 0;
    try_dissipate_gases(map_->cell_indices().cell_to_index(cells[static_cast<std::size_t>(cycle_index_dissipation_)]));
    ++cycle_index_dissipation_;
  }
  count = mathf::ceil_to_int(static_cast<float>(area) * (1.0f / 32.0f));
  Rand rand = map_->world().rand(rng_purpose::kWorldGasDiffusion, ThingId{0});
  for (int i = 0; i < count; ++i) {
    if (cycle_index_diffusion_ >= area) cycle_index_diffusion_ = 0;
    try_diffuse_gases(cells[static_cast<std::size_t>(cycle_index_diffusion_)], rand);
    ++cycle_index_diffusion_;
  }
  if (map_->is_hash_interval_tick(kAnyGasCheckIntervalTicks)) recalculate_ever_had_gas();
}

void GasGrid::add_gas(Cell c, GasType gas, int amount, bool can_overflow) {
  if (amount <= 0 || !gas_can_move_to(c)) return;
  any_gas_ever_added_ = true;
  gas_added_this_fight_ = true;
  const int i = index(c);
  std::uint8_t smoke = density_at(i, GasType::BlindSmoke);
  std::uint8_t toxic = density_at(i, GasType::ToxGas);
  std::uint8_t rot_stink = density_at(i, GasType::RotStink);
  std::uint8_t deadlife = density_at(i, GasType::DeadlifeDust);
  int overflow_amount = 0;
  // ModLister.CheckBiotech and CheckAnomaly pass: every DLC is active.
  switch (gas) {
    case GasType::BlindSmoke:
      smoke = adjusted_density(smoke + amount, overflow_amount);
      break;
    case GasType::ToxGas:
      toxic = adjusted_density(toxic + amount, overflow_amount);
      break;
    case GasType::RotStink:
      rot_stink = adjusted_density(rot_stink + amount, overflow_amount);
      break;
    case GasType::DeadlifeDust:
      deadlife = adjusted_density(deadlife + amount, overflow_amount);
      break;
  }
  set_direct(i, smoke, toxic, rot_stink, deadlife);
  if (can_overflow && overflow_amount > 0) overflow(c, gas, overflow_amount);
}

void GasGrid::overflow(Cell c, GasType gas, int amount) {
  if (amount <= 0) return;
  // FloodFiller.FloodFill from the cell with GasCanMoveTo as the pass check:
  // each cell is processed as it leaves the queue, the fill stops when the
  // processor reports the amount spent or after maxCellsToProcess cells, and
  // the neighbours of a processed cell join in CardinalDirectionsAround order.
  // The root passed GasCanMoveTo in AddGas.
  const int max_cells = gen_radial::num_cells_in_radius(kMaxOverflowFloodfillRadius);
  const IntVec2 size = map_->size();
  int remaining = amount;
  std::vector<int> visited{index(c)};
  flood_visited_[static_cast<std::size_t>(visited.front())] = 1;
  std::deque<Cell> open{c};
  int processed = 0;
  while (!open.empty()) {
    const Cell cell = open.front();
    open.pop_front();
    const int fits = std::min(remaining, kMaxGasPerCell - static_cast<int>(density_at(cell, gas)));
    if (fits > 0) {
      add_gas(cell, gas, fits, false);
      remaining -= fits;
    }
    if (remaining <= 0) break;
    if (++processed == max_cells) break;
    for (const Cell offset : gen_adj::kCardinalDirectionsAround) {
      const Cell next = cell + offset;
      if (!next.in_bounds(size)) continue;
      const int next_index = index(next);
      if (flood_visited_[static_cast<std::size_t>(next_index)] != 0 || !gas_can_move_to(next)) continue;
      flood_visited_[static_cast<std::size_t>(next_index)] = 1;
      visited.push_back(next_index);
      open.push_back(next);
    }
  }
  for (const int i : visited) flood_visited_[static_cast<std::size_t>(i)] = 0;
}

bool GasGrid::gas_can_move_to(Cell c) const {
  if (!c.in_bounds(map_->size())) return false;
  const Building* edifice = map_->edifice_grid()[c];
  if (edifice != nullptr && edifice->def->fillage() == FillCategory::Full) {
    // Building_Door.Open.
    return edifice->door.has_value() && edifice->door->open;
  }
  return true;
}

void GasGrid::notify_thing_spawned(const Thing& thing) {
  if (!thing.spawned || thing.def->fillage() != FillCategory::Full) return;
  for (const Cell c : gen_adj::occupied_rect(thing)) {
    if (any_gas_at(c)) set_direct(index(c), 0, 0, 0, 0);
  }
}

void GasGrid::try_dissipate_gases(int i) {
  if (density_[static_cast<std::size_t>(i)] == 0u) return;
  const Cell c = map_->cell_indices().index_to_cell(i);
  const float normal = map_->roof_grid().roofed(c) ? 0.5f : 1.0f;
  const float factor = normal + 25.0f * vacuum_at(*map_, c);
  const auto next = [&](GasType gas, int amount) {
    return static_cast<std::uint8_t>(dissipated(density_at(i, gas), amount, factor));
  };
  set_direct(i, next(GasType::BlindSmoke, kDissipationBlindSmoke), next(GasType::ToxGas, kDissipationToxGas),
             next(GasType::RotStink, kDissipationRotStink), next(GasType::DeadlifeDust, kDissipationDeadlifeDust));
}

void GasGrid::try_diffuse_gases(Cell c, Rand& rand) {
  const int i = index(c);
  int toxic = density_at(i, GasType::ToxGas);
  int rot_stink = density_at(i, GasType::RotStink);
  int deadlife = density_at(i, GasType::DeadlifeDust);
  if (toxic + rot_stink + deadlife < kMinDiffusion) return;
  bool changed = false;
  // GenList.Shuffle of the persistent direction list.
  for (std::size_t n = cardinal_directions_.size(); n > 1;) {
    --n;
    const int k = rand.range_inclusive(0, static_cast<int>(n));
    std::swap(cardinal_directions_[static_cast<std::size_t>(k)], cardinal_directions_[n]);
  }
  for (const Cell direction : cardinal_directions_) {
    const Cell next = c + direction;
    if (!gas_can_move_to(next)) continue;
    const int j = index(next);
    int toxic_b = density_at(j, GasType::ToxGas);
    int rot_stink_b = density_at(j, GasType::RotStink);
    int deadlife_b = density_at(j, GasType::DeadlifeDust);
    // Each gas is tried, whether or not an earlier one moved (the game ORs
    // the three results without short-circuiting).
    const bool moved_toxic = try_diffuse_individual_gas(toxic, toxic_b);
    const bool moved_rot = try_diffuse_individual_gas(rot_stink, rot_stink_b);
    const bool moved_deadlife = try_diffuse_individual_gas(deadlife, deadlife_b);
    if (moved_toxic || moved_rot || moved_deadlife) {
      set_direct(j, density_at(j, GasType::BlindSmoke), static_cast<std::uint8_t>(toxic_b),
                 static_cast<std::uint8_t>(rot_stink_b), static_cast<std::uint8_t>(deadlife_b));
      changed = true;
      // The game's early stop leaves deadlife dust out of the sum.
      if (toxic + rot_stink < kMinDiffusion) break;
    }
  }
  if (changed) {
    set_direct(i, density_at(i, GasType::BlindSmoke), static_cast<std::uint8_t>(toxic),
               static_cast<std::uint8_t>(rot_stink), static_cast<std::uint8_t>(deadlife));
  }
}

}  // namespace rwsim
