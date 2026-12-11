#include "rwsim/world/path_finder.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/avoid_grid.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/edifice_grid.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/path_grid.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

constexpr int kCostBlockedWallBase = 70;
constexpr float kCostBlockedWallPerHitPoint = 0.2f;
constexpr int kCostBlockedDoor = 50;
constexpr float kCostBlockedDoorPerHitPoint = 0.2f;

struct FrontierEntry {
  float priority;
  int index;
  std::int16_t x;
  std::int16_t z;
};

// LudeonTK.NativePriorityQueue is a four-ary min heap. Reproduce its strict
// comparison so equal priorities retain the game's insertion order.
class Frontier {
 public:
  void clear() { entries_.clear(); }
  bool empty() const { return entries_.empty(); }
  void enqueue(int index, std::int16_t x, std::int16_t z, float priority) {
    FrontierEntry entry{priority, index, x, z};
    std::size_t position = entries_.size();
    entries_.push_back({});
    while (position > 0) {
      const std::size_t parent = (position - 1) >> 2;
      if (entry.priority >= entries_[parent].priority) break;
      entries_[position] = entries_[parent];
      position = parent;
    }
    entries_[position] = entry;
  }

  FrontierEntry dequeue() {
    const FrontierEntry root = entries_.front();
    const FrontierEntry last = entries_.back();
    entries_.pop_back();
    if (entries_.empty()) return root;
    std::size_t position = 0;
    while (true) {
      const std::size_t first_child = (position << 2) + 1;
      if (first_child >= entries_.size()) break;
      std::size_t best_child = first_child;
      const std::size_t end = std::min(first_child + 4, entries_.size());
      for (std::size_t child = first_child + 1; child < end; ++child) {
        if (entries_[child].priority < entries_[best_child].priority) best_child = child;
      }
      if (last.priority <= entries_[best_child].priority) break;
      entries_[position] = entries_[best_child];
      position = best_child;
    }
    entries_[position] = last;
    return root;
  }

 private:
  std::vector<FrontierEntry> entries_;
};

struct Node {
  int cost = std::numeric_limits<int>::max();
  float score = 0.0f;
  int parent = -1;
  bool closed = false;
};

struct FloodQueued {
  int index;
  int next;
};

// Per-thread reusable generation-stamped scratch buffers for A* and Dial's flood.
// Eliminates O(W*H) zeroing and per-call heap allocations while remaining 100%
// thread-isolated and bit-identical across parallel environments.
struct PathFinderScratch {
  std::vector<int> enter;
  std::vector<std::uint8_t> corner;
  std::vector<std::uint32_t> enter_stamp;
  std::uint32_t enter_gen = 0;

  std::vector<std::uint32_t> block_stamp;
  std::uint32_t block_gen = 0;

  std::vector<Node> nodes;
  std::vector<std::uint32_t> node_stamp;
  std::uint32_t node_gen = 0;
  Frontier frontier;

  std::vector<int> heads;
  std::vector<FloodQueued> queued;
  std::vector<int> reached;
  std::vector<std::uint32_t> reached_stamp;
  std::uint32_t reached_gen = 0;

  static std::uint32_t next_gen(std::uint32_t& gen, std::vector<std::uint32_t>& stamps, std::size_t needed) {
    if (stamps.size() < needed) stamps.resize(needed, 0);
    ++gen;
    if (gen == 0) [[unlikely]] {
      std::ranges::fill(stamps, 0u);
      gen = 1;
    }
    return gen;
  }
};

PathFinderScratch& thread_scratch() {
  thread_local PathFinderScratch scratch;
  return scratch;
}

constexpr std::array<Cell, 8> kPathConnections{{
    {0, 1}, {0, -1}, {1, 0}, {-1, 0}, {1, 1}, {1, -1}, {-1, -1}, {-1, 1}}};
// kPathConnections' first four steps are cardinal, the last four diagonal.
constexpr int kCardinalSteps = 4;

