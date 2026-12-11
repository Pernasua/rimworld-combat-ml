#include "rwsim/combat/ce_lighting.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim::combat::ce {

namespace {

// LightingTracker's constants: FLASHAGE, the weights (WEIGHTS_DIG for the
// cardinal neighbours, WEIGHTS_COL for the diagonal ones) and their sum, and
// MUZZLEFLASH_MEAN.
constexpr int kFlashAge = 500;
constexpr float kWeightsDig = 0.8f;
constexpr float kWeightsCol = 0.5f;
constexpr float kWeightsSum = kWeightsDig * 4.0f + kWeightsCol * 4.0f + 1.0f;
constexpr float kMuzzleFlashMean = 13.0f;

// LightingTracker.AdjCells and AdjWeights, in the static constructor's order.
struct AdjCell {
  Cell offset;
  float weight;
};
constexpr std::array<AdjCell, 9> kAdjCells{{{{0, 0}, 1.0f},
                                            {{1, 1}, kWeightsCol},
                                            {{-1, 1}, kWeightsCol},
                                            {{1, -1}, kWeightsCol},
                                            {{-1, -1}, kWeightsCol},
                                            {{1, 0}, kWeightsDig},
                                            {{-1, 0}, kWeightsDig},
                                            {{0, 1}, kWeightsDig},
                                            {{0, -1}, kWeightsDig}}};

// The tracker sized to the map (LightingTracker's constructor: every grid
// NumGridCells long, the muzzle records default).
const LightingTrackerState& tracker(const World& world) {
  const LightingTrackerState& state = world.lighting_tracker;
  const auto cells = static_cast<std::size_t>(world.map().cell_indices().num_grid_cells());
  if (state.muzzle_grid.size() != cells) {
    state.muzzle_grid.assign(cells, MuzzleRecord{});
    state.glow_grid_cache.assign(cells, 0.0f);
    state.cover_grid_cache.assign(cells, 0.0f);
  }
  return state;
}

std::size_t index_of(const World& world, Cell c) {
  return static_cast<std::size_t>(world.map().cell_indices().cell_to_index(c));
}

// MuzzleRecord.Recent.
bool recent(const MuzzleRecord& record, int ticks_game) {
  return record.created_at >= 0 && ticks_game - record.created_at <= kFlashAge;
}

// MuzzleRecord.Intensity: decayed linearly over FLASHAGE ticks.
float decayed_intensity(const MuzzleRecord& record, int ticks_game) {
  const float age = static_cast<float>(ticks_game) - static_cast<float>(record.created_at);
  return record.intensity * (1.0f - mathf::min(age, static_cast<float>(kFlashAge)) / static_cast<float>(kFlashAge));
}

// new MuzzleRecord(intensity): stamped now and clamped to [0, 1] above 0.01,
// else empty (createdAt -1).
MuzzleRecord make_record(float intensity, int ticks_game) {
  if (intensity > 1e-2f) return MuzzleRecord{ticks_game, mathf::clamp01(intensity)};
  return MuzzleRecord{-1, 0.0f};
}

// MuzzleRecord's + operator: when either record is old, a new record of the
// larger raw intensity (Mathf.Max(first, second, 0)) stamped now; else the
// sum of both decayed by their ages.
MuzzleRecord add(const MuzzleRecord& first, const MuzzleRecord& second, int ticks_game) {
  if (!recent(first, ticks_game) || !recent(second, ticks_game)) {
    float largest = first.intensity;
    if (second.intensity > largest) largest = second.intensity;
    if (0.0f > largest) largest = 0.0f;
    return make_record(largest, ticks_game);
  }
  const float a = 1.0f - static_cast<float>(std::min(ticks_game - first.created_at, kFlashAge)) /
                             static_cast<float>(kFlashAge);
  const float b = 1.0f - static_cast<float>(std::min(ticks_game - second.created_at, kFlashAge)) /
                             static_cast<float>(kFlashAge);
  return make_record(a * first.intensity + b * second.intensity, ticks_game);
}

// LightingTracker.GameGlowAt: GlowGrid.GroundGlowAt, kept per tick.
float game_glow_at(const World& world, Cell source) {
  const LightingTrackerState& state = tracker(world);
  if (world.tick() != state.last_glow_tick) {
    std::ranges::fill(state.glow_grid_cache, -1.0f);
    state.last_glow_tick = world.tick();
  }
  float& glow = state.glow_grid_cache[index_of(world, source)];
  if (glow == -1.0f) glow = world.map().glow_grid().ground_glow_at(source);
  return glow;
}

}  // namespace

bool is_night(const World& world) { return world.map().conditions.sky_glow < 0.5f; }

void notify_shots_fired_at(World& world, Cell position, float intensity) {
  const Map& map = world.map();
  if (!position.in_bounds(map.size()) || intensity <= 1e-3f) return;
  const LightingTrackerState& state = tracker(world);
  for (const AdjCell& adj : kAdjCells) {
    const Cell cell = position + adj.offset;
    if (!cell.in_bounds(map.size())) continue;
    MuzzleRecord& record = state.muzzle_grid[index_of(world, cell)];
    record = add(record, make_record(intensity * adj.weight / kMuzzleFlashMean, world.tick()), world.tick());
  }
}

float glow_for_cell(const World& world, Cell position) {
  if (!position.in_bounds(world.map().size())) return 0.0f;
  const float glow = game_glow_at(world, position);
  const MuzzleRecord& record = tracker(world).muzzle_grid[index_of(world, position)];
  if (!recent(record, world.tick())) return glow;
  return mathf::clamp01(mathf::max(glow, decayed_intensity(record, world.tick()) * 0.75f));
}

float combat_glow_at(const World& world, Cell position) {
  float result = 0.0f;
  for (const AdjCell& adj : kAdjCells) result += adj.weight * glow_for_cell(world, position + adj.offset) / kWeightsSum;
  return mathf::min(result, is_night(world) ? 0.5f : 1.0f);
}

float combat_glow_at_for(const World& world, Cell source, Cell target) {
  const float glow_at_source = game_glow_at(world, source);
  // Daylight: being under a roof helps the defender only so much.
  if (glow_at_source > 0.5f) return mathf::max(combat_glow_at(world, target), glow_at_source / 2.0f);
  return combat_glow_at(world, target);
}

float highest_cover_at(const World& world, Cell position) {
  const LightingTrackerState& state = tracker(world);
  if (world.tick() != state.last_cover_tick) {
    std::ranges::fill(state.cover_grid_cache, -1.0f);
    state.last_cover_tick = world.tick();
  }
  float& cover_height = state.cover_grid_cache[index_of(world, position)];
  if (cover_height == -1.0f) {
    const Map& map = world.map();
    const Thing* pawn = gen_grid::get_first_pawn(position, map);
    const Thing* cover = gen_grid::get_cover(position, map);
    const float pawn_height = pawn == nullptr ? 0.0f : bounds_for(world, pawn).max().y;
    const float cover_thing_height = cover == nullptr ? 0.0f : bounds_for(world, cover).max().y;
    cover_height = mathf::max(pawn_height, cover_thing_height);
  }
  return cover_height;
}

}  // namespace rwsim::combat::ce
