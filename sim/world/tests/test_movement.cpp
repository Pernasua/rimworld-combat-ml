// Reachability, PathFinder and Pawn_PathFollower against their 1.6 members.

#include <algorithm>
#include <array>
#include <tuple>

#include "rwsim/data/job_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/dormancy.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::Scene;

namespace {

struct MovementListener : world_test::RecordingListener {
  int hostile_blocker_events = 0;
  void pather_blocked_by_hostile_pawn(World&, Pawn&, Pawn&) override { ++hostile_blocker_events; }
};

void prepare_path_request(Scene& scene, Pawn& pawn, LocalTarget target) {
  REQUIRE(start_path(scene.world, pawn, target, PathEndMode::OnCell));
  path_finder_tick(*scene.map);
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK(pawn.pather.cur_path_request->computed);
  CHECK(!pawn.pather.cur_path_request->result_ready);
  scene.world.set_tick(scene.world.tick() + 1);
  pather_tick(scene.world, pawn);
  CHECK(!pawn.pather.cur_path.has_value());
  path_finder_tick(*scene.map);
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK(pawn.pather.cur_path_request->result_ready);
  pather_tick(scene.world, pawn);
  REQUIRE(pawn.pather.cur_path.has_value());
}

void advance_path(Scene& scene, Pawn& pawn, int ticks) {
  for (int i = 0; i < ticks && pawn.pather.moving; ++i) {
    scene.world.set_tick(scene.world.tick() + 1);
    pather_tick(scene.world, pawn);
  }
}

}  // namespace

TEST_CASE("reachability and A-star route through a gap in a wall") {
  Scene scene({7, 5});
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 2));
  for (int z = 0; z < 5; ++z) {
    if (z == 4) continue;
    scene.spawn_building("Wall", Cell(3, z), scene.colony, "Steel");
  }
  scene.map->finalize_init();
  const TraverseParms parms = TraverseParms::for_pawn(scene.world, pawn);
  const LocalTarget destination(Cell(5, 2));
  CHECK(scene.map->reachability().can_reach(pawn.position, destination, PathEndMode::OnCell, parms));
  const auto path = find_path_now(*scene.map, pawn.position, destination, PathEndMode::OnCell, parms);
  REQUIRE(path.has_value());
  CHECK_EQ(path->nodes.front(), Cell(5, 2));
  CHECK_EQ(path->nodes.back(), Cell(1, 2));
  CHECK(std::ranges::find(path->nodes, Cell(3, 4)) != path->nodes.end());
  CHECK(std::ranges::none_of(path->nodes, [](Cell c) { return c.x == 3 && c.z < 4; }));

  Building& gap_wall = scene.spawn_building("Wall", Cell(3, 4), scene.colony, "Steel");
  CHECK(!scene.map->reachability().can_reach(pawn.position, destination, PathEndMode::OnCell, parms));
  destroy(scene.world, gap_wall);
  CHECK(scene.map->reachability().can_reach(pawn.position, destination, PathEndMode::OnCell, parms));
}

TEST_CASE("path diagonals pass alongside partial cover while solid walls and fences block the corner") {
  // Verse.PathFinderJob.Execute reads the side cell's cost, then the full-fill
  // building and fence bits from Verse.BuildingSource and Verse.FenceSource.
  for (const auto& [def, stuff, steps] : {std::tuple{"Sandbags", "Cloth", 1},
                                        std::tuple{"Wall", "Steel", 2},
                                        std::tuple{"Fence", "WoodLog", 2}}) {
    Scene scene({5, 5});
    Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 1));
    scene.spawn_building(def, Cell(1, 2), scene.colony, stuff);
    scene.map->finalize_init();
    const TraverseParms parms = TraverseParms::for_pawn(scene.world, pawn);
    const Cell destination(2, 2);
    const auto path = find_path_now(*scene.map, pawn.position, LocalTarget(destination), PathEndMode::OnCell, parms);
    REQUIRE(path.has_value());
    CHECK_EQ(path->nodes_left_count() - 1, steps);

    std::vector<int> costs;
    path_cost_flood(*scene.map, pawn.position, parms, 60, costs);
    CHECK_EQ(costs.at(static_cast<std::size_t>(scene.map->cell_indices().cell_to_index(destination))),
             static_cast<int>(path->total_cost));
  }
}

