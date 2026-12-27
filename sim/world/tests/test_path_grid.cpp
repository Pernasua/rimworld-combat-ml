// PathGrid, Pathing and TraverseParms (world/path_grid.hpp, pathing.hpp and
// traverse_parms.hpp) on the vanilla defs. Soil, every cell's terrain from the
// start, has pathCost 2.

#include <stdexcept>
#include <string_view>

#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_grid.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::Scene;

namespace {

const TerrainDef* terrain(std::string_view name) { return &world_test::vanilla_pack()->get<TerrainDef>(name); }
const PathGridDef& path_grid_def(std::string_view name) { return world_test::vanilla_pack()->get<PathGridDef>(name); }

// A scene after Map.FinalizeInit, so every cell holds its perceived cost
// before the test spawns anything.
struct PathScene : Scene {
  PathScene() { map->finalize_init(); }
  const PathGrid& normal() const { return map->pathing().normal().path_grid; }
  const PathGrid& fence_blocked() const { return map->pathing().fence_blocked().path_grid; }
  // The Normal cost of stepping into c from prev, without the fire term.
  int step_cost(Cell c, Cell prev) const { return normal().calculated_cost_at(c, false, prev); }
};

}  // namespace

TEST_CASE("a cell costs its terrain's pathCost raised to each thing's, and impassable ones cost ImpassableCost") {
  PathScene s;
  CHECK_EQ(s.normal().cost({3, 3}), 2);
  s.map->terrain_grid().set_terrain({4, 3}, terrain("Concrete"));
  CHECK_EQ(s.normal().cost({4, 3}), 0);
  // A Steel stack (ResourceBase pathCost 14) and Sandbags (42) raise Soil's 2;
  // a Snowman (30) raises Concrete's 0.
  s.spawn_new("Steel", {5, 3});
  s.spawn_new("Sandbags", {6, 3}, nullptr, "Cloth");
  s.spawn_new("Snowman", {4, 3});
  CHECK_EQ(s.normal().cost({5, 3}), 14);
  CHECK_EQ(s.normal().cost({6, 3}), 42);
  CHECK_EQ(s.normal().cost({4, 3}), 30);
  // A Wall is Impassable, and so is WaterDeep terrain.
  s.spawn_new("Wall", {7, 3}, s.colony, "Steel");
  s.map->terrain_grid().set_terrain({8, 3}, terrain("WaterDeep"));
  CHECK_EQ(s.normal().cost({7, 3}), PathGrid::kImpassableCost);
  CHECK_EQ(s.normal().cost({8, 3}), PathGrid::kImpassableCost);
  CHECK(!s.normal().walkable({7, 3}));
  CHECK(!s.normal().walkable({8, 3}));
  CHECK(s.normal().walkable({6, 3}));
  CHECK(!s.normal().walkable({-1, 3}));
  CHECK(!s.normal().walkable({20, 3}));
  CHECK(!s.normal().walkable_fast(7, 3));
  CHECK(s.normal().walkable_fast(3 * 20 + 6));
  // An override replaces the terrain's cost, not the things': 7 on bare Soil,
  // still 14 on the Steel, and impassable terrain stays impassable.
  CHECK_EQ(s.normal().calculated_cost_at({3, 3}, false, Cell::invalid(), 7), 7);
  CHECK_EQ(s.normal().calculated_cost_at({5, 3}, false, Cell::invalid(), 7), 14);
  CHECK_EQ(s.normal().calculated_cost_at({8, 3}, false, Cell::invalid(), 0), PathGrid::kImpassableCost);
}

TEST_CASE("a fence is impassable only for the FenceBlocked context") {
  PathScene s;
  // Fence: PassThroughOnly, pathCost 80, building.isFence; FenceBlocked's
  // fencePassable is false.
  s.spawn_new("Fence", {5, 5}, s.colony, "Steel");
  CHECK_EQ(s.normal().cost({5, 5}), 80);
  CHECK_EQ(s.fence_blocked().cost({5, 5}), PathGrid::kImpassableCost);
  CHECK(s.normal().walkable({5, 5}));
  CHECK(!s.fence_blocked().walkable({5, 5}));
  CHECK_EQ(s.fence_blocked().cost({6, 5}), 2);
}

