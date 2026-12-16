// GenPlace.TryPlaceThing (Near and Direct), GenDrop.TryDropSpawn and the
// stack rules they use, Thing.CanStackWith, TryAbsorbStack and SplitOff
// (world/gen_place.hpp, world/thing_lifecycle.hpp), on vanilla defs.
//
// GenRadial.RadialPattern starts (0, 0), (1, 0), (0, 1), (0, -1), (-1, 0),
// (1, 1), (-1, 1), (1, -1), (-1, -1), (2, 0), (-2, 0), (0, 2), (0, -2),
// (1, 2), (-1, 2), (1, -2), (-1, -2), ... (fixtures/gen_radial_head.txt).
// TryFindPlaceSpotNear scores the first 9 of those cells around the centre,
// then the 29 within radius 3, then the 517 within 12.9, keeping the first
// cell of the best quality and stopping at a Perfect one.

#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::Scene;
using rwsim::world_test::thing_def;

namespace {

Thing& make_stack(Scene& scene, std::string_view def, int count) {
  Thing& thing = scene.make(def);
  thing.stack_count = count;
  return thing;
}

// The things of the cell's thing list as "def xN", in list order.
std::string cell_contents(const Scene& scene, Cell c) {
  std::string text;
  for (const Thing* thing : scene.map->thing_grid().things_list_at(c)) {
    if (!text.empty()) text += ", ";
    text += thing->def->def_name + " x" + std::to_string(thing->stack_count);
  }
  return text;
}

}  // namespace

TEST_CASE("GenPlace: the radius passes cover 9, 29 and 517 cells") {
  // GenPlace.PlaceNearMiddleRadialCells and PlaceNearMaxRadialCells:
  // GenRadial.NumCellsInRadius(3) counts the offsets with x^2 + z^2 <= 9
  // (1 + 4 + 4 + 4 + 8 + 4 + 4 = 29); NumCellsInRadius(12.9) those within
  // 12.9^2 = 166.41.
  CHECK_EQ(gen_radial::num_cells_in_radius(3.0f), 29);
  int within = 0;
  for (int x = -13; x <= 13; ++x) {
    for (int z = -13; z <= 13; ++z) {
      if (static_cast<float>(x * x + z * z) <= 12.9f * 12.9f) ++within;
    }
  }
  CHECK_EQ(gen_radial::num_cells_in_radius(12.9f), within);
  CHECK_EQ(within, 517);
}