TEST_CASE("path requests resolve on the second map pre-tick and the pawn follows to arrival") {
  Scene scene({12, 8});
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 2));
  scene.map->finalize_init();

  prepare_path_request(scene, pawn, Cell(8, 2));
  CHECK_EQ(pawn.pather.status, PathFollowerStatus::Moving);
  CHECK_EQ(pawn.pather.next_cell, Cell(2, 2));
  CHECK_EQ(pawn.position, Cell(1, 2));
  advance_path(scene, pawn, 200);
  CHECK_EQ(pawn.position, Cell(8, 2));
  // Pawn_PathFollower.TryEnterNextPathCell moves the pawn through the
  // Thing.Position setter, so the thing grid follows it.
  CHECK(scene.map->thing_grid().things_at(Cell(1, 2)).empty());
  CHECK(scene.map->thing_grid().things_at(Cell(8, 2)).front() == &pawn);
  CHECK_EQ(pawn.pather.status, PathFollowerStatus::Arrived);
  CHECK(!scene.map->pawn_destination_reservation_manager().is_reserved(Cell(8, 2)));
}

TEST_CASE("step costs follow move speed, direction, restraints and locomotion urgency") {
  Scene scene({20, 14});
  const std::array<Cell, 6> starts{{Cell(1, 1), Cell(1, 4), Cell(1, 7), Cell(10, 1), Cell(10, 4), Cell(10, 8)}};
  const std::array<Cell, 6> destinations{{Cell(2, 1), Cell(2, 4), Cell(2, 7), Cell(11, 1), Cell(11, 5), Cell(11, 8)}};
  const std::array<LocomotionUrgency, 6> urgency{{LocomotionUrgency::Amble, LocomotionUrgency::Walk,
                                                  LocomotionUrgency::Jog, LocomotionUrgency::Sprint,
                                                  LocomotionUrgency::Jog, LocomotionUrgency::Jog}};
  std::array<Pawn*, 6> pawns{};
  for (std::size_t i = 0; i < pawns.size(); ++i) {
    pawns[i] = &scene.spawn_pawn("Colonist", scene.colony, starts[i]);
    if (i == 5) pawns[i]->restrained = true;
  }
  scene.map->finalize_init();
  // Pawn_PathFollower.CostToMoveIntoCell reads the urgency of the pawn's
  // current job (Job.locomotionUrgency); a pawn without a job moves at its
  // speed.
  for (std::size_t i = 0; i < pawns.size(); ++i) {
    Job job;
    job.def = &scene.pack->get<JobDef>("Goto");
    job.locomotion_urgency = urgency[i];
    pawns[i]->ai.cur_job = job;
    REQUIRE(start_path(scene.world, *pawns[i], destinations[i], PathEndMode::OnCell));
  }
  path_finder_tick(*scene.map);
  scene.world.set_tick(1);
  for (Pawn* pawn : pawns) pather_tick(scene.world, *pawn);
  path_finder_tick(*scene.map);
  for (Pawn* pawn : pawns) pather_tick(scene.world, *pawn);

  // Colonist MoveSpeed is 4.6 and Soil path cost is 2. Cardinal cost is
  // 60 / 4.6 + 2 = 15.0435. Urgency follows CostToMoveIntoCell after the cap.
  CHECK_NEAR(pawns[0]->pather.next_cell_cost_total, 60.0f, 1e-6f);
  CHECK_NEAR(pawns[1]->pather.next_cell_cost_total, 50.0f, 1e-6f);
  CHECK_NEAR(pawns[2]->pather.next_cell_cost_total, 15.043478f, 1e-4f);
  CHECK_NEAR(pawns[3]->pather.next_cell_cost_total, 11.0f, 1e-6f);
  // TicksPerMoveDiagonal multiplies by 1.41421 before adding the terrain cost.
  CHECK_NEAR(pawns[4]->pather.next_cell_cost_total, 20.4465f, 1e-3f);
  // RestraintsUtility.InRestraints applies x0.35 before calculating ticks.
  CHECK_NEAR(pawns[5]->pather.next_cell_cost_total, 39.2671f, 1e-3f);
}

