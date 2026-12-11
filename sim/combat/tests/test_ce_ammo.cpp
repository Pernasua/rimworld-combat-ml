// Combat Extended's ammunition in combat on the vanilla pack with the Combat
// Extended overlay: CompAmmoUser's magazine through a CE verb's casts (an
// empty one refuses the shot and starts the reload, a loaded one spends a
// round a shot of its loaded round's bullet), a bow that feeds each shot
// from the inventory and leaves arrows to reuse, the pawn out of rounds that
// puts its gun away, CompInventory's load and its weight on the move speed,
// and a CE turret's first magazine and TurretTracker.

#include <algorithm>
#include <vector>

#include "ce_fixture.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using combat_test::CeScene;

namespace {

namespace ce = combat::ce;

void carry(CeScene& scene, Pawn& pawn, std::string_view round, int count) {
  Thing& rounds = make_thing(scene.world, &scene.def(round));
  rounds.stack_count = count;
  ce::inventory_add(scene.world, pawn, rounds);
}

// Ticks until the pawn's stance is Mobile again (the cast's warmup, burst
// and cooldown are over), at most 600 ticks.
void finish_cast(CeScene& scene, const Pawn& pawn) {
  for (int i = 0; i < 600; ++i) {
    scene.tick_world();
    if (pawn.combat.stance.kind == StanceKind::Mobile) return;
  }
}

float stat(const CeScene& scene, const Thing& thing, std::string_view name) {
  return scene.stats.stat_value(thing, scene.pack->get<StatDef>(name), true);
}

}  // namespace

TEST_CASE("ce ammo: an empty magazine refuses the shot and starts the reload, and a loaded one spends a round a shot") {
  CeScene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 10});
  Thing& rifle = scene.equip(pawn, "Gun_AssaultRifle");
  combat::notify_equipped(pawn, rifle);
  // CompAmmoUser.Initialize: the set's first round loaded and selected, the
  // magazine empty; StatWorker_Magazine: Gun_AssaultRifle's magazineSize 30.
  const ThingDef& ball = scene.def("Ammo_556x45mmNATO_FMJ");
  CHECK(ce::selected_ammo(rifle) == &ball);
  CHECK(ce::current_ammo(rifle) == &ball);
  CHECK_EQ(ce::cur_mag_count(rifle), 0);
  CHECK_EQ(ce::mag_size(scene.world, rifle), 30);
  CHECK(!ce::can_be_fired_now(scene.world, rifle));
  carry(scene, pawn, "Ammo_556x45mmNATO_FMJ", 60);
  CHECK(!ce::can_be_fired_now(scene.world, rifle));
  CHECK(ce::has_ammo(scene.world, rifle));

  // The human's CompTacticalManager answers Harmony_Verb_TryStartCastOn (CE's
  // tactical AI), so the cast warms up; at its end Verb_ShootCE.Available
  // refuses the attacking shooter's empty gun and starts the reload
  // (the scene records the ReloadWeapon job it has no ai to run).
  ce::try_set_fire_mode(rifle, FireMode::SingleFire);
  Pawn& target = scene.spawn_human(scene.pirates, {25, 10});
  const VerbRef verb = scene.weapon_verb(pawn);
  REQUIRE(combat::start_attack(scene.world, pawn, verb, LocalTarget(&target)));
  finish_cast(scene, pawn);
  CHECK(scene.ce_projectiles().empty());
  const std::vector<ThingId> reloaders{pawn.id};
  CHECK(scene.listener.reload_jobs == reloaders);

  // Loaded (CompAmmoUser.LoadAmmo from the carried stack), each shot spends a
  // round and fires the ball round's bullet.
  ce::load_ammo(scene.world, rifle);
  CHECK_EQ(ce::cur_mag_count(rifle), 30);
  CHECK_EQ(ce::ammo_count_of_def(pawn, ball), 30);
  REQUIRE(combat::start_attack(scene.world, pawn, verb, LocalTarget(&target)));
  finish_cast(scene, pawn);
  const std::vector<Thing*> shots = scene.ce_projectiles();
  REQUIRE(shots.size() == 1u);
  CHECK_EQ(shots.front()->def->def_name, "Bullet_556x45mmNATO_FMJ");
  CHECK_EQ(ce::cur_mag_count(rifle), 29);
}

