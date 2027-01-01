#include "rwsim/world/path_follower.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health_state.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/edifice_grid.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_grid.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/run_and_gun.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// Pawn_PathFollower's constants.
constexpr int kMaxMoveTicks = 450;
constexpr int kMaxCheckAheadNodes = 20;
constexpr int kCheckNeedNewPathIntervalTicks = 30;
constexpr int kClamorCellsInterval = 12;
constexpr float kMinCostWalk = 50.0f;
constexpr float kMinCostAmble = 60.0f;
constexpr int kCheckForMovingCollidingPawnsIfCloserToTargetThanX = 15;
constexpr int kAttackBlockingHostilePawnAfterTicks = 180;
// Pawn_PathFollower.BestPathHadDangerRecently: how long a claimed path that
// saw a known danger stops NeedNewPath from asking about dangers.
constexpr int kBestPathHadDangerTicks = 240;

bool pawn_can_crawl(const World& world, const Pawn& pawn) {
  return world.listener != nullptr && world.listener->pawn_can_crawl(world, pawn);
}

// Pawn.CurJob.
const Job* cur_job(const Pawn& pawn) { return pawn.ai.cur_job.has_value() ? &*pawn.ai.cur_job : nullptr; }


// Pawn_PathFollower.PawnCanOccupy: walkable for the pawn, and not a closed
// door it cannot open.
bool pawn_can_occupy(const World& world, const Pawn& pawn, Cell c) {
  const Map& map = *pawn.map;
  if (!gen_grid::walkable_by(c, map, &pawn)) return false;
  const Building* door = gen_grid::get_door(c, map);
  return door == nullptr || pawn_can_open(world, *door, pawn) || door->door->open;
}

// Pawn_PathFollower.DisposeAndClearCurPathRequest: PathRequest.Dispose
// cancels the request, which the path finder then drops.
void dispose_and_clear_cur_path_request(Pawn& pawn) {
  if (pawn.pather.cur_path_request.has_value()) pawn.pather.cur_path_request->cancelled = true;
  pawn.pather.cur_path_request.reset();
}

// Pawn_PathFollower.DisposeAndClearCurPath.
void dispose_and_clear_cur_path(Pawn& pawn) { pawn.pather.cur_path.reset(); }

// Pawn_PathFollower.GenerateNewPathRequest: PathFinder.CreateRequest from
// nextCell (the cell the pawn is stepping into, its own cell between steps)
// to the destination, then PushRequest. CreateRequest reads the current
// job's flags (PathFinder.ResolveCanBash) into TraverseParms.For(pawn,
// Deadly, ByPawn, canBashDoors, alwaysUseAvoidGrid: false, canBashFences);
// its PathFinderCostTuning.For(pawn) is what the search derives from the
// pawn. GuestUtility.PrisonerCanReturnToCell's cachedReturningToCell is read
// only by a prisoner's path costs, and no prisoner paths in a fight.
void generate_new_path_request(World& world, Pawn& pawn) {
  PathFollowerState& pather = pawn.pather;
  pather.last_pathed_target_position = pather.destination.cell_of();
  const Job* job = cur_job(pawn);
  PathRequestState request;
  request.tick_created = world.tick();
  request.start = pather.next_cell;
  request.dest = pather.destination;
  request.end_mode = pather.pe_mode;
  request.traverse_parms =
      TraverseParms::for_pawn(world, pawn, Danger::Deadly, TraverseMode::ByPawn, job != nullptr && job->can_bash_doors,
                              false, job != nullptr && job->can_bash_fences);
  pather.cur_path_request = std::move(request);
  if (!pather.cur_path.has_value()) pather.status = PathFollowerStatus::WaitingForPath;
}

// Pawn_PathFollower.SetNewPathRequest: the pending request, if any, gives way
// to a new one.
void set_new_path_request(World& world, Pawn& pawn) {
  dispose_and_clear_cur_path_request(pawn);
  generate_new_path_request(world, pawn);
}

// Pawn_PathFollower.TrySetNewPathRequest: a new request only when none is
// pending. A request needs two path finder ticks to become ready, so one
// replaced on every tick would never be.
void try_set_new_path_request(World& world, Pawn& pawn) {
  if (!pawn.pather.cur_path_request.has_value()) set_new_path_request(world, pawn);
}

// Pawn_PathFollower.StopDead. The sim's destination claim (start_path)
// goes with the path, so stopping releases it (docs/ARCHITECTURE.md,
// Reachability and movement); status is the sim's summary.
void stop_dead(World& world, Pawn& pawn, PathFollowerStatus status) {
  PathFollowerState& pather = pawn.pather;
  dispose_and_clear_cur_path_request(pawn);
  dispose_and_clear_cur_path(pawn);
  pather.moving = false;
  pather.next_cell = pawn.position;
  pather.cached_move_percentage = 0.0f;
  pather.next_cell_cost_left = 0.0f;
  pather.next_cell_cost_total = 1.0f;
  pather.cached_will_collide_next_cell = false;
  pather.cur_path_job_is_stale = false;
  pather.status = status;
  if (world.map().size().x > 0) world.map().pawn_destination_reservation_manager().release_all(pawn);
}

// Pawn_PathFollower.PatherArrived and PatherFailed: StopDead, then the job
// driver's Notify_PatherArrived or Notify_PatherFailed when the pawn has a
// job (the listener's, ai's). StopDead clears curPathJobIsStale before the
// game tests it, so the driver hears of every arrival and failure.
void pather_arrived(World& world, Pawn& pawn) {
  stop_dead(world, pawn, PathFollowerStatus::Arrived);
  if (world.listener != nullptr) world.listener->pather_arrived(world, pawn);
}