TEST_CASE("ticks per move invert the speed per tick as Pawn.TicksPerMove does") {
  Scene scene({6, 6});
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(2, 2));
  // Pawn.TicksPerMove: MoveSpeed / 60 cells per tick, then 1 / that. For the
  // human's MoveSpeed 4.6 this is 13.043478 (0x4150B216), one ulp below the
  // 60 / 4.6 a direct division gives; the diagonal multiplies by 1.41421.
  const float speed = 4.6f;
  const float cells_per_tick = speed / 60.0f;
  const float cardinal = 1.0f / cells_per_tick;
  CHECK_EQ(ticks_per_move(scene.world, pawn, false), cardinal);
  CHECK(ticks_per_move(scene.world, pawn, false) != 60.0f / speed);
  CHECK_EQ(ticks_per_move(scene.world, pawn, true), cardinal * 1.41421f);
}

TEST_CASE("friendly pawns cannot reserve the same destination and stop releases the claim") {
  Scene scene({12, 8});
  Pawn& first = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 1));
  Pawn& second = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 2));
  scene.map->finalize_init();
  const Cell destination(8, 4);
  CHECK(start_path(scene.world, first, destination, PathEndMode::OnCell));
  CHECK(!scene.map->pawn_destination_reservation_manager().can_reserve(destination, second));
  CHECK(!start_path(scene.world, second, destination, PathEndMode::OnCell));
  stop_path(scene.world, first);
  CHECK(scene.map->pawn_destination_reservation_manager().can_reserve(destination, second));
}

TEST_CASE("attack target reservations stop at the target's number of standable adjacent cells") {
  Scene scene({14, 14});
  Pawn& target = scene.spawn_pawn("Pirate", scene.pirates, Cell(7, 7));
  std::vector<Pawn*> claimants;
  for (int i = 0; i < 9; ++i) {
    claimants.push_back(&scene.spawn_pawn("Colonist", scene.colony, Cell(1 + i, 1)));
  }
  scene.map->finalize_init();
  AttackTargetReservationManager& reservations = scene.map->attack_target_reservation_manager();
  for (int i = 0; i < 8; ++i) {
    REQUIRE(reservations.can_reserve(*claimants[static_cast<std::size_t>(i)], target));
    reservations.reserve(*claimants[static_cast<std::size_t>(i)], i, target);
  }
  CHECK(!reservations.can_reserve(*claimants[8], target));
  CHECK_EQ(reservations.first_reservation_for(*claimants[0]), &target);
  // AttackTargetReservationManager.ReleaseClaimedBy(claimant, job) releases
  // only the reservations made for that job.
  reservations.release_claimed_by(*claimants[1], 5);
  CHECK(reservations.is_reserved_by(*claimants[1], target));
  reservations.release_claimed_by(*claimants[1], 1);
  CHECK(!reservations.is_reserved_by(*claimants[1], target));
  reservations.reserve(*claimants[1], 1, target);
  reservations.release_all_claimed_by(*claimants[0]);
  CHECK(reservations.can_reserve(*claimants[8], target));
  reservations.release_all_for_target(target);
  CHECK(reservations.can_reserve(*claimants[0], target));
}

TEST_CASE("hostile pawns contesting a one-cell route trigger the blocked-pawn attack callback") {
  Scene scene({10, 8});
  MovementListener listener;
  scene.world.listener = &listener;
  Pawn& first = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 3));
  Pawn& second = scene.spawn_pawn("Pirate", scene.pirates, Cell(8, 3));
  for (Pawn* pawn : {&first, &second}) pawn->ai.mind.any_close_hostiles_recently = true;
  for (int x = 0; x < 10; ++x) {
    scene.spawn_building("Wall", Cell(x, 2), scene.colony, "Steel");
    scene.spawn_building("Wall", Cell(x, 4), scene.colony, "Steel");
  }
  for (int z = 0; z < 8; ++z) {
    scene.spawn_building("Wall", Cell(0, z), scene.colony, "Steel");
    scene.spawn_building("Wall", Cell(9, z), scene.colony, "Steel");
  }
  scene.map->finalize_init();
  CHECK(start_path(scene.world, first, Cell(8, 3), PathEndMode::OnCell));
  CHECK(start_path(scene.world, second, Cell(1, 3), PathEndMode::OnCell));
  path_finder_tick(*scene.map);
  scene.world.set_tick(1);
  pather_tick(scene.world, first);
  pather_tick(scene.world, second);
  path_finder_tick(*scene.map);
  pather_tick(scene.world, first);
  pather_tick(scene.world, second);

  for (int i = 0; i < 100 && listener.hostile_blocker_events == 0; ++i) {
    scene.world.set_tick(scene.world.tick() + 1);
    pather_tick(scene.world, first);
    pather_tick(scene.world, second);
  }
  CHECK(listener.hostile_blocker_events > 0);
}

