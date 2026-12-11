// path_cost_flood (world/path_finder.hpp) against the flood's rules written
// out plainly: PathFinder's step costs (the move ticks of a cardinal or
// diagonal step plus the entered cell's path cost, door terms, the avoid grid
// and 175 for a blocking pawn) and its diagonal rule, relaxed over every cell
// until nothing changes. The flood must give the same cost to every cell.

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/avoid_grid.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/edifice_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/path_grid.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/terrain_grid.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::Scene;

namespace {

constexpr int kUnreached = -1;

// The cost of stepping into c, or -1 where the flood may not enter. The test
// maps hold no fences and the parameters never pass destroyable things, so a
// cell whose stored path cost is ImpassableCost is never entered. The avoid
// grid applies through alwaysUseAvoidGrid only: no test pawn's kind or lord
// uses it (PawnUtility.TryGetAvoidGrid). Another pawn blocks the searching
// pawn when both are standing humans that had hostiles close recently, they
// are hostile (PathFinderJob's Cost_Blocked; no test pawn is on a job that
// collides with pawns) and the blocker stands within 32 cells (Manhattan) of
// the start (PathGridDoorsBlockedJob.CanBlockEver for the flood, which has no
// destination; no test pawn's last path had pawns in the way).
int reference_step_cost(const Map& map, Cell c, const TraverseParms& parms, Cell start) {
  if (!can_traverse_cell(map, c, parms)) return kUnreached;
  const World& world = map.world();
  int cost = map.pathing().for_traverse_parms(parms).path_grid.cost(c);
  if (cost >= PathGrid::kImpassableCost) return kUnreached;
  if (parms.pawn != nullptr && parms.always_use_avoid_grid) cost += 8 * map.avoid_grid()[c];
  const Building* edifice = map.edifice_grid()[c];
  if (edifice != nullptr && edifice->door.has_value()) {
    if (parms.mode == TraverseMode::ByPawn) {
      if (pawn_can_open(world, *edifice, *parms.pawn) && !free_passage(world, *edifice)) {
        cost = std::max(cost, ticks_to_open_now(world, *edifice));
      } else if (!can_physically_pass(world, *edifice, *parms.pawn) && !free_passage(world, *edifice)) {
        cost = std::max(cost, parms.can_bash_doors ? 300 : 10000);
      }
    } else if (parms.mode == TraverseMode::PassDoors && !free_passage(world, *edifice)) {
      cost = std::max(cost, 150);
    }
  }
  if (parms.pawn != nullptr && parms.pawn->ai.mind.any_close_hostiles_recently) {
    for (const Thing* thing : map.thing_grid().things_at(c)) {
      const Pawn* other = as_pawn(*thing);
      if (other != nullptr && other != parms.pawn && other->ai.mind.any_close_hostiles_recently &&
          hostile_to(world, *parms.pawn, *other) && (other->position - start).length_manhattan() <= 32) {
        cost += 175;
        break;
      }
    }
  }
  return cost < PathGrid::kImpassableCost ? cost : kUnreached;
}

// Verse.PathFinderJob.Execute reads the side cell's search cost, then the
// full-fill building and fence bits.
bool reference_corner_open(const Map& map, Cell c, const TraverseParms& parms, Cell start) {
  if (reference_step_cost(map, c, parms, start) == kUnreached) return false;
  const Building* building = map.edifice_grid()[c];
  if (building == nullptr) return true;
  if (building->def->fillage() == FillCategory::Full) return false;
  return !building->def->is_fence() || parms.can_bash_fences;
}

std::vector<int> reference_flood(const Map& map, Cell start, const TraverseParms& parms, int max_cost) {
  const CellIndices& indices = map.cell_indices();
  std::vector<int> costs(static_cast<std::size_t>(indices.num_grid_cells()), kUnreached);
  if (!start.in_bounds(map.size())) return costs;
  const auto ticks = [&](bool diagonal) {
    return parms.pawn == nullptr ? 18 : mathf::round_to_int(ticks_per_move(map.world(), *parms.pawn, diagonal));
  };
  const int cardinal = ticks(false);
  const int diagonal = ticks(true);
  costs[static_cast<std::size_t>(indices.cell_to_index(start))] = 0;
  for (bool changed = true; changed;) {
    changed = false;
    for (int index = 0; index < indices.num_grid_cells(); ++index) {
      const int cost = costs[static_cast<std::size_t>(index)];
      if (cost == kUnreached) continue;
      const Cell from = indices.index_to_cell(index);
      for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
          const Cell to(from.x + dx, from.z + dz);
          if ((dx == 0 && dz == 0) || !to.in_bounds(map.size())) continue;
          const int step = reference_step_cost(map, to, parms, start);
          if (step == kUnreached) continue;
          const bool is_diagonal = dx != 0 && dz != 0;
          if (is_diagonal && (!reference_corner_open(map, Cell(to.x, from.z), parms, start) ||
                              !reference_corner_open(map, Cell(from.x, to.z), parms, start))) {
            continue;
          }
          const int next = cost + step + (is_diagonal ? diagonal : cardinal);
          if (next > max_cost) continue;
          int& slot = costs[static_cast<std::size_t>(indices.cell_to_index(to))];
          if (slot == kUnreached || next < slot) {
            slot = next;
            changed = true;
          }
        }
      }
    }
  }
  return costs;
}

