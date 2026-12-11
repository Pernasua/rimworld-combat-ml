// ThingMaker.MakeThing, GenSpawn.Spawn and the DeSpawn, Destroy and Kill
// chains (world/thing_lifecycle.hpp) on vanilla defs.

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/rng_purposes.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::ids;
using rwsim::world_test::Scene;
using rwsim::world_test::thing_def;

namespace {

std::string joined(const std::vector<std::string>& events) {
  std::string text;
  for (const std::string& event : events) text += (text.empty() ? "" : " | ") + event;
  return text;
}

// Corpse defs come from ThingDefGenerator_Corpses at load time, so the pack
// has none.
ThingDef corpse_def() {
  ThingDef def;
  def.def_name = "TestCorpse";
  def.thing_class = "Corpse";
  def.category = ThingCategory::Item;
  def.use_hit_points = false;
  return def;
}

}  // namespace

TEST_CASE("make_thing picks the C++ type from the thingClass family and gives doors their state") {
  const ThingDef corpse = corpse_def();
  Scene scene;
  CHECK(as_pawn(make_thing(scene.world, thing_def("Human"))) != nullptr);
  CHECK(as_building(scene.make("Wall", "Steel")) != nullptr);
  CHECK(scene.make("Steel").kind == ThingKind::Item);
  CHECK(scene.make("Gun_Revolver").kind == ThingKind::Item);
  CHECK(scene.make("Fire").kind == ThingKind::Fire);
  CHECK(as_fire(scene.make("Fire")) != nullptr);
  CHECK(as_explosion(scene.make("Explosion")) != nullptr);
  // ThingWithComps.InitializeComps gives a CompExplosive its state.
  CHECK(scene.make("Chemfuel").explosive.has_value());
  CHECK(!scene.make("Steel").explosive.has_value());
  CHECK(scene.make("Plant_Grass").kind == ThingKind::Plant);
  CHECK(scene.make("Bullet_Revolver").kind == ThingKind::Projectile);
  CHECK(as_projectile(scene.make("Bullet_Revolver")) != nullptr);
  CHECK(make_thing(scene.world, &corpse).kind == ThingKind::Corpse);
  CHECK(as_building(scene.make("Door", "Steel"))->door.has_value());
  CHECK(!as_building(scene.make("Sandbags", "Cloth"))->door.has_value());
  // ThingMaker gives every new thing the next id.
  const Thing& next = scene.make("Steel");
  CHECK_EQ(next.id, static_cast<ThingId>(scene.world.things().size()) - 1);
  CHECK(scene.world.find(next.id) == &next);
}

TEST_CASE("make_thing sets hit points from MaxHitPoints without a draw when startingHpRange is one") {
  Scene scene;
  scene.stats.factor = 1.5f;
  // Wall: MaxHitPoints 300 times the fake stuff factor 1.5 is 450, and the
  // default startingHpRange 1~1 gives Clamp01(1) = 1: RoundToInt(450 * 1) = 450.
  Thing& wall = scene.make("Wall", "Steel");
  CHECK_EQ(wall.hit_points, 450);
  CHECK_EQ(scene.stats.calls, 1);
  // Steel does not use hit points, so it never asks for MaxHitPoints.
  scene.make("Steel");
  CHECK_EQ(scene.stats.calls, 1);
}

TEST_CASE("make_thing draws startingHpRange from the thing's kWorldStartingHitPoints stream") {
  Scene scene;
  // AncientConcreteBarrier: MaxHitPoints 500, startingHpRange 0.5~1.3. A draw
  // of 1 or more clamps to 1 (probability 0.3 / 0.8 = 0.375), so of ten
  // barriers some start at 500 and some below it, never below 250.
  int at_max = 0;
  for (int i = 0; i < 10; ++i) {
    const Thing& barrier = scene.make("AncientConcreteBarrier");
    Rand rand = scene.world.rand(rng_purpose::kWorldStartingHitPoints, barrier.id);
    const float fraction = mathf::clamp01(rand.range(0.5f, 1.3f));
    CHECK_EQ(barrier.hit_points, mathf::round_to_int(500.0f * fraction));
    CHECK(barrier.hit_points >= 250 && barrier.hit_points <= 500);
    if (barrier.hit_points == 500) ++at_max;
  }
  CHECK(at_max > 0);
  CHECK(at_max < 10);
}

