// Pawn_PathFollower's requests and its blocked cells against the 1.6 members:
// TryEnterNextPathCell, SetupMoveIntoNextCell, TrySetNewPathRequest and
// SetNewPathRequest, ResetToCurrentPosition, NeedNewPath and PatherTick's
// collision branch. Each case runs the game's tick order: Map.MapPreTick's
// PathFinder.PathFinderTick while TicksGame is T, TicksGame becomes T + 1,
// then each pawn's PatherTick (Pawn.Tick). A path request made on tick T is
// computed by the first and made ready by the second path finder tick after
// it, and claimed on tick T + 2.
//
// A colonist's cardinal step on Soil costs c = TicksPerMoveCardinal + 2 =
// 1 / (4.6 / 60) + 2 = 15.043478 (Pawn.TicksPerMove, Soil's pathCost 2). The
// pather pays one tick a tick from the claim and carries each step's overshoot
// into the next (SetupMoveIntoNextCell), so on a straight walk the pawn enters
// its n-th cell on its ceil(n * c)-th paid tick: 16, 31, 46, 61, 76.

#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/path_grid.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::Scene;

namespace {

// The pather's callbacks with the tick they came on.
struct PatherListener : world_test::RecordingListener {
  std::vector<int> arrived;
  std::vector<int> failed;
  std::vector<std::pair<int, const Thing*>> bashed;
  std::vector<int> hostile_blocked;
  void pather_arrived(World& world, Pawn&) override { arrived.push_back(world.tick()); }
  void pather_failed(World& world, Pawn&) override { failed.push_back(world.tick()); }
  void pather_blocked_by_building(World& world, Pawn&, Thing& building) override {
    bashed.emplace_back(world.tick(), &building);
  }
  void pather_blocked_by_hostile_pawn(World& world, Pawn&, Pawn&) override { hostile_blocked.push_back(world.tick()); }
};

// One game tick for the pather.
void game_tick(Scene& scene, std::initializer_list<Pawn*> pawns) {
  path_finder_tick(*scene.map);
  scene.world.set_tick(scene.world.tick() + 1);
  for (Pawn* pawn : pawns) pather_tick(scene.world, *pawn);
}

void run_to(Scene& scene, Pawn& pawn, int tick) {
  while (scene.world.tick() < tick) game_tick(scene, {&pawn});
}

// A job as Toils_Goto runs one: the def, the urgency and the flags the
// pather reads from Pawn.CurJob.
Job make_job(const Scene& scene, std::string_view def) {
  Job job;
  job.def = &scene.pack->get<JobDef>(def);
  return job;
}

// The first tick at or after `from` for which `wanted` says, of the pawn's
// 30-tick hash interval (Gen.IsHashIntervalTick, when PatherTick asks
// NeedNewPath), whether it falls on each of the ticks given as offsets.
int start_tick(const Pawn& pawn, int from, const std::vector<std::pair<int, bool>>& wanted) {
  for (int t = from;; ++t) {
    bool fits = true;
    for (const auto& [offset, hash] : wanted) fits = fits && gen::is_hash_interval_tick(t + offset, pawn.id, 30) == hash;
    if (fits) return t;
  }
}

}  // namespace