void pather_failed(World& world, Pawn& pawn) {
  stop_dead(world, pawn, PathFollowerStatus::Failed);
  if (world.listener != nullptr) world.listener->pather_failed(world, pawn);
}

// Pawn_PathFollower.ResetToCurrentPosition: the request and the path go, the
// pawn stands on its cell, and a moving pawn asks for a path from there.
void reset_to_current_position(World& world, Pawn& pawn) {
  PathFollowerState& pather = pawn.pather;
  dispose_and_clear_cur_path_request(pawn);
  dispose_and_clear_cur_path(pawn);
  pather.next_cell = pawn.position;
  pather.next_cell_cost_left = 0.0f;
  pather.next_cell_cost_total = 1.0f;
  pather.cached_move_percentage = 0.0f;
  pather.last_entered_cell_tick = world.tick();
  if (pather.moving && pather.destination.is_valid()) set_new_path_request(world, pawn);
}

// Pawn_PathFollower.AtDestinationPosition: Pawn.CanReachImmediate.
bool at_destination_position(const Pawn& pawn) {
  return can_reach_immediate(pawn, pawn.pather.destination, pawn.pather.pe_mode);
}

// Pawn_PathFollower.WillCollideWithPawnAt.
bool will_collide_with_pawn_at(const World& world, const Pawn& pawn, Cell c, bool force_only_standing = false,
                               bool use_id = false) {
  return should_collide_with_pawns(world, pawn) &&
         pawn_blocking_path_at(world, c, pawn, false, force_only_standing, false, use_id) != nullptr;
}

// Verse.CellFinder.TryFindBestPawnStandCell: Dijkstra over cardinal neighbors
// inside an expanding radius starting at 10, picking the lowest-cost walkable,
// unblocked, non-closed-door cell and stepping one cell along the path when
// cell_by_cell is true.
bool try_find_best_pawn_stand_cell(const World& world, const Pawn& pawn, Cell& out_cell, bool cell_by_cell = true) {
  out_cell = Cell::invalid();
  if (!pawn.spawned || pawn.map == nullptr) return false;
  const Map& map = *pawn.map;
  const CellIndices& indices = map.cell_indices();
  const int n_cells = indices.num_grid_cells();
  const Cell start = pawn.position;
  int prev_count = -1;
  float radius = 10.0f;

  std::vector<float> dist(static_cast<std::size_t>(n_cells), std::numeric_limits<float>::infinity());
  std::vector<Cell> parent(static_cast<std::size_t>(n_cells), Cell::invalid());
  std::vector<int> touched;

  while (true) {
    for (int idx : touched) {
      dist[static_cast<std::size_t>(idx)] = std::numeric_limits<float>::infinity();
      parent[static_cast<std::size_t>(idx)] = Cell::invalid();
    }
    touched.clear();

    using Node = std::pair<float, int>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> pq;
    const int start_idx = indices.cell_to_index(start);
    dist[static_cast<std::size_t>(start_idx)] = 0.0f;
    touched.push_back(start_idx);
    pq.push({0.0f, start_idx});

    while (!pq.empty()) {
      const auto [cur_d, cur_idx] = pq.top();
      pq.pop();
      if (cur_d > dist[static_cast<std::size_t>(cur_idx)]) continue;
      const Cell cur = indices.index_to_cell(cur_idx);
      for (const Cell dir : gen_adj::kCardinalDirections) {
        const Cell next = cur + dir;
        if (!next.in_bounds(map.size())) continue;
        if (!next.in_hor_dist_of(start, radius)) continue;
        if (!gen_grid::walkable_by(next, map, &pawn)) continue;

        float step = (cur.x != next.x && cur.z != next.z) ? 1.414214f : 1.0f;
        if (!gen_grid::standable(next, map)) step += 3.0f;
        if (pawn_blocking_path_at(world, next, pawn) != nullptr) {
          bool hostile = false;
          for (const Thing* t : gen_grid::get_thing_list(next, map)) {
            if (as_pawn(*t) != nullptr && hostile_to(world, *t, pawn)) {
              hostile = true;
              break;
            }
          }
          step += hostile ? 40.0f : 15.0f;
        }
        if (const Building* door = gen_grid::get_door(next, map); door != nullptr && !free_passage(world, *door)) {
          step += pawn_can_open(world, *door, pawn) ? 6.0f : 50.0f;
        }

        const int next_idx = indices.cell_to_index(next);
        const float cand = cur_d + step;
        if (std::isinf(dist[static_cast<std::size_t>(next_idx)])) {
          touched.push_back(next_idx);
        }
        if (cand < dist[static_cast<std::size_t>(next_idx)]) {
          dist[static_cast<std::size_t>(next_idx)] = cand;
          parent[static_cast<std::size_t>(next_idx)] = cur;
          pq.push({cand, next_idx});
        }
      }
    }

    if (static_cast<int>(touched.size()) == prev_count) return false;

    float best_dist = 0.0f;
    for (int idx : touched) {
      const float d = dist[static_cast<std::size_t>(idx)];
      if (out_cell.is_valid() && d >= best_dist) continue;
      const Cell c = indices.index_to_cell(idx);
      if (!gen_grid::walkable_by(c, map, &pawn)) continue;
      if (pawn_blocking_path_at(world, c, pawn) != nullptr) continue;
      if (const Building* door = gen_grid::get_door(c, map); door != nullptr && !free_passage(world, *door)) continue;
      out_cell = c;
      best_dist = d;
    }

    if (out_cell.is_valid()) {
      if (!cell_by_cell) return true;
      Cell cur = out_cell;
      for (int iter = 0; iter < 10000 && cur.is_valid() && cur != start; ++iter) {
        if (gen_grid::walkable_by(cur, map, &pawn)) {
          const Building* door = gen_grid::get_door(cur, map);
          if (door == nullptr || free_passage(world, *door)) out_cell = cur;
        }
        cur = parent[static_cast<std::size_t>(indices.cell_to_index(cur))];
      }
      return true;
    }

    if (radius > static_cast<float>(map.size().x) && radius > static_cast<float>(map.size().z)) return false;
    radius *= 2.0f;
    prev_count = static_cast<int>(touched.size());
  }
}