TEST_CASE("an ignore-repeater adds nothing when the previous cell holds one") {
  PathScene s;
  // Sandbags and ChunkSlagSteel have pathCost 42 (at least 25) with
  // pathCostIgnoreRepeat; a Snowman's 30 has it false.
  s.spawn_new("Sandbags", {5, 5}, nullptr, "Cloth");
  s.spawn_new("Sandbags", {6, 5}, nullptr, "Cloth");
  s.spawn_new("ChunkSlagSteel", {4, 5});
  s.spawn_new("Snowman", {5, 6});
  s.spawn_new("Snowman", {5, 7});
  CHECK_EQ(s.step_cost({5, 5}, {5, 4}), 42);
  CHECK_EQ(s.step_cost({6, 5}, {5, 5}), 2);
  CHECK_EQ(s.step_cost({5, 5}, {4, 5}), 2);
  CHECK_EQ(s.step_cost({6, 5}, Cell::invalid()), 42);
  // The snowman is no repeater: it counts after a snowman or sandbags, and
  // sandbags after a snowman count too.
  CHECK_EQ(s.step_cost({5, 7}, {5, 6}), 30);
  CHECK_EQ(s.step_cost({5, 6}, {5, 5}), 30);
  CHECK_EQ(s.step_cost({5, 5}, {5, 6}), 42);
}

TEST_CASE("stepping from a closed door into another adds 45 unless either gives free passage") {
  PathScene s;
  Building& from = s.spawn_building("Door", {5, 5}, s.colony, "Steel");
  Building& into = s.spawn_building("Door", {6, 5}, s.colony, "Steel");
  // A Door's pathCost is 0, so Soil's 2 remains; a closed door never gives
  // free passage (Building_Door.FreePassage).
  CHECK_EQ(s.step_cost({6, 5}, {5, 5}), 2 + 45);
  CHECK_EQ(s.step_cost({6, 5}, {6, 4}), 2);
  CHECK_EQ(s.step_cost({6, 5}, Cell::invalid()), 2);
  CHECK_EQ(s.normal().cost({6, 5}), 2);
  // A door held open gives free passage, on either side of the step.
  from.door->open = true;
  from.door->hold_open = true;
  CHECK_EQ(s.step_cost({6, 5}, {5, 5}), 2);
  CHECK_EQ(s.step_cost({5, 5}, {6, 5}), 2);
  from.door->open = false;
  from.door->hold_open = false;
  into.door->open = true;
  into.door->hold_open = true;
  CHECK_EQ(s.step_cost({6, 5}, {5, 5}), 2);
}

TEST_CASE("a fire adds 1000 to its cell's perceived cost and 150 to each neighbour's") {
  PathScene s;
  s.spawn_new("Fire", {5, 5});
  // Fire.SpawnSetup recalculates its cell and the eight around it.
  CHECK_EQ(s.normal().cost({5, 5}), 2 + 1000);
  CHECK_EQ(s.normal().cost({6, 6}), 2 + 150);
  CHECK_EQ(s.fence_blocked().cost({4, 5}), 2 + 150);
  CHECK_EQ(s.normal().cost({7, 5}), 2);
  CHECK_EQ(s.step_cost({5, 5}, Cell::invalid()), 2);
  // A second fire at (6, 5): each fire cell has one fire in it and one next to
  // it; (5, 4) is next to both.
  Thing& second = s.spawn_new("Fire", {6, 5});
  CHECK_EQ(s.normal().cost({5, 5}), 2 + 1000 + 150);
  CHECK_EQ(s.normal().cost({6, 5}), 2 + 1000 + 150);
  CHECK_EQ(s.normal().cost({5, 4}), 2 + 150 + 150);
  CHECK_EQ(s.normal().cost({7, 5}), 2 + 150);
  // Fire.DeSpawn recalculates around the fire once it has left the grid.
  despawn(s.world, second);
  CHECK_EQ(s.normal().cost({5, 5}), 2 + 1000);
  CHECK_EQ(s.normal().cost({6, 5}), 2 + 150);
  CHECK_EQ(s.normal().cost({5, 4}), 2 + 150);
  CHECK_EQ(s.normal().cost({7, 5}), 2);
}