TEST_CASE("a pawn whose destination changes on its path's last step keeps the pending request, re-paths and arrives") {
  Scene scene({12, 6});
  PatherListener listener;
  scene.world.listener = &listener;
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 2));
  scene.map->finalize_init();
  // NeedNewPath, on the pawn's hash interval, finds no current path while the
  // first request waits (t0 + 1) and an old path that cannot reach the new
  // destination while the second waits (t0 + 47), and would replace either
  // request; t0 keeps both ticks off the interval.
  const int t0 = start_tick(pawn, 100, {{1, false}, {47, false}});
  scene.world.set_tick(t0);
  REQUIRE(start_path(scene.world, pawn, Cell(4, 2), PathEndMode::OnCell));
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK_EQ(pawn.pather.cur_path_request->tick_created, t0);

  // Claimed on t0 + 2, which pays the step into (2, 2) its first tick:
  // payment k falls on t0 + 1 + k, so (2, 2) on t0 + 17, (3, 2) on t0 + 32.
  run_to(scene, pawn, t0 + 2);
  REQUIRE(pawn.pather.cur_path.has_value());
  CHECK_EQ(pawn.pather.next_cell, Cell(2, 2));
  run_to(scene, pawn, t0 + 16);
  CHECK_EQ(pawn.position, Cell(1, 2));
  run_to(scene, pawn, t0 + 17);
  CHECK_EQ(pawn.position, Cell(2, 2));
  run_to(scene, pawn, t0 + 32);
  CHECK_EQ(pawn.position, Cell(3, 2));
  CHECK_EQ(pawn.pather.next_cell, Cell(4, 2));
  CHECK_EQ(pawn.pather.cur_path->nodes_left_count(), 1);

  // On t0 + 46, one paid tick before the last step ends, the job's toil
  // starts a path to (6, 2) (Pawn_PathFollower.StartPath). The step under way
  // goes on, so the old path stays and the request starts at nextCell (4, 2).
  run_to(scene, pawn, t0 + 46);
  REQUIRE(start_path(scene.world, pawn, Cell(6, 2), PathEndMode::OnCell));
  REQUIRE(pawn.pather.cur_path.has_value());
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK_EQ(pawn.pather.cur_path_request->tick_created, t0 + 46);
  CHECK_EQ(pawn.pather.cur_path_request->start, Cell(4, 2));

  // t0 + 47: payment 46 = ceil(3c) enters (4, 2), the old path's last node.
  // TryEnterNextPathCell's TrySetNewPathRequest keeps the pending request.
  run_to(scene, pawn, t0 + 47);
  CHECK_EQ(pawn.position, Cell(4, 2));
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK_EQ(pawn.pather.cur_path_request->tick_created, t0 + 46);

  // t0 + 48: the request is ready and claimed; the pawn stands on nextCell,
  // so SetupMoveIntoNextCell starts the step into (5, 2) with the overshoot
  // carried, and the payments go on: (5, 2) at payment 61 = ceil(4c) on
  // t0 + 62, (6, 2) at payment 76 = ceil(5c) on t0 + 77, the arrival.
  run_to(scene, pawn, t0 + 48);
  CHECK(!pawn.pather.cur_path_request.has_value());
  CHECK_EQ(pawn.pather.next_cell, Cell(5, 2));
  run_to(scene, pawn, t0 + 61);
  CHECK_EQ(pawn.position, Cell(4, 2));
  run_to(scene, pawn, t0 + 62);
  CHECK_EQ(pawn.position, Cell(5, 2));
  run_to(scene, pawn, t0 + 76);
  CHECK(pawn.pather.moving);
  run_to(scene, pawn, t0 + 77);
  CHECK_EQ(pawn.position, Cell(6, 2));
  CHECK(!pawn.pather.moving);
  CHECK_EQ(listener.arrived, std::vector<int>{t0 + 77});
  CHECK(listener.failed.empty());
}

TEST_CASE("NeedNewPath replaces the request of a pawn whose old path cannot reach its new destination, a tick later") {
  Scene scene({12, 6});
  PatherListener listener;
  scene.world.listener = &listener;
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 2));
  scene.map->finalize_init();
  // As above, but t0 + 47 falls on the pawn's hash interval: before the step
  // ends, NeedNewPath finds the old path's last node (4, 2) cannot reach
  // (6, 2) (ReachabilityImmediate.CanReachImmediate) and SetNewPathRequest
  // replaces the request with one made on t0 + 47.
  const int t0 = start_tick(pawn, 100, {{1, false}, {47, true}});
  scene.world.set_tick(t0);
  REQUIRE(start_path(scene.world, pawn, Cell(4, 2), PathEndMode::OnCell));
  run_to(scene, pawn, t0 + 46);
  REQUIRE(start_path(scene.world, pawn, Cell(6, 2), PathEndMode::OnCell));
  run_to(scene, pawn, t0 + 47);
  CHECK_EQ(pawn.position, Cell(4, 2));
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK_EQ(pawn.pather.cur_path_request->tick_created, t0 + 47);
  // t0 + 48: the request waits, and the pawn re-enters its cell with nothing
  // left to pay; it is claimed on t0 + 49, one tick behind the case above.
  run_to(scene, pawn, t0 + 48);
  CHECK_EQ(pawn.pather.cur_path_request->tick_created, t0 + 47);
  CHECK_EQ(pawn.pather.next_cell, Cell(4, 2));
  run_to(scene, pawn, t0 + 49);
  CHECK(!pawn.pather.cur_path_request.has_value());
  CHECK_EQ(pawn.pather.next_cell, Cell(5, 2));
  run_to(scene, pawn, t0 + 63);
  CHECK_EQ(pawn.position, Cell(5, 2));
  run_to(scene, pawn, t0 + 78);
  CHECK_EQ(pawn.position, Cell(6, 2));
  CHECK_EQ(listener.arrived, std::vector<int>{t0 + 78});
}