// Whether a search adds the avoid grid to its costs: PathFinderCostTuning's
// avoid grid for a pawn that is not downed and uses one (TraverseParms
// alwaysUseAvoidGrid or PawnUtility.TryGetAvoidGrid). Nothing in a search
// changes it, so a search asks once.
bool search_uses_avoid_grid(const Map& map, const TraverseParms& parms) {
  return parms.pawn != nullptr && !parms.pawn->downed() &&
         (parms.always_use_avoid_grid || try_get_avoid_grid(map.world(), *parms.pawn));
}

int cell_path_cost(const Map& map, const PathGrid& path_grid, Cell cell, const TraverseParms& parms,
                   bool use_avoid_grid) {
  const int base = path_grid.cost(cell);
  if (base < PathGrid::kImpassableCost) {
    int result = base;
    if (use_avoid_grid) result += static_cast<int>(map.avoid_grid()[cell]) * 8;
    // RimWorld 1.6/1.7 PathFinderJob.IndexCost takes max(pathGrid + avoid, doorOrFenceCost).
    const Building* building = map.edifice_grid()[cell];
    if (building != nullptr && building->door.has_value()) {
      if (parms.mode == TraverseMode::ByPawn && parms.pawn != nullptr) {
        if (pawn_can_open(map.world(), *building, *parms.pawn) && !free_passage(map.world(), *building)) {
          result = std::max(result, ticks_to_open_now(map.world(), *building));
        } else if (!can_physically_pass(map.world(), *building, *parms.pawn) && !free_passage(map.world(), *building)) {
          result = std::max(result, parms.can_bash_doors ? 300 : 10000);
        }
      } else if (parms.mode == TraverseMode::PassDoors && !free_passage(map.world(), *building)) {
        result = std::max(result, 150);
      }
    } else if (building != nullptr && parms.fence_blocked && building->def->building.has_value() &&
               building->def->building->is_fence && parms.can_bash_fences) {
      result = std::max(result, 300);
    }
    return result;
  }

  const Building* building = map.edifice_grid()[cell];
  if (building != nullptr && building->door.has_value()) {
    if (parms.can_bash_doors || parms.mode == TraverseMode::PassDoors) {
      return kCostBlockedDoor + mathf::round_to_int(static_cast<float>(building->hit_points) * kCostBlockedDoorPerHitPoint);
    }
  }
  if (building != nullptr && parms.can_bash_fences && parms.fence_blocked && building->def->building.has_value() &&
      building->def->building->is_fence) {
    return 300;
  }
  for (const Thing* thing : map.thing_grid().things_list_at(cell)) {
    if (thing->def->passability == Traversability::Impassable && thing->def->destroyable && thing->def->use_hit_points &&
        (parms.mode == TraverseMode::PassAllDestroyableThings ||
         parms.mode == TraverseMode::PassAllDestroyableThingsNotWater ||
         (parms.mode == TraverseMode::PassAllDestroyablePlayerOwnedThings &&
          thing->faction != kNoFaction && map.world().find_faction(thing->faction) != nullptr &&
          map.world().find_faction(thing->faction)->def->is_player))) {
      return kCostBlockedWallBase + mathf::round_to_int(static_cast<float>(thing->hit_points) * kCostBlockedWallPerHitPoint);
    }
  }
  return PathGrid::kImpassableCost;
}