TEST_CASE("a fire attached to a pawn adds no perceived cost, and it decides for its cell when listed first") {
  PathScene s;
  Pawn& pawn = s.make_pawn("Colonist", s.colony);
  spawn(s.world, pawn, {5, 5});
  // AttachableThing.parent set before the fire spawns, as
  // FireUtility.TryAttachFire does: PathGrid.CalculatedCostAt takes the first
  // Fire in each of the nine cells and counts it only without a parent.
  Fire& attached = *as_fire(s.make("Fire"));
  attached.fire.parent = &pawn;
  spawn(s.world, attached, {5, 5});
  CHECK_EQ(s.normal().cost({5, 5}), 2);
  CHECK_EQ(s.normal().cost({6, 5}), 2);
  // A fire on the ground listed after the attached one in the same cell adds
  // nothing either; on its own cell next door it counts.
  s.spawn_new("Fire", {5, 5});
  CHECK_EQ(s.normal().cost({5, 5}), 2);
  CHECK_EQ(s.normal().cost({4, 5}), 2);
  s.spawn_new("Fire", {7, 5});
  CHECK_EQ(s.normal().cost({7, 5}), 2 + 1000);
  CHECK_EQ(s.normal().cost({6, 5}), 2 + 150);
}

TEST_CASE("spawns, despawns and terrain changes keep every perceived cost current") {
  PathScene s;
  s.spawn_new("Wall", {3, 3}, s.colony, "Steel");
  Thing& sandbags = s.spawn_new("Sandbags", {4, 3}, nullptr, "Cloth");
  s.spawn_new("Fence", {5, 3}, s.colony, "Steel");
  // The 2 x 2 autocannon (pathCost 50) covers (8, 8) to (9, 9).
  s.spawn_new("Turret_Autocannon", {8, 8}, s.colony);
  s.spawn_new("Fire", {12, 12});
  s.map->terrain_grid().set_terrain({6, 3}, terrain("Mud"));
  despawn(s.world, sandbags);
  CHECK_EQ(s.normal().cost({9, 9}), 50);
  CHECK_EQ(s.normal().cost({4, 3}), 2);
  CHECK_EQ(s.normal().cost({6, 3}), 14);
  int stale = 0;
  for (const PathGrid* grid : {&s.normal(), &s.fence_blocked()}) {
    for (int z = 0; z < 20; ++z) {
      for (int x = 0; x < 20; ++x) {
        if (grid->cost({x, z}) != grid->calculated_cost_at({x, z}, true, Cell::invalid())) ++stale;
      }
    }
  }
  CHECK_EQ(stale, 0);
}

TEST_CASE("recalculating a cell sets the shared flag only when its walkability changes") {
  Scene s;
  // Before Map.FinalizeInit only the cells under things that have a path cost
  // are recalculated; the rest hold 0.
  s.spawn_new("Wall", {5, 5}, s.colony, "Steel");
  CHECK_EQ(s.map->pathing().normal().path_grid.cost({5, 5}), PathGrid::kImpassableCost);
  CHECK_EQ(s.map->pathing().normal().path_grid.cost({6, 6}), 0);
  PathGrid grid(*s.map, path_grid_def("Normal"));
  bool notified = false;
  grid.recalculate_perceived_path_cost_at({6, 6}, notified);
  CHECK(!notified);
  CHECK_EQ(grid.cost({6, 6}), 2);
  grid.recalculate_perceived_path_cost_at({5, 5}, notified);
  CHECK(notified);
  CHECK_EQ(grid.cost({5, 5}), PathGrid::kImpassableCost);
  // A set flag stays set, and the cell is still recalculated.
  grid.recalculate_perceived_path_cost_at({7, 7}, notified);
  CHECK(notified);
  CHECK_EQ(grid.cost({7, 7}), 2);
  bool again = false;
  grid.recalculate_perceived_path_cost_at({5, 5}, again);
  CHECK(!again);
  bool outside = false;
  grid.recalculate_perceived_path_cost_at({-1, 5}, outside);
  CHECK(!outside);
}