// The first cell where the two floods differ, for the failure message.
std::string first_difference(const Map& map, const std::vector<int>& flood, const std::vector<int>& reference) {
  for (std::size_t i = 0; i < flood.size(); ++i) {
    if (flood[i] != reference[i]) {
      const Cell c = map.cell_indices().index_to_cell(static_cast<int>(i));
      return "(" + std::to_string(c.x) + ", " + std::to_string(c.z) + "): flood " + std::to_string(flood[i]) +
             ", reference " + std::to_string(reference[i]);
    }
  }
  return "none";
}

// Floods from start under each cap and compares every cell with the
// reference; a difference names the case and the first cell.
void check_against_reference(const Map& map, Cell start, const TraverseParms& parms, const std::string& context) {
  for (const int cap : {100000, 400, 120, 0}) {
    std::vector<int> flood;
    path_cost_flood(map, start, parms, cap, flood);
    const std::vector<int> reference = reference_flood(map, start, parms, cap);
    REQUIRE(flood.size() == reference.size());
    const std::string where = context + ", start (" + std::to_string(start.x) + ", " + std::to_string(start.z) +
                              "), cap " + std::to_string(cap) + ", first difference ";
    CHECK_EQ(where + first_difference(map, flood, reference), where + "none");
  }
}

int cost_at(const Map& map, const std::vector<int>& costs, Cell c) {
  return costs[static_cast<std::size_t>(map.cell_indices().cell_to_index(c))];
}

// A 14 x 9 room: a wall along x = 6 with a colony door at (6, 4), a wall at
// (3, 2) beside the colonist's diagonal step from (2, 2) to (3, 3), a pirate
// standing at (4, 5) and another east of the wall at (10, 4).
struct RoomScene {
  Scene scene{IntVec2{14, 9}};
  Pawn& colonist;
  Pawn& blocker;
  Pawn& raider;
  Building* door = nullptr;

  RoomScene()
      : colonist(scene.spawn_pawn("Colonist", scene.colony, Cell(2, 2))),
        blocker(scene.spawn_pawn("Pirate", scene.pirates, Cell(4, 5))),
        raider(scene.spawn_pawn("Pirate", scene.pirates, Cell(10, 4))) {
    for (int z = 0; z < 9; ++z) {
      if (z != 4) scene.spawn_building("Wall", Cell(6, z), scene.colony, "Steel");
    }
    door = &scene.spawn_building("Door", Cell(6, 4), scene.colony, "Steel");
    scene.spawn_building("Wall", Cell(3, 2), scene.colony, "Steel");
    scene.map->finalize_init();
  }
};

}  // namespace

