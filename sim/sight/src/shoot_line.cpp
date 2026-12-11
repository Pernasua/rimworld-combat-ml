#include "rwsim/sight/shoot_line.hpp"

#include <array>
#include <cmath>
#include <cstddef>

#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

bool in_strict_range(float value, float lower, float upper) { return value > lower && value < upper; }

bool can_hit_cell_from_cell(Cell source, Cell destination, const Map& map, const VerbProperties& verb,
                            bool include_corners) {
  if (verb.must_cast_on_open_ground &&
      (!gen_grid::standable(destination, map) || map.thing_grid().cell_contains(destination, ThingCategory::Pawn))) {
    return false;
  }
  if (!verb.require_line_of_sight) return true;
  if (include_corners) return gen_sight::line_of_sight_to_edges(source, destination, map, true);
  return gen_sight::line_of_sight(source, destination, map, true);
}

bool in_or_adjacent(Cell cell, CellRect rect) {
  return cell.x >= rect.min_x - 1 && cell.x <= rect.max_x + 1 && cell.z >= rect.min_z - 1 && cell.z <= rect.max_z + 1;
}

bool immediate_touch_reachable(const Map& map, Cell root, LocalTarget target) {
  if (!target.is_valid() || !root.in_bounds(map.size()) || !target.cell_of().in_bounds(map.size())) return false;
  if (!target.has_thing()) return root == target.cell;
  const Thing& thing = *target.thing;
  if (!thing.spawned || thing.map != &map) return false;
  const CellRect rect = gen_adj::occupied_rect(thing);
  if (rect.contains(root)) return true;
  if (!in_or_adjacent(root, rect)) return false;

  const bool corner = (root.x == rect.min_x - 1 || root.x == rect.max_x + 1) &&
                      (root.z == rect.min_z - 1 || root.z == rect.max_z + 1);
  if (!corner) return true;
  const ThingDef& def = *thing.def;
  if (def.is_edifice() && def.holds_roof) return true;

  const Cell toward_x{root.x < rect.min_x ? 1 : -1, 0};
  const Cell toward_z{0, root.z < rect.min_z ? 1 : -1};
  const Cell adjacent_x = root + toward_x;
  const Cell adjacent_z = root + toward_z;
  const auto can_touch_through = [&map](Cell adjacent) {
    return map.pathing().normal().path_grid.walkable(adjacent) && gen_grid::get_door(adjacent, map) == nullptr;
  };
  return can_touch_through(adjacent_x) || can_touch_through(adjacent_z);
}


bool out_of_range(Cell root, CellRect target_rect, float range, float min_range) {
  const Cell closest = root.clamp_inside_rect(target_rect);
  const float distance_squared = static_cast<float>(root.distance_to_squared(closest));
  return distance_squared > range * range || distance_squared < min_range * min_range;
}

// The sources of one shooter without a heap list: the four lean cells, the
// shooter's own and the four cover cells at most.
class LeanSources {
 public:
  void push_back(Cell c) { cells_[size_++] = c; }
  bool empty() const { return size_ == 0; }
  const Cell* begin() const { return cells_.data(); }
  const Cell* end() const { return cells_.data() + size_; }

 private:
  std::array<Cell, 9> cells_{};
  std::size_t size_ = 0;
};