// PathGridDoorsBlockedJob's pawns, the cells PathFinderJob adds its
// Cost_Blocked (175) to: for a searcher that collides with pawns
// (PawnUtility.ShouldCollideWithPawns), each cell holding a pawn that
// PawnUtility.PawnBlockedBy says blocks it (forPathFinder: a friendly pawn on
// a job that collides with pawns blocks a searcher whose job does too), but a
// pawn more than 32 cells (Manhattan) from both the start and the
// destination only when the searcher's last path had pawns in the way
// recently (CanBlockEver). The searcher's job is read at the first pawn that
// can block, where a cleared job raises the game's NullReferenceException.
class PawnBlocks {
 public:
  PawnBlocks(const Map& map, const Pawn* searcher, Cell start, Cell dest, PathFinderScratch& scratch)
      : indices_(map.cell_indices()) {
    if (searcher == nullptr || !should_collide_with_pawns(map.world(), *searcher)) return;
    const World& world = map.world();
    const bool near_only = !best_path_had_pawns_in_the_way_recently(world, *searcher);
    std::optional<bool> collide_with_non_hostile;
    for (const Pawn* other : map.map_pawns().all_pawns_spawned()) {
      if (other == nullptr || other == searcher) continue;
      if (near_only &&
          std::min((other->position - start).length_manhattan(), (other->position - dest).length_manhattan()) > 32) {
        continue;
      }
      if (!should_collide_with_pawns(world, *other)) continue;
      if (!collide_with_non_hostile.has_value()) {
        collide_with_non_hostile = searcher->ai.cur_job.has_value() && job_collides_with_pawns(*searcher);
      }
      if (pawn_blocked_by(world, *searcher, *other, false, *collide_with_non_hostile, true)) {
        if (!has_blockers_) {
          block_gen_ = PathFinderScratch::next_gen(scratch.block_gen, scratch.block_stamp,
                                                   static_cast<std::size_t>(indices_.num_grid_cells()));
          block_stamp_ = scratch.block_stamp.data();
          has_blockers_ = true;
        }
        block_stamp_[static_cast<std::size_t>(indices_.cell_to_index(other->position))] = block_gen_;
      }
    }
  }

  bool blocked(Cell c) const {
    return has_blockers_ && block_stamp_[static_cast<std::size_t>(indices_.cell_to_index(c))] == block_gen_;
  }

 private:
  const CellIndices& indices_;
  std::uint32_t* block_stamp_ = nullptr;
  std::uint32_t block_gen_ = 0;
  bool has_blockers_ = false;
};