TEST_CASE("make_thing gives a CompQuality thing Normal quality after its hit points") {
  Scene scene;
  const Thing& revolver = scene.make("Gun_Revolver");
  CHECK(revolver.quality == QualityCategory::Normal);
  CHECK_EQ(revolver.hit_points, 100);
  // Thing.PostMake reads MaxHitPoints before ThingWithComps.InitializeComps
  // makes the CompQuality.
  CHECK(!scene.stats.saw_quality);
  CHECK(!scene.make("Steel").quality.has_value());
}

TEST_CASE("make_thing powers CompPowerTrader buildings, fuels CompRefuelable ones and leaves CompMannable unmanned") {
  Scene scene;
  // GetComp<CompPowerTrader> finds CompPowerTrader and the CompPowerPlant
  // family; CompPowerBattery and CompPowerTransmitter derive from CompPower. A
  // powered net turns on what FlickUtility.WantsToBeOn, which CompLightball
  // denies outside a ritual.
  const Building& turret = *as_building(scene.make("Turret_MiniTurret", "Steel"));
  CHECK(turret.power_on == std::optional<bool>(true));
  CHECK(as_building(scene.make("Autodoor", "Steel"))->power_on == std::optional<bool>(true));
  CHECK(as_building(scene.make("WoodFiredGenerator"))->power_on == std::optional<bool>(true));
  CHECK(as_building(scene.make("SolarGenerator"))->power_on == std::optional<bool>(true));
  CHECK(as_building(scene.make("LightBall"))->power_on == std::optional<bool>(false));
  CHECK(!as_building(scene.make("Battery"))->power_on.has_value());
  CHECK(!as_building(scene.make("PowerConduit"))->power_on.has_value());
  CHECK(!as_building(scene.make("Door", "Steel"))->power_on.has_value());
  // CompRefuelable.Initialize: fuelCapacity * initialFuelPercent, 60 * 1 shots
  // until the mini-turret's barrel change, 20 * 1 for the torch lamp and 75 * 0
  // for the wood-fired generator.
  CHECK(turret.fuel == std::optional<float>(60.0f));
  CHECK(as_building(scene.make("TorchLamp"))->fuel == std::optional<float>(20.0f));
  CHECK(as_building(scene.make("WoodFiredGenerator"))->fuel == std::optional<float>(0.0f));
  CHECK(!as_building(scene.make("StandingLamp"))->fuel.has_value());
  // CompMannable.lastManTick starts at -1 with no pawn.
  const Building& mortar = *as_building(scene.make("Turret_Mortar", "Steel"));
  CHECK(!mortar.power_on.has_value());
  REQUIRE(mortar.mannable.has_value());
  CHECK_EQ(mortar.mannable->last_man_tick, -1);
  CHECK_EQ(mortar.mannable->last_man_pawn, kNoThing);
  CHECK(!turret.mannable.has_value());
}

TEST_CASE("make_thing makes a turret's gun right after it and gives CompStunnable buildings a stunner") {
  Scene scene;
  // Building_TurretGun.PostMake: the burst cooldown starts at turretInitialCooldownTime in ticks (0 for the
  // mini-turret, 120 s for the mechanoid auto-mortar), then MakeGun makes the turretGunDef with the next id.
  const Building& turret = *as_building(scene.make("Turret_MiniTurret", "Steel"));
  REQUIRE(turret.turret.has_value());
  REQUIRE(turret.turret->gun != nullptr);
  CHECK_EQ(turret.turret->gun->def->def_name, "Gun_MiniTurret");
  CHECK_EQ(turret.turret->gun->id, turret.id + 1);
  CHECK_EQ(turret.turret->burst_cooldown_ticks_left, 0);
  CHECK(turret.turret->verbs.empty());
  // The next thing made follows the gun.
  CHECK_EQ(scene.make("Steel").id, turret.id + 2);
  CHECK_EQ(as_building(scene.make("Turret_AutoMortar"))->turret->burst_cooldown_ticks_left, 7200);
  CHECK(!as_building(scene.make("Door", "Steel"))->turret.has_value());
  // CompStunnable.Initialize: an unstunned StunHandler for the turrets and the power buildings that carry the comp.
  REQUIRE(turret.stunner.has_value());
  CHECK_EQ(turret.stunner->stun_ticks_left, 0);
  CHECK(as_building(scene.make("Battery"))->stunner.has_value());
  CHECK(!as_building(scene.make("Door", "Steel"))->stunner.has_value());
}