namespace {

// A pawn walking from (1, 2) to (8, 2) with a building put on (3, 2) while
// it steps from (2, 2) into that cell: claimed on t0 + 2, it enters (2, 2)
// on t0 + 17 and would enter (3, 2) on t0 + 32 (a colonist's c, or a
// muffalo's 1 / (4.5 / 60) + 2 = 15.33: 16 and 31 paid ticks too), where
// TryEnterNextPathCell finds the building blocking it. t0 keeps the pawn's
// hash interval off t0 + 1 and t0 + 33, where NeedNewPath would replace a
// request that has no path yet.
struct BlockedStep {
  Scene scene{{12, 6}};
  PatherListener listener;
  Pawn* pawn = nullptr;
  int t0 = 0;

  explicit BlockedStep(std::string_view kind = "Colonist") {
    scene.world.listener = &listener;
    pawn = &scene.spawn_pawn(kind, kind == "Colonist" ? scene.colony : nullptr, Cell(1, 2));
    t0 = start_tick(*pawn, 100, {{1, false}, {33, false}});
    scene.world.set_tick(t0);
  }
  void walk(std::optional<Job> job = std::nullopt) {
    scene.map->finalize_init();
    pawn->ai.cur_job = std::move(job);
    REQUIRE(start_path(scene.world, *pawn, Cell(8, 2), PathEndMode::OnCell));
    run_to(scene, *pawn, t0 + 17);
    REQUIRE(pawn->position == Cell(2, 2));
    REQUIRE(pawn->pather.next_cell == Cell(3, 2));
  }
};

}  // namespace

TEST_CASE("a building blocking the next cell: a hostile one is bashed, a friendly one resets the pather") {
  {
    // A wall of a hostile faction: MakeBashBlockerJob (the listener's
    // pather_blocked_by_building), on the tick the step ends.
    BlockedStep s;
    s.walk();
    Building& wall = s.scene.spawn_building("Wall", Cell(3, 2), s.scene.pirates, "Steel");
    run_to(s.scene, *s.pawn, s.t0 + 31);
    CHECK(s.listener.bashed.empty());
    run_to(s.scene, *s.pawn, s.t0 + 32);
    REQUIRE(s.listener.bashed.size() == std::size_t{1});
    CHECK_EQ(s.listener.bashed.front().first, s.t0 + 32);
    CHECK(s.listener.bashed.front().second == &wall);
    CHECK_EQ(s.pawn->position, Cell(2, 2));
  }
  {
    // The colony's own wall and no job that bashes doors:
    // ResetToCurrentPosition drops the path and the step and asks for a path
    // from the pawn's cell, which goes round the wall.
    BlockedStep s;
    s.walk();
    s.scene.spawn_building("Wall", Cell(3, 2), s.scene.colony, "Steel");
    run_to(s.scene, *s.pawn, s.t0 + 32);
    CHECK(s.listener.bashed.empty());
    CHECK(!s.pawn->pather.cur_path.has_value());
    CHECK_EQ(s.pawn->pather.next_cell, Cell(2, 2));
    CHECK_EQ(s.pawn->pather.next_cell_cost_left, 0.0f);
    CHECK_EQ(s.pawn->pather.next_cell_cost_total, 1.0f);
    CHECK_EQ(s.pawn->pather.last_entered_cell_tick, s.t0 + 32);
    REQUIRE(s.pawn->pather.cur_path_request.has_value());
    CHECK_EQ(s.pawn->pather.cur_path_request->tick_created, s.t0 + 32);
    CHECK_EQ(s.pawn->pather.cur_path_request->start, Cell(2, 2));
    // The next tick has no path to step on and waits for the request.
    run_to(s.scene, *s.pawn, s.t0 + 33);
    CHECK_EQ(s.pawn->pather.cur_path_request->tick_created, s.t0 + 32);
    run_to(s.scene, *s.pawn, s.t0 + 400);
    CHECK_EQ(s.pawn->position, Cell(8, 2));
    CHECK_EQ(s.listener.arrived.size(), std::size_t{1});
    CHECK(s.listener.failed.empty());
  }
  {
    // The same wall bashed when the current job can bash doors: the pather
    // reads Job.canBashDoors when the step ends, after the path started.
    BlockedStep s;
    s.walk(make_job(s.scene, "Goto"));
    s.pawn->ai.cur_job->can_bash_doors = true;
    s.scene.spawn_building("Wall", Cell(3, 2), s.scene.colony, "Steel");
    run_to(s.scene, *s.pawn, s.t0 + 32);
    REQUIRE(s.listener.bashed.size() == std::size_t{1});
    CHECK_EQ(s.listener.bashed.front().first, s.t0 + 32);
  }
}