TEST_CASE("GenPlace: items dropped on an occupied map corner go where the game's spot rules put them") {
  // A 60 by 60 map whose corner (0, 59) already holds 30 steel. Around
  // (0, 59) the pattern's cells with z = 60 or x = -1 lie off the map, so
  // GenSpawn.CanSpawnAt makes them Unusable: the first pass sees (0, 59),
  // (1, 59), (0, 58) and (1, 58), in that order, and the radius 3 pass goes
  // on with (2, 59) (offset (2, 0), index 9), then (0, 57).
  Scene scene({60, 60});
  const Cell corner(0, 59);
  Thing& steel = scene.spawn_new("Steel", corner);
  steel.stack_count = 30;
  scene.map->finalize_init();

  // Go-juice: the corner is full (one item, GetMaxItemsAllowedInCell 1) and
  // steel cannot take go-juice, so it is Unusable; (1, 59) is open soil in
  // the same room, Perfect, and ends the search.
  Thing& juice = make_stack(scene, "GoJuice", 1);
  CHECK(try_place_thing(scene.world, juice, corner, ThingPlaceMode::Near));
  CHECK(juice.spawned);
  CHECK_EQ(juice.position, Cell(1, 59));

  // Yayo: the corner and (1, 59) are full and neither stack takes yayo;
  // (0, 60) is off the map; (0, 58) is Perfect.
  Thing& yayo = make_stack(scene, "Yayo", 1);
  CHECK(try_place_thing(scene.world, yayo, corner, ThingPlaceMode::Near));
  CHECK_EQ(yayo.position, Cell(0, 58));

  // Two more go-juice: (1, 59) holds go-juice with room below its stack
  // limit of 150, so the cell is Perfect (PlaceSpotQualityAt's stacking
  // test) and TryPlaceDirect merges the dose into it: the stack grows to 3
  // and the placed thing is destroyed. Hit points: ceil((40 * 1 + 50 * 2) /
  // 3) = ceil(46.67) = 47 (go-juice has MaxHitPoints 50).
  juice.hit_points = 40;
  Thing& more_juice = make_stack(scene, "GoJuice", 2);
  CHECK_EQ(more_juice.hit_points, 50);
  CHECK(try_place_thing(scene.world, more_juice, corner, ThingPlaceMode::Near));
  CHECK(more_juice.destroyed);
  CHECK(!more_juice.spawned);
  CHECK_EQ(juice.stack_count, 3);
  CHECK_EQ(juice.hit_points, 47);
  CHECK_EQ(cell_contents(scene, Cell(1, 59)), "GoJuice x3");

  // Silver: the first three map cells are full; (1, 58), offset (1, -1) at
  // index 7, is Perfect.
  Thing& silver = make_stack(scene, "Silver", 40);
  CHECK(try_place_thing(scene.world, silver, corner, ThingPlaceMode::Near));
  CHECK_EQ(silver.position, Cell(1, 58));

  // Medicine: all four map cells of the first pass are full, so the best is
  // Unusable and the radius 3 pass runs from the centre again: (2, 59) is
  // Perfect.
  Thing& medicine = make_stack(scene, "MedicineIndustrial", 2);
  CHECK(try_place_thing(scene.world, medicine, corner, ThingPlaceMode::Near));
  CHECK_EQ(medicine.position, Cell(2, 59));

  // More steel stacks onto the corner itself: the centre is the first cell
  // and the steel there has room (30 of 75).
  Thing& more_steel = make_stack(scene, "Steel", 30);
  CHECK(try_place_thing(scene.world, more_steel, corner, ThingPlaceMode::Near));
  CHECK(more_steel.destroyed);
  CHECK_EQ(steel.stack_count, 60);

  CHECK_EQ(cell_contents(scene, corner), "Steel x60");
  CHECK_EQ(cell_contents(scene, Cell(0, 58)), "Yayo x1");
  CHECK_EQ(cell_contents(scene, Cell(1, 58)), "Silver x40");
  CHECK_EQ(cell_contents(scene, Cell(2, 59)), "MedicineIndustrial x2");
  CHECK_EQ(scene.map->lister_things().things_of_def(thing_def("GoJuice")).size(), 1u);
}

TEST_CASE("GenPlace: a stack that fills up mid-merge places the rest on the next spot") {
  // TryPlaceThing(Near) loops while the stack shrinks: TryPlaceDirect at
  // (5, 5) absorbs 1 of the 3 doses into the 149 there (TryAbsorbStack with
  // respectStackLimit), then finds no item room in the cell (1 item, 1
  // allowed) and returns false. The search runs again: the full stack makes
  // (5, 5) Unusable, and (6, 5), the pattern's second cell, takes the 2 left.
  Scene scene({12, 12});
  Thing& stack = scene.spawn_new("GoJuice", {5, 5});
  stack.stack_count = 149;
  scene.map->finalize_init();
  Thing& doses = make_stack(scene, "GoJuice", 3);
  CHECK(try_place_thing(scene.world, doses, {5, 5}, ThingPlaceMode::Near));
  CHECK_EQ(stack.stack_count, 150);
  CHECK_EQ(doses.stack_count, 2);
  CHECK(doses.spawned);
  CHECK_EQ(doses.position, Cell(6, 5));
}