TEST_CASE("make_thing rejects a missing def, a wrong stuff and a missing StatSource") {
  Scene scene;
  CHECK_THROWS_AS(make_thing(scene.world, nullptr), std::invalid_argument);
  // Wall is madeFromStuff; Gun_Revolver is not; Human is no stuff.
  CHECK_THROWS_AS(scene.make("Wall"), std::logic_error);
  CHECK_THROWS_AS(scene.make("Gun_Revolver", "Steel"), std::logic_error);
  CHECK_THROWS_AS(make_thing(scene.world, thing_def("Wall"), thing_def("Human")), std::logic_error);
  scene.world.stats = nullptr;
  CHECK_THROWS_AS(scene.make("Wall", "Steel"), std::logic_error);
  scene.make("Steel");
}

TEST_CASE("spawn and despawn run the hooks in the C# order around the grid and MapPawns updates") {
  Scene scene;
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, {3, 3});
  const std::string p = std::to_string(pawn.id);
  // Thing.SpawnSetup ends with MapEvents.Notify_ThingSpawned; Pawn.SpawnSetup
  // registers the pawn in MapPawns after its base.
  CHECK_EQ(joined(scene.listener.events), "thing_spawned " + p + " in grid | pawn_spawned " + p + " listed");
  scene.listener.events.clear();
  despawn(scene.world, pawn);
  // Pawn.DeSpawn: StopAll, then Thing.DeSpawn, then the pather and the rest
  // before MapPawns.DeRegisterPawn.
  CHECK_EQ(joined(scene.listener.events), "pawn_despawning " + p + " listed | thing_despawned " + p +
                                              " off grid | pawn_despawned " + p + " listed");
  CHECK(!pawn.spawned);
  CHECK(pawn.map == nullptr);
  CHECK(scene.map->map_pawns().all_pawns_spawned().empty());

  scene.listener.events.clear();
  Thing& steel = scene.spawn_new("Steel", {4, 4});
  const std::string s = std::to_string(steel.id);
  CHECK_EQ(joined(scene.listener.events), "thing_spawned " + s + " in grid");
  CHECK(steel.spawned);
  CHECK(steel.map == scene.map);
  CHECK_EQ(steel.spawned_tick, 0);
  CHECK_EQ(steel.despawned_tick, -1);
  scene.world.set_tick(40);
  despawn(scene.world, steel);
  CHECK_EQ(steel.spawned_tick, -1);
  CHECK_EQ(steel.despawned_tick, 40);
}

TEST_CASE("spawn wipes what the new thing displaces in every cell it occupies, before its own setup") {
  Scene scene;
  // GenSpawn.SpawningWipes(Wall, Steel): an impassable thing without a surface
  // wipes an item. (Wall, Plant_Grass): a wall blocks planting (FillCategory
  // Full). (Wall, Sandbags): an edifice wipes an edifice.
  Thing& steel = scene.spawn_new("Steel", {1, 1});
  Thing& grass = scene.spawn_new("Plant_Grass", {2, 1});
  Thing& sandbags = scene.spawn_new("Sandbags", {3, 1}, nullptr, "Cloth");
  scene.listener.events.clear();
  Thing& wall = scene.spawn_new("Wall", {1, 1}, scene.colony, "Steel");
  CHECK_EQ(joined(scene.listener.events), "thing_despawned " + std::to_string(steel.id) + " off grid | thing_spawned " +
                                              std::to_string(wall.id) + " in grid");
  CHECK(steel.destroyed);
  CHECK_EQ(steel.stack_count, 0);
  CHECK_EQ(ids(scene.map->thing_grid().things_at({1, 1})), ids({&wall}));
  scene.spawn_new("Wall", {2, 1}, scene.colony, "Steel");
  CHECK(grass.destroyed);
  scene.spawn_new("Wall", {3, 1}, scene.colony, "Steel");
  CHECK(sandbags.destroyed);
  CHECK(scene.map->lister_buildings().all_buildings_non_colonist().empty());

  // ShipChunk, size (2, 2), at (5, 5) facing north covers x 5..6, z 5..6: the
  // sandbags in its far corner go, the ones next to it stay.
  Thing& inside = scene.spawn_new("Sandbags", {6, 6}, nullptr, "Cloth");
  Thing& outside = scene.spawn_new("Sandbags", {7, 6}, nullptr, "Cloth");
  Thing& chunk = scene.spawn_new("ShipChunk", {5, 5});
  CHECK(inside.destroyed);
  CHECK(!outside.destroyed);
  CHECK(scene.map->edifice_grid()[Cell(6, 6)] == &chunk);
  // Sandbags let a thing through, so they do not wipe the steel under them.
  Thing& under = scene.spawn_new("Steel", {9, 9});
  scene.spawn_new("Sandbags", {9, 9}, nullptr, "Cloth");
  CHECK(!under.destroyed);
}