TEST_CASE("a slow door opens when reached and its cooldown stance pauses path movement") {
  Scene scene({10, 8});
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(2, 3));
  for (int x = 0; x < 10; ++x) {
    scene.spawn_building("Wall", Cell(x, 2), scene.colony, "Steel");
    scene.spawn_building("Wall", Cell(x, 4), scene.colony, "Steel");
  }
  for (int z = 0; z < 8; ++z) {
    scene.spawn_building("Wall", Cell(0, z), scene.colony, "Steel");
    scene.spawn_building("Wall", Cell(9, z), scene.colony, "Steel");
  }
  Building& door = scene.spawn_building("Door", Cell(3, 3), scene.colony, "Steel");
  scene.map->finalize_init();

  prepare_path_request(scene, pawn, Cell(4, 3));
  advance_path(scene, pawn, 30);
  CHECK_EQ(pawn.position, Cell(2, 3));
  CHECK(door.door->open);
  CHECK_EQ(pawn.combat.stance.kind, StanceKind::Cooldown);
  CHECK_EQ(pawn.combat.stance.ticks_left, 45);

  pather_tick(scene.world, pawn);
  CHECK_EQ(pawn.position, Cell(2, 3));
}

TEST_CASE("dormancy and initiation delay control vanilla automatic targetability") {
  Scene scene({20, 20});
  Thing& hive = scene.make("Hive");
  CHECK(!comp_can_be_dormant_awake(scene.world, hive));
  wake_up_dormant_thing(scene.world, hive);
  CHECK(comp_can_be_dormant_awake(scene.world, hive));
  put_dormant_thing_to_sleep(hive);
  CHECK(!comp_can_be_dormant_awake(scene.world, hive));

  Building& defoliator = scene.spawn_building("Defoliator", Cell(10, 10), scene.pirates);
  CHECK(comp_initiatable_initiated(scene.world, defoliator));
  defoliator.initiation_delay_ticks_override = 2;
  CHECK(!comp_initiatable_initiated(scene.world, defoliator));
  scene.world.set_tick(scene.world.tick() + 2);
  CHECK(comp_initiatable_initiated(scene.world, defoliator));
}

TEST_CASE("path cost flood gives the path finder's cost and stops at the cap") {
  Scene scene({12, 7});
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 3));
  for (int z = 0; z < 7; ++z) {
    if (z == 6) continue;
    scene.spawn_building("Wall", Cell(6, z), scene.colony, "Steel");
  }
  scene.map->finalize_init();
  const TraverseParms parms = TraverseParms::for_pawn(scene.world, pawn);
  std::vector<int> costs;
  path_cost_flood(*scene.map, pawn.position, parms, 100000, costs);
  const auto cost_at = [&](Cell c) { return costs[static_cast<std::size_t>(scene.map->cell_indices().cell_to_index(c))]; };
  CHECK_EQ(cost_at(pawn.position), 0);
  // A straight run along the row: FindPathNow's cost is its Dijkstra cost.
  for (const Cell c : {Cell(2, 3), Cell(4, 3), Cell(5, 3)}) {
    const auto path = find_path_now(*scene.map, pawn.position, c, PathEndMode::OnCell, parms);
    REQUIRE(path.has_value());
    CHECK_EQ(cost_at(c), static_cast<int>(path->total_cost));
  }
  // A cardinal step costs the rounded TicksPerMoveCardinal plus the entered
  // cell's path cost, Soil's pathCost 2 (Terrain_Natural.xml).
  CHECK_EQ(cost_at(Cell(2, 3)), mathf::round_to_int(ticks_per_move(scene.world, pawn, false)) + 2);
  // Around the wall through the gap at z = 6; walls themselves are unreached.
  CHECK(cost_at(Cell(8, 3)) > cost_at(Cell(5, 3)));
  CHECK_EQ(cost_at(Cell(6, 3)), -1);
  // The cap: no reached cell costs more, the far cells stay unreached.
  const int cap = cost_at(Cell(4, 3));
  path_cost_flood(*scene.map, pawn.position, parms, cap, costs);
  CHECK_EQ(cost_at(Cell(4, 3)), cap);
  CHECK_EQ(cost_at(Cell(5, 3)), -1);
  CHECK(std::ranges::all_of(costs, [&](int cost) { return cost <= cap; }));
}