// The per-cell answers one search reads, over the map's cells padded by a
// ring of cells the search never enters, so that a step from a map cell needs
// no bounds check: whether the search may enter a cell and what that step
// costs (Reachability.CanTraverse, then the cell's path cost and a blocking
// pawn's 175, under ImpassableCost), and whether a diagonal step may pass
// beside it (PathFinderJob's diagonal checks read cost, full-fill buildings
// and fences).
// The map does not change while a search runs, so each cell's answers are
// worked out once, the first time the search asks.
class SearchGrid {
 public:
  SearchGrid(const Map& map, const TraverseParms& parms, Cell start, Cell dest, PathFinderScratch& scratch)
      : map_(map),
        parms_(parms),
        path_grid_(map.pathing().for_traverse_parms(parms).path_grid),
        use_avoid_grid_(search_uses_avoid_grid(map, parms)),
        pawn_blocks_(map, parms.pawn, start, dest, scratch),
        width_(map.size().x + 2),
        height_(map.size().z + 2),
        size_(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_)) {
    if (scratch.enter.size() < size_) {
      scratch.enter.resize(size_);
      scratch.corner.resize(size_);
    }
    enter_gen_ = PathFinderScratch::next_gen(scratch.enter_gen, scratch.enter_stamp, size_);
    enter_ = scratch.enter.data();
    corner_ = scratch.corner.data();
    enter_stamp_ = scratch.enter_stamp.data();

    const std::size_t top_row = static_cast<std::size_t>(height_ - 1) * static_cast<std::size_t>(width_);
    for (int x = 0; x < width_; ++x) {
      const auto ux = static_cast<std::size_t>(x);
      enter_stamp_[ux] = enter_gen_;
      enter_[ux] = kNoEntry;
      corner_[ux] = 0;
      enter_stamp_[top_row + ux] = enter_gen_;
      enter_[top_row + ux] = kNoEntry;
      corner_[top_row + ux] = 0;
    }
    for (int z = 1; z < height_ - 1; ++z) {
      const auto left = static_cast<std::size_t>(z) * static_cast<std::size_t>(width_);
      const auto right = left + static_cast<std::size_t>(width_ - 1);
      enter_stamp_[left] = enter_gen_;
      enter_[left] = kNoEntry;
      corner_[left] = 0;
      enter_stamp_[right] = enter_gen_;
      enter_[right] = kNoEntry;
      corner_[right] = 0;
    }
  }

  int size() const { return static_cast<int>(size_); }
  int width() const { return width_; }
  // The padded index of a cell of the map, and back.
  int index(Cell c) const { return (c.z + 1) * width_ + c.x + 1; }
  Cell cell(int index) const { return {index % width_ - 1, index / width_ - 1}; }
  // The padded index offset of each of kPathConnections, and of the two sides
  // of each diagonal step: (to.x, from.z) and (from.x, to.z).
  std::array<int, 8> steps() const { return offsets([](Cell o) { return o; }); }
  std::array<int, 8> sides_x() const { return offsets([](Cell o) { return Cell(o.x, 0); }); }
  std::array<int, 8> sides_z() const { return offsets([](Cell o) { return Cell(0, o.z); }); }

  // The cost of stepping into the cell when the search may enter it, else
  // kNoEntry.
  int enter_cost(int index) {
    const auto u = static_cast<std::size_t>(index);
    if (enter_stamp_[u] != enter_gen_) evaluate(index);
    return enter_[u];
  }
  // Whether a diagonal step may pass beside the cell.
  bool corner_open(int index) {
    const auto u = static_cast<std::size_t>(index);
    if (enter_stamp_[u] != enter_gen_) evaluate(index);
    return corner_[u] != 0;
  }

  static constexpr int kNoEntry = -1;

 private:
  template <class Offset>
  std::array<int, 8> offsets(Offset offset) const {
    std::array<int, 8> result{};
    for (std::size_t k = 0; k < kPathConnections.size(); ++k) {
      const Cell o = offset(kPathConnections[k]);
      result[k] = o.z * width_ + o.x;
    }
    return result;
  }

  void evaluate(int index) {
    const Cell c = cell(index);
    const bool traversable = can_traverse_cell(map_, c, parms_);
    int cost = kNoEntry;
    if (traversable) {
      cost = cell_path_cost(map_, path_grid_, c, parms_, use_avoid_grid_);
      if (cost < PathGrid::kImpassableCost && pawn_blocks_.blocked(c)) cost += 175;
      if (cost >= PathGrid::kImpassableCost) cost = kNoEntry;
    }
    const auto u = static_cast<std::size_t>(index);
    enter_stamp_[u] = enter_gen_;
    enter_[u] = cost;
    // Verse.PathFinderJob.Execute tests the side cell's cost and the bits
    // from BuildingSource.SetBuildingData and FenceSource. Partial cover
    // can be on a side cell without blocking the diagonal.
    const Building* edifice = map_.edifice_grid()[c];
    const bool blocked_side = edifice != nullptr && (edifice->def->fillage() == FillCategory::Full ||
        (edifice->def->is_fence() && !parms_.can_bash_fences));
    corner_[u] = cost != kNoEntry && !blocked_side ? 1 : 0;
  }

  const Map& map_;
  const TraverseParms& parms_;
  const PathGrid& path_grid_;
  bool use_avoid_grid_;
  PawnBlocks pawn_blocks_;
  int width_;
  int height_;
  std::size_t size_;
  int* enter_ = nullptr;
  std::uint8_t* corner_ = nullptr;
  std::uint32_t* enter_stamp_ = nullptr;
  std::uint32_t enter_gen_ = 0;
};

float heuristic(Cell a, Cell b, float strength) {
  const int dx = std::abs(a.x - b.x);
  const int dz = std::abs(a.z - b.z);
  const float octile = static_cast<float>(dx + dz) - 0.58579004f * static_cast<float>(std::min(dx, dz));
  return octile * 13.0f * strength;
}

float heuristic_strength(const Map& map, const Pawn* pawn, Cell start, LocalTarget dest) {
  if (pawn == nullptr) return 1.0f;
  if (race_props(*pawn).animal()) return 1.75f;
  if (is_colonist(map.world(), *pawn)) {
    return map.conditions.unnatural_darkness && affected_by_darkness(map.world(), *pawn) ? 1.5f : 1.0f;
  }
  static const SimpleCurve ai_heuristic_scale({{40.0f, 1.0f}, {120.0f, 2.0f}});
  return static_cast<float>(mathf::round_to_int(ai_heuristic_scale.evaluate(start.distance_to(dest.cell_of()))));
}

int move_ticks(const Map& map, const TraverseParms& parms, bool diagonal) {
  return parms.pawn == nullptr ? 18 : mathf::round_to_int(ticks_per_move(map.world(), *parms.pawn, diagonal));
}

