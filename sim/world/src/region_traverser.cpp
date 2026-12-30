#include "rwsim/world/region_traverser.hpp"

#include "rwsim/world/map.hpp"

namespace rwsim {

RegionTraverser& region_traverser_of(const Map& map) { return map.region_traverser(); }

void RegionTraverser::reset_worker(const Map* map, int worker) {
  if (map != nullptr) {
    for (Region* region : map->region_grid().all_regions_no_rebuild_invalid_allowed()) {
      region->closed_index[static_cast<std::size_t>(worker)] = 0u;
    }
  }
  closed_index_[worker] = 1u;
}

District& flood_and_set_districts(Region& root, Map& map, District* existing) {
  District& flooding = existing != nullptr ? *existing : map.region_grid().make_new_district();
  root.set_district(&flooding);
  if (!allows_multiple_regions_per_district(root.type)) return flooding;
  const RegionType type = root.type;
  breadth_first_traverse(
      root, [&](const Region&, const Region& r) { return r.type == type && r.district() != &flooding; },
      [&](Region& r) {
        r.set_district(&flooding);
        return false;
      },
      999999, kRegionSetAll);
  return flooding;
}

void flood_and_set_new_region_index(Region& root, int new_region_group_index) {
  root.new_region_group_index = new_region_group_index;
  if (!allows_multiple_regions_per_district(root.type)) return;
  const RegionType type = root.type;
  breadth_first_traverse(
      root, [&](const Region&, const Region& r) { return r.type == type && r.new_region_group_index < 0; },
      [&](Region& r) {
        r.new_region_group_index = new_region_group_index;
        return false;
      },
      999999, kRegionSetAll);
}

bool within_regions(Cell a, Cell b, const Map& map, int region_look_count, const TraverseParms& parms,
                    RegionTypeMask traversable_region_types) {
  Region* region = region_at(a, map, traversable_region_types);
  if (region == nullptr) return false;
  const Region* region_b = region_at(b, map, traversable_region_types);
  if (region_b == nullptr) return false;
  if (region == region_b) return true;
  bool found = false;
  breadth_first_traverse(
      *region, [&](const Region&, const Region& r) { return r.allows(parms, false); },
      [&](Region& r) {
        if (&r != region_b) return false;
        found = true;
        return true;
      },
      region_look_count, traversable_region_types);
  return found;
}

void mark_regions_bfs(Region& root, int max_regions, int in_radius_mark, RegionTypeMask traversable_region_types) {
  breadth_first_traverse(
      root, pass_all,
      [&](Region& r) {
        r.mark = in_radius_mark;
        return false;
      },
      max_regions, traversable_region_types);
}

}  // namespace rwsim