TEST_CASE("Pathing holds all three path grids") {
  Scene s;
  const Pathing& pathing = s.map->pathing();
  CHECK(&pathing.get(path_grid_def("Normal")) == &pathing.normal());
  CHECK(&pathing.get(path_grid_def("FenceBlocked")) == &pathing.fence_blocked());
  CHECK(&pathing.normal().path_grid.def() == &path_grid_def("Normal"));
  CHECK(&pathing.normal().path_grid.map() == s.map);
  CHECK(&pathing.get(path_grid_def("Flying")) == &pathing.flying());
  PathGridDef stray;
  stray.def_name = "TestStrayGrid";
  CHECK_THROWS_AS(pathing.get(stray), std::out_of_range);
}

TEST_CASE("Pathing.For gives FenceBlocked to fence-blocked traversers that cannot bash fences") {
  Scene s;
  const Pathing& pathing = s.map->pathing();
  TraverseParms parms = TraverseParms::for_mode(TraverseMode::PassDoors);
  CHECK(&pathing.for_traverse_parms(parms) == &pathing.normal());
  parms.fence_blocked = true;
  CHECK(&pathing.for_traverse_parms(parms) == &pathing.fence_blocked());
  parms.can_bash_fences = true;
  CHECK(&pathing.for_traverse_parms(parms) == &pathing.normal());

  CHECK(&pathing.for_pawn(nullptr) == &pathing.normal());
  CHECK(&pathing.for_pawn(&s.make_pawn("Colonist", s.colony)) == &pathing.normal());
  // A Muffalo roams (roamMtbDays), so it should avoid fences unless its job
  // ignores them (Wait does not) or its job can bash them.
  Pawn& muffalo = s.make_pawn("Muffalo", s.colony);
  CHECK(&pathing.for_pawn(&muffalo) == &pathing.fence_blocked());
  Job& job = muffalo.ai.cur_job.emplace();
  job.def = &s.pack->get<JobDef>("Wait");
  CHECK(&pathing.for_pawn(&muffalo) == &pathing.fence_blocked());
  job.can_bash_fences = true;
  CHECK(&pathing.for_pawn(&muffalo) == &pathing.normal());
}

TEST_CASE("Flight uses the flying grid through landing, then observes the full cooldown") {
  PathScene s;
  const Pathing& pathing = s.map->pathing();
  Pawn& chicken = s.make_pawn("Chicken", s.colony);
  CHECK(!pathing.for_pawn(&chicken).path_grid.def().flying);
  s.map->terrain_grid().set_terrain({3, 3}, terrain("WaterDeep"));
  CHECK(!pathing.normal().path_grid.walkable({3, 3}));
  CHECK(chicken.flight.can_start(s.world, chicken));
  chicken.flight.start();
  const PathGrid& grid = pathing.for_pawn(&chicken).path_grid;
  CHECK(grid.def().flying);
  CHECK(grid.walkable({3, 3}));
  CHECK(grid.cost({4, 4}) == 0);
  s.spawn_building("Wall", {5, 5}, s.colony, "Steel");
  CHECK(!grid.walkable({5, 5}));
  // Takeoff, three seconds of flight (counter starts at -1), then landing.
  for (int tick = 0; tick < 50 + 180 + 50; ++tick) chicken.flight.tick(s.world, chicken);
  CHECK(chicken.flight.airborne());
  chicken.flight.tick(s.world, chicken);
  CHECK(!chicken.flight.airborne());
  CHECK(!chicken.flight.can_start(s.world, chicken));
  CHECK(!pathing.for_pawn(&chicken).path_grid.walkable({3, 3}));
  for (int tick = 0; tick < 600; ++tick) chicken.flight.tick(s.world, chicken);
  CHECK(chicken.flight.can_start(s.world, chicken));
}

TEST_CASE("A wasp can fly in vacuum and lands early when interrupted") {
  PathScene s;
  s.map->enable_vacuum();
  Pawn& chicken = s.make_pawn("Chicken", s.colony);
  CHECK(!chicken.flight.can_start(s.world, chicken));
  Pawn& wasp = s.make_pawn("Drone_Wasp", s.colony);
  CHECK(wasp.flight.can_start(s.world, wasp));
  wasp.flight.start();
  wasp.flight.force_land();
  for (int tick = 0; tick < 25; ++tick) wasp.flight.tick(s.world, wasp);
  CHECK(!wasp.flight.airborne());
}