TEST_CASE("spawn rotates a randomizeRotationOnSpawn thing from its kWorldSpawnRotation stream") {
  Scene scene;
  // ChunkGranite has randomizeRotationOnSpawn: Rot4.Random is
  // Rand.RangeInclusive(0, 3), whatever rotation the caller passes.
  int turned = 0;
  for (int i = 0; i < 8; ++i) {
    Thing& chunk = scene.spawn_new("ChunkGranite", {i, 2}, nullptr, {}, Rot4::north());
    Rand rand = scene.world.rand(rng_purpose::kWorldSpawnRotation, chunk.id);
    CHECK_EQ(chunk.rotation.as_int(), rand.range_inclusive(0, 3));
    if (chunk.rotation.as_int() != Rot4::north().as_int()) ++turned;
  }
  CHECK(turned > 0);
  // Without the flag the caller's rotation stands.
  CHECK_EQ(scene.spawn_new("Steel", {1, 5}, nullptr, {}, Rot4::west()).rotation.as_int(), Rot4::west().as_int());
}

TEST_CASE("spawn takes a thing out of the pawn tracker that holds it") {
  const ThingDef corpse = corpse_def();
  Scene scene;
  Pawn& carrier = scene.spawn_pawn("Colonist", scene.colony, {1, 1});
  Thing& gun = scene.make("Gun_Revolver");
  carrier.equipment.push_back(&gun);
  gun.holder = &carrier;
  Thing& steel = scene.make("Steel");
  carrier.carried = &steel;
  steel.holder = &carrier;
  spawn(scene.world, gun, {2, 1});
  spawn(scene.world, steel, {3, 1});
  CHECK(carrier.equipment.empty());
  CHECK(carrier.carried == nullptr);
  CHECK(gun.holder == nullptr);
  CHECK(steel.holder == nullptr);

  // Holders other than a pawn's trackers are deferred.
  Thing& held = scene.make("Steel");
  held.holder = &make_thing(scene.world, &corpse);
  CHECK_THROWS_AS(spawn(scene.world, held, {4, 1}), std::logic_error);
}