std::optional<PawnPath> compute_path(const Map& map, Cell start, LocalTarget dest, PathEndMode end_mode,
                                     const TraverseParms& parms) {
  parms.validate();
  if (!start.in_bounds(map.size())) return std::nullopt;
  if (parms.pawn != nullptr && (!parms.pawn->spawned || parms.pawn->map != &map)) return std::nullopt;
  const std::vector<Cell> goals = path_end_cells(map, start, dest, end_mode, parms);
  if (goals.empty()) return std::nullopt;
  const int move_ticks_cardinal = move_ticks(map, parms, false);
  const int move_ticks_diagonal = move_ticks(map, parms, true);
  const int closed_tolerance = mathf::ceil_to_int(static_cast<float>(move_ticks_cardinal) * 0.8f);
  const float heuristic_scale = heuristic_strength(map, parms.pawn, start, dest);
  PathFinderScratch& scratch = thread_scratch();
  SearchGrid grid(map, parms, start, dest.cell_of(), scratch);
  // Only a cell of the map can end the search.
  std::vector<int> goal_indices;
  goal_indices.reserve(goals.size());
  for (const Cell goal : goals) {
    if (goal.in_bounds(map.size())) goal_indices.push_back(grid.index(goal));
  }
  const int single_goal = goal_indices.size() == 1 ? goal_indices[0] : -1;
  const std::array<int, 8> steps = grid.steps();
  const std::array<int, 8> sides_x = grid.sides_x();
  const std::array<int, 8> sides_z = grid.sides_z();

  const auto grid_sz = static_cast<std::size_t>(grid.size());
  if (scratch.nodes.size() < grid_sz) scratch.nodes.resize(grid_sz);
  const std::uint32_t node_gen = PathFinderScratch::next_gen(scratch.node_gen, scratch.node_stamp, grid_sz);
  Node* nodes = scratch.nodes.data();
  std::uint32_t* node_stamp = scratch.node_stamp.data();

  Frontier& frontier = scratch.frontier;
  frontier.clear();
  const Cell dest_cell = dest.cell_of();
  const int start_index = grid.index(start);
  node_stamp[static_cast<std::size_t>(start_index)] = node_gen;
  nodes[static_cast<std::size_t>(start_index)] = {0, 0.0f, start_index, false};
  frontier.enqueue(start_index, static_cast<std::int16_t>(start.x), static_cast<std::int16_t>(start.z), 0.0f);
  int found_index = -1;
  int found_cost = -1;
  int expanded_nodes = 0;
  const int map_cells = map.cell_indices().num_grid_cells();

  while (!frontier.empty()) {
    const FrontierEntry entry = frontier.dequeue();
    Node& current_node = nodes[static_cast<std::size_t>(entry.index)];
    if (current_node.closed || !mathf::approximately(entry.priority, current_node.score)) continue;
    current_node.closed = true;
    const bool is_goal = single_goal >= 0
                             ? (entry.index == single_goal)
                             : (std::ranges::find(goal_indices, entry.index) != goal_indices.end());
    if (is_goal) {
      found_index = entry.index;
      found_cost = current_node.cost;
      break;
    }
    if (expanded_nodes >= map_cells) break;

    const Cell current{entry.x, entry.z};
    for (std::size_t k = 0; k < kPathConnections.size(); ++k) {
      const int next_index = entry.index + steps[k];
      const int step_cost = grid.enter_cost(next_index);
      if (step_cost == SearchGrid::kNoEntry) continue;
      const bool diagonal = k >= kCardinalSteps;
      if (diagonal && (!grid.corner_open(entry.index + sides_x[k]) || !grid.corner_open(entry.index + sides_z[k]))) {
        continue;
      }
      const int next_cost = current_node.cost + step_cost + (diagonal ? move_ticks_diagonal : move_ticks_cardinal);
      const auto u_next = static_cast<std::size_t>(next_index);
      Node& next_node = nodes[u_next];
      if (node_stamp[u_next] == node_gen) {
        if (next_node.cost <= next_cost + (next_node.closed ? closed_tolerance : 0)) continue;
      } else {
        node_stamp[u_next] = node_gen;
      }
      const Cell next_cell = current + kPathConnections[k];
      next_node.cost = next_cost;
      next_node.parent = entry.index;
      const float score = std::max(
          static_cast<float>(next_cost) + heuristic(next_cell, dest_cell, heuristic_scale), 0.0f);
      next_node.score = score;
      next_node.closed = false;
      frontier.enqueue(next_index, static_cast<std::int16_t>(next_cell.x), static_cast<std::int16_t>(next_cell.z),
                       score);
    }
    ++expanded_nodes;
  }

  if (found_index < 0) return std::nullopt;
  PawnPath path;
  path.total_cost = static_cast<float>(found_cost);
  for (int index = found_index;; index = nodes[static_cast<std::size_t>(index)].parent) {
    path.nodes.push_back(grid.cell(index));
    if (index == start_index) break;
  }
  path.cur_node_index = static_cast<int>(path.nodes.size()) - 1;
  return path;
}

}  // namespace