// Pawn_PathFollower.IsNextCellWalkable.
bool is_next_cell_walkable(const World& world, const Pawn& pawn) {
  return gen_grid::walkable_by(pawn.pather.next_cell, *pawn.map, &pawn) &&
         !will_collide_with_pawn_at(world, pawn, pawn.pather.next_cell);
}

// Pawn_PathFollower.BuildingBlockingNextPathCell.
Building* building_blocking_next_path_cell(const World& world, const Pawn& pawn) {
  Building* edifice = gen_grid::get_edifice(pawn.pather.next_cell, *pawn.map);
  return edifice != nullptr && blocks_pawn(world, *edifice, pawn) ? edifice : nullptr;
}

// Pawn_PathFollower.NextCellDoorToWaitForOrManuallyOpen: a slow door in the
// next cell, not yet fully open, that the pawn can open.
Building* next_cell_door_to_wait_for_or_manually_open(const World& world, const Pawn& pawn) {
  Building* door = gen_grid::get_door(pawn.pather.next_cell, *pawn.map);
  if (door == nullptr || !slows_pawns(world, *door) ||
      (door->door->open && ticks_till_fully_opened(world, *door) <= 0) || !pawn_can_open(world, *door, pawn)) {
    return nullptr;
  }
  return door;
}

// Pawn_PathFollower.TrySetMovePercent.
void try_set_move_percent(const World& world, Pawn& pawn) {
  PathFollowerState& pather = pawn.pather;
  if (pather.moving && pawn.spawned && building_blocking_next_path_cell(world, pawn) == nullptr &&
      next_cell_door_to_wait_for_or_manually_open(world, pawn) == nullptr) {
    pather.cached_move_percentage = mathf::clamp01(1.0f - pather.next_cell_cost_left / pather.next_cell_cost_total);
  }
}

// Pawn_PathFollower.BestPathHadDangerRecently.
bool best_path_had_danger_recently(const World& world, const Pawn& pawn) {
  return pawn.pather.found_path_with_danger + kBestPathHadDangerTicks > world.tick();
}

// Pawn_PathFollower.ChangedCellRecently.
bool changed_cell_recently(const World& world, const Pawn& pawn, int ticks) {
  return world.tick() - pawn.pather.last_entered_cell_tick <= ticks;
}

// PawnUtility.KnownDangerAt (the listener's, ai's: a trap the pawn knows of).
bool known_danger_at(const World& world, Cell c, const Pawn& pawn) {
  return world.listener != nullptr && world.listener->known_danger_at(world, c, pawn);
}

// PathUtility.BlocksDiagonalMovement(x, z, pc, canBashFences): an unwalkable
// cell, or a fence for a pawn whose job may bash fences.
bool blocks_diagonal_movement(const Map& map, const PathingContext& pc, int x, int z, bool can_bash_fences) {
  if (!pc.path_grid.walkable_fast(x, z)) return true;
  const Building* building = gen_grid::get_edifice(Cell(x, z), map);
  return building != nullptr && can_bash_fences && building->def->is_fence();
}

bool can_share_cell_by_body_size(const Pawn& a, const Pawn& b) {
  const float a_size = body_size(a);
  const float b_size = body_size(b);
  if (a_size >= 1.5f || b_size >= 1.5f) return false;
  const float ratio = a_size / b_size;
  return std::max(ratio, 1.0f / ratio) > 3.57f;
}

float cost_to_move_into_cell(World& world, Pawn& pawn, Cell cell) {
  const bool diagonal = cell.x != pawn.position.x && cell.z != pawn.position.z;
  float cost = ticks_per_move(world, pawn, diagonal);
  const int path_cost = world.map().pathing().for_pawn(&pawn).path_grid.calculated_cost_at(cell, false, pawn.position);
  cost += static_cast<float>(path_cost);
  // Building.PathWalkCostFor has no supported vanilla override in rwsim's
  // class table; Building.cs returns 0 for the base implementation.
  const TerrainDef& terrain = *world.map().terrain_grid().terrain_at(cell);
  for (const std::string& tag : terrain.tags) {
    const auto factor = std::ranges::find_if(pawn.kind_def->move_speed_factor_by_terrain_tag,
                                             [&tag](const auto& entry) { return entry.first == tag; });
    if (factor != pawn.kind_def->move_speed_factor_by_terrain_tag.end()) cost /= factor->second;
  }
  cost = std::min(cost, static_cast<float>(kMaxMoveTicks));
  // The current job's urgency; a pawn without a job moves at its speed. The
  // driver's locomotionUrgencySameAs belongs to following and roping, which
  // the sim does not model.
  if (const Job* job = cur_job(pawn)) {
    switch (job->locomotion_urgency) {
      case LocomotionUrgency::Amble:
        cost *= 3.0f;
        cost = std::max(cost, kMinCostAmble);
        break;
      case LocomotionUrgency::Walk:
        cost *= 2.0f;
        cost = std::max(cost, kMinCostWalk);
        break;
      case LocomotionUrgency::Sprint:
        cost = static_cast<float>(mathf::round_to_int(cost * 0.75f));
        break;
      case LocomotionUrgency::None:
      case LocomotionUrgency::Jog:
        break;
    }
  }
  return std::max(cost, 1.0f);
}

