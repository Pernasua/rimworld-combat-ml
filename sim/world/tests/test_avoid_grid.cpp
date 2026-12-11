// AvoidGrid (world/avoid_grid.hpp) on the vanilla turrets: Turret_MiniTurret
// fires Gun_MiniTurret (range 28.9, no minRange) and Turret_Autocannon, 2 x 2,
// fires Gun_AutocannonTurret (range 32.9, minRange 8.9). Both are
// ai_combatDangerous and see-through (fillPercent 0.4 and 0.5).

#include <cstddef>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/avoid_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::Scene;

namespace {

// AvoidGrid.Grid: the weight after regenerating a dirty grid.
int weight(Scene& s, Cell c) {
  return s.map->avoid_grid().grid()[static_cast<std::size_t>(s.map->cell_indices().cell_to_index(c))];
}

// The stored weight, as the indexer reads it without regenerating.
int stored(const Scene& s, Cell c) { return s.map->avoid_grid()[c]; }

int cells_weighted(Scene& s, int value) {
  int count = 0;
  for (int z = 0; z < s.map->size().z; ++z) {
    for (int x = 0; x < s.map->size().x; ++x) {
      if (weight(s, {x, z}) == value) ++count;
    }
  }
  return count;
}

}  // namespace

TEST_CASE("a colony turret weights by 45 every walkable cell within range + 4 that sees it") {
  Scene s;
  s.spawn_new("Turret_MiniTurret", {10, 10}, s.colony, "Steel");
  s.map->finalize_init();
  // NumCellsInRadius(32.9) reaches past the farthest cell, (0, 0) at 14.1;
  // the turret's own cell sees itself and is walkable (PassThroughOnly).
  CHECK_EQ(cells_weighted(s, 45), 20 * 20);
}

TEST_CASE("a turret reaches 4 cells past its gun's range") {
  Scene s(IntVec2{40, 40});
  s.spawn_new("Turret_MiniTurret", {2, 2}, s.colony, "Steel");
  s.map->finalize_init();
  // The radius is 28.9 + 4 = 32.9 (squared 1082.41): 32 cells away along x is
  // in, 33 is out, and so are the diagonal offsets (23, 23) (1058) and (24, 23)
  // (1105).
  CHECK_EQ(weight(s, {31, 2}), 45);
  CHECK_EQ(weight(s, {34, 2}), 45);
  CHECK_EQ(weight(s, {35, 2}), 0);
  CHECK_EQ(weight(s, {25, 25}), 45);
  CHECK_EQ(weight(s, {26, 25}), 0);
}

TEST_CASE("a wall shadows the cells behind it and takes the weight of its neighbours") {
  Scene s;
  s.spawn_new("Turret_MiniTurret", {10, 10}, s.colony, "Steel");
  s.spawn_new("Wall", {12, 10}, s.colony, "Steel");
  s.map->finalize_init();
  // The line from (13, 11) back to the turret passes (12, 11), then the wall's
  // (12, 10); from (13, 10) and (19, 10) it runs along z 10 through the wall.
  CHECK_EQ(weight(s, {13, 10}), 0);
  CHECK_EQ(weight(s, {19, 10}), 0);
  CHECK_EQ(weight(s, {13, 11}), 0);
  CHECK_EQ(weight(s, {11, 10}), 45);
  CHECK_EQ(weight(s, {10, 15}), 45);
  // The wall cell is not walkable, so the turret prints nothing there;
  // ExpandAvoidGridIntoEdifices raises it to its neighbours' 45.
  CHECK_EQ(weight(s, {12, 10}), 45);
}

TEST_CASE("an edifice takes the highest weight among the open cells around it") {
  Scene s;
  // A wall along x 10 (z 5 to 15) splits the map: the cells at x 9 see the two
  // turrets on the left (90), those at x 11 only the one on the right (45).
  s.spawn_new("Turret_MiniTurret", {3, 8}, s.colony, "Steel");
  s.spawn_new("Turret_MiniTurret", {3, 12}, s.colony, "Steel");
  s.spawn_new("Turret_MiniTurret", {16, 10}, s.colony, "Steel");
  for (int z = 5; z <= 15; ++z) s.spawn_new("Wall", {10, z}, s.colony, "Steel");
  s.map->finalize_init();
  CHECK_EQ(weight(s, {9, 10}), 90);
  CHECK_EQ(weight(s, {11, 10}), 45);
  // The last open neighbour in cell index order, (11, 11), holds 45; the wall
  // keeps the 90 of its left side.
  CHECK_EQ(weight(s, {11, 11}), 45);
  CHECK_EQ(weight(s, {10, 10}), 90);
}