TEST_CASE("GenPlace: downed pawns, doorways and selectable plants make a cell worse, standing pawns and grass do not") {
  Scene scene({20, 20});
  // A standing pawn does not lower its cell: the drop lands under it.
  Pawn& standing = scene.spawn_pawn("Colonist", scene.colony, {3, 3});
  // A downed pawn makes its cell Bad; the east neighbour (offset (1, 0)) is
  // Perfect.
  Pawn& downed = scene.spawn_pawn("Colonist", scene.colony, {3, 8});
  downed.health.state = PawnHealthState::Down;
  // A door fills its cell (fillPercent 1) and is a door: Bad. Its portal
  // region is a district and room of its own, so every neighbour lies in
  // another room, reachable through the door: Bad as well. No cell beats the
  // first Bad one, the doorway itself, through all three passes.
  scene.spawn_building("Door", {10, 3}, nullptr, "Steel");
  // A selectable plant (an oak) makes a cell Okay, which a Perfect cell
  // beats; grass is not selectable.
  scene.spawn_new("Plant_TreeOak", {10, 10});
  scene.spawn_new("Plant_TreeOak", {11, 10});
  scene.spawn_new("Plant_Grass", {15, 15});
  scene.map->finalize_init();

  Thing& under_standing = make_stack(scene, "GoJuice", 1);
  CHECK(try_place_thing(scene.world, under_standing, {3, 3}, ThingPlaceMode::Near));
  CHECK_EQ(under_standing.position, Cell(3, 3));
  CHECK(standing.spawned);

  Thing& beside_downed = make_stack(scene, "GoJuice", 1);
  CHECK(try_place_thing(scene.world, beside_downed, {3, 8}, ThingPlaceMode::Near));
  CHECK_EQ(beside_downed.position, Cell(4, 8));

  Thing& in_doorway = make_stack(scene, "Yayo", 1);
  CHECK(try_place_thing(scene.world, in_doorway, {10, 3}, ThingPlaceMode::Near));
  CHECK_EQ(in_doorway.position, Cell(10, 3));

  // (10, 10) and (11, 10) hold oaks (Okay); (10, 11), offset (0, 1), is Perfect.
  Thing& beside_oaks = make_stack(scene, "Yayo", 1);
  CHECK(try_place_thing(scene.world, beside_oaks, {10, 10}, ThingPlaceMode::Near));
  CHECK_EQ(beside_oaks.position, Cell(10, 11));

  Thing& on_grass = make_stack(scene, "Yayo", 1);
  CHECK(try_place_thing(scene.world, on_grass, {15, 15}, ThingPlaceMode::Near));
  CHECK_EQ(on_grass.position, Cell(15, 15));
}

TEST_CASE("GenPlace: from a sealed cell the drop lands outside, Awful, on the first cell of the radius 3 pass") {
  // (5, 5) holds steel and is walled in on all eight sides. The first pass
  // finds the centre full and the walls unwalkable, so the best is
  // Unusable; in the radius 3 pass every open cell lies in another room and
  // Reachability.CanReach(PassDoors) fails, so each is Awful, and the first,
  // (7, 5) at offset (2, 0), stays the best through the last pass.
  Scene scene({12, 12});
  scene.spawn_new("Steel", {5, 5});
  for (const Cell offset : gen_adj::kAdjacentCells) scene.spawn_building("Wall", Cell(5, 5) + offset, nullptr, "Steel");
  scene.map->finalize_init();
  Thing& juice = make_stack(scene, "GoJuice", 1);
  CHECK(try_place_thing(scene.world, juice, {5, 5}, ThingPlaceMode::Near));
  CHECK_EQ(juice.position, Cell(7, 5));
}

TEST_CASE("GenPlace: with no usable spot nothing is placed and the thing stays where it was") {
  // A 3 by 3 map with steel on every cell: each cell is full and no steel
  // takes go-juice, every other cell within 12.9 is off the map, so
  // TryFindPlaceSpotNear fails and TryPlaceThing returns false, as the game
  // does (GenDrop.TryDropSpawn too).
  Scene scene({3, 3});
  for (int x = 0; x < 3; ++x) {
    for (int z = 0; z < 3; ++z) scene.spawn_new("Steel", {x, z});
  }
  scene.map->finalize_init();
  Thing& juice = make_stack(scene, "GoJuice", 1);
  CHECK(!try_place_thing(scene.world, juice, {1, 1}, ThingPlaceMode::Near));
  CHECK(!try_drop_spawn(scene.world, juice, {1, 1}, ThingPlaceMode::Near));
  CHECK(!juice.spawned);
  CHECK(!juice.destroyed);
  CHECK_EQ(juice.stack_count, 1);
  for (int x = 0; x < 3; ++x) {
    for (int z = 0; z < 3; ++z) CHECK_EQ(cell_contents(scene, {x, z}), "Steel x1");
  }
}