// Pawn_PathFollower.CostToPayThisTick.
float cost_to_pay_this_tick(const Pawn& pawn) {
  float cost = 1.0f;
  if (pawn.combat.stagger_ticks_left > 0) cost *= pawn.combat.stagger_move_speed_factor;
  if (pawn.flight.airborne()) cost *= race_props(pawn).flight_speed_factor;
  cost = std::max(cost, pawn.pather.next_cell_cost_total / static_cast<float>(kMaxMoveTicks));
  return cost;
}

float angle_flat(Cell direction) {
  if (direction.x == 0 && direction.z == 0) return 0.0f;
  float angle = std::atan2(static_cast<float>(direction.x), static_cast<float>(direction.z)) * 57.29577951308232f;
  if (angle < 0.0f) angle += 360.0f;
  return angle;
}

// Pawn_PathFollower.SetupMoveIntoNextCell.
void setup_move_into_next_cell(World& world, Pawn& pawn) {
  PathFollowerState& pather = pawn.pather;
  PawnPath& path = pather.cur_path.value();
  if (path.nodes_left_count() <= 1) {
    // The game logs that the pawn ran out of path nodes.
    pather_failed(world, pawn);
    return;
  }
  const Cell previous = pather.next_cell;
  pather.next_cell = path.consume_next_node();
  if (previous == pather.next_cell) {
    if (path.nodes_left_count() <= 1) {
      if (at_destination_position(pawn)) {
        pather_arrived(world, pawn);
      } else {
        set_new_path_request(world, pawn);
      }
      return;
    }
    pather.next_cell = path.consume_next_node();
  }
  if (!gen_grid::walkable_by(pather.next_cell, *pawn.map, &pawn)) {
    try_set_new_path_request(world, pawn);
    return;
  }
  const float total = cost_to_move_into_cell(world, pawn, pather.next_cell);
  pather.next_cell_cost_total = total;
  pather.next_cell_cost_left = std::max(total + std::min(pather.next_cell_cost_left, 0.0f), 1.0f);
  pather.cached_will_collide_next_cell = will_collide_with_pawn_at(world, pawn, pather.next_cell);
  pather.cached_move_percentage = mathf::clamp01(1.0f - pather.next_cell_cost_left / pather.next_cell_cost_total);
  if (Building* door = gen_grid::get_door(pather.next_cell, *pawn.map); door != nullptr) {
    notify_pawn_approaching(world, *door, pawn, total);
  }
}

// Pawn_PathFollower.MakeBashBlockerJob: an AttackMelee job on the blocker,
// expiring after 300 ticks, started with Incompletable (the listener's, ai's).
void make_bash_blocker_job(World& world, Pawn& pawn, Building& blocker) {
  if (world.listener != nullptr) world.listener->pather_blocked_by_building(world, pawn, blocker);
}

// Pawn_StanceTracker.SetStance(new Stance_Cooldown(door.TicksTillFullyOpened,
// door, null) { neverAimWeapon = true }): a new stance object, whose identity
// stance_serial stands in for, then JobDriver.Notify_StanceChanged.
void set_door_wait_stance(World& world, Pawn& pawn, Building& door) {
  Stance stance;
  stance.kind = StanceKind::Cooldown;
  stance.ticks_left = ticks_till_fully_opened(world, door);
  stance.started_tick = world.tick();
  stance.focus = LocalTarget(&door);
  stance.never_aim_weapon = true;
  pawn.combat.stance = stance;
  ++pawn.combat.stance_serial;
  if (world.listener != nullptr) world.listener->stance_changed(world, pawn);
}