// Dijkstra's search with a bucket queue (Dial's algorithm). Every step costs a
// whole number of ticks, at least 1 (Pawn.TicksPerMove is clamped to 1 or
// more) and at most ImpassableCost - 1 plus a move's ticks, so a ring of
// buckets one longer than the longest step the cap allows holds each queued
// cost in its own bucket. The cheapest cost to a cell does not depend on the
// order in which cells of equal cost are expanded, so the costs are those of
// any Dijkstra search over the same steps.
void path_cost_flood(const Map& map, Cell start, const TraverseParms& parms, int max_cost, std::vector<int>& costs) {
  parms.validate();
  const CellIndices& indices = map.cell_indices();
  const auto num_cells = static_cast<std::size_t>(indices.num_grid_cells());
  if (!start.in_bounds(map.size())) {
    costs.assign(num_cells, -1);
    return;
  }
  costs.resize(num_cells);
  const int move_ticks_cardinal = move_ticks(map, parms, false);
  const int move_ticks_diagonal = move_ticks(map, parms, true);
  // The flood has no destination, so a pawn blocks as in a search to the
  // start's own cell: within 32 cells of the start (CanBlockEver).
  PathFinderScratch& scratch = thread_scratch();
  SearchGrid grid(map, parms, start, start, scratch);
  const std::array<int, 8> steps = grid.steps();
  const std::array<int, 8> sides_x = grid.sides_x();
  const std::array<int, 8> sides_z = grid.sides_z();

  const int longest_step = PathGrid::kImpassableCost - 1 + std::max(move_ticks_cardinal, move_ticks_diagonal);
  const std::size_t buckets = std::bit_ceil(static_cast<std::size_t>(std::clamp(max_cost, 0, longest_step)) + 1);
  const std::size_t bucket_mask = buckets - 1;
  if (scratch.heads.size() < buckets) scratch.heads.resize(buckets);
  std::fill_n(scratch.heads.data(), buckets, -1);
  int* heads = scratch.heads.data();

  auto& queued = scratch.queued;
  queued.clear();
  if (queued.capacity() < num_cells * 2) queued.reserve(num_cells * 2);

  const auto grid_sz = static_cast<std::size_t>(grid.size());
  if (scratch.reached.size() < grid_sz) scratch.reached.resize(grid_sz);
  const std::uint32_t reached_gen =
      PathFinderScratch::next_gen(scratch.reached_gen, scratch.reached_stamp, grid_sz);
  int* reached = scratch.reached.data();
  std::uint32_t* reached_stamp = scratch.reached_stamp.data();

  const auto enqueue = [&](int index, int cost) {
    int& head = heads[static_cast<std::size_t>(cost) & bucket_mask];
    queued.push_back({index, head});
    head = static_cast<int>(queued.size()) - 1;
  };

  const int start_index = grid.index(start);
  reached_stamp[static_cast<std::size_t>(start_index)] = reached_gen;
  reached[static_cast<std::size_t>(start_index)] = 0;
  enqueue(start_index, 0);
  std::size_t dequeued = 0;
  for (int cost = 0; dequeued < queued.size(); ++cost) {
    int& head = heads[static_cast<std::size_t>(cost) & bucket_mask];
    while (head >= 0) {
      const FloodQueued entry = queued[static_cast<std::size_t>(head)];
      head = entry.next;
      ++dequeued;
      // A stale entry: the cell was reached more cheaply after it was queued.
      if (reached[static_cast<std::size_t>(entry.index)] != cost) continue;
      for (std::size_t k = 0; k < kPathConnections.size(); ++k) {
        const int next_index = entry.index + steps[k];
        const int step_cost = grid.enter_cost(next_index);
        if (step_cost == SearchGrid::kNoEntry) continue;
        const bool diagonal = k >= kCardinalSteps;
        if (diagonal && (!grid.corner_open(entry.index + sides_x[k]) || !grid.corner_open(entry.index + sides_z[k]))) {
          continue;
        }
        const int next_cost = cost + step_cost + (diagonal ? move_ticks_diagonal : move_ticks_cardinal);
        if (next_cost > max_cost) continue;
        const auto u_next = static_cast<std::size_t>(next_index);
        if (reached_stamp[u_next] == reached_gen && reached[u_next] <= next_cost) continue;
        reached_stamp[u_next] = reached_gen;
        reached[u_next] = next_cost;
        enqueue(next_index, next_cost);
      }
    }
  }

  const int sx = indices.size_x();
  const int sz = indices.size_z();
  const int pw = grid.width();
  int* out = costs.data();
  for (int z = 0; z < sz; ++z) {
    const int src_row = (z + 1) * pw + 1;
    const int dst_row = z * sx;
    for (int x = 0; x < sx; ++x) {
      const auto p = static_cast<std::size_t>(src_row + x);
      out[dst_row + x] = (reached_stamp[p] == reached_gen) ? reached[p] : -1;
    }
  }
}