TEST_CASE("spawn rejects what GenSpawn.Spawn and SpawnSetup log as errors") {
  Scene scene;
  Thing& steel = scene.spawn_new("Steel", {1, 1});
  CHECK_THROWS_AS(spawn(scene.world, steel, {2, 2}), std::logic_error);
  CHECK_THROWS_AS(spawn(scene.world, scene.make("Steel"), {20, 0}), std::out_of_range);
  CHECK_THROWS_AS(spawn(scene.world, scene.make("Steel"), {-1, 3}), std::out_of_range);
  // Table2x4c facing north at (0, 0) covers z -1..2.
  CHECK_THROWS_AS(spawn(scene.world, scene.make("Table2x4c", "WoodLog"), {0, 0}), std::out_of_range);
  // A second item in a cell without a shelf moves the first one aside: it
  // leaves (1, 1) and GenPlace.TryPlaceThing (Near) puts it on the first
  // pattern cell off the new item's cell, (2, 1) at offset (1, 0).
  Thing& second = scene.make("Steel");
  spawn(scene.world, second, {1, 1});
  CHECK_EQ(second.position, Cell(1, 1));
  CHECK(steel.spawned);
  CHECK_EQ(steel.position, Cell(2, 1));
  CHECK_THROWS_AS(spawn(scene.world, scene.make("Steel"), {5, 5}, Rot4::north(), WipeMode::FullRefund),
                  std::logic_error);
  Thing& empty_stack = scene.make("Steel");
  empty_stack.stack_count = 0;
  CHECK_THROWS_AS(spawn(scene.world, empty_stack, {7, 7}), std::logic_error);
  Thing& big_stack = scene.make("Steel");
  big_stack.stack_count = 76;  // stackLimit 75
  CHECK_THROWS_AS(spawn(scene.world, big_stack, {7, 7}), std::logic_error);
  Pawn& nobody = *as_pawn(make_thing(scene.world, thing_def("Human")));
  CHECK_THROWS_AS(spawn(scene.world, nobody, {8, 8}), std::logic_error);
  Pawn& dead = scene.make_pawn("Colonist", scene.colony);
  dead.health.state = PawnHealthState::Dead;
  CHECK_THROWS_AS(spawn(scene.world, dead, {8, 8}), std::logic_error);
  Thing& gone = scene.make("Steel");
  destroy(scene.world, gone);
  CHECK_THROWS_AS(spawn(scene.world, gone, {8, 8}), std::logic_error);
  // None of the failed spawns left a trace at (7, 7) or (8, 8).
  CHECK(scene.map->thing_grid().things_at({7, 7}).empty());
  CHECK(scene.map->thing_grid().things_at({8, 8}).empty());
}

TEST_CASE("an impassable spawn moves each pawn under it to the nearest cell it can occupy and ends its job") {
  // GenSpawn.Spawn's last step: Pawn_PathFollower.TryRecoverFromUnwalkablePosition
  // (error: false) for every pawn on the new thing's cells. The pawn takes
  // the first cell of GenRadial.RadialPattern around it that it can occupy;
  // a wall already on the first ring cell makes it skip to the next.
  Scene scene;
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, {6, 6});
  const Cell first = Cell(6, 6) + gen_radial::radial_pattern()[1];
  const Cell second = Cell(6, 6) + gen_radial::radial_pattern()[2];
  scene.spawn_new("Wall", first, nullptr, "Steel");
  scene.listener.events.clear();
  Thing& wall = scene.spawn_new("Wall", {6, 6}, nullptr, "Steel");
  CHECK(wall.spawned);
  CHECK(pawn.position == second);
  CHECK(scene.map->thing_grid().things_list_at(second).front() == &pawn);
  // Pawn.Notify_Teleported: the pather stops and the job ends (the hook).
  CHECK(pawn.pather.next_cell == second);
  CHECK(!pawn.pather.moving);
  CHECK_EQ(joined(scene.listener.events), "thing_spawned " + std::to_string(wall.id) + " in grid | pawn_teleported " +
                                              std::to_string(pawn.id) + " listed");

  // With no cell to stand on anywhere around, the pawn is destroyed.
  Scene boxed({3, 3});
  Pawn& trapped = boxed.spawn_pawn("Colonist", boxed.colony, {1, 1});
  for (const Cell offset : gen_adj::kAdjacentCells) boxed.spawn_new("Wall", Cell(1, 1) + offset, nullptr, "Steel");
  boxed.spawn_new("Wall", {1, 1}, nullptr, "Steel");
  CHECK(trapped.destroyed);
  CHECK(!trapped.spawned);
}

