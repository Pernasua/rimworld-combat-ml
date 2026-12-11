#include "rwsim/world/cell_finder.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/region_traverser.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim {

namespace cell_finder {

Cell random_edge_cell(const Map& map, Rand& rand) {
  const IntVec2 size = map.size();
  Cell result;
  if (rand.value() < 0.5f) {
    result.x = rand.value() < 0.5f ? 0 : size.x - 1;
    result.z = rand.range(0, size.z);
  } else {
    result.z = rand.value() < 0.5f ? 0 : size.z - 1;
    result.x = rand.range(0, size.x);
  }
  return result;
}

std::optional<Cell> try_find_random_edge_cell_with(const Map& map, float road_chance, const CellValidator& validator,
                                                   Rand& rand) {
  // The road branch: an arena map has no MapRoadInfo.roadEdgeTiles, so the
  // filtered list is empty and TryRandomElement draws nothing.
  (void)rand.chance(road_chance);
  for (int i = 0; i < 100; ++i) {
    const Cell cell = random_edge_cell(map, rand);
    if (validator(cell)) return cell;
  }
  std::vector<Cell> edge_cells = CellRect::whole_map(map.size()).edge_cells();
  // GenList.Shuffle: from the last index down, swap with RangeInclusive(0, index).
  for (int n = static_cast<int>(edge_cells.size()) - 1; n >= 1; --n) {
    const int k = rand.range_inclusive(0, n);
    std::swap(edge_cells[static_cast<std::size_t>(n)], edge_cells[static_cast<std::size_t>(k)]);
  }
  for (const Cell cell : edge_cells) {
    if (validator(cell)) return cell;
  }
  return std::nullopt;
}

Region* try_find_closest_region_with(Region* root, const TraverseParms& parms, const RegionValidator& validator,
                                     int max_regions, RegionTypeMask traversable_region_types) {
  if (root == nullptr) return nullptr;
  Region* found = nullptr;
  breadth_first_traverse(
      *root, [&](const Region&, const Region& r) { return r.allows(parms, true); },
      [&](Region& r) {
        if (!validator(r)) return false;
        found = &r;
        return true;
      },
      max_regions, traversable_region_types);
  return found;
}

void all_regions_near(std::vector<Region*>& results, Region& root, int max_regions, const TraverseParms& parms,
                      const RegionValidator& validator, RegionTypeMask traversable_region_types) {
  results.clear();
  breadth_first_traverse(
      root, [&](const Region&, const Region& r) { return (!validator || validator(r)) && r.allows(parms, true); },
      [&](Region& r) {
        results.push_back(&r);
        return false;
      },
      max_regions, traversable_region_types);
}

Region& random_region_near(Region& root, int max_regions, const TraverseParms& parms, Rand& rand,
                           const RegionValidator& validator, RegionTypeMask traversable_region_types) {
  if (max_regions <= 1) return root;
  std::vector<Region*> working;
  all_regions_near(working, root, max_regions, parms, validator, traversable_region_types);
  return **rand.random_element_by_weight(working, [](const Region* r) { return static_cast<float>(r->cell_count()); });
}

bool try_find_random_cell_in_region(const Region& region, const CellValidator& validator, Rand& rand, Cell& result) {
  for (int i = 0; i < 10; ++i) {
    result = region.random_cell(rand);
    if (!validator || validator(result)) return true;
  }
  std::vector<Cell> working = region.cells();
  // GenList.Shuffle: from the last index down, swap with RangeInclusive(0, index).
  for (int n = static_cast<int>(working.size()) - 1; n >= 1; --n) {
    const int k = rand.range_inclusive(0, n);
    std::swap(working[static_cast<std::size_t>(n)], working[static_cast<std::size_t>(k)]);
  }
  for (const Cell c : working) {
    if (!validator || validator(c)) {
      result = c;
      return true;
    }
  }
  result = region.random_cell(rand);
  return false;
}

std::optional<Cell> try_find_random_reachable_nearby_cell(Cell root, const Map& map, float radius,
                                                          const TraverseParms& parms,
                                                          const CellValidator& cell_validator,
                                                          const RegionValidator& region_validator, Rand& rand,
                                                          int max_regions) {
  if (!root.in_bounds(map.size())) return std::nullopt;
  if (!gen_grid::standable(root, map)) {
    const std::vector<Thing*>& things = gen_grid::get_thing_list(root, map);
    const auto blocker = std::ranges::find_if(
        things, [](const Thing* t) { return t->def->passability != Traversability::Standable; });
    if (blocker != things.end()) {
      for (const Cell c : gen_adj::cells_adjacent_8way(**blocker)) {
        if (gen_grid::standable(c, map)) {
          root = c;
          break;
        }
      }
    }
  }
  Region* region = region_at(root, map);
  if (region == nullptr) return std::nullopt;
  const float rad_squared = radius * radius;
  std::vector<Region*> working;
  breadth_first_traverse(
      *region,
      [&](const Region&, const Region& r) {
        return r.allows(parms, true) && (radius > 1000.0f || r.extents_close.closest_dist_squared_to(root) <= rad_squared) &&
               (!region_validator || region_validator(r));
      },
      [&](Region& r) {
        working.push_back(&r);
        return false;
      },
      max_regions);
  const CellValidator in_radius = [&](Cell c) {
    return static_cast<float>((c - root).length_horizontal_squared()) <= rad_squared &&
           (!cell_validator || cell_validator(c));
  };
  while (!working.empty()) {
    Region* picked =
        *rand.random_element_by_weight(working, [](const Region* r) { return static_cast<float>(r->cell_count()); });
    Cell result;
    if (try_find_random_cell_in_region(*picked, in_radius, rand, result)) return result;
    working.erase(std::ranges::find(working, picked));
  }
  return std::nullopt;
}

std::optional<Cell> try_random_closewalk_cell_near(const Map& map, Cell root, int radius, Rand& rand,
                                                   const CellValidator& extra_validator) {
  const TraverseParms parms = TraverseParms::for_mode(TraverseMode::NoPassClosedDoors).with_fenceblocked(true);
  return try_find_random_reachable_nearby_cell(
      root, map, static_cast<float>(radius), parms,
      [&](Cell c) { return gen_grid::standable(c, map) && (!extra_validator || extra_validator(c)); }, {}, rand);
}

Cell random_closewalk_cell_near(const Map& map, Cell root, int radius, Rand& rand,
                                const CellValidator& extra_validator) {
  return try_random_closewalk_cell_near(map, root, radius, rand, extra_validator).value_or(root);
}

}  // namespace cell_finder

namespace r_cell_finder {

std::optional<Cell> try_find_random_pawn_entry_cell(const Map& map, float road_chance, Rand& rand,
                                                    const cell_finder::CellValidator& extra_validator) {
  const auto validator = [&](Cell c) {
    return gen_grid::standable(c, map) && !gen_grid::get_terrain(c, map).dangerous && !gen_grid::roofed(c, map) &&
           map.reachability().can_reach_colony(c) && district_at(c, map)->touches_map_edge() &&
           (!extra_validator || extra_validator(c));
  };
  return cell_finder::try_find_random_edge_cell_with(map, road_chance, validator, rand);
}

}  // namespace r_cell_finder
}  // namespace rwsim
