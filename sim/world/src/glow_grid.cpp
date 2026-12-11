#include "rwsim/world/glow_grid.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

namespace {

// ComputeGlowGridsJob.Directions: the cardinals (south, east, north, west) and
// then the diagonals; the order fixes which blocker bits a diagonal step tests.
constexpr std::array<Cell, 8> kDirections = {Cell(0, -1), Cell(1, 0),  Cell(0, 1),  Cell(-1, 0),
                                             Cell(1, -1), Cell(1, 1), Cell(-1, 1), Cell(-1, -1)};
// ComputeGlowGridsJob.CardinalCost and DiagonalCost: distances in hundredths of a cell.
constexpr int kCardinalCost = 100;
constexpr int kDiagonalCost = 141;
// PrepareFill starts the light's own cell at distance 1.
constexpr int kStartDist = 100;

// GlowGrid.AlphaOfOverlit, GameGlowLitThreshold, GameGlowOverlitThreshold,
// GroundGameGlowFactor and MaxGameGlowFromNonOverlitGroundLights.
constexpr int kAlphaOfOverlit = 1;
constexpr float kLitThreshold = 0.3f;
constexpr float kOverlitThreshold = 0.9f;
constexpr float kGroundGlowFactor = 3.6f;
constexpr float kMaxGroundGlowFromNonOverlitLights = 0.5f;

// Verse.Glow.GlowCellStatus.
enum class GlowCellStatus : std::uint8_t { Unvisited, Open, Finalized };

// Verse.Glow.GlowCell.
struct GlowCell {
  int int_dist = 0;
  GlowCellStatus status = GlowCellStatus::Unvisited;
};

// Unity.Collections.UnsafeHeap with GlowCellComparer: a binary min-heap of
// deltas keyed by their cell's current distance in the area. A cell that gets a
// shorter distance is pushed again and its older entries compare by the new
// distance too, so the pop order is the game's only with the same sift steps.
class GlowQueue {
 public:
  GlowQueue(const std::vector<GlowCell>& area, int radius, int diameter)
      : area_(&area), radius_(radius), diameter_(diameter) {}

  // UnsafeHeap.Insert: append, then sift up.
  void insert(Cell delta) {
    heap_.push_back(delta);
    sift_up(delta, static_cast<int>(heap_.size()) - 1);
  }

  // UnsafeHeap.TryPop: take the root and sift the last entry down from the top.
  bool try_pop(Cell& out) {
    if (heap_.empty()) return false;
    out = heap_.front();
    const Cell last = heap_.back();
    heap_.pop_back();
    if (!heap_.empty()) sift_down(last, 0);
    return true;
  }

 private:
  // GlowCellComparer.Compare.
  int compare(Cell a, Cell b) const {
    const int dist_a = (*area_)[static_cast<std::size_t>(index_of(a))].int_dist;
    const int dist_b = (*area_)[static_cast<std::size_t>(index_of(b))].int_dist;
    return dist_a < dist_b ? -1 : (dist_a > dist_b ? 1 : 0);
  }
  int index_of(Cell delta) const { return (radius_ + delta.z) * diameter_ + (radius_ + delta.x); }

  // UnsafeHeap.InsertAndBubbleUp.
  void sift_up(Cell node, int index) {
    while (index != 0) {
      const int parent = (index - 1) / 2;
      if (compare(heap_[static_cast<std::size_t>(parent)], node) <= 0) break;
      heap_[static_cast<std::size_t>(index)] = heap_[static_cast<std::size_t>(parent)];
      index = parent;
    }
    heap_[static_cast<std::size_t>(index)] = node;
  }

  // UnsafeHeap.InsertAndBubbleDown: the left child wins ties between children.
  void sift_down(Cell node, int index) {
    const int count = static_cast<int>(heap_.size());
    while (true) {
      const int left = index * 2 + 1;
      const int right = index * 2 + 2;
      if (left >= count) break;
      const int child = (right >= count || compare(heap_[static_cast<std::size_t>(left)],
                                                   heap_[static_cast<std::size_t>(right)]) <= 0)
                            ? left
                            : right;
      if (compare(node, heap_[static_cast<std::size_t>(child)]) <= 0) break;
      heap_[static_cast<std::size_t>(index)] = heap_[static_cast<std::size_t>(child)];
      index = child;
    }
    heap_[static_cast<std::size_t>(index)] = node;
  }