TEST_CASE("ce ammo: reload_job_would_start foretells whether TryStartReload starts the reload job") {
  CeScene scene;
  const std::vector<ThingId>& jobs = scene.listener.reload_jobs;
  // Asks, then reloads: the job starts exactly when foretold.
  const auto foretold_then_reload = [&](Thing& gun) {
    const bool foretold = ce::reload_job_would_start(scene.world, gun);
    const std::size_t before = jobs.size();
    ce::try_start_reload(scene.world, gun);
    CHECK_EQ(jobs.size() > before, foretold);
    return foretold;
  };
  Pawn& rifleman = scene.spawn_human(scene.colony, {5, 10});
  Thing& rifle = scene.equip(rifleman, "Gun_AssaultRifle");
  combat::notify_equipped(rifleman, rifle);
  carry(scene, rifleman, "Ammo_556x45mmNATO_FMJ", 60);
  // An empty magazine with rounds carried reloads, once a tick
  // (CompAmmoUser._lastReloadJobTick).
  CHECK(foretold_then_reload(rifle));
  CHECK(!foretold_then_reload(rifle));
  // A full magazine unloads into the inventory and reloads.
  scene.tick_world();
  ce::load_ammo(scene.world, rifle);
  REQUIRE(ce::cur_mag_count(rifle) == 30);
  CHECK(foretold_then_reload(rifle));

  // A shotgun loading one shell at a time keeps a full magazine of its
  // selected shell, and tops up a partial one.
  Pawn& shotgunner = scene.spawn_human(scene.colony, {5, 12});
  Thing& shotgun = scene.equip(shotgunner, "Gun_PumpShotgun");
  combat::notify_equipped(shotgunner, shotgun);
  carry(scene, shotgunner, ce::selected_ammo(shotgun)->def_name, 10);
  ce::set_cur_mag_count(scene.world, shotgun, ce::mag_size(scene.world, shotgun));
  CHECK(!foretold_then_reload(shotgun));
  ce::set_cur_mag_count(scene.world, shotgun, 2);
  CHECK(foretold_then_reload(shotgun));

  // Without a round to load, the gun runs out of ammunition instead.
  Pawn& empty_handed = scene.spawn_human(scene.colony, {5, 14});
  Thing& unloaded = scene.equip(empty_handed, "Gun_AssaultRifle");
  combat::notify_equipped(empty_handed, unloaded);
  CHECK(!foretold_then_reload(unloaded));
}

TEST_CASE("ce ammo: a bow without a magazine takes each arrow from the inventory, and spent arrows land for reuse") {
  CeScene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 10});
  Thing& bow = scene.equip(pawn, "Bow_Short");
  combat::notify_equipped(pawn, bow);
  // Bow_Short's CompProperties_AmmoUser has no magazineSize: no magazine, so
  // CompAmmoUser.TryPrepareShot splits each shot's arrow off the carried
  // stack and Notify_ShotFired destroys it.
  CHECK(!ce::has_magazine(scene.world, bow));
  carry(scene, pawn, "Ammo_Arrow_Stone", 12);
  CHECK(ce::can_be_fired_now(scene.world, bow));
  Pawn& target = scene.spawn_human(scene.pirates, {17, 10});
  const VerbRef verb = scene.weapon_verb(pawn);
  const ThingDef& arrow = scene.def("Ammo_Arrow_Stone");
  for (int shot = 1; shot <= 10; ++shot) {
    REQUIRE(combat::start_attack(scene.world, pawn, verb, LocalTarget(&target)));
    finish_cast(scene, pawn);
    CHECK_EQ(ce::ammo_count_of_def(pawn, arrow), 12 - shot);
  }
  REQUIRE(scene.ce_projectiles().size() == 10u);
  for (int i = 0; i < 120; ++i) scene.tick_world();
  // Projectile_Arrow_Stone's preExplosionSpawnChance 0.333: with
  // Settings.reuseNeolithicProjectiles on, each impact whose roll passes
  // leaves one stone arrow near the impact cell (merged into a stack of the
  // region that has room).
  int landed = 0;
  for (const auto& thing : scene.world.things()) {
    if (thing->def == &arrow && thing->spawned) landed += thing->stack_count;
  }
  CHECK(landed >= 1);
  CHECK(landed <= 10);
}

