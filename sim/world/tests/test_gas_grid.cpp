// Verse.GasGrid and MapCellsInRandomOrder: adding gas with its overflow,
// dissipation outdoors and under a roof over the shuffled cell order,
// diffusion of tox gas, the cells gas cannot enter and the walls that clear
// it.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gas_grid.hpp"
#include "rwsim/world/rng_purposes.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using world_test::Scene;

namespace {

// GasGrid.Tick on the next tick, as Map.MapPostTick runs it.
void gas_tick(Scene& s) {
  s.world.set_tick(s.world.tick() + 1);
  s.map->gas_grid().tick();
}

// GenList.Shuffle of Map.AllCells on the kWorldCellsInRandomOrder stream.
std::vector<Cell> expected_shuffle(const Scene& s) {
  std::vector<Cell> cells;
  for (int z = 0; z < s.map->size().z; ++z) {
    for (int x = 0; x < s.map->size().x; ++x) cells.emplace_back(x, z);
  }
  Rand rand(s.world.seed(), RngStreamKey{0, 0, rng_purpose::kWorldCellsInRandomOrder, 0});
  for (std::size_t n = cells.size(); n > 1;) {
    --n;
    std::swap(cells[static_cast<std::size_t>(rand.range_inclusive(0, static_cast<int>(n)))], cells[n]);
  }
  return cells;
}

int smoke(const Scene& s, Cell c) { return s.map->gas_grid().density_at(c, GasType::BlindSmoke); }
int tox(const Scene& s, Cell c) { return s.map->gas_grid().density_at(c, GasType::ToxGas); }

}  // namespace

TEST_CASE("MapCellsInRandomOrder shuffles every cell once on a stream that does not depend on the tick") {
  Scene s({16, 16});
  const std::vector<Cell> expected = expected_shuffle(s);
  s.world.set_tick(500);
  const std::vector<Cell>& cells = s.map->cells_in_random_order();
  REQUIRE(cells.size() == 256u);
  CHECK(cells == expected);
  CHECK(&s.map->cells_in_random_order() == &cells);
  std::vector<Cell> sorted = cells;
  std::ranges::sort(sorted, [](Cell a, Cell b) { return a.z != b.z ? a.z < b.z : a.x < b.x; });
  CHECK(std::ranges::adjacent_find(sorted) == sorted.end());
}

TEST_CASE("GasGrid starts its diffusion cursor at Rand.Range(0, area / 2) and its dissipation cursor at 0") {
  Scene s({16, 16});
  Rand rand(s.world.seed(), RngStreamKey{0, 0, rng_purpose::kWorldGasGridCycleStart, 0});
  CHECK_EQ(s.map->gas_grid().cycle_index_diffusion(), rand.range(0, 128));
  CHECK_EQ(s.map->gas_grid().cycle_index_dissipation(), 0);
  CHECK(!s.map->gas_grid().calculate_gas_effects());
  // Before any gas, GasGrid.Tick does nothing: the cursors stay.
  const int diffusion = s.map->gas_grid().cycle_index_diffusion();
  gas_tick(s);
  CHECK_EQ(s.map->gas_grid().cycle_index_diffusion(), diffusion);
  CHECK_EQ(s.map->gas_grid().cycle_index_dissipation(), 0);
}

