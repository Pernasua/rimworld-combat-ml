#pragma once

// Verse.RegionTraverser: breadth-first walks over regions. A walk takes one of
// RegionTraverser.NumWorkers (8) workers, each marking the regions it queues
// in its own slot of Region.closedIndex, so a walk can run inside another's
// callback; a ninth nested walk throws std::logic_error (the game logs an
// error and walks nothing). The game's workers are a queue of free workers
// and the sim takes them by depth, which marks the same regions.

#include <cstdint>
#include <deque>
#include <stdexcept>

#include "rwsim/core/types.hpp"
#include "rwsim/world/region.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim {

class Map;

// The workers' state: each worker's closedIndex counter and how many walks
// are running.
class RegionTraverser {
 public:
  // RegionTraverser.BFSWorker.BreadthFirstTraverseWork: nothing when the root's
  // type is outside the mask. Otherwise each region in breadth-first order goes
  // to the processor (which stops the walk by returning true), counts toward
  // max_regions unless it is a doorway (ShouldCountRegion), and the walk ends
  // once max_regions regions are counted; the regions across its links (each
  // link's two slots in order) not yet queued, of a type in the mask, that the
  // entry predicate admits (from the region being expanded) are queued.
  // Entry is called as entry(const Region& from, const Region& to) (pass_all
  // for the game's null predicate) and processor as processor(Region&).
  template <class Entry, class Processor>
  void breadth_first_traverse(Region& root, Entry&& entry, Processor&& processor, int max_regions = 999999,
                              RegionTypeMask traversable_region_types = kRegionSetPassable);

 private:
  void reset_worker(const Map* map, int worker);

  std::uint32_t closed_index_[Region::kNumTraversalWorkers] = {1, 1, 1, 1, 1, 1, 1, 1};
  int busy_ = 0;
  std::deque<Region*> open_[Region::kNumTraversalWorkers];
};

// The map's workers (Map::region_traverser).
RegionTraverser& region_traverser_of(const Map& map);

// RegionTraverser.PassAll.
inline constexpr auto pass_all = [](const Region&, const Region&) { return true; };

// RegionTraverser.BreadthFirstTraverse(root, ...), the walk on the root's map.
template <class Entry, class Processor>
void breadth_first_traverse(Region& root, Entry&& entry, Processor&& processor, int max_regions = 999999,
                            RegionTypeMask traversable_region_types = kRegionSetPassable);
// RegionTraverser.BreadthFirstTraverse(start cell, map, ...): from the region of
// the cell within the mask (RegionAndRoomQuery.RegionAt), nothing without one.
template <class Entry, class Processor>
void breadth_first_traverse(Cell start, const Map& map, Entry&& entry, Processor&& processor,
                            int max_regions = 999999, RegionTypeMask traversable_region_types = kRegionSetPassable);

// RegionTraverser.ShouldCountRegion: a doorway does not count.
inline bool should_count_region(const Region& region) { return !region.is_doorway(); }

// RegionTraverser.FloodAndSetDistricts: the root, and for a type that allows
// several regions per district every region of its type the walk reaches,
// join the district (a new one when existing is null).
District& flood_and_set_districts(Region& root, Map& map, District* existing);
// RegionTraverser.FloodAndSetNewRegionIndex.
void flood_and_set_new_region_index(Region& root, int new_region_group_index);
// RegionTraverser.WithinRegions (IntVec3.WithinRegions): both cells have
// regions of the mask and b's is among the region_look_count regions a walk
// admitting the regions that allow the parameters reaches from a's.
bool within_regions(Cell a, Cell b, const Map& map, int region_look_count, const TraverseParms& parms,
                    RegionTypeMask traversable_region_types = kRegionSetPassable);
// RegionTraverser.MarkRegionsBFS: every region the walk processes gets the mark.
void mark_regions_bfs(Region& root, int max_regions, int in_radius_mark,
                      RegionTypeMask traversable_region_types = kRegionSetPassable);

template <class Entry, class Processor>
void RegionTraverser::breadth_first_traverse(Region& root, Entry&& entry, Processor&& processor, int max_regions,
                                             RegionTypeMask traversable_region_types) {
  if (busy_ >= Region::kNumTraversalWorkers) {
    throw std::logic_error("RegionTraverser: more nested breadth-first traversals than workers");
  }
  if (!region_type_in(root.type, traversable_region_types)) return;
  const int worker = busy_++;
  struct Release {
    int& busy;
    std::deque<Region*>& open;
    ~Release() {
      open.clear();
      --busy;
    }
  } release{busy_, open_[worker]};
  std::deque<Region*>& open = open_[worker];
  std::uint32_t closed = ++closed_index_[worker];
  if (closed == 0u) [[unlikely]] {
    reset_worker(root.map, worker);
    closed = closed_index_[worker];
  }
  open.clear();
  int num_regions_processed = 0;
  root.closed_index[static_cast<std::size_t>(worker)] = closed;
  open.push_back(&root);
  while (!open.empty()) {
    Region& region = *open.front();
    open.pop_front();
    if (processor(region)) return;
    if (should_count_region(region)) ++num_regions_processed;
    if (num_regions_processed >= max_regions) return;
    for (const RegionLink* link : region.links) {
      for (Region* other : link->regions) {
        if (other != nullptr && other->closed_index[static_cast<std::size_t>(worker)] != closed &&
            region_type_in(other->type, traversable_region_types) && entry(static_cast<const Region&>(region),
                                                                           static_cast<const Region&>(*other))) {
          other->closed_index[static_cast<std::size_t>(worker)] = closed;
          open.push_back(other);
        }
      }
    }
  }
}

template <class Entry, class Processor>
void breadth_first_traverse(Region& root, Entry&& entry, Processor&& processor, int max_regions,
                            RegionTypeMask traversable_region_types) {
  region_traverser_of(*root.map).breadth_first_traverse(root, entry, processor, max_regions, traversable_region_types);
}

template <class Entry, class Processor>
void breadth_first_traverse(Cell start, const Map& map, Entry&& entry, Processor&& processor, int max_regions,
                            RegionTypeMask traversable_region_types) {
  Region* region = region_at(start, map, traversable_region_types);
  if (region != nullptr) breadth_first_traverse(*region, entry, processor, max_regions, traversable_region_types);
}

}  // namespace rwsim