  const std::vector<GlowCell>* area_;
  int radius_;
  int diameter_;
  std::vector<Cell> heap_;
};

// CombineColorsJob.AddColors: a light adds its colour to the cell's sum, and a
// cell closer to it than its overlight radius becomes overlit (alpha 1); the
// light's alpha holds the whole cells of its distance.
void add_colors(Color32& sum, Color32 to_add, float overlight_radius) {
  const float distance = static_cast<float>(static_cast<int>(to_add.a));
  ColorInt color(to_add);
  color.clamp_to_non_negative();
  color.a = 0;
  if (color.r <= 0 && color.g <= 0 && color.b <= 0) return;
  ColorInt total = ColorInt(sum) + color;
  if (distance < overlight_radius) total.a = kAlphaOfOverlit;
  sum = total.project_to_color32();
}

}  // namespace

GlowGrid::GlowGrid(const Map& map)
    : map_(&map),
      indices_(map.cell_indices()),
      light_blockers_(static_cast<std::size_t>(indices_.num_grid_cells()), false),
      dirty_cells_(static_cast<std::size_t>(indices_.num_grid_cells()), false),
      accumulated_glow_(static_cast<std::size_t>(indices_.num_grid_cells())),
      accumulated_glow_no_cave_plants_(static_cast<std::size_t>(indices_.num_grid_cells())) {}

Color32 GlowGrid::accumulated_glow_at(Cell c, bool ignore_cave_plants) const {
  const int index = indices_.cell_to_index(c);
  if (map_->terrain_grid().terrain_at(index)->exposes_to_vacuum) return Color32{};
  const std::vector<Color32>& grid = ignore_cave_plants ? accumulated_glow_no_cave_plants_ : accumulated_glow_;
  return grid.at(static_cast<std::size_t>(index));
}

float GlowGrid::ground_glow_at(Cell c, bool ignore_cave_plants, bool ignore_sky) const {
  float sky = 0.0f;
  if (!ignore_sky && !map_->roof_grid().roofed(c)) {
    sky = map_->conditions.sky_glow;
    if (sky >= 1.0f) return sky;
  }
  const Color32 glow = accumulated_glow_at(c, ignore_cave_plants);
  if (glow.a == kAlphaOfOverlit) return 1.0f;
  const int brightest = mathf::max(mathf::max(static_cast<int>(glow.r), static_cast<int>(glow.g)),
                                   static_cast<int>(glow.b));
  float from_lights = static_cast<float>(brightest) / 255.0f * kGroundGlowFactor;
  from_lights = mathf::min(kMaxGroundGlowFromNonOverlitLights, from_lights);
  return mathf::max(sky, from_lights);
}

PsychGlow GlowGrid::psych_glow_at(Cell c) const { return psych_glow_at_glow(ground_glow_at(c)); }

PsychGlow GlowGrid::psych_glow_at_glow(float glow) {
  if (glow > kOverlitThreshold) return PsychGlow::Overlit;
  if (glow > kLitThreshold) return PsychGlow::Lit;
  return PsychGlow::Dark;
}

GlowGrid::Light GlowGrid::make_light(Cell position, float glow_radius, ColorInt glow_color) const {
  Light light;
  light.glow_radius = glow_radius;
  light.glow_color = glow_color;
  light.position = position;
  light.diameter = mathf::ceil_to_int(glow_radius * 2.0f + 1.0f);
  light.radius = mathf::ceil_to_int(glow_radius);
  if (light.diameter > kMaxLightDiameter) {
    throw std::logic_error("a light of radius " + std::to_string(glow_radius) + " at " + to_string(position) +
                           " overruns the game's 81 x 81 flood buffers (GlowGrid.MaxLightCells)");
  }
  light.colors.resize(static_cast<std::size_t>(light.diameter * light.diameter));
  return light;
}

void GlowGrid::add_light(Light light) {
  lights_.push_back(std::move(light));
  any_dirty_light_ = true;
  for (Cell cell : lights_.back().affected_rect().clip_inside_map(indices_.map_size())) dirty_cell(cell);
}