TEST_CASE("destroy despawns, leaves the holder and zeroes the stack of a non-pawn") {
  Scene scene;
  Building& wall = scene.spawn_building("Wall", {2, 2}, scene.colony, "Steel");
  scene.listener.events.clear();
  destroy(scene.world, wall);
  CHECK_EQ(joined(scene.listener.events), "thing_despawned " + std::to_string(wall.id) + " off grid");
  CHECK(wall.destroyed);
  CHECK(!wall.spawned);
  CHECK_EQ(wall.stack_count, 0);
  CHECK(scene.map->edifice_grid()[Cell(2, 2)] == nullptr);
  CHECK(scene.map->lister_buildings().all_buildings_colonist().empty());
  CHECK_THROWS_AS(destroy(scene.world, wall), std::logic_error);
  CHECK_THROWS_AS(despawn(scene.world, wall), std::logic_error);
  CHECK_THROWS_AS(despawn(scene.world, scene.make("Steel")), std::logic_error);

  Pawn& carrier = scene.spawn_pawn("Colonist", scene.colony, {1, 1});
  Thing& meal = scene.make("MealSimple");
  carrier.inventory.push_back(&meal);
  meal.holder = &carrier;
  destroy(scene.world, meal);
  CHECK(carrier.inventory.empty());
  CHECK(meal.holder == nullptr);

  // SteamGeyser is not destroyable.
  CHECK_THROWS_AS(destroy(scene.world, scene.make("SteamGeyser")), std::logic_error);
}

namespace {

// Records the comp hooks of ThingWithComps.DeSpawn and Destroy with the thing
// state they see.
struct CompHookListener : world_test::RecordingListener {
  void thing_comps_post_despawn(World& world, Thing& thing, DestroyMode mode) override {
    events.push_back("comps_post_despawn " + std::to_string(thing.id) + " " + enum_name(mode) +
                     (thing.spawned ? " spawned" : " unspawned"));
  }
  void thing_comps_post_destroy(World& world, Thing& thing, DestroyMode mode) override {
    events.push_back("comps_post_destroy " + std::to_string(thing.id) + " " + enum_name(mode) +
                     (thing.destroyed ? " destroyed" : " alive") + " stack " + std::to_string(thing.stack_count));
  }
};

}  // namespace

TEST_CASE("a ThingWithComps' despawn and destroy call the comp hooks after the base steps; a plain Thing does not") {
  Scene scene;
  CompHookListener listener;
  scene.world.listener = &listener;
  Building& wall = scene.spawn_building("Wall", {2, 2}, scene.colony, "Steel");
  Thing& explosion = scene.spawn_new("Explosion", {4, 4});
  listener.events.clear();
  kill(scene.world, wall);
  const std::string w = std::to_string(wall.id);
  // Thing.DeSpawn's last hook, then ThingWithComps.DeSpawn's comps;
  // ThingWithComps.Destroy's comps once Thing.Destroy is done.
  CHECK_EQ(joined(listener.events), "thing_despawned " + w + " off grid | comps_post_despawn " + w +
                                        " KillFinalize unspawned | comps_post_destroy " + w +
                                        " KillFinalize destroyed stack 0");
  listener.events.clear();
  destroy(scene.world, explosion);
  CHECK_EQ(joined(listener.events), "thing_despawned " + std::to_string(explosion.id) + " off grid");
}

TEST_CASE("destroying a pawn other than by KillFinalize destroys its gear; a corpse keeps its pawn") {
  const ThingDef corpse_type = corpse_def();
  Scene scene;
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, {1, 1});
  Thing& gun = scene.make("Gun_Revolver");
  Thing& meal = scene.make("MealSimple");
  Thing& duster = scene.make("Apparel_Duster", "Cloth");
  pawn.equipment.push_back(&gun);
  pawn.inventory.push_back(&meal);
  pawn.apparel.push_back(&duster);
  for (Thing* gear : {&gun, &meal, &duster}) gear->holder = &pawn;
  CHECK_THROWS_AS(destroy(scene.world, pawn, DestroyMode::Deconstruct), std::logic_error);
  destroy(scene.world, pawn);
  CHECK(pawn.destroyed);
  CHECK_EQ(pawn.stack_count, 1);
  CHECK(gun.destroyed && meal.destroyed && duster.destroyed);
  CHECK(pawn.equipment.empty() && pawn.inventory.empty() && pawn.apparel.empty());
  CHECK(scene.map->map_pawns().all_pawns_spawned().empty());

  // Pawn.Kill finalizes with KillFinalize after the equipment tracker has
  // dropped what it drops, so destroy leaves the rest with the pawn.
  Pawn& victim = scene.spawn_pawn("Pirate", scene.pirates, {2, 2});
  Thing& knife = scene.make("MeleeWeapon_Knife", "Steel");
  victim.equipment.push_back(&knife);
  knife.holder = &victim;
  destroy(scene.world, victim, DestroyMode::KillFinalize);
  CHECK(victim.destroyed);
  CHECK(!knife.destroyed);
  CHECK(knife.holder == &victim);
  CHECK_EQ(victim.equipment.size(), std::size_t{1});

  // ThingOwnerUtility.ShouldAutoRemoveDestroyedThings is false for a corpse.
  Thing& corpse = make_thing(scene.world, &corpse_type);
  Pawn& inner = scene.make_pawn("Colonist", scene.colony);
  inner.holder = &corpse;
  destroy(scene.world, inner);
  CHECK(inner.destroyed);
  CHECK(inner.holder == &corpse);
}