TEST_CASE("ce ammo: a colonist out of rounds puts its gun away into its inventory") {
  CeScene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 10});
  Thing& rifle = scene.equip(pawn, "Gun_AssaultRifle");
  combat::notify_equipped(pawn, rifle);
  ce::update_inventory(scene.world, pawn);
  const float armed_weight = pawn.combat.ce.inventory_weight;
  // CompAmmoUser.TryStartReload: nothing carried, so DoOutOfAmmoAction: no
  // other weapon to equip and no round to pick up, so
  // CompInventory.SwitchToNextViableWeapon with useFists puts the gun into
  // the inventory (Pawn_EquipmentTracker.TryTransferEquipmentToContainer).
  ce::try_start_reload(scene.world, rifle);
  CHECK(primary(pawn) == nullptr);
  CHECK(std::ranges::find(pawn.inventory, &rifle) != pawn.inventory.end());
  CHECK(scene.listener.reload_jobs.empty());
  const std::vector<Thing*> carried{&rifle};
  CHECK(ce::ranged_weapon_list(pawn) == carried);
  // Carried, the rifle weighs as it did equipped (its Mass, the loaded rounds
  // none).
  CHECK_EQ(pawn.combat.ce.inventory_weight, armed_weight);
}

TEST_CASE("ce inventory: carried rounds weigh and take bulk, and past a quarter of CarryWeight slow the pawn") {
  CeScene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 10});
  const StatDef& move_speed = scene.pack->get<StatDef>("MoveSpeed");
  const float unloaded = scene.stats.stat_value(pawn, move_speed, true);
  const float capacity = stat(scene, pawn, "CarryWeight");
  CHECK_EQ(pawn.combat.ce.inventory_weight, 0.0f);
  // A fifth of the capacity in 5.56mm ball rounds (Mass 0.013, Bulk 0.02
  // each) leaves the move speed alone: MassBulkUtility.MoveSpeedFactor is 1
  // up to a quarter.
  const ThingDef& ball = scene.def("Ammo_556x45mmNATO_FMJ");
  const float mass = scene.stats.stat_value_abstract(ball, scene.pack->get<StatDef>("Mass"), nullptr);
  const float bulk = scene.stats.stat_value_abstract(ball, scene.pack->get<StatDef>("Bulk"), nullptr);
  const int fifth = static_cast<int>(0.2f * capacity / mass);
  carry(scene, pawn, "Ammo_556x45mmNATO_FMJ", fifth);
  // CompInventory.UpdateInventory: each stack's Mass and Bulk times its count.
  CHECK_EQ(pawn.combat.ce.inventory_weight, mass * static_cast<float>(fifth));
  CHECK_EQ(pawn.combat.ce.inventory_bulk, bulk * static_cast<float>(fifth));
  CHECK_EQ(scene.stats.stat_value(pawn, move_speed, true), unloaded);
  // Three fifths: the factor is Lerp(1, 0.75, weight / capacity), no
  // encumbrance below the capacity.
  const int more = static_cast<int>(0.6f * capacity / mass) - fifth;
  carry(scene, pawn, "Ammo_556x45mmNATO_FMJ", more);
  const float weight = mass * static_cast<float>(fifth + more);
  CHECK_EQ(pawn.combat.ce.inventory_weight, weight);
  const float factor = mathf::lerp(1.0f, 0.75f, weight / capacity);
  CHECK_NEAR(scene.stats.stat_value(pawn, move_speed, true), unloaded * factor, 1e-5f);
}

TEST_CASE("ce turret: a pirate CE turret spawns with a full magazine and joins TurretTracker, the colony's spawns empty") {
  CeScene scene;
  Thing& pirate = make_thing(scene.world, &scene.def("Turret_MiniTurret"), &scene.def("Steel"));
  pirate.faction = scene.pirates->id;
  spawn(scene.world, pirate, {10, 10});
  Thing& colony = make_thing(scene.world, &scene.def("Turret_MiniTurret"), &scene.def("Steel"));
  colony.faction = scene.colony->id;
  spawn(scene.world, colony, {20, 10});
  // Building_TurretGunCE.SpawnSetup: a turret that is not the player's loads
  // its gun's 100 rounds at its first spawn (CompAmmoUser.ResetAmmoCount);
  // the player's waits for a reload.
  const Thing& pirate_gun = *ce::turret_ammo_gun(*as_building(pirate));
  const Thing& colony_gun = *ce::turret_ammo_gun(*as_building(colony));
  CHECK_EQ(ce::cur_mag_count(pirate_gun), 100);
  CHECK_EQ(ce::cur_mag_count(colony_gun), 0);
  CHECK(ce::turret_should_reload(scene.world, *as_building(colony), 0.5f));
  CHECK(!ce::turret_should_reload(scene.world, *as_building(pirate), 0.5f));
  const std::vector<Building*> both{as_building(pirate), as_building(colony)};
  CHECK(ce::ce_turrets(scene.world) == both);
  // Building_TurretGunCE.DeSpawn leaves the tracker.
  destroy(scene.world, pirate);
  const std::vector<Building*> left{as_building(colony)};
  CHECK(ce::ce_turrets(scene.world) == left);
}