TEST_CASE("path cost flood: a wall beside a diagonal step, a door and a blocking pawn") {
  RoomScene room;
  const Map& map = *room.scene.map;
  World& world = room.scene.world;
  const TraverseParms parms = TraverseParms::for_pawn(world, room.colonist);
  std::vector<int> costs;
  path_cost_flood(map, room.colonist.position, parms, 100000, costs);
  // Soil's pathCost is 2 (Terrain_Natural.xml); the colonist's move ticks are
  // 13 and 18 (MoveSpeed 4.6). The wall at (3, 2) closes the diagonal step to
  // (3, 3), so the cell costs two cardinal steps; (1, 1) is one diagonal step.
  REQUIRE(mathf::round_to_int(ticks_per_move(world, room.colonist, false)) == 13);
  REQUIRE(mathf::round_to_int(ticks_per_move(world, room.colonist, true)) == 18);
  CHECK_EQ(cost_at(map, costs, Cell(1, 1)), 18 + 2);
  CHECK_EQ(cost_at(map, costs, Cell(3, 3)), 2 * (13 + 2));
  // The door is entered only from (5, 4): the diagonals beside it pass the
  // walls at (6, 3) and (6, 5). A closed door the colonist opens costs
  // max(pathCost, TicksToOpenNow) in PathFinderJob.IndexCost.
  const int door_step =
      13 + std::max(map.pathing().normal().path_grid.cost(Cell(6, 4)), ticks_to_open_now(world, *room.door));
  CHECK_EQ(cost_at(map, costs, Cell(6, 4)), cost_at(map, costs, Cell(5, 4)) + door_step);
  // The pirate at (4, 5) blocks only once both had hostiles close.
  const int open_field = cost_at(map, costs, Cell(4, 5));
  room.blocker.ai.mind.any_close_hostiles_recently = true;
  path_cost_flood(map, room.colonist.position, parms, 100000, costs);
  CHECK_EQ(cost_at(map, costs, Cell(4, 5)), open_field);
  room.colonist.ai.mind.any_close_hostiles_recently = true;
  path_cost_flood(map, room.colonist.position, parms, 100000, costs);
  CHECK_EQ(cost_at(map, costs, Cell(4, 5)), open_field + 175);
  check_against_reference(map, room.colonist.position, parms, "colonist");

  // The raider cannot open the colony's door: without bashing the west side is
  // out of reach, with bashing the door costs 300 more.
  room.raider.ai.mind.any_close_hostiles_recently = true;
  const TraverseParms raider = TraverseParms::for_pawn(world, room.raider);
  path_cost_flood(map, room.raider.position, raider, 100000, costs);
  CHECK_EQ(cost_at(map, costs, Cell(6, 4)), kUnreached);
  CHECK_EQ(cost_at(map, costs, Cell(2, 2)), kUnreached);
  check_against_reference(map, room.raider.position, raider, "raider");
  const TraverseParms basher = TraverseParms::for_pawn(world, room.raider, Danger::Deadly, TraverseMode::ByPawn, true);
  path_cost_flood(map, room.raider.position, basher, 100000, costs);
  CHECK_EQ(cost_at(map, costs, Cell(6, 4)),
           cost_at(map, costs, Cell(7, 4)) + 13 + std::max(map.pathing().normal().path_grid.cost(Cell(6, 4)), 300));
  check_against_reference(map, room.raider.position, basher, "raider bashing doors");
  // Without a pawn, PassDoors pays 150 for a closed door and 18 a step.
  check_against_reference(map, Cell(12, 7), TraverseParms::for_mode(TraverseMode::PassDoors), "no pawn");
  // A start off the map reaches nothing.
  path_cost_flood(map, Cell(-1, 3), parms, 100000, costs);
  CHECK(std::ranges::all_of(costs, [](int cost) { return cost == kUnreached; }));
}

TEST_CASE("path cost flood: the reference relaxation's costs on random maps") {
  for (int seed = 1; seed <= 6; ++seed) {
    const std::string context = "seed " + std::to_string(seed);
    Scene scene(IntVec2{24, 24});
    World& world = scene.world;
    SeededRand rand(seed);
    const TerrainDef& mud = scene.pack->get<TerrainDef>("Mud");
    const TerrainDef& deep_water = scene.pack->get<TerrainDef>("WaterDeep");
    std::vector<Cell> open;
    std::vector<Building*> doors;
    for (int z = 0; z < 24; ++z) {
      for (int x = 0; x < 24; ++x) {
        const Cell c(x, z);
        const int roll = rand.range(0, 100);
        if (roll < 18) {
          scene.spawn_building("Wall", c, scene.colony, "Steel");
        } else if (roll < 23) {
          doors.push_back(&scene.spawn_building("Door", c, roll < 21 ? scene.colony : scene.pirates, "Steel"));
        } else if (roll < 27) {
          scene.spawn_building("Sandbags", c, nullptr, "Cloth");
        } else if (roll < 30) {
          scene.map->terrain_grid().set_terrain(c, &deep_water);
        } else {
          if (roll < 38) scene.map->terrain_grid().set_terrain(c, &mud);
          open.push_back(c);
        }
      }
    }
    const auto take_open = [&] {
      const std::size_t i = static_cast<std::size_t>(rand.range(0, static_cast<int>(open.size())));
      const Cell c = open[i];
      open.erase(open.begin() + static_cast<std::ptrdiff_t>(i));
      return c;
    };
    // A colony turret weights the avoid grid around it.
    scene.spawn_new("Turret_MiniTurret", take_open(), scene.colony, "Steel");
    std::vector<Pawn*> pawns;
    for (int i = 0; i < 6; ++i) {
      Pawn& pawn = scene.spawn_pawn(i % 2 == 0 ? "Colonist" : "Pirate", i % 2 == 0 ? scene.colony : scene.pirates,
                                    take_open());
      pawn.ai.mind.any_close_hostiles_recently = i != 4;
      pawns.push_back(&pawn);
    }
    scene.map->finalize_init();
    // Some doors stand open, some of the colony's held open.
    for (Building* door : doors) {
      const int state = rand.range(0, 3);
      if (state >= 1) start_manual_open_by(world, *door);
      if (state == 2 && door->faction == scene.colony->id) toggle_hold_open(world, *door);
    }
    for (Pawn* pawn : pawns) {
      check_against_reference(*scene.map, pawn->position, TraverseParms::for_pawn(world, *pawn), context);
      check_against_reference(*scene.map, pawn->position,
                              TraverseParms::for_pawn(world, *pawn, Danger::Deadly, TraverseMode::ByPawn, true, true),
                              context + ", bashing doors with the avoid grid");
    }
    check_against_reference(*scene.map, take_open(), TraverseParms::for_mode(TraverseMode::PassDoors),
                            context + ", no pawn");
  }
}