TEST_CASE("AddGas caps a cell at 255 and floods the rest out breadth first, never into walls") {
  Scene s;
  GasGrid& gas = s.map->gas_grid();
  const Cell pop{10, 10};
  s.spawn_building("Wall", {10, 9}, s.colony, "Steel");
  s.spawn_building("Wall", {9, 10}, s.colony, "Steel");
  // 3 * 255 + 100: the cell keeps 255 and 610 overflow. FloodFiller visits
  // the cell's neighbours in CardinalDirectionsAround order, (0, -1),
  // (-1, 0), (0, 1), (1, 0): the walls south and west are skipped, so
  // (10, 11) takes 255, then (11, 10) 255, then the first cell queued from
  // (10, 11), its west neighbour (9, 11), the last 100.
  gas.add_gas(pop, GasType::BlindSmoke, 3 * 255 + 100);
  CHECK(gas.calculate_gas_effects());
  CHECK_EQ(smoke(s, pop), 255);
  CHECK_EQ(smoke(s, {10, 11}), 255);
  CHECK_EQ(smoke(s, {11, 10}), 255);
  CHECK_EQ(smoke(s, {9, 11}), 100);
  CHECK_EQ(smoke(s, {10, 12}), 0);
  CHECK_EQ(smoke(s, {10, 9}), 0);
  CHECK_EQ(smoke(s, {9, 10}), 0);
  CHECK(!gas.gas_can_move_to({10, 9}));
  // Each gas has its own byte: tox gas fills beside the smoke.
  gas.add_gas(pop, GasType::ToxGas, 40);
  CHECK_EQ(tox(s, pop), 40);
  CHECK_EQ(smoke(s, pop), 255);
  CHECK_EQ(gas.get_direct(pop), (40u << 8) | 255u);
  CHECK_NEAR(gas.density_percent_at(pop, GasType::ToxGas), 40.0f / 255.0f, 1e-7f);
  // Nothing for an amount of 0 or a cell gas cannot enter.
  gas.add_gas({10, 9}, GasType::BlindSmoke, 255);
  CHECK_EQ(smoke(s, {10, 9}), 0);
  // Without overflow the excess is lost.
  gas.add_gas({9, 11}, GasType::BlindSmoke, 400, false);
  CHECK_EQ(smoke(s, {9, 11}), 255);
  CHECK_EQ(smoke(s, {8, 11}), 0);
}

TEST_CASE("gas enters a door's cell only while the door is open, and a spawned wall clears its cell") {
  Scene s;
  GasGrid& gas = s.map->gas_grid();
  Building& door = s.spawn_building("Door", {5, 5}, s.colony, "Steel");
  CHECK(!gas.gas_can_move_to({5, 5}));
  door.door->open = true;
  CHECK(gas.gas_can_move_to({5, 5}));
  CHECK(!gas.gas_can_move_to({-1, 5}));
  // GasGrid.Notify_ThingSpawned: a full-fillage thing clears every gas of its cells.
  gas.add_gas({8, 8}, GasType::BlindSmoke, 200);
  gas.add_gas({8, 8}, GasType::ToxGas, 30);
  gas.add_gas({8, 9}, GasType::BlindSmoke, 200);
  s.spawn_building("Wall", {8, 8}, s.colony, "Steel");
  CHECK_EQ(gas.get_direct({8, 8}), 0u);
  CHECK_EQ(smoke(s, {8, 9}), 200);
  // A sandbag fills its cell only partly and leaves the gas.
  s.spawn_building("Sandbags", {8, 9}, s.colony, "Cloth");
  CHECK_EQ(smoke(s, {8, 9}), 200);
}

TEST_CASE("blind smoke loses 4 a visit outdoors and 2 under a roof, every cell once in a 64-tick cycle") {
  Scene s({16, 16});
  GasGrid& gas = s.map->gas_grid();
  const RoofDef* roof = &s.pack->get<RoofDef>("RoofConstructed");
  for (int z = 0; z < 8; ++z) {
    for (int x = 0; x < 16; ++x) s.map->roof_grid().set_roof({x, z}, roof);
  }
  for (int z = 0; z < 16; ++z) {
    for (int x = 0; x < 16; ++x) gas.add_gas({x, z}, GasType::BlindSmoke, 100);
  }
  const std::vector<Cell>& order = s.map->cells_in_random_order();
  // 256 cells: Tick dissipates ceil(256 / 64) = 4 cells, the next four of the
  // shuffled order from cycleIndexDissipation 0. A visit takes
  // Mathf.RoundToInt(4 * 1) = 4 outdoors and RoundToInt(4 * 0.5) = 2 under
  // a roof. Blind smoke never diffuses, so nothing else moves.
  const auto expected_after = [](Cell c) { return c.z < 8 ? 98 : 96; };
  gas_tick(s);
  for (std::size_t i = 0; i < order.size(); ++i) {
    CHECK_EQ(smoke(s, order[i]), i < 4 ? expected_after(order[i]) : 100);
  }
  CHECK_EQ(gas.cycle_index_dissipation(), 4);
  for (int t = 1; t < 64; ++t) gas_tick(s);
  // After 64 ticks every cell has had exactly one visit.
  for (const Cell c : order) CHECK_EQ(smoke(s, c), expected_after(c));
  CHECK_EQ(gas.cycle_index_dissipation(), 256);
  gas_tick(s);
  CHECK_EQ(smoke(s, order[0]), order[0].z < 8 ? 96 : 92);
  CHECK_EQ(gas.cycle_index_dissipation(), 4);
}