void GlowGrid::remove_light(std::size_t index) {
  for (Cell cell : lights_[index].affected_rect().clip_inside_map(indices_.map_size())) dirty_cell(cell);
  lights_.erase(lights_.begin() + static_cast<std::ptrdiff_t>(index));
}

void GlowGrid::register_glower(const Thing& glower) {
  const CompProperties_Glower* props = glower.def->comp_properties<CompProperties_Glower>();
  if (props == nullptr) throw std::logic_error(glower.def->def_name + " has no CompProperties_Glower to light");
  if (is_lit_glower(glower)) return;
  // CompGlower.GlowRadius and GlowColor: the overrides, which in a fight only
  // CompDisruptorFlare sets (the colour picker, construction from a player's
  // colour choice, CompVoidStructure activation and Building_VoidMonolith are
  // outside one), else the props' values.
  Light light = make_light(glower.position, glower.glow_radius_override.value_or(props->glow_radius),
                           glower.glow_color_override.value_or(props->glow_color));
  light.overlight_radius = props->overlight_radius;
  light.is_cave_plant = props->override_is_cave_plant || (glower.def->plant && glower.def->plant->cave_plant);
  light.id = glower.id;
  add_light(std::move(light));
}

void GlowGrid::deregister_glower(const Thing& glower) {
  for (std::size_t i = 0; i < lights_.size(); ++i) {
    if (!lights_[i].is_terrain && lights_[i].id == glower.id) {
      remove_light(i);
      return;
    }
  }
}

bool GlowGrid::is_lit_glower(const Thing& glower) const {
  return std::ranges::any_of(lights_, [&](const Light& light) { return !light.is_terrain && light.id == glower.id; });
}

void GlowGrid::register_terrain(Cell c) {
  for (const Light& light : lights_) {
    if (light.is_terrain && light.position == c) return;
  }
  const int index = indices_.cell_to_index(c);
  const TerrainDef& terrain = *map_->terrain_grid().terrain_at(index);
  Light light = make_light(c, terrain.glow_radius, terrain.glow_color);
  light.is_terrain = true;
  light.id = index;
  add_light(std::move(light));
}

void GlowGrid::deregister_terrain(Cell c) {
  for (std::size_t i = 0; i < lights_.size(); ++i) {
    if (lights_[i].is_terrain && lights_[i].position == c) {
      remove_light(i);
      return;
    }
  }
}

void GlowGrid::dirty_cell(Cell c) {
  if (!has_run_initially_) return;
  dirty_cells_[static_cast<std::size_t>(indices_.cell_to_index(c))] = true;
  any_dirty_cell_ = true;
}

void GlowGrid::light_blocker_added(Cell c) {
  light_blockers_[static_cast<std::size_t>(indices_.cell_to_index(c))] = true;
  dirty_cell(c);
  dirty_lights_around(c);
}

void GlowGrid::light_blocker_removed(Cell c) {
  light_blockers_[static_cast<std::size_t>(indices_.cell_to_index(c))] = false;
  dirty_cell(c);
  dirty_lights_around(c);
}

void GlowGrid::dirty_lights_around(Cell c) {
  if (!has_run_initially_) return;
  for (Light& light : lights_) {
    if (light.dirty || !light.affected_rect().contains(c)) continue;
    light.dirty = true;
    for (Cell cell : light.affected_rect()) {
      if (cell.in_bounds(indices_.map_size())) dirty_cell(cell);
    }
    any_dirty_light_ = true;
  }
}

void GlowGrid::glow_grid_update_first() {
  if (any_dirty_light_) {
    for (Light& light : lights_) {
      if (light.dirty) flood(light);
    }
    any_dirty_light_ = false;
  }
  if (any_dirty_cell_) {
    combine_colors(!has_run_initially_);
    any_dirty_cell_ = false;
  }
  has_run_initially_ = true;
}