TEST_CASE("a turret with a minimum range leaves the cells inside it alone") {
  Scene s(IntVec2{40, 40});
  s.spawn_new("Turret_Autocannon", {20, 20}, s.colony);
  s.map->finalize_init();
  // The pattern starts after NumCellsInRadius(8.9), the cells whose squared
  // distance is at most 79.21: (8, 0) and (8, 3) away (64 and 73) stay 0, while
  // (9, 0) and (8, 4) away (81 and 80) see the turret over its own body.
  CHECK_EQ(weight(s, {28, 20}), 0);
  CHECK_EQ(weight(s, {29, 20}), 45);
  CHECK_EQ(weight(s, {28, 23}), 0);
  CHECK_EQ(weight(s, {28, 24}), 45);
  // The turret's four cells are edifices whose neighbours are all inside the
  // minimum range.
  CHECK_EQ(weight(s, {20, 20}), 0);
  CHECK_EQ(weight(s, {21, 21}), 0);
}

TEST_CASE("only the colony's turrets enter the avoid grid") {
  Scene s;
  s.spawn_new("Turret_MiniTurret", {10, 10}, s.pirates, "Steel");
  s.map->finalize_init();
  CHECK_EQ(cells_weighted(s, 0), 20 * 20);
}

TEST_CASE("weights add up per turret and cap at 255") {
  Scene s;
  for (int x = 2; x <= 10; x += 2) s.spawn_new("Turret_MiniTurret", {x, 2}, s.colony, "Steel");
  s.map->finalize_init();
  CHECK_EQ(weight(s, {7, 10}), 5 * 45);
  // A sixth turret would make 270.
  s.spawn_new("Turret_MiniTurret", {12, 2}, s.colony, "Steel");
  CHECK_EQ(weight(s, {7, 10}), 255);
}

TEST_CASE("the grid regenerates on first use after a dangerous or sight-blocking building comes or goes") {
  Scene s;
  s.map->finalize_init();
  Thing& turret = s.spawn_new("Turret_MiniTurret", {10, 10}, s.colony, "Steel");
  CHECK_EQ(stored(s, {15, 10}), 0);
  CHECK_EQ(weight(s, {15, 10}), 45);
  // Neither a terrain change nor a see-through, harmless building marks the
  // grid dirty, so deep water keeps the weight it had as Soil.
  s.map->terrain_grid().set_terrain({15, 10}, &s.pack->get<TerrainDef>("WaterDeep"));
  s.spawn_new("Sandbags", {5, 5}, nullptr, "Cloth");
  CHECK_EQ(weight(s, {15, 10}), 45);
  // A wall does; the next regeneration finds the water impassable.
  s.spawn_new("Wall", {3, 3}, s.colony, "Steel");
  CHECK_EQ(stored(s, {15, 10}), 45);
  CHECK_EQ(weight(s, {15, 10}), 0);
  despawn(s.world, turret);
  CHECK_EQ(stored(s, {11, 10}), 45);
  CHECK_EQ(weight(s, {11, 10}), 0);
}

namespace {

// The game's listener answering PawnUtility.TryGetAvoidGrid's lord term.
struct LordToilListener : world_test::RecordingListener {
  bool uses_avoid_grid = false;
  bool lord_toil_uses_avoid_grid(const World&, const Pawn&) const override { return uses_avoid_grid; }
};

}  // namespace

TEST_CASE("a raider's path pays the avoid grid when its lord's toil uses it") {
  Scene s;
  LordToilListener listener;
  s.world.listener = &listener;
  s.spawn_new("Turret_MiniTurret", {10, 10}, s.colony, "Steel");
  s.map->finalize_init();
  // A Pirate kind does not use the avoid grid itself (canUseAvoidGrid false),
  // so only the lord's toil (LordToil.useAvoidGrid) makes the path finder
  // read it. Every cell of the map sees the turret and weighs 45, which the
  // path cost counts 8 times per cell entered: the straight walk east along
  // row 0 enters 19 weighted cells, 19 * 45 * 8 = 6840 more.
  Pawn& raider = s.spawn_pawn("Pirate", s.pirates, {0, 0});
  const TraverseParms parms = TraverseParms::for_pawn(s.world, raider, Danger::Deadly);
  const auto plain = find_path_now(*s.map, raider.position, LocalTarget(Cell(19, 0)), PathEndMode::OnCell, parms);
  listener.uses_avoid_grid = true;
  const auto avoiding = find_path_now(*s.map, raider.position, LocalTarget(Cell(19, 0)), PathEndMode::OnCell, parms);
  REQUIRE(plain.has_value() && avoiding.has_value());
  CHECK_EQ(avoiding->nodes.size(), plain->nodes.size());
  CHECK_EQ(avoiding->total_cost - plain->total_cost, 6840.0f);
  // A colonist never uses it, whatever its lord.
  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, {0, 1});
  const TraverseParms colonist_parms = TraverseParms::for_pawn(s.world, colonist, Danger::Deadly);
  const auto walk = find_path_now(*s.map, colonist.position, LocalTarget(Cell(19, 1)), PathEndMode::OnCell,
                                  colonist_parms);
  listener.uses_avoid_grid = false;
  const auto walk_plain = find_path_now(*s.map, colonist.position, LocalTarget(Cell(19, 1)), PathEndMode::OnCell,
                                        colonist_parms);
  CHECK_EQ(walk->total_cost, walk_plain->total_cost);
}