// Pawn_PathFollower.TryEnterNextPathCell.
void try_enter_next_path_cell(World& world, Pawn& pawn) {
  PathFollowerState& pather = pawn.pather;
  const Job* job = cur_job(pawn);
  if (Building* building = building_blocking_next_path_cell(world, pawn); building != nullptr) {
    // A door with FreePassage. Building_Door.BlocksPawn is false for an open
    // door and FreePassage needs one open, so of the vanilla doors only a
    // shut Building_VacBarrier (always free to pass) can come here, and none
    // is a fence (ThingDef.IsFence).
    if (building->door.has_value() && free_passage(world, *building)) {
      if (building->def->is_fence() && fence_blocked(pawn) && job != nullptr && job->can_bash_fences) {
        make_bash_blocker_job(world, pawn, *building);
      } else {
        reset_to_current_position(world, pawn);
      }
    } else if ((job != nullptr && job->can_bash_doors) || hostile_to(world, pawn, *building)) {
      make_bash_blocker_job(world, pawn, *building);
    } else {
      reset_to_current_position(world, pawn);
    }
    return;
  }
  if (pather.cached_will_collide_next_cell) return;
  if (Building* door = next_cell_door_to_wait_for_or_manually_open(world, pawn); door != nullptr) {
    if (is_forbidden_to_pass(world, *door, pawn)) {
      try_set_new_path_request(world, pawn);
      return;
    }
    if (!door->door->open) start_manual_open_by(world, *door);
    set_door_wait_stance(world, pawn, *door);
    check_friendly_touched(world, *door, pawn);
    return;
  }

  pather.last_cell = pawn.position;
  set_position(pawn, pather.next_cell);
  pather.last_move_direction = angle_flat(pawn.position - pather.last_cell);
  pather.last_entered_cell_tick = world.tick();
  if (humanlike(pawn)) {
    --pather.cells_until_clamor;
    if (pather.cells_until_clamor <= 0) {
      if (world.listener != nullptr) world.listener->pawn_made_movement_clamor(world, pawn);
      pather.cells_until_clamor = kClamorCellsInterval;
    }
  }
  // Pawn_FilthTracker.Notify_EnteredNewCell and the snow a big pawn treads
  // down: neither filth nor snow is modelled.
  if (Building* door = gen_grid::get_door(pather.last_cell, *pawn.map);
      door != nullptr && !hostile_to(world, pawn, *door)) {
    check_friendly_touched(world, *door, pawn);
    if (!blocked_open_momentary(*door) && !door->door->hold_open && slows_pawns(world, *door) &&
        pawn_can_open(world, *door, pawn)) {
      start_manual_close_by(*door);
      return;
    }
  }
  // RopeeWithStretchedRopeAtNextPathCell: roping is not modelled.
  if (at_destination_position(pawn)) {
    pather_arrived(world, pawn);
    return;
  }
  // The movement clamor's hearers act through the listener; a path stopped
  // there leaves curPath null, which the game reads next.
  if (!pather.cur_path.has_value()) {
    throw GameNullReference("Pawn_PathFollower.TryEnterNextPathCell's curPath of " + describe(pawn));
  }
  if (pather.cur_path->nodes_left_count() <= 1) {
    try_set_new_path_request(world, pawn);
  } else {
    setup_move_into_next_cell(world, pawn);
  }
}

// Pawn_PathFollower.NeedNewPath, asked on the pawn's 30-tick hash interval.
// PawnPath.UsedRegionHeuristics is always false in 1.6.
bool need_new_path(World& world, Pawn& pawn) {
  PathFollowerState& pather = pawn.pather;
  const LocalTarget dest = pather.destination;
  if (dest.is_valid() && can_reach_immediate(pawn, dest, pather.pe_mode)) return false;
  if (!dest.is_valid() || !pather.cur_path.has_value() || !pather.cur_path->found() ||
      pather.cur_path->nodes_left_count() == 0) {
    return true;
  }
  if (dest.has_thing() && dest.thing->map != pawn.map) return true;
  const Map& map = *pawn.map;
  const Cell dest_cell = dest.cell_of();
  const Cell last_node = pather.cur_path->last_node();
  if ((pawn.position.in_hor_dist_of(last_node, 15.0f) || pawn.position.in_hor_dist_of(dest_cell, 15.0f)) &&
      !can_reach_immediate(last_node, dest, map, pather.pe_mode, &pawn)) {
    return true;
  }
  // The destination moved since the request: farther from the pawn, a
  // longer move is needed to re-path.
  if (pather.last_pathed_target_position != dest_cell) {
    const float distance_squared = static_cast<float>((pawn.position - dest_cell).length_horizontal_squared());
    const float tolerance = distance_squared > 900.0f   ? 10.0f
                            : distance_squared > 289.0f ? 5.0f
                            : distance_squared > 100.0f ? 3.0f
                            : distance_squared > 49.0f  ? 2.0f
                                                        : 0.5f;
    if (static_cast<float>((pather.last_pathed_target_position - dest_cell).length_horizontal_squared()) >
        tolerance * tolerance) {
      return true;
    }
  }
  const PathingContext& pc = map.pathing().for_pawn(&pawn);
  const Job* job = cur_job(pawn);
  const bool can_bash_fences = job != nullptr && job->can_bash_fences;
  Cell other = Cell::invalid();
  for (int i = 0; i < kMaxCheckAheadNodes && i < pather.cur_path->nodes_left_count(); ++i) {
    const Cell c = pather.cur_path->peek(i);
    if (!gen_grid::walkable_by(c, map, &pawn)) return true;
    if (!best_path_had_pawns_in_the_way_recently(world, pawn) && will_collide_with_pawn_at(world, pawn, c)) {
      if (!changed_cell_recently(world, pawn, static_cast<int>(pather.next_cell_cost_total) + 10)) {
        reset_to_current_position(world, pawn);
      }
      pather.found_path_which_collides_with_pawns = world.tick();
      return true;
    }
    if (!best_path_had_danger_recently(world, pawn) && known_danger_at(world, c, pawn)) return true;
    if (const Building* door = gen_grid::get_door(c, map); door != nullptr) {
      if (blocks_pawn(world, *door, pawn) && !can_physically_pass(world, *door, pawn) &&
          !hostile_to(world, pawn, *door)) {
        return true;
      }
      if (is_forbidden_to_pass(world, *door, pawn)) return true;
    }
    if (i != 0 && c.adjacent_to_diagonal(other) &&
        (blocks_diagonal_movement(map, pc, c.x, other.z, can_bash_fences) ||
         blocks_diagonal_movement(map, pc, other.x, c.z, can_bash_fences))) {
      return true;
    }
    other = c;
  }
  return false;
}