TEST_CASE("a full cell of blind smoke clears after 64 visits outdoors, and the recheck then turns gas effects off") {
  Scene s({16, 16});
  GasGrid& gas = s.map->gas_grid();
  const std::vector<Cell>& order = s.map->cells_in_random_order();
  const Cell cell = order[37];
  gas.add_gas(cell, GasType::BlindSmoke, 255);
  // The cell is the 38th of the order, visited on the tenth tick of each
  // 64-tick cycle (37 / 4 = 9 cells' batches before it). 255 = 63 * 4 + 3:
  // after 63 visits 3 is left and the 64th clears it, on tick 10 + 63 * 64
  // = 4042 (67.4 seconds).
  int cleared = -1;
  for (int t = 1; t <= 4100 && cleared < 0; ++t) {
    gas_tick(s);
    if (smoke(s, cell) == 0) cleared = s.world.tick();
  }
  CHECK_EQ(cleared, 10 + 63 * 64);
  // GasGrid.RecalculateEverHadGas runs on Map.IsHashIntervalTick(600):
  // until then the grid still walks its cells.
  CHECK(gas.calculate_gas_effects());
  while (!s.map->is_hash_interval_tick(600)) gas_tick(s);
  CHECK(!gas.calculate_gas_effects());
  const int cursor = gas.cycle_index_dissipation();
  gas_tick(s);
  CHECK_EQ(gas.cycle_index_dissipation(), cursor);
  CHECK(gas.gas_added_this_fight());
}

TEST_CASE("tox gas diffuses half the difference to each open neighbour in shuffled order, never into walls") {
  Scene s({16, 16});
  GasGrid& gas = s.map->gas_grid();
  const std::vector<Cell>& order = s.map->cells_in_random_order();
  // The first cell the diffusion cursor visits on tick 1, away from the
  // edges; the dissipation visits of tick 1 (order[0..3]) and the seven
  // diffusion visits after it must not touch it or its neighbours, so
  // only this cell's diffusion acts.
  const int first = gas.cycle_index_diffusion();
  const Cell x = order[static_cast<std::size_t>(first)];
  REQUIRE(x.x > 0 && x.x < 15 && x.z > 0 && x.z < 15);
  for (int i = 0; i < 4; ++i) REQUIRE(order[static_cast<std::size_t>(i)] != x);
  for (int i = 1; i < 8; ++i) {
    const Cell other = order[static_cast<std::size_t>((first + i) % 256)];
    REQUIRE(std::abs(other.x - x.x) + std::abs(other.z - x.z) > 1);
  }
  const Cell west = x + Cell(-1, 0);
  s.spawn_building("Wall", west, s.colony, "Steel");
  gas.add_gas(x, GasType::ToxGas, 255);
  // GenList.Shuffle of GasGrid.cardinalDirections (north, east, south, west)
  // on tick 1's kWorldGasDiffusion stream: this cell is the stream's first
  // user.
  std::vector<Cell> directions{{0, 1}, {1, 0}, {0, -1}, {-1, 0}};
  Rand rand(s.world.seed(), RngStreamKey{1, 0, rng_purpose::kWorldGasDiffusion, 0});
  for (std::size_t n = directions.size(); n > 1;) {
    --n;
    std::swap(directions[static_cast<std::size_t>(rand.range_inclusive(0, static_cast<int>(n)))], directions[n]);
  }
  gas_tick(s);
  // TryDiffuseIndividualGas: 255 against 0 moves 127 (255 / 2, truncated),
  // leaving 128; then 64 of 128; then 32 of 64; then 16 is below 17 and
  // nothing moves. The wall takes none, so its turn passes.
  std::vector<int> moved{127, 64, 32};
  std::size_t next = 0;
  for (const Cell direction : directions) {
    const Cell neighbour = x + direction;
    if (neighbour == west) {
      CHECK_EQ(tox(s, neighbour), 0);
      continue;
    }
    CHECK_EQ(tox(s, neighbour), moved[next]);
    ++next;
  }
  CHECK_EQ(tox(s, x), 32);
  CHECK(std::ranges::equal(gas.cardinal_directions(), directions));
}