TEST_CASE("GenPlace: Direct merges into the cell's largest stacks first and spawns the rest within the item room") {
  // TryPlaceDirect sorts the cell's things by stack count, largest first,
  // and offers the thing to each stack that can take it. A one-item cell
  // with a full stack of the def has no room left: nothing is placed.
  Scene scene({8, 8});
  Thing& full = scene.spawn_new("Steel", {2, 2});
  full.stack_count = 75;
  Thing& part = scene.spawn_new("Steel", {4, 4});
  part.stack_count = 70;
  scene.map->finalize_init();
  Thing& steel = make_stack(scene, "Steel", 10);
  CHECK(!try_place_thing(scene.world, steel, {2, 2}, ThingPlaceMode::Direct));
  CHECK(!steel.spawned);
  // 5 of 10 fit into the 70; the cell has no item room for the other 5.
  CHECK(!try_place_thing(scene.world, steel, {4, 4}, ThingPlaceMode::Direct));
  CHECK_EQ(part.stack_count, 75);
  CHECK_EQ(steel.stack_count, 5);
  // An empty cell takes it whole.
  CHECK(try_place_thing(scene.world, steel, {6, 6}, ThingPlaceMode::Direct));
  CHECK_EQ(steel.position, Cell(6, 6));
}

TEST_CASE("GenPlace: a stack over its limit spawns stackLimit pieces while the cell has item room") {
  // SplitAndSpawnOneStackOnCell: 80 steel (limit 75) at an empty cell splits
  // 75 off and spawns them (Thing.SplitOff, the next id); the cell's one item
  // room is used, so TryPlaceDirect fails and Near looks again: (6, 5) takes
  // the 5 left.
  Scene scene({12, 12});
  scene.map->finalize_init();
  Thing& steel = make_stack(scene, "Steel", 80);
  const ThingId next = static_cast<ThingId>(scene.world.things().size());
  CHECK(try_place_thing(scene.world, steel, {5, 5}, ThingPlaceMode::Near));
  const Thing* piece = scene.world.find(next);
  REQUIRE(piece != nullptr);
  CHECK_EQ(piece->position, Cell(5, 5));
  CHECK_EQ(piece->stack_count, 75);
  CHECK_EQ(steel.position, Cell(6, 5));
  CHECK_EQ(steel.stack_count, 5);
}

TEST_CASE("GenSpawn.Spawn moves a full cell's item aside off the new item's cells, or destroys it with no spot") {
  // GenSpawn.Spawn of an item into a full cell despawns the cell's first
  // other item and places it with GenPlace.TryPlaceThing (Near) under a
  // validator that refuses the new thing's cells, else destroys it.
  //
  // A 3 by 3 map with a granite chunk on every cell: go-juice spawned on
  // (1, 1) lifts that cell's chunk; its own cell is refused, every other one
  // holds a chunk (one item allowed, and a chunk stacks with nothing), and
  // the rest of the 12.9 radius is off the map, so no spot takes it and it
  // is destroyed.
  Scene scene({3, 3});
  std::vector<Thing*> chunks;
  for (int x = 0; x < 3; ++x) {
    for (int z = 0; z < 3; ++z) chunks.push_back(&scene.spawn_new("ChunkGranite", {x, z}));
  }
  scene.map->finalize_init();
  Thing& centre_chunk = *chunks[4];
  REQUIRE(centre_chunk.position == Cell(1, 1));
  Thing& juice = make_stack(scene, "GoJuice", 1);
  spawn(scene.world, juice, {1, 1});
  CHECK(centre_chunk.destroyed);
  CHECK_EQ(cell_contents(scene, {1, 1}), "GoJuice x1");

  // Direct placement of a one-per-stack item into a full cell spawns it
  // regardless (TryPlaceDirect gives it room for one), and the spawn moves
  // the cell's item aside: the revolver takes (0, 0), the chunk there finds
  // no free cell either and is destroyed.
  Thing& revolver = scene.make("Gun_Revolver");
  CHECK(try_place_thing(scene.world, revolver, {0, 0}, ThingPlaceMode::Direct));
  CHECK_EQ(revolver.position, Cell(0, 0));
  CHECK(chunks[0]->destroyed);
}