// ShootLeanUtility.LeanShootingSourcesFromTo into out (a std::vector or a
// LeanSources).
template <class Out>
void lean_sources(Cell shooter, Cell target, const Map& map, Out& sources) {
  const float angle = (target - shooter).angle_flat();
  const bool toward_east = angle > 270.0f || angle < 90.0f;
  const bool toward_west = in_strict_range(angle, 90.0f, 270.0f);
  const bool toward_south = angle > 180.0f;
  const bool toward_north = angle < 180.0f;
  bool blocked[8]{};
  for (std::size_t i = 0; i < gen_adj::kAdjacentCells.size(); ++i) {
    blocked[i] = !gen_grid::can_be_seen_over(shooter + gen_adj::kAdjacentCells[i], map);
  }

  if (!blocked[1] && ((blocked[0] && !blocked[5] && toward_east) || (blocked[2] && !blocked[4] && toward_west))) {
    sources.push_back(shooter + Cell{1, 0});
  }
  if (!blocked[3] && ((blocked[0] && !blocked[6] && toward_east) || (blocked[2] && !blocked[7] && toward_west))) {
    sources.push_back(shooter + Cell{-1, 0});
  }
  if (!blocked[2] && ((blocked[3] && !blocked[7] && toward_south) || (blocked[1] && !blocked[4] && toward_north))) {
    sources.push_back(shooter + Cell{0, -1});
  }
  if (!blocked[0] && ((blocked[3] && !blocked[6] && toward_south) || (blocked[1] && !blocked[5] && toward_north))) {
    sources.push_back(shooter + Cell{0, 1});
  }
  if (gen_grid::can_be_seen_over(shooter, map)) sources.push_back(shooter);
  for (std::size_t i = 0; i < 4; ++i) {
    if (blocked[i]) continue;
    if ((i == 0 && !toward_east) || (i == 1 && !toward_north) || (i == 2 && !toward_west) ||
        (i == 3 && !toward_south)) {
      continue;
    }
    const Cell cell = shooter + gen_adj::kAdjacentCells[i];
    if (gen_grid::get_cover(cell, map) != nullptr) sources.push_back(cell);
  }
}

}  // namespace

bool can_hit_from_cell_ignoring_range(const Map& map, Cell source, LocalTarget target, const VerbProperties& verb,
                                      Cell& good_dest) {
  if (target.has_thing()) {
    if (target.thing->map != &map || !target.thing->spawned) return false;
    const std::vector<Cell> destinations = shoot_lean::shootable_cells_of(*target.thing, source);
    const bool include_corners = target.thing->def->fillage() == FillCategory::Full;
    for (const Cell destination : destinations) {
      if (can_hit_cell_from_cell(source, destination, map, verb, include_corners)) {
        good_dest = destination;
        return true;
      }
    }
  } else if (can_hit_cell_from_cell(source, target.cell, map, verb, false)) {
    good_dest = target.cell;
    return true;
  }
  return false;
}

std::vector<Cell> ShootLine::points() const { return gen_sight::points_on_line_of_sight(source, dest); }

namespace shoot_lean {

std::vector<Cell> sources_from_to(Cell shooter, Cell target, const Map& map) {
  std::vector<Cell> sources;
  lean_sources(shooter, target, map, sources);
  return sources;
}

std::vector<Cell> shootable_cells_of(const Thing& target, Cell shooter) {
  if (as_pawn(target) != nullptr) return sources_from_to(target.position, shooter, *target.map);
  std::vector<Cell> cells{target.position};
  if (target.def->size.x == 1 && target.def->size.z == 1) return cells;
  for (const Cell cell : gen_adj::occupied_rect(target)) {
    if (cell != target.position) cells.push_back(cell);
  }
  return cells;
}

bool cell_can_see_cell(Cell source, Cell dest, const Map& map) {
  if (!source.in_bounds(map.size()) || !dest.in_bounds(map.size()) || !gen_grid::can_be_seen_over(source, map) ||
      !gen_grid::can_be_seen_over(dest, map)) {
    return false;
  }
  LeanSources dest_leans;
  lean_sources(dest, source, map, dest_leans);
  if (!dest_leans.empty() && gen_sight::line_of_sight(source, dest, map, true)) return true;
  LeanSources source_leans;
  lean_sources(source, dest, map, source_leans);
  for (const Cell source_lean : source_leans) {
    for (const Cell dest_lean : dest_leans) {
      if (gen_sight::line_of_sight(source_lean, dest_lean, map, true)) return true;
    }
  }
  return false;
}

}  // namespace shoot_lean