TEST_CASE("a shut door with free passage resets the pather before any bash; a fence-gated one is bashed by its job") {
  {
    // Building_VacBarrier always gives free passage (FreePassage), so a shut
    // one that blocks the pawn takes TryEnterNextPathCell's first branch and
    // ResetToCurrentPosition, though its faction is hostile and the next
    // branch would bash it. The game keeps a vac barrier open (StuckOpen), so
    // the case forces it shut.
    BlockedStep s;
    s.walk();
    Building& barrier = s.scene.spawn_building("VacBarrier", Cell(3, 2), s.scene.pirates);
    barrier.door->open = false;
    REQUIRE(blocks_pawn(s.scene.world, barrier, *s.pawn));
    REQUIRE(free_passage(s.scene.world, barrier));
    run_to(s.scene, *s.pawn, s.t0 + 32);
    CHECK(s.listener.bashed.empty());
    CHECK(!s.pawn->pather.cur_path.has_value());
    CHECK_EQ(s.pawn->pather.next_cell, Cell(2, 2));
    REQUIRE(s.pawn->pather.cur_path_request.has_value());
    CHECK_EQ(s.pawn->pather.cur_path_request->tick_created, s.t0 + 32);
  }
  {
    // The branch's fence term: a door that is a fence (ThingDef.IsFence; no
    // vanilla def is both, so the case marks a vac barrier's def), a
    // fence-blocked pawn (a roaming muffalo, Pawn.FenceBlocked) and a job
    // that can bash fences: MakeBashBlockerJob. Without that job flag the
    // pather resets.
    for (const bool bash_fences : {true, false}) {
      ThingDef fence_door = *world_test::thing_def("VacBarrier");
      fence_door.building->is_fence = true;
      BlockedStep s("Muffalo");
      Job job = make_job(s.scene, "Goto");
      job.can_bash_fences = bash_fences;
      s.walk(job);
      Building& gate = *as_building(make_thing(s.scene.world, &fence_door, nullptr));
      spawn(s.scene.world, gate, Cell(3, 2));
      gate.door->open = false;
      REQUIRE(fence_blocked(*s.pawn));
      REQUIRE(blocks_pawn(s.scene.world, gate, *s.pawn));
      // A muffalo's step costs its own speed, so the step ends some ticks on.
      for (int i = 0; i < 100 && s.pawn->pather.cur_path.has_value() && s.listener.bashed.empty(); ++i) {
        game_tick(s.scene, {s.pawn});
      }
      CHECK_EQ(s.pawn->position, Cell(2, 2));
      CHECK_EQ(s.listener.bashed.size(), std::size_t{bash_fences ? 1u : 0u});
      CHECK_EQ(s.pawn->pather.cur_path.has_value(), bash_fences);
    }
  }
}

