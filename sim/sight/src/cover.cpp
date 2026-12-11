#include "rwsim/sight/cover.hpp"

#include <array>
#include <cstddef>
#include <optional>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/cover_grid.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

namespace {

float angle_difference(float a, float b) {
  float difference = mathf::abs(a - b);
  difference = mathf::min(difference, mathf::abs(a + 360.0f - b));
  difference = mathf::min(difference, mathf::abs(a - (b + 360.0f)));
  return difference;
}

bool can_benefit_from_cover(const Thing& thing) {
  return thing.def->category == ThingCategory::Pawn ||
         (thing.def->building.has_value() && thing.def->building->turret_gun_def != nullptr);
}

// One shooter against one target for CoverUtility.TryFindAdjustedCoverInCell:
// the target's cell, and the shooter's angle from it, the same for each cell
// around the target, worked out once (the angle when a first cell has cover).
struct CoverQuery {
  Cell shooter;
  const Thing* target_thing = nullptr;
  Cell target_cell;

  CoverQuery(Cell shooter_cell, LocalTarget target)
      : shooter(shooter_cell), target_thing(target.thing), target_cell(target.cell_of()) {}

  float shooter_angle() const {
    if (!shooter_angle_) shooter_angle_ = (shooter - target_cell).angle_flat();
    return *shooter_angle_;
  }

 private:
  mutable std::optional<float> shooter_angle_;
};

// IntVec3.AngleFlat of each GenAdj.AdjacentCells offset: the angle of an
// adjacent cell from the target, the same eight values for every target.
const std::array<float, 8>& adjacent_angles() {
  static const std::array<float, 8> angles = [] {
    std::array<float, 8> result{};
    for (std::size_t i = 0; i < gen_adj::kAdjacentCells.size(); ++i) result[i] = gen_adj::kAdjacentCells[i].angle_flat();
    return result;
  }();
  return angles;
}

// CoverUtility.TryFindAdjustedCoverInCell for the i-th adjacent cell of the
// target, its cover thing (CoverGrid) already looked up.
bool adjusted_cover_in_cell(const CoverQuery& query, Thing* cover, std::size_t i, CoverInfo& result) {
  if (cover == nullptr || cover == query.target_thing || query.shooter == query.target_cell) return false;

  const Cell adjacent = query.target_cell + gen_adj::kAdjacentCells[i];
  float angle = angle_difference(adjacent_angles()[i], query.shooter_angle());
  if (!query.target_cell.adjacent_to_cardinal(adjacent)) angle *= 1.75f;
  float block = base_block_chance(*cover);
  if (angle < 15.0f) {
    block *= 1.0f;
  } else if (angle < 27.0f) {
    block *= 0.8f;
  } else if (angle < 40.0f) {
    block *= 0.6f;
  } else if (angle < 52.0f) {
    block *= 0.4f;
  } else if (angle < 65.0f) {
    block *= 0.2f;
  } else {
    return false;
  }

  const float shooter_distance = query.shooter.distance_to(adjacent);
  if (shooter_distance < 1.9f) {
    block *= 0.3333f;
  } else if (shooter_distance < 2.9f) {
    block *= 0.66666f;
  }
  result = {cover, block};
  return true;
}

}  // namespace

float base_block_chance(const Thing& thing) {
  const Building* building = as_building(thing);
  if (building != nullptr && building->door.has_value() && building->door->open) return 0.0f;
  return thing.def->fillage() == FillCategory::Full ? 0.75f : thing.def->fill_percent;
}

std::vector<CoverInfo> calculate_cover_giver_set(LocalTarget target, Cell shooter, const Map& map) {
  if (target.has_thing() && !can_benefit_from_cover(*target.thing)) return {};
  const CoverQuery query(shooter, target);
  const CoverGrid& cover_grid = map.cover_grid();
  std::vector<CoverInfo> covers;
  for (std::size_t i = 0; i < gen_adj::kAdjacentCells.size(); ++i) {
    const Cell cell = query.target_cell + gen_adj::kAdjacentCells[i];
    if (!cell.in_bounds(map.size())) continue;
    CoverInfo info;
    if (adjusted_cover_in_cell(query, cover_grid[cell], i, info) && info.block_chance > 0.0f) covers.push_back(info);
  }
  return covers;
}

float calculate_overall_block_chance(LocalTarget target, Cell shooter, const Map& map) {
  if (target.has_thing() && !can_benefit_from_cover(*target.thing)) return 0.0f;
  const CoverQuery query(shooter, target);
  const CoverGrid& cover_grid = map.cover_grid();
  float chance = 0.0f;
  const IntVec2 size = map.size();
  for (std::size_t i = 0; i < gen_adj::kAdjacentCells.size(); ++i) {
    const Cell cell = query.target_cell + gen_adj::kAdjacentCells[i];
    if (!cell.in_bounds(size) || shooter == cell) continue;
    // Most cells give no cover: skip them before the angle work.
    Thing* cover = cover_grid[cell];
    if (cover == nullptr) continue;
    CoverInfo info;
    if (adjusted_cover_in_cell(query, cover, i, info)) chance += (1.0f - chance) * info.block_chance;
  }
  return chance;
}

bool thing_covered(const Thing& thing, const Map& map) {
  for (const Cell c : gen_adj::occupied_rect(thing)) {
    bool covered = false;
    for (const Thing* other : gen_grid::get_thing_list(c, map)) {
      if (other != &thing && other->def->fillage() == FillCategory::Full &&
          other->def->altitude() >= thing.def->altitude()) {
        covered = true;
        break;
      }
    }
    if (!covered) return false;
  }
  return true;
}

float total_surrounding_cover_score(Cell cell, const Map& map) {
  float score = 0.0f;
  for (const Cell offset : gen_adj::kAdjacentCells) {
    const Cell adjacent = cell + offset;
    if (!adjacent.in_bounds(map.size())) continue;
    if (Thing* cover = gen_grid::get_cover(adjacent, map)) score += base_block_chance(*cover);
  }
  return score;
}

}  // namespace rwsim