std::optional<ShootLine> find_shoot_line_from_to(const World& world, const Thing& caster, Cell root, LocalTarget target,
                                                 const VerbProperties& verb, float effective_range,
                                                 float effective_min_range, bool ignore_range) {
  const Map& map = world.map();
  if (!target.is_valid()) return std::nullopt;
  if (target.has_thing() && target.thing->map != &map) return std::nullopt;
  if (verb.is_melee_attack() || effective_range <= 1.42f) {
    if (immediate_touch_reachable(map, root, target)) return ShootLine{root, target.cell_of()};
    return std::nullopt;
  }

  const CellRect target_rect = target.has_thing() ? gen_adj::occupied_rect(*target.thing) : CellRect::single_cell(target.cell);
  if (!ignore_range && out_of_range(root, target_rect, effective_range, effective_min_range)) return std::nullopt;
  if (!verb.require_line_of_sight) return ShootLine{root, target.cell_of()};

  Cell good_dest = Cell::invalid();
  if (as_pawn(caster) != nullptr) {
    if (can_hit_from_cell_ignoring_range(map, root, target, verb, good_dest)) return ShootLine{root, good_dest};
    const Cell closest = root.clamp_inside_rect(target_rect);
    const std::vector<Cell> lean_sources = shoot_lean::sources_from_to(root, closest, map);
    for (const Cell source : lean_sources) {
      if (can_hit_from_cell_ignoring_range(map, source, target, verb, good_dest)) return ShootLine{source, good_dest};
    }
  } else {
    for (const Cell source : gen_adj::occupied_rect(caster)) {
      if (can_hit_from_cell_ignoring_range(map, source, target, verb, good_dest)) return ShootLine{source, good_dest};
    }
  }
  return std::nullopt;
}

float adjusted_forced_miss_radius(float forced_miss, Cell shot_vector) {
  const float distance_squared = static_cast<float>(shot_vector.length_horizontal_squared());
  if (distance_squared < 9.0f) return 0.0f;
  if (distance_squared < 25.0f) return forced_miss * 0.5f;
  if (distance_squared < 49.0f) return forced_miss * 0.8f;
  return forced_miss;
}

namespace {

// ShootTuning.MissDistanceFromAimOnChanceCurves.Evaluate(aimOnChance, y):
// SimpleSurface.Evaluate takes the columns either side of the aim chance and
// lerps between their curves' values at y; each curve runs from (0, 1) to
// (1, its maximum distance).
float miss_distance_from_aim_chance(float aim_on_chance, float random_y) {
  constexpr float kAim[] = {0.02f, 0.04f, 0.07f, 0.11f, 0.22f, 1.0f};
  constexpr float kMaxDistance[] = {10.0f, 8.0f, 6.0f, 4.0f, 2.0f, 1.0f};
  const auto column = [random_y](float max_distance) { return mathf::lerp(1.0f, max_distance, random_y); };
  if (aim_on_chance <= kAim[0]) return column(kMaxDistance[0]);
  if (aim_on_chance >= kAim[5]) return column(kMaxDistance[5]);
  std::size_t high = 0;
  while (aim_on_chance > kAim[high]) ++high;
  const std::size_t low = high - 1;
  const float t = (aim_on_chance - kAim[low]) / (kAim[high] - kAim[low]);
  return mathf::lerp(column(kMaxDistance[low]), column(kMaxDistance[high]), t);
}

Cell sample_wild_miss_destination(Cell source, Cell target, float distance, Rand& rand) {
  Cell destination;
  do {
    const float x = rand.gaussian();
    const float z = rand.gaussian();
    const float magnitude = mathf::sqrt(x * x + z * z);
    const float unit_x = magnitude > 1.0e-5f ? x / magnitude : 0.0f;
    const float unit_z = magnitude > 1.0e-5f ? z / magnitude : 0.0f;
    destination = (target.to_vector3_shifted() + Vector3{unit_x * distance, 0.0f, unit_z * distance}).to_cell();
  } while ((target - source).x * (destination - source).x + (target - source).z * (destination - source).z < 0);
  return destination;
}

}  // namespace

Cell change_dest_to_miss_wild(Cell source, Cell target, float aim_on_chance, bool fly_overhead, const Map& map,
                              Rand& rand) {
  Cell destination = sample_wild_miss_destination(source, target, miss_distance_from_aim_chance(aim_on_chance, rand.value()), rand);
  if (fly_overhead || shoot_lean::cell_can_see_cell(source, destination, map)) return destination;
  for (const Cell cell : gen_sight::points_on_line_of_sight(source, destination)) {
    destination = cell;
    if (cell != source && cell.in_bounds(map.size()) && gen_grid::filled(cell, map) && !source.in_hor_dist_of(cell, 1.5f)) {
      const Building* door = gen_grid::get_door(cell, map);
      if (door == nullptr || !door->door->open) break;
    }
  }
  return destination;
}

}  // namespace rwsim
