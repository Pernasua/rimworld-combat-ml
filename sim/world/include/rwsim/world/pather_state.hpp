#pragma once

// Verse.AI.Pawn_PathFollower, Verse.AI.PawnPath and Verse.PathRequest state as
// a pawn carries it. The world area owns the rules (PatherTick, StartPath,
// the PathFinder queue).

#include <cstddef>
#include <optional>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/world/target.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim {

struct Pawn;

// Verse.AI.PawnPath. nodes run from the destination (index 0) to the start
// (last), as the game stores them (NodesReversed); cur_node_index walks down.
struct PawnPath {
  std::vector<Cell> nodes;
  // PawnPath.totalCostInt; PawnPath.NotFound carries -1.
  float total_cost = 0.0f;
  int cur_node_index = 0;
  bool used_region_heuristics = false;

  // PawnPath.Found.
  bool found() const { return total_cost >= 0.0f; }
  // PawnPath.NodesLeftCount and Finished.
  int nodes_left_count() const { return cur_node_index + 1; }
  bool finished() const { return nodes_left_count() <= 0; }
  // PawnPath.FirstNode and LastNode.
  Cell first_node() const { return nodes.back(); }
  Cell last_node() const { return nodes.front(); }
  // PawnPath.Peek and ConsumeNextNode.
  Cell peek(int nodes_ahead) const { return nodes[static_cast<std::size_t>(cur_node_index - nodes_ahead)]; }
  Cell consume_next_node() {
    const Cell next = peek(1);
    --cur_node_index;
    return next;
  }
};

enum class PathFollowerStatus : std::uint8_t { Stopped, WaitingForPath, Moving, Arrived, Failed };

// Verse.PathRequest as the pawn sees it: pushed at tick_created, scheduled by
// PathFinderTick at the start of the next tick and resolved at the start of
// the tick after (docs/ARCHITECTURE.md, Path requests).
struct PathRequestState {
  int tick_created = -1;
  Cell start = Cell::invalid();
  LocalTarget dest;
  PathEndMode end_mode = PathEndMode::None;
  TraverseParms traverse_parms;
  bool cancelled = false;
  bool computed = false;
  bool result_ready = false;
  bool found = false;
  // A path is computed at the first PathFinderTick after creation, then
  // becomes ready at the next one (Verse.PathFinder.PathFinderTick).
  std::optional<PawnPath> computed_path;
  std::optional<PawnPath> path;

  bool result_is_ready() const { return result_ready; }
};

// Verse.AI.Pawn_PathFollower fields. The traverse parameters of a request,
// the bash flags and the locomotion urgency are the current job's, read when
// the game reads them (PathFinder.CreateRequest, TryEnterNextPathCell,
// CostToMoveIntoCell). status is the sim's summary for tests.
struct PathFollowerState {
  PathFollowerStatus status = PathFollowerStatus::Stopped;
  bool moving = false;
  Cell next_cell;
  Cell last_cell;
  float last_move_direction = 0.0f;
  float next_cell_cost_left = 0.0f;
  float next_cell_cost_total = 1.0f;
  int cells_until_clamor = 0;
  int last_entered_cell_tick = -999999;
  int last_moved_tick = -999999;
  bool cur_path_job_is_stale = false;
  LocalTarget destination;
  PathEndMode pe_mode = PathEndMode::None;
  std::optional<PathRequestState> cur_path_request;
  std::optional<PawnPath> cur_path;
  Cell last_pathed_target_position;
  int found_path_which_collides_with_pawns = -999999;
  int found_path_with_danger = -999999;
  int failed_to_find_close_unoccupied_cell_ticks = -999999;
  float cached_move_percentage = 0.0f;
  bool cached_will_collide_next_cell = false;
  bool cached_returning_to_cell = false;
  Pawn* last_blocker = nullptr;
};

}  // namespace rwsim