TEST_CASE("a forbidden door the pawn would open makes TrySetNewPathRequest ask once and stays shut") {
  Scene scene({12, 6});
  PatherListener listener;
  scene.world.listener = &listener;
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(2, 2));
  Building& door = scene.spawn_building("Door", Cell(3, 2), scene.colony, "Steel");
  for (const int z : {0, 1, 3, 4, 5}) scene.spawn_building("Wall", Cell(3, z), scene.colony, "Steel");
  scene.map->finalize_init();
  set_forbidden(door, true);
  // ForbidUtility.IsForbiddenToPass: a colonist cares about forbidden things
  // (CaresAboutForbidden with bypassDraftedCheck), drafted or not.
  CHECK(is_forbidden_to_pass(scene.world, door, pawn));
  pawn.drafted = true;
  CHECK(is_forbidden_to_pass(scene.world, door, pawn));
  pawn.drafted = false;
  // The first step goes into the door's cell (the sim's path finder does not
  // read forbidden doors, docs/ARCHITECTURE.md, Deferred (world)) and costs
  // CostToMoveIntoCell: TicksPerMoveCardinal plus the door cell's
  // PathGrid.CalculatedCostAt. Paid from the claim on t0 + 2, it ends on
  // t0 + 1 + ceil(cost). NeedNewPath would see the forbidden door too, so t0
  // keeps the pawn's hash interval off t0 + 1 and from t0 + 3 to one tick
  // past the step.
  const float step = ticks_per_move(scene.world, pawn, false) +
                     static_cast<float>(scene.map->pathing().for_pawn(&pawn).path_grid.calculated_cost_at(
                         Cell(3, 2), false, Cell(2, 2)));
  const int step_end = 1 + mathf::ceil_to_int(step);
  REQUIRE(step_end + 1 < 30);
  std::vector<std::pair<int, bool>> off_interval{{1, false}};
  for (int offset = 3; offset <= step_end + 1; ++offset) off_interval.emplace_back(offset, false);
  const int t0 = start_tick(pawn, 100, off_interval);
  scene.world.set_tick(t0);
  REQUIRE(start_path(scene.world, pawn, Cell(8, 2), PathEndMode::OnCell));
  run_to(scene, pawn, t0 + 2);
  REQUIRE(pawn.pather.next_cell == Cell(3, 2));
  run_to(scene, pawn, t0 + step_end - 1);
  CHECK(!pawn.pather.cur_path_request.has_value());
  // The step ends with the door to wait for (a slow door the pawn can open),
  // forbidden: no manual opening, no cooldown stance, a request from the
  // door's cell (nextCell).
  run_to(scene, pawn, t0 + step_end);
  CHECK_EQ(pawn.position, Cell(2, 2));
  CHECK(!door.door->open);
  CHECK_EQ(pawn.combat.stance.kind, StanceKind::Mobile);
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK_EQ(pawn.pather.cur_path_request->tick_created, t0 + step_end);
  CHECK_EQ(pawn.pather.cur_path_request->start, Cell(3, 2));
  // The next tick ends the step again and keeps the pending request.
  run_to(scene, pawn, t0 + step_end + 1);
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK_EQ(pawn.pather.cur_path_request->tick_created, t0 + step_end);
  CHECK(!door.door->open);
  CHECK(listener.failed.empty());
}

TEST_CASE("the driver hears of arrival and failure while a request is pending") {
  Scene scene({12, 8});
  PatherListener listener;
  scene.world.listener = &listener;
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 2));
  Pawn& target = scene.spawn_pawn("Colonist", scene.colony, Cell(5, 2));
  // A cell walled in on every side.
  for (const Cell c : {Cell(9, 5), Cell(11, 5), Cell(10, 4), Cell(10, 6), Cell(9, 4), Cell(11, 4), Cell(9, 6),
                       Cell(11, 6)}) {
    scene.spawn_building("Wall", c, scene.colony, "Steel");
  }
  scene.map->finalize_init();
  // StopDead clears curPathJobIsStale before PatherFailed and PatherArrived
  // test it, so a path started this tick (stale until claimed) still tells
  // the driver.
  REQUIRE(start_path(scene.world, pawn, Cell(3, 2), PathEndMode::OnCell));
  CHECK(pawn.pather.cur_path_job_is_stale);
  CHECK(!start_path(scene.world, pawn, Cell(10, 5), PathEndMode::OnCell));
  CHECK_EQ(listener.failed, std::vector<int>{scene.world.tick()});

  // Touching the target pawn: it steps next to the pawn while the request
  // waits, and the next PatherTick arrives.
  REQUIRE(start_path(scene.world, pawn, LocalTarget(&target), PathEndMode::Touch));
  REQUIRE(pawn.pather.cur_path_request.has_value());
  set_position(target, Cell(2, 2));
  game_tick(scene, {&pawn});
  CHECK(!pawn.pather.moving);
  CHECK_EQ(listener.arrived, std::vector<int>{scene.world.tick()});
}