std::optional<PawnPath> find_path_now(const Map& map, Cell start, LocalTarget dest, PathEndMode end_mode,
                                      const TraverseParms& parms) {
  if (!map.reachability().can_reach(start, dest, end_mode, parms)) return std::nullopt;
  return compute_path(map, start, dest, end_mode, parms);
}

Building* first_blocking_building(const Map& map, const PawnPath& path, const Pawn& pawn) {
  const std::vector<Cell>& nodes = path.nodes;
  if (nodes.size() <= 1) return nullptr;
  Building* pass_through = nullptr;
  for (int i = static_cast<int>(nodes.size()) - 2; i >= 0; --i) {
    Building* edifice = map.edifice_grid()[nodes[static_cast<std::size_t>(i)]];
    if (edifice != nullptr) {
      const bool closed_door = edifice->door.has_value() && !free_passage(map.world(), *edifice) &&
                               !pawn_can_open(map.world(), *edifice, pawn);
      const bool fence = edifice->def->building.has_value() && edifice->def->building->is_fence && fence_blocked(pawn);
      if (closed_door || fence || edifice->def->passability == Traversability::Impassable) {
        return pass_through != nullptr ? pass_through : edifice;
      }
    }
    if (edifice != nullptr && edifice->def->passability == Traversability::PassThroughOnly &&
        edifice->def->fillage() == FillCategory::Full) {
      if (pass_through == nullptr) pass_through = edifice;
    } else if (edifice == nullptr || edifice->def->passability != Traversability::PassThroughOnly) {
      pass_through = nullptr;
    }
  }
  return nullptr;
}

void path_finder_tick(Map& map) {
  World& world = map.world();
  for (Pawn* pawn : world.pawns()) {
    if (!pawn->pather.cur_path_request.has_value()) continue;
    PathRequestState& request = *pawn->pather.cur_path_request;
    if (request.cancelled || request.result_ready) continue;
    if (!request.computed) {
      if (request.tick_created <= world.tick()) {
        request.computed_path = compute_path(map, request.start, request.dest, request.end_mode, request.traverse_parms);
        request.found = request.computed_path.has_value();
        request.computed = true;
      }
      continue;
    }
    if (request.tick_created < world.tick()) {
      request.path = std::move(request.computed_path);
      request.result_ready = true;
    }
  }
}

}  // namespace rwsim