TEST_CASE("kill finalizes a non-pawn and leaves pawns to health") {
  Scene scene;
  Thing& sandbags = scene.spawn_new("Sandbags", {3, 3}, nullptr, "Cloth");
  kill(scene.world, sandbags);
  CHECK(sandbags.destroyed);
  CHECK_EQ(sandbags.stack_count, 0);
  CHECK(scene.map->cover_grid()[Cell(3, 3)] == nullptr);
  Pawn& pawn = scene.spawn_pawn("Colonist", scene.colony, {4, 4});
  CHECK_THROWS_AS(kill(scene.world, pawn), std::logic_error);
  CHECK(pawn.spawned);
}

TEST_CASE("spawning_wipes follows GenSpawn.SpawningWipes rule by rule") {
  const ThingDef& wall = *thing_def("Wall");
  const ThingDef& sandbags = *thing_def("Sandbags");
  const ThingDef& steel = *thing_def("Steel");
  const ThingDef& grass = *thing_def("Plant_Grass");
  const ThingDef& human = *thing_def("Human");
  const ThingDef& blood = *thing_def("Filth_Blood");
  const ThingDef& conduit = *thing_def("PowerConduit");
  // Attachments, motes, filth and projectiles never wipe.
  CHECK(!spawning_wipes(*thing_def("Fire"), sandbags));
  CHECK(!spawning_wipes(*thing_def("Bullet_Revolver"), steel));
  // Nothing wipes what cannot be destroyed.
  CHECK(!spawning_wipes(wall, *thing_def("SteamGeyser")));
  // A new plant never wipes.
  CHECK(!spawning_wipes(grass, steel));
  // Filth goes under anything that is not standable.
  CHECK(spawning_wipes(sandbags, blood));
  CHECK(!spawning_wipes(steel, blood));
  // Items go under impassable things without a surface.
  CHECK(spawning_wipes(wall, steel));
  CHECK(!spawning_wipes(sandbags, steel));
  // Plants go under anything that blocks planting (Fillage above None).
  CHECK(spawning_wipes(sandbags, grass));
  CHECK(!spawning_wipes(steel, grass));
  // An edifice wipes an edifice; a conduit is no edifice.
  CHECK(spawning_wipes(sandbags, wall));
  CHECK(spawning_wipes(wall, sandbags));
  CHECK(!spawning_wipes(conduit, wall));
  CHECK(!spawning_wipes(wall, human));
}

TEST_CASE("set_position moves a spawned thing between the thing grid and cover grid cells") {
  Scene scene;
  // Thing.Position's setter: the thing leaves its old cell's lists and joins
  // the new cell's. Sandbags (fillPercent 0.55) are the cover of their cell.
  Building& sandbags = scene.spawn_building("Sandbags", {4, 4}, nullptr, "Cloth");
  set_position(sandbags, {6, 4});
  CHECK(scene.map->thing_grid().things_at({4, 4}).empty());
  CHECK(scene.map->thing_grid().things_at({6, 4}).front() == &sandbags);
  CHECK(scene.map->cover_grid()[Cell(4, 4)] == nullptr);
  CHECK(scene.map->cover_grid()[Cell(6, 4)] == &sandbags);
  // An unspawned thing only takes the new position.
  Thing& steel = scene.make("Steel");
  set_position(steel, {2, 2});
  CHECK_EQ(steel.position, Cell(2, 2));
  CHECK(scene.map->thing_grid().things_at({2, 2}).empty());
}