TEST_CASE("GenDrop: a destroyOnDrop thing is destroyed, a drop off the map throws") {
  Scene scene({8, 8});
  scene.map->finalize_init();
  // Gun_Needle sets destroyOnDrop.
  Thing& needle = scene.make("Gun_Needle");
  CHECK(try_drop_spawn(scene.world, needle, {3, 3}, ThingPlaceMode::Near));
  CHECK(needle.destroyed);
  CHECK(scene.map->thing_grid().things_list_at({3, 3}).empty());
  CHECK_THROWS_AS(try_drop_spawn(scene.world, scene.make("Steel"), {8, 3}, ThingPlaceMode::Near), std::out_of_range);
}

TEST_CASE("GenPlace refuses buildings, whose spots the game ranks with construction rules") {
  Scene scene({8, 8});
  scene.map->finalize_init();
  CHECK_THROWS_AS(try_place_thing(scene.world, scene.make("Wall", "Steel"), {3, 3}, ThingPlaceMode::Near),
                  std::logic_error);
}

TEST_CASE("can_stack_with, try_absorb_stack and split_off follow Thing's stack rules") {
  Scene scene({8, 8});
  Thing& juice = make_stack(scene, "GoJuice", 4);
  Thing& other_juice = make_stack(scene, "GoJuice", 1);
  Thing& yayo = make_stack(scene, "Yayo", 1);
  // Thing.CanStackWith: same def and stuff, an item, both alive.
  CHECK(can_stack_with(juice, other_juice));
  CHECK(!can_stack_with(juice, yayo));
  Thing& oak_log = scene.make("WoodLog");
  CHECK(!can_stack_with(oak_log, juice));
  CHECK(!can_stack_with(juice, oak_log));
  // CompQuality.AllowStackWith: the same quality.
  Thing& belt = scene.make("Apparel_ShieldBelt");
  Thing& other_belt = scene.make("Apparel_ShieldBelt");
  CHECK(can_stack_with(belt, other_belt));
  other_belt.quality = QualityCategory::Good;
  CHECK(!can_stack_with(belt, other_belt));
  // Book.CanStackWith: never.
  CHECK(!can_stack_with(scene.make("Novel"), scene.make("Novel")));
  // CompIngredients: sim meals share empty ingredients (FoodKind.Any), so
  // dropped raider meals stack cleanly without throwing.
  Thing& meal1 = make_stack(scene, "MealSimple", 1);
  Thing& meal2 = make_stack(scene, "MealSimple", 2);
  CHECK(can_stack_with(meal1, meal2));
  CHECK(try_place_thing(scene.world, meal1, {2, 2}, ThingPlaceMode::Near));
  CHECK(try_place_thing(scene.world, meal2, {2, 2}, ThingPlaceMode::Near));
  CHECK_EQ(meal1.stack_count, 3);
  CHECK(meal2.destroyed);
  // CompArt.AllowStackWith (the revolver's CompArt comes before its
  // CompQuality): refused while the thing's own art is set up, whatever the
  // other's is.
  Thing& revolver = scene.make("Gun_Revolver");
  Thing& other_revolver = scene.make("Gun_Revolver");
  CHECK(can_stack_with(revolver, other_revolver));
  revolver.art_active = true;
  CHECK(!can_stack_with(revolver, other_revolver));
  CHECK(can_stack_with(other_revolver, revolver));
  // A pawn is no item.
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, {1, 1});
  CHECK(!can_stack_with(pawn, juice));

  // Thing.SplitOff below the stack: a new thing with the next id, the count
  // and the hit points.
  juice.hit_points = 30;
  const ThingId next = static_cast<ThingId>(scene.world.things().size());
  Thing& piece = split_off(scene.world, juice, 1);
  CHECK_EQ(piece.id, next);
  CHECK_EQ(piece.stack_count, 1);
  CHECK_EQ(piece.hit_points, 30);
  CHECK_EQ(juice.stack_count, 3);
  CHECK_THROWS_AS(split_off(scene.world, juice, 0), std::invalid_argument);
  CHECK_THROWS_AS(split_off(scene.world, juice, 4), std::logic_error);
  // The whole stack is the thing itself, out of its holder.
  pawn.inventory.push_back(&juice);
  juice.holder = &pawn;
  CHECK(&split_off(scene.world, juice, 3) == &juice);
  CHECK(pawn.inventory.empty());
  CHECK(juice.holder == nullptr);

  // Thing.TryAbsorbStack: without the stack limit all of it; the absorbed
  // thing is destroyed. Hit points ceil((30 * 3 + 50 * 1) / 4) = 35.
  CHECK(try_absorb_stack(scene.world, juice, other_juice, false));
  CHECK_EQ(juice.stack_count, 4);
  CHECK_EQ(juice.hit_points, 35);
  CHECK(other_juice.destroyed);
  CHECK(!try_absorb_stack(scene.world, juice, yayo, true));
  CHECK_EQ(yayo.stack_count, 1);
}