// The claim of Pawn_PathFollower.PatherTick: a request whose result is ready
// gives its path, or fails the pather. The next 21 cells of a claimed path
// (PawnPath.PeekNextCells(20) from the current node) mark a known danger or a
// pawn in the way.
void claim_ready_path(World& world, Pawn& pawn) {
  PathFollowerState& pather = pawn.pather;
  PathRequestState& request = *pather.cur_path_request;
  pather.cur_path_job_is_stale = false;
  if (!request.found) {
    pather_failed(world, pawn);
    return;
  }
  if (!request.path.has_value() || !request.path->found()) {
    // The game logs that reachability and the path finder disagree.
    pather_failed(world, pawn);
    return;
  }
  dispose_and_clear_cur_path(pawn);
  pather.cur_path = std::move(request.path);
  dispose_and_clear_cur_path_request(pawn);
  pather.status = PathFollowerStatus::Moving;
  const PawnPath& path = *pather.cur_path;
  const int last_peek = std::min(kMaxCheckAheadNodes, path.cur_node_index);
  for (int i = 0; i <= last_peek; ++i) {
    const Cell c = path.peek(i);
    if (known_danger_at(world, c, pawn)) {
      pather.found_path_with_danger = world.tick();
      break;
    }
    if (will_collide_with_pawn_at(world, pawn, c)) pather.found_path_which_collides_with_pawns = world.tick();
  }
  pather.last_moved_tick = world.tick();
  if (!pather.next_cell.is_valid() || pawn.position == pather.next_cell) setup_move_into_next_cell(world, pawn);
}

}  // namespace

float ticks_per_move(const World& world, const Pawn& pawn, bool diagonal) {
  if (world.stats == nullptr || world.defs().move_speed == nullptr || world.defs().crawl_speed == nullptr) {
    throw std::logic_error("Pawn.TicksPerMove needs MoveSpeed and CrawlSpeed stats and a StatSource");
  }
  const StatDef& stat = pawn.downed() && pawn_can_crawl(world, pawn) ? *world.defs().crawl_speed : *world.defs().move_speed;
  float speed = world.stats->stat_value(pawn, stat, true);
  if (pawn.restrained) speed *= 0.35f;
  if (pawn.carried != nullptr && pawn.carried->def->category == ThingCategory::Pawn) speed *= 0.6f;
  // The game divides the speed by 60 and inverts it, which rounds differently
  // from 60 / speed for about a quarter of all speeds (4.6 among them).
  const float cells_per_tick = speed / 60.0f;
  if (cells_per_tick == 0.0f) return 450.0f;
  float ticks = 1.0f / cells_per_tick;
  if (pawn.spawned && pawn.map != nullptr && !pawn.map->roof_grid().roofed(pawn.position)) {
    ticks /= pawn.map->conditions.move_speed_multiplier;
  }
  if (diagonal) ticks *= 1.41421f;
  ticks = mathf::clamp(ticks, 1.0f, 450.0f);
  if (!shooting_on_the_move(world, pawn)) return ticks;
  // RunAndGun.Pawn_TicksPerMove uses the def's mass and floors the
  // penalized cost after diagonal movement is accounted for.
  const StatDef& mass = world.pack().get<StatDef>("Mass");
  const float weight = world.stats->stat_value_abstract(*primary(pawn)->def, mass, nullptr);
  return std::floor(ticks * (weight >= 3.4f ? 1.4f : 1.1f));
}

bool start_path(World& world, Pawn& pawn, LocalTarget dest, PathEndMode end_mode) {
  if (!pawn.spawned || pawn.map == nullptr) return false;
  PathFollowerState& pather = pawn.pather;
  // The game fails an invalid destination at CanReach below; the sim fails
  // it first, as GenPath.ResolvePathMode would read its cell.
  if (!dest.is_valid()) {
    pather_failed(world, pawn);
    return false;
  }
  // GenPath.ResolvePathMode: a thing that is not spawned is touched; an
  // interaction cell is Thing.InteractionCell (for a thing without one, a
  // pawn, a free cell next to it) on the cell.
  if (dest.has_thing() && !dest.thing->spawned) {
    end_mode = PathEndMode::Touch;
  } else if (end_mode == PathEndMode::InteractionCell) {
    if (!dest.has_thing()) {
      pather_failed(world, pawn);
      return false;
    }
    dest = LocalTarget(interaction_cell(*dest.thing));
    end_mode = PathEndMode::OnCell;
  } else if (end_mode == PathEndMode::ClosestTouch) {
    end_mode = resolve_closest_touch_path_mode(&pawn, *pawn.map, dest.cell_of());
  }
  if (dest.has_thing() && dest.thing->destroyed) {
    // The game logs an error first.
    pather_failed(world, pawn);
    return false;
  }
  // A pawn on a cell it cannot occupy (a jump that landed on a rock raised
  // under its destination) first moves off it: TryRecoverFromUnwalkablePosition
  // teleports it to the first radial cell it can occupy and ends its job (the
  // game warns), and the path goes on from there; with no such cell the pawn
  // is destroyed and no path starts.
  if (!pawn_can_occupy(world, pawn, pawn.position) && !try_recover_from_unwalkable_position(world, pawn)) {
    return false;
  }
  if (pather.moving && pather.cur_path.has_value() && pather.destination == dest && pather.pe_mode == end_mode) {
    return true;
  }
  if (!pawn.map->reachability().can_reach(pawn.position, dest, end_mode,
                                          TraverseParms::for_mode(TraverseMode::PassDoors))) {
    pather_failed(world, pawn);
    return false;
  }
  // The sim's destination claim: a cell another pawn of the faction holds is
  // refused (docs/ARCHITECTURE.md, Reachability and movement), where the game
  // reserves through the jobs and obsoletes this pawn's older claims.
  if (!world.allow_shared_destination_reservations && !dest.has_thing() && end_mode == PathEndMode::OnCell &&
      !pawn.map->pawn_destination_reservation_manager().can_reserve(dest.cell, pawn)) {
    pather_failed(world, pawn);
    return false;
  }
  pather.pe_mode = end_mode;
  pather.destination = dest;
  // The step under way goes on unless it cannot: its cell is unwalkable or
  // taken, a door must be waited for, it has not begun, or a pawn blocks it.
  if (!is_next_cell_walkable(world, pawn) || next_cell_door_to_wait_for_or_manually_open(world, pawn) != nullptr ||
      mathf::approximately(pather.next_cell_cost_left, pather.next_cell_cost_total) ||
      (pather.next_cell != pawn.position && will_collide_with_pawn_at(world, pawn, pather.next_cell))) {
    reset_to_current_position(world, pawn);
  }
  if (at_destination_position(pawn)) {
    pather_arrived(world, pawn);
    return true;
  }
  if (pawn.downed() && !pawn_can_crawl(world, pawn)) {
    // The game logs an error first.
    pather_failed(world, pawn);
    return false;
  }
  pather.moving = true;
  pawn.ai.posture = PawnPosture::Standing;
  pather.cached_move_percentage = 0.0f;
  pather.cached_will_collide_next_cell = false;
  pather.cur_path_job_is_stale = true;
  if (!dest.has_thing() && end_mode == PathEndMode::OnCell) {
    pawn.map->pawn_destination_reservation_manager().reserve(pawn, dest.cell);
  }
  set_new_path_request(world, pawn);
  return true;
}