// ComputeGlowGridsJob.Execute for one dirty light: PrepareFill, then Flood,
// which settles cells in distance order (100 a cardinal step, 141 a diagonal
// one, up to the glow radius in hundredths) and colours each settled cell by
// SetGlowFromDist. A blocker cell is never entered, and a diagonal step is
// skipped when the last cardinal steps tested on both its sides found blockers.
void GlowGrid::flood(Light& light) const {
  light.dirty = false;
  const int cells = light.diameter * light.diameter;
  std::fill(light.colors.begin(), light.colors.end(), Color32{});
  std::vector<GlowCell> area(static_cast<std::size_t>(cells));
  area[static_cast<std::size_t>(light.delta_to_local_index(Cell(0, 0)))].int_dist = kStartDist;
  GlowQueue queue(area, light.radius, light.diameter);
  queue.insert(Cell(0, 0));

  const int max_dist = mathf::round_to_int(light.glow_radius * 100.0f);
  const IntVec2 map_size = indices_.map_size();
  // GlowUniqueState.blockers: what the last test in each direction found; it
  // carries over between settled cells of the same light.
  std::array<bool, 8> blocked_toward{};
  const float falloff_slope = -1.0f / light.glow_radius;
  Cell settled;
  while (queue.try_pop(settled)) {
    const int index = light.delta_to_local_index(settled);
    area[static_cast<std::size_t>(index)].status = GlowCellStatus::Finalized;

    // SetGlowFromDist: a linear falloff blended 40% toward the inverse square.
    const float dist = static_cast<float>(area[static_cast<std::size_t>(index)].int_dist) / 100.0f;
    ColorInt color;
    if (dist <= light.glow_radius) {
      const float inverse_square = 1.0f / (dist * dist);
      const float falloff = mathf::lerp(1.0f + falloff_slope * dist, inverse_square, 0.4f);
      color = light.glow_color * falloff;
      color.a = 0;
    }
    if (color.r > 0 || color.g > 0 || color.b > 0) {
      color.clamp_to_non_negative();
      color.a = static_cast<int>(dist);
      light.colors[static_cast<std::size_t>(index)] = color.project_to_color32();
    }

    for (std::size_t i = 0; i < kDirections.size(); ++i) {
      const Cell delta = settled + kDirections[i];
      const int neighbour = light.delta_to_local_index(delta);
      if (neighbour < 0 || neighbour >= cells) continue;
      GlowCell& next = area[static_cast<std::size_t>(neighbour)];
      if (next.status == GlowCellStatus::Finalized) continue;
      const Cell c = light.position + delta;
      if (c.x >= map_size.x || c.z >= map_size.z || c.x < 0 || c.z < 0) continue;
      const bool blocked = light_blockers_[static_cast<std::size_t>(indices_.cell_to_index(c))];
      blocked_toward[i] = blocked;
      if (blocked) continue;
      const int next_dist = area[static_cast<std::size_t>(index)].int_dist + (i < 4 ? kCardinalCost : kDiagonalCost);
      if (next_dist > max_dist) continue;
      if ((i == 4 && blocked_toward[0] && blocked_toward[1]) || (i == 5 && blocked_toward[1] && blocked_toward[2]) ||
          (i == 6 && blocked_toward[2] && blocked_toward[3]) || (i == 7 && blocked_toward[0] && blocked_toward[3])) {
        continue;
      }
      if (next.status == GlowCellStatus::Unvisited) {
        next.int_dist = INT_MAX;
        next.status = GlowCellStatus::Open;
      }
      if (next_dist < next.int_dist) {
        next.int_dist = next_dist;
        next.status = GlowCellStatus::Open;
        queue.insert(delta);
      }
    }
  }
}

// GlowGrid.CombineColorsJob: each dirty cell sums the lights whose area holds
// it, in list order, once with every light and once without cave plants.
void GlowGrid::combine_colors(bool all_dirty) {
  for (int i = 0; i < indices_.num_grid_cells(); ++i) {
    const std::size_t slot = static_cast<std::size_t>(i);
    if (!dirty_cells_[slot] && !all_dirty) continue;
    dirty_cells_[slot] = false;
    const Cell cell = indices_.index_to_cell(i);
    Color32 sum;
    Color32 sum_without_cave_plants;
    for (const Light& light : lights_) {
      if (!light.affected_rect().contains(cell)) continue;
      const Color32 to_add = light.colors[static_cast<std::size_t>(light.delta_to_local_index(cell - light.position))];
      add_colors(sum, to_add, light.overlight_radius);
      if (!light.is_cave_plant) add_colors(sum_without_cave_plants, to_add, light.overlight_radius);
    }
    accumulated_glow_[slot] = sum;
    accumulated_glow_no_cave_plants_[slot] = sum_without_cave_plants;
  }
}

}  // namespace rwsim