TEST_CASE("set_quality_outsider sets up a weapon's art from its minQualityForArtistic") {
  Scene scene({8, 8});
  Rand rand(scene.world.seed(), RngStreamKey{0, 0, rng_purpose::kWorld, 0});
  // Gun_Revolver: CompQuality, and CompArt with minQualityForArtistic
  // Excellent. A made revolver is Normal, its art not set up.
  Thing& revolver = scene.make("Gun_Revolver");
  REQUIRE(revolver.def->comp_properties<CompProperties_Art>() != nullptr);
  CHECK_EQ(revolver.def->comp_properties<CompProperties_Art>()->min_quality_for_artistic, QualityCategory::Excellent);
  CHECK(revolver.quality == QualityCategory::Normal);
  CHECK(!revolver.art_active);
  // CompArt.CanShowArt refuses Good: no tale, no draw.
  set_quality_outsider(revolver, QualityCategory::Good, rand);
  CHECK(revolver.quality == QualityCategory::Good);
  CHECK(!revolver.art_active);
  CHECK_EQ(rand.draws(), 0u);
  // Excellent sets it up with TaleReference.Taleless, whose seed is one
  // Rand.Range(0, int.MaxValue).
  set_quality_outsider(revolver, QualityCategory::Excellent, rand);
  CHECK(revolver.art_active);
  CHECK_EQ(rand.draws(), 1u);
  // Art set up stays so (CompArt.InitializeArtInternal returns at once).
  set_quality_outsider(revolver, QualityCategory::Poor, rand);
  CHECK(revolver.quality == QualityCategory::Poor);
  CHECK(revolver.art_active);
  CHECK_EQ(rand.draws(), 1u);
  // A thing without CompQuality has no quality to set.
  CHECK_THROWS_AS(set_quality_outsider(scene.make("WoodLog"), QualityCategory::Good, rand), std::logic_error);
}

TEST_CASE("GenPlace: a shelf takes what its storage settings allow, and a chunk lands beside it") {
  Scene scene({20, 20});
  // ShelfSmall: Building_Storage, one cell, three items a cell. Its default
  // settings allow foods, manufactured things, raw resources, items, weapons,
  // apparel and body parts; its fixed ones everything but chunks, plants and
  // buildings (Buildings_Furniture.xml's StorageShelfBase).
  scene.spawn_building("ShelfSmall", {5, 5}, nullptr, "WoodLog");
  scene.map->finalize_init();
  Thing& pistol = scene.make("Gun_Autopistol");
  CHECK(try_place_thing(scene.world, pistol, {5, 5}, ThingPlaceMode::Near));
  CHECK_EQ(pistol.position, Cell(5, 5));
  Thing& medicine = make_stack(scene, "MedicineIndustrial", 2);
  CHECK(try_place_thing(scene.world, medicine, {5, 5}, ThingPlaceMode::Near));
  CHECK_EQ(medicine.position, Cell(5, 5));
  // IHaulDestination.Accepts refuses the slag chunk (Chunks): the shelf's
  // cell is Unusable for it, and the first Perfect neighbour, (6, 5), takes it.
  Thing& slag = scene.make("ChunkSlagSteel");
  CHECK(try_place_thing(scene.world, slag, {5, 5}, ThingPlaceMode::Near));
  CHECK_EQ(slag.position, Cell(6, 5));
}

TEST_CASE("GenPlace: a bookcase rejects a weapon dropped on its cell") {
  Scene scene({20, 20});
  scene.spawn_building("BookcaseSmall", {5, 5}, nullptr, "WoodLog");
  scene.map->finalize_init();
  Thing& pistol = scene.make("Gun_Autopistol");
  CHECK(try_place_thing(scene.world, pistol, {5, 5}, ThingPlaceMode::Near));
  CHECK_EQ(pistol.position, Cell(6, 5));
}