void stop_path(World& world, Pawn& pawn) { stop_dead(world, pawn, PathFollowerStatus::Stopped); }

void reset_path_to_current_position(World& world, Pawn& pawn) { reset_to_current_position(world, pawn); }

void pather_tick(World& world, Pawn& pawn) {
  if (!pawn.spawned || pawn.map == nullptr) return;
  if (race_props(pawn).doesnt_move) return;
  PathFollowerState& pather = pawn.pather;
  try_set_move_percent(world, pawn);
  // Pawn_PathFollower.PatherTick standing-pawn overlap unstuck rule. Enabled
  // under live replay (allow_shared_destination_reservations) so recorded live
  // fights match RimWorld's CellFinder.TryFindBestPawnStandCell; training keeps
  // the documented deferred behavior and preserves cleared-job exceptions.
  if (world.allow_shared_destination_reservations) {
    if (will_collide_with_pawn_at(world, pawn, pawn.position, true, true)) {
      if (pather.failed_to_find_close_unoccupied_cell_ticks + 100 <= world.tick()) {
        Cell stand_cell = Cell::invalid();
        if (try_find_best_pawn_stand_cell(world, pawn, stand_cell, true) && stand_cell != pawn.position) {
          set_position(pawn, stand_cell);
          reset_to_current_position(world, pawn);
          if (pather.moving) {
            set_new_path_request(world, pawn);
          }
          return;
        }
        pather.failed_to_find_close_unoccupied_cell_ticks = world.tick();
      }
      return;
    }
  } else if (should_collide_with_pawns(world, pawn) && pawn.ai.cur_job.has_value()) {
    static_cast<void>(job_collides_with_pawns(pawn));
  }
  if (pawn.combat.stunner.stunned() || (pawn.combat.stance.busy() && !run_and_gun_enabled(world, pawn))) return;
  if (pather.moving) {
    if (at_destination_position(pawn)) {
      pather_arrived(world, pawn);
      return;
    }
    if (pather.cur_path_request.has_value() && pather.cur_path_request->result_is_ready()) {
      claim_ready_path(world, pawn);
    } else if ((pather.destination.is_valid() && !pather.cur_path_request.has_value() &&
                !pather.cur_path.has_value() && !at_destination_position(pawn)) ||
               (gen::is_hash_interval_tick(world.tick(), pawn.id, kCheckNeedNewPathIntervalTicks) &&
                need_new_path(world, pawn))) {
      set_new_path_request(world, pawn);
    }
  }
  if (pather.moving && !pather.cur_path.has_value()) return;

  pather.cached_will_collide_next_cell = will_collide_with_pawn_at(world, pawn, pather.next_cell);
  if (pather.moving && pather.cached_will_collide_next_cell) {
    const bool near_end = pather.cur_path.has_value() &&
                          pather.cur_path->nodes_left_count() < kCheckForMovingCollidingPawnsIfCloserToTargetThanX;
    if (world.tick() - pather.last_moved_tick >= kAttackBlockingHostilePawnAfterTicks || pather.last_blocker != nullptr) {
      Pawn* blocker = pawn_blocking_path_at(world, pather.next_cell, pawn);
      if ((pather.last_blocker == nullptr || pather.last_blocker == blocker) && blocker != nullptr &&
          hostile_to(world, pawn, *blocker)) {
        if (world.listener != nullptr) world.listener->pather_blocked_by_hostile_pawn(world, pawn, *blocker);
        return;
      }
    }
    pather.cached_move_percentage = 1.0f - pather.next_cell_cost_left / pather.next_cell_cost_total;
    if (near_end && !best_path_had_pawns_in_the_way_recently(world, pawn)) {
      pather.last_blocker = pawn_blocking_path_at(world, pather.next_cell, pawn);
      try_set_new_path_request(world, pawn);
    }
    return;
  }

  pather.last_blocker = nullptr;
  if (pather.cur_path.has_value() && (pather.next_cell_cost_left > 0.0f || pather.moving)) {
    pather.cur_path_job_is_stale = false;
    if (pather.next_cell_cost_left > 0.0f) pather.next_cell_cost_left -= cost_to_pay_this_tick(pawn);
    if (pather.next_cell_cost_left <= 0.0f) try_enter_next_path_cell(world, pawn);
    pather.last_moved_tick = world.tick();
    try_set_move_percent(world, pawn);
  }
}