TEST_CASE("TraverseParms factories fill the game's defaults") {
  Scene s;
  const TraverseParms none;
  CHECK(none.pawn == nullptr);
  CHECK(none.mode == TraverseMode::ByPawn);
  CHECK(none.max_danger == Danger::Unspecified);
  CHECK(!none.avoid_persistent_danger);
  CHECK_THROWS_AS(none.validate(), std::logic_error);

  const TraverseParms doors = TraverseParms::for_mode(TraverseMode::NoPassClosedDoors);
  CHECK(doors.pawn == nullptr);
  CHECK(doors.mode == TraverseMode::NoPassClosedDoors);
  CHECK(doors.max_danger == Danger::Deadly);
  CHECK(!doors.can_bash_doors);
  CHECK(!doors.can_bash_fences);
  CHECK(!doors.always_use_avoid_grid);
  CHECK(!doors.fence_blocked);
  CHECK(doors.avoid_persistent_danger);
  CHECK(!doors.avoid_darkness_danger);
  doors.validate();
  CHECK(TraverseParms::from_mode(TraverseMode::NoPassClosedDoors) == doors);
  CHECK_THROWS_AS(TraverseParms::from_mode(TraverseMode::ByPawn), std::logic_error);

  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, {5, 5});
  const TraverseParms by_colonist =
      TraverseParms::for_pawn(s.world, colonist, Danger::Some, TraverseMode::ByPawn, true, false, true);
  CHECK(by_colonist.pawn == &colonist);
  CHECK(by_colonist.max_danger == Danger::Some);
  CHECK(by_colonist.can_bash_doors);
  CHECK(by_colonist.can_bash_fences);
  CHECK(!by_colonist.fence_blocked);
  CHECK(by_colonist.avoid_persistent_danger);
  CHECK(by_colonist.avoid_darkness_danger);
  by_colonist.validate();
  const TraverseParms by_muffalo = TraverseParms::for_pawn(s.world, s.make_pawn("Muffalo", s.colony));
  CHECK(by_muffalo.fence_blocked);
  CHECK(!by_muffalo.avoid_darkness_danger);
}

TEST_CASE("WithFenceblocked keeps the traverser and resets the danger flags; equality ignores the darkness flag") {
  Scene s;
  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, {5, 5});
  Pawn& muffalo = s.make_pawn("Muffalo", s.colony);
  const TraverseParms by_colonist =
      TraverseParms::for_pawn(s.world, colonist, Danger::Some, TraverseMode::ByPawn, true, true, false, false);
  const TraverseParms fenced = by_colonist.with_fenceblocked_of(muffalo);
  CHECK(fenced.fence_blocked);
  CHECK(fenced.pawn == &colonist);
  CHECK(fenced.max_danger == Danger::Some);
  CHECK(fenced.can_bash_doors);
  CHECK(fenced.always_use_avoid_grid);
  CHECK(fenced.avoid_persistent_danger);
  CHECK(!fenced.avoid_darkness_danger);
  CHECK(!by_colonist.with_fenceblocked_of(colonist).fence_blocked);
  CHECK(by_colonist.with_fenceblocked(true).fence_blocked);
  // The copy differs from the source only in avoid_persistent_danger here.
  TraverseParms persistent = by_colonist;
  persistent.avoid_persistent_danger = true;
  CHECK(by_colonist.with_fenceblocked(false) == persistent);
  CHECK(!(by_colonist.with_fenceblocked(false) == by_colonist));
  CHECK(!(fenced == persistent));
}

TEST_CASE("unnatural darkness affects spawned, conscious, player-controlled humanlike colonists") {
  Scene s;
  Pawn& colonist = s.make_pawn("Colonist", s.colony);
  CHECK(!affected_by_darkness(s.world, colonist));
  spawn(s.world, colonist, {5, 5});
  CHECK(affected_by_darkness(s.world, colonist));
  CHECK(!affected_by_darkness(s.world, s.spawn_pawn("Pirate", s.pirates, {7, 7})));
  CHECK(!affected_by_darkness(s.world, s.spawn_pawn("Muffalo", s.colony, {9, 9})));
}