TEST_CASE("a friendly pawn in the way past 180 ticks keeps the pather waiting and re-asking") {
  Scene scene({12, 5});
  PatherListener listener;
  scene.world.listener = &listener;
  Pawn& walker = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 2));
  Pawn& stander = scene.spawn_pawn("Colonist", scene.colony, Cell(3, 2));
  for (int x = 0; x < 12; ++x) {
    scene.spawn_building("Wall", Cell(x, 1), scene.colony, "Steel");
    scene.spawn_building("Wall", Cell(x, 3), scene.colony, "Steel");
  }
  scene.map->finalize_init();
  // Both have had hostiles close (ShouldCollideWithPawns) and are on jobs
  // whose def collides with pawns (AttackMelee's collideWithPawns), so the
  // stander blocks the walker (PawnUtility.PawnBlockedBy).
  for (Pawn* p : {&walker, &stander}) {
    p->ai.mind.any_close_hostiles_recently = true;
    p->ai.cur_job = make_job(scene, "AttackMelee");
  }
  REQUIRE(pawn_blocking_path_at(scene.world, Cell(3, 2), walker) == &stander);
  REQUIRE(start_path(scene.world, walker, Cell(6, 2), PathEndMode::OnCell));
  for (int i = 0; i < 400; ++i) game_tick(scene, {&walker, &stander});
  // Only a hostile blocker is attacked after 180 ticks; a friendly one leaves
  // the pawn waiting on its cell, still moving, asking again for a path when
  // its last one had nobody in the way recently (TrySetNewPathRequest).
  CHECK_EQ(walker.position, Cell(2, 2));
  CHECK(walker.pather.moving);
  CHECK(walker.pather.cached_will_collide_next_cell);
  CHECK(walker.pather.last_blocker == &stander);
  CHECK(listener.failed.empty());
  CHECK(listener.hostile_blocked.empty());
}

TEST_CASE("NeedNewPath on the pawn's hash interval re-paths round a wall raised on the path ahead") {
  Scene scene({14, 7});
  PatherListener listener;
  scene.world.listener = &listener;
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(1, 3));
  scene.map->finalize_init();
  const int t0 = start_tick(pawn, 100, {{1, false}, {2, false}});
  scene.world.set_tick(t0);
  REQUIRE(start_path(scene.world, pawn, Cell(12, 3), PathEndMode::OnCell));
  run_to(scene, pawn, t0 + 2);
  REQUIRE(pawn.pather.cur_path.has_value());
  CHECK(!pawn.pather.cur_path_request.has_value());
  // A wall five cells ahead, within the 20 nodes NeedNewPath looks at.
  scene.spawn_building("Wall", Cell(7, 3), scene.colony, "Steel");
  int hash_tick = t0 + 3;
  while (!gen::is_hash_interval_tick(hash_tick, pawn.id, 30)) ++hash_tick;
  // Until the hash interval the pawn walks its old path; on it NeedNewPath
  // finds the wall's cell unwalkable and SetNewPathRequest asks from nextCell.
  run_to(scene, pawn, hash_tick - 1);
  CHECK(!pawn.pather.cur_path_request.has_value());
  run_to(scene, pawn, hash_tick);
  REQUIRE(pawn.pather.cur_path_request.has_value());
  CHECK_EQ(pawn.pather.cur_path_request->tick_created, hash_tick);
  CHECK_EQ(pawn.pather.cur_path_request->start, pawn.pather.next_cell);
  bool entered_wall = false;
  for (int i = 0; i < 400 && pawn.pather.moving; ++i) {
    game_tick(scene, {&pawn});
    entered_wall = entered_wall || pawn.position == Cell(7, 3);
  }
  CHECK(!entered_wall);
  CHECK_EQ(pawn.position, Cell(12, 3));
  CHECK_EQ(listener.arrived.size(), std::size_t{1});
}

TEST_CASE("PatherTick's first question raises the game's NullReferenceException for a cleared job") {
  Scene scene({8, 8});
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, Cell(3, 3));
  scene.map->finalize_init();
  // Job.Clear leaves the job current with no def and collideWithPawns false.
  pawn.ai.cur_job = Job{};
  // Without close hostiles the pawn does not collide with pawns
  // (ShouldCollideWithPawns), and the unstuck rule's question stops there.
  pather_tick(scene.world, pawn);
  // With them, PawnUtility.PawnBlockingPathAt reads the job's def before the
  // pawns of the pawn's cell: the NullReferenceException that ends its tick.
  pawn.ai.mind.any_close_hostiles_recently = true;
  CHECK_THROWS_AS(pather_tick(scene.world, pawn), GameNullReference);
  // A job that collides with pawns of its own never reaches the def.
  pawn.ai.cur_job->collide_with_pawns = true;
  pather_tick(scene.world, pawn);
}