PathFollowerStatus movement_status(const Pawn& pawn) { return pawn.pather.status; }

bool should_collide_with_pawns(const World& world, const Pawn& pawn) {
  // Pawn.IsSelfShutdown is a mechanoid's charging state and IsShambler
  // Anomaly's; neither exists in the sim.
  if (pawn.downed() || pawn.dead()) return false;
  if (!pawn.ai.mind.any_close_hostiles_recently) return false;
  if (is_psychologically_invisible(world, pawn)) return false;
  return pawn.kind_def != nullptr && pawn.kind_def->collides_with_pawns;
}

Pawn* pawn_blocking_path_at(const World& world, Cell cell, const Pawn& for_pawn, bool act_as_if_had_collide_with_pawns_job,
                            bool collide_only_with_standing_pawns, bool for_path_finder, bool use_id) {
  const std::vector<Thing*>& things = gen_grid::get_thing_list(cell, *for_pawn.map);
  if (things.empty()) return nullptr;
  bool collide_with_non_hostile = act_as_if_had_collide_with_pawns_job;
  if (!collide_with_non_hostile && for_pawn.ai.cur_job.has_value()) {
    collide_with_non_hostile = job_collides_with_pawns(for_pawn);
  }
  for (Thing* thing : things) {
    Pawn* other = as_pawn(*thing);
    if (other != nullptr && pawn_blocked_by(world, for_pawn, *other, collide_only_with_standing_pawns,
                                            collide_with_non_hostile, for_path_finder, use_id)) {
      return other;
    }
  }
  return nullptr;
}

bool pawn_blocked_by(const World& world, const Pawn& for_pawn, const Pawn& other, bool collide_only_with_standing_pawns,
                     bool collide_with_non_hostile, bool for_path_finder, bool use_id) {
  if (!should_collide_with_pawns(world, other)) return false;
  // Pawn_StanceTracker.FullBodyBusyRecently is (TicksGame > lastTickFullBodyBusy + 2).
  if (use_id && for_pawn.id < other.id && !(world.tick() > other.combat.last_tick_full_body_busy + 2)) {
    return false;
  }
  if (&other == &for_pawn) return false;
  if (collide_only_with_standing_pawns) {
    // The other's Pawn_PathFollower.MovingNow, then Moving with
    // MovedRecently(60).
    if (other.pather.moving && !other.pather.cached_will_collide_next_cell) return false;
    if (other.pather.moving && world.tick() - other.pather.last_moved_tick <= 60) return false;
  }
  // PawnUtility.PawnsCanShareCellBecauseOfBodySize.
  if (can_share_cell_by_body_size(other, for_pawn)) return false;
  if (!kind_def_of(other).collides_with_pawns) return false;
  if (hostile_to(world, other, for_pawn)) return true;
  if (!collide_with_non_hostile) return false;
  if (!for_path_finder && for_pawn.drafted && race_props(other).animal()) return false;
  return other.ai.cur_job.has_value() && job_collides_with_pawns(other);
}

bool job_collides_with_pawns(const Pawn& pawn) {
  const Job& job = *pawn.ai.cur_job;
  if (job.collide_with_pawns) return true;
  if (job.def == nullptr) {
    throw GameNullReference("PawnUtility.PawnBlockingPathAt of the cleared job of " + describe(pawn));
  }
  return job.def->collide_with_pawns || pawn.ai.driver.collide_with_pawns;
}

bool best_path_had_pawns_in_the_way_recently(const World& world, const Pawn& pawn) {
  // Pawn.IsPlayerControlled: a player-controlled colonist (colony mechs need
  // a mechanitor and colony subhumans are Anomaly's).
  const int ticks = is_colonist_player_controlled(world, pawn) ? 15 : 100;
  return pawn.pather.found_path_which_collides_with_pawns + ticks > world.tick();
}

void notify_teleported(World& world, Pawn& pawn, bool end_current_job) {
  // The tweener's reset is drawing. Pawn_PathFollower.Notify_Teleported_Int:
  // StopDead, then ResetToCurrentPosition.
  stop_path(world, pawn);
  reset_path_to_current_position(world, pawn);
  if (end_current_job && world.listener != nullptr) world.listener->pawn_teleported(world, pawn);
}

bool try_recover_from_unwalkable_position(World& world, Pawn& pawn) {
  for (const Cell offset : gen_radial::radial_pattern()) {
    const Cell c = pawn.position + offset;
    if (!pawn_can_occupy(world, pawn, c)) continue;
    if (c == pawn.position) return true;
    // The warning is logging.
    set_position(pawn, c);
    notify_teleported(world, pawn, true);
    return true;
  }
  // The error is logging.
  destroy(world, pawn, DestroyMode::Vanish);
  return false;
}

}  // namespace rwsim
