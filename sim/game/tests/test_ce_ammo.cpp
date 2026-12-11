// Combat Extended's ammunition through the Simulation on the vanilla pack
// with the Combat Extended overlay: an emptied magazine stops the shooting
// until JobDriver_Reload's wait ends and takes its rounds from the carried
// ones; a pump shotgun loads a shell per wait; switching an assault rifle to
// armor-piercing rounds unloads the ball rounds and fires the AP bullet; a
// defender reloads its faction's emptied mini-turret with rounds from the
// floor (JobGiver_DefenderReloadTurret, JobDriver_ReloadTurret); and a
// raider's empty grenade launcher with no rounds goes into the inventory
// before it aims (CE's CompReload), its trash job resumed with the launcher's
// verb and suspended again without an aim; a reload ordered while a dose of
// go-juice is in the hands drops it, and the resumed Ingest picks it up; a
// reload queued before lost Manipulation dropped the gun ends in
// JobDriver.SetupToils' catch; a reload whose cancelled busy stance gets its
// pawn killed raises the game's NullReferenceException.

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/drugs.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

namespace ce = combat::ce;

// A human of the faction holding the weapon (Pawn_EquipmentTracker.AddEquipment
// sets the gun's verbs' caster, CompAmmoUser.Wielder), spawned at the cell.
Pawn& armed(Fight& fight, const Faction* faction, Cell cell, std::string_view weapon) {
  Pawn& pawn = fight.make_human(faction);
  fight.equip(pawn, weapon);
  fight.sim.spawn(pawn, cell);
  return pawn;
}

// A stack of the round in the pawn's inventory (ThingOwner.TryAdd).
void carry(Fight& fight, Pawn& pawn, const ThingDef& round, int count) {
  Thing& rounds = make_thing(fight.world, &round);
  rounds.stack_count = count;
  ce::inventory_add(fight.world, pawn, rounds);
}

// The ProjectileCEs the thing launched so far, landed or flying.
std::vector<const Thing*> launched_by(const Fight& fight, const Thing& launcher) {
  std::vector<const Thing*> made;
  for (const auto& thing : fight.world.things()) {
    if (thing->projectile_ce.has_value() && thing->projectile_ce->launcher == &launcher) made.push_back(thing.get());
  }
  return made;
}

// A pirate mini-turret whose gun holds no round: a threat to shoot at that
// shoots back at nothing (an unmanned CE turret with an empty magazine does
// not start a burst).
Building& empty_pirate_turret(Fight& fight, Cell cell) {
  Thing& turret = make_thing(fight.world, &fight.def("Turret_MiniTurret"), &fight.def("Steel"));
  turret.faction = fight.pirates->id;
  fight.sim.spawn(turret, cell);
  Building& building = *as_building(turret);
  ce::set_cur_mag_count(fight.world, *ce::turret_ammo_gun(building), 0);
  return building;
}

float stat(const Fight& fight, const Thing& thing, std::string_view name) {
  return fight.world.stats->stat_value(thing, fight.pack->get<StatDef>(name), true);
}

bool on_job(const Pawn& pawn, const JobDef& def) { return pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def == &def; }

}  // namespace

TEST_CASE("ce ammo: an empty magazine stops the shooting until the reload's wait ends, paid from the carried rounds") {
  Fight fight(game_test::ce_pack(), {40, 21}, 41, {.think_tree_inserts = {}, .simulate_power_nets = false});
  // A colonist whose assault rifle (magazine 30) holds 3 ball rounds, firing
  // single shots, with 60 more carried.
  Pawn& pawn = armed(fight, fight.colony, {6, 10}, "Gun_AssaultRifle");
  Thing& rifle = *primary(pawn);
  const ThingDef& ball = fight.def("Ammo_556x45mmNATO_FMJ");
  REQUIRE(ce::selected_ammo(rifle) == &ball);
  ce::try_set_fire_mode(rifle, FireMode::SingleFire);
  ce::set_cur_mag_count(fight.world, rifle, 3);
  carry(fight, pawn, ball, 60);
  empty_pirate_turret(fight, {22, 10});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);

  // Drafted, it shoots the turret until the third shot empties the magazine;
  // Verb_ShootCE.OnCastSuccessful then starts the reload
  // (CompAmmoUser.TryStartReload: ReloadWeapon, InterruptForced).
  const JobDef& reload = fight.job("ReloadWeapon");
  int started = -1;
  for (int i = 0; i < 3000 && started < 0; ++i) {
    fight.sim.tick();
    if (on_job(pawn, reload)) started = fight.world.tick();
  }
  REQUIRE(started >= 0);
  CHECK_EQ(launched_by(fight, pawn).size(), 3u);
  CHECK_EQ(ce::cur_mag_count(rifle), 0);
  CHECK_EQ(ce::ammo_count_of_def(pawn, ball), 60);

  // JobDriver_Reload waits Ceil(SecondsToTicks(ReloadTime 4) x
  // CE_RangedWeapon_ReloadFactor / ReloadSpeed) ticks. The job started in the
  // shot's verb tick, before Pawn.Tick's job tracker ticked its new driver,
  // so the magazine fills one tick before the wait's length has passed. No
  // shot leaves the empty rifle meanwhile.
  const int wait = mathf::ceil_to_int(240.0f * stat(fight, rifle, "CE_RangedWeapon_ReloadFactor") /
                                      stat(fight, pawn, "ReloadSpeed"));
  int filled = -1;
  for (int i = 0; i < 2 * wait && filled < 0; ++i) {
    fight.sim.tick();
    CHECK_EQ(launched_by(fight, pawn).size(), 3u);
    if (ce::cur_mag_count(rifle) == 30) filled = fight.world.tick();
  }
  REQUIRE(filled >= 0);
  CHECK_EQ(filled - started, wait - 1);
  // CompAmmoUser.LoadAmmo took a magazine's 30 rounds from the 60 carried.
  CHECK_EQ(ce::ammo_count_of_def(pawn, ball), 30);
  CHECK(ce::current_ammo(rifle) == &ball);

  // Back on its resumed Wait_Combat the colonist shoots again.
  for (int i = 0; i < 1000 && launched_by(fight, pawn).size() == 3u; ++i) fight.sim.tick();
  CHECK(launched_by(fight, pawn).size() > 3u);
  CHECK(ce::cur_mag_count(rifle) < 30);
}

TEST_CASE("ce ammo: a reload ordered mid-chew drops the dose, and the Ingest resumed after it picks the dose up") {
  Fight fight(game_test::ce_pack(), {40, 21}, 53);
  Pawn& pawn = armed(fight, fight.colony, {6, 10}, "Gun_AssaultRifle");
  Thing& rifle = *primary(pawn);
  carry(fight, pawn, fight.def("Ammo_556x45mmNATO_FMJ"), 30);
  carry(fight, pawn, fight.def("GoJuice"), 1);
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  fight.sim.tick();
  REQUIRE(use_drug(fight.world, fight.sim.ai(), pawn, fight.def("GoJuice")) == DrugRefusal::None);
  Thing* dose = pawn.carried;
  REQUIRE(dose != nullptr);
  fight.sim.run(10);
  // Command_Reload's TryStartReload: ReloadWeapon with resumeCurJobAfterwards,
  // so the Ingest is suspended and its cleanup drops the dose.
  ce::try_start_reload(fight.world, rifle);
  REQUIRE(on_job(pawn, fight.job("ReloadWeapon")));
  CHECK(dose->spawned);
  REQUIRE(pawn.ai.job_queue.size() == 1u);
  const HediffDef& high = fight.pack->get<HediffDef>("GoJuiceHigh");
  int taken = -1;
  for (int i = 0; i < 1000 && taken < 0; ++i) {
    fight.sim.tick();
    if (health::first_hediff_of_def(pawn, high) != nullptr) taken = fight.world.tick();
  }
  REQUIRE(taken >= 0);
  CHECK(dose->destroyed);
  CHECK(pawn.ai.job_queue.empty());
  CHECK_EQ(ce::cur_mag_count(rifle), 30);
}

TEST_CASE("ce ammo: a pump shotgun reloads one shell per wait while it has shells and room") {
  Fight fight(game_test::ce_pack(), {40, 21}, 43);
  // Gun_PumpShotgun: magazine 5, reloadOneAtATime, reloadTime 0.85.
  Pawn& pawn = armed(fight, fight.colony, {6, 10}, "Gun_PumpShotgun");
  Thing& shotgun = *primary(pawn);
  const ThingDef& shell = *ce::selected_ammo(shotgun);
  ce::set_cur_mag_count(fight.world, shotgun, 0);
  carry(fight, pawn, shell, 3);
  fight.sim.start();
  fight.sim.tick();
  ce::try_start_reload(fight.world, shotgun);
  REQUIRE(on_job(pawn, fight.job("ReloadWeapon")));
  const int started = fight.world.tick();
  // Started between ticks, the wait counts its whole length: each shell goes
  // in Ceil(SecondsToTicks(0.85) = 51 x the reload factor / ReloadSpeed)
  // ticks after the last, and the job ends once the three shells are in.
  const int wait = mathf::ceil_to_int(51.0f * stat(fight, shotgun, "CE_RangedWeapon_ReloadFactor") /
                                      stat(fight, pawn, "ReloadSpeed"));
  std::vector<int> loads;
  int loaded = 0;
  for (int i = 0; i < 5 * wait && loads.size() < 3u; ++i) {
    fight.sim.tick();
    if (ce::cur_mag_count(shotgun) != loaded) {
      loaded = ce::cur_mag_count(shotgun);
      loads.push_back(fight.world.tick());
      CHECK_EQ(ce::ammo_count_of_def(pawn, shell), 3 - loaded);
    }
  }
  REQUIRE(loads.size() == 3u);
  CHECK_EQ(loads[0] - started, wait);
  CHECK_EQ(loads[1] - loads[0], wait);
  CHECK_EQ(loads[2] - loads[1], wait);
  fight.sim.tick();
  CHECK_EQ(ce::cur_mag_count(shotgun), 3);
  CHECK(!on_job(pawn, fight.job("ReloadWeapon")));
}

TEST_CASE("ce ammo: switching the rifle to armor-piercing rounds unloads the ball rounds and fires the AP bullet") {
  Fight fight(game_test::ce_pack(), {40, 21}, 47, {.think_tree_inserts = {}, .simulate_power_nets = false});
  Pawn& pawn = armed(fight, fight.colony, {6, 10}, "Gun_AssaultRifle");
  Thing& rifle = *primary(pawn);
  const ThingDef& ball = fight.def("Ammo_556x45mmNATO_FMJ");
  const ThingDef& piercing = fight.def("Ammo_556x45mmNATO_AP");
  ce::reset_ammo_count(fight.world, rifle);
  ce::try_set_fire_mode(rifle, FireMode::SingleFire);
  carry(fight, pawn, piercing, 60);
  fight.sim.start();
  fight.sim.tick();
  CHECK(ce::cur_ammo_projectile(rifle) == &fight.def("Bullet_556x45mmNATO_FMJ"));
  // Command_Reload's menu offers the set's rounds the pawn carries.
  REQUIRE(ce::ammo_options(pawn) == std::vector<const ThingDef*>{&piercing});
  // The choice selects AP and, with autoReloadOnChangeAmmo, reloads: the 30
  // ball rounds go back to the inventory (CompAmmoUser.TryUnload) and 30 AP
  // rounds come out of it.
  REQUIRE(ce::switch_ammo(fight.world, pawn, piercing));
  CHECK(ce::selected_ammo(rifle) == &piercing);
  CHECK_EQ(ce::cur_mag_count(rifle), 0);
  CHECK_EQ(ce::ammo_count_of_def(pawn, ball), 30);
  REQUIRE(on_job(pawn, fight.job("ReloadWeapon")));
  for (int i = 0; i < 1000 && ce::cur_mag_count(rifle) < 30; ++i) fight.sim.tick();
  CHECK(ce::current_ammo(rifle) == &piercing);
  CHECK_EQ(ce::cur_mag_count(rifle), 30);
  CHECK_EQ(ce::ammo_count_of_def(pawn, piercing), 30);
  CHECK_EQ(ce::ammo_count_of_def(pawn, ball), 30);
  const ThingDef& ap_bullet = fight.def("Bullet_556x45mmNATO_AP");
  CHECK(ce::cur_ammo_projectile(rifle) == &ap_bullet);

  // Drafted at an empty pirate turret, it fires the AP bullet, whose
  // armorPenetrationSharp 12 doubles the ball round's 6 (both through the
  // rifle's RangedWeapon_ArmorPenetrationMultiplier).
  empty_pirate_turret(fight, {22, 10});
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  for (int i = 0; i < 1000 && launched_by(fight, pawn).empty(); ++i) fight.sim.tick();
  const std::vector<const Thing*> shots = launched_by(fight, pawn);
  REQUIRE(!shots.empty());
  CHECK(shots.front()->def == &ap_bullet);
  CHECK_EQ(ap_bullet.projectile->ce->armor_penetration_sharp, 12.0f);
  CHECK_EQ(fight.def("Bullet_556x45mmNATO_FMJ").projectile->ce->armor_penetration_sharp, 6.0f);
  const float multiplier = stat(fight, rifle, "RangedWeapon_ArmorPenetrationMultiplier");
  CHECK_EQ(ce::penetration_amount(fight.world, *shots.front()), multiplier * 12.0f);
}

TEST_CASE("ce ammo: a CE turret empties its magazine and a defender reloads it with rounds from the floor") {
  Fight fight(game_test::ce_pack(), {40, 21}, 53, {.think_tree_inserts = {}, .simulate_power_nets = false});
  // The outlanders' mini-turret (Gun_MiniTurret, magazine 100) with one
  // burst's 10 rounds, an empty pirate turret in its sights and 200 rounds of
  // its round on the floor.
  Thing& turret_thing = make_thing(fight.world, &fight.def("Turret_MiniTurret"), &fight.def("Steel"));
  turret_thing.faction = fight.outlanders->id;
  fight.sim.spawn(turret_thing, {30, 10});
  Building& turret = *as_building(turret_thing);
  Thing& gun = *ce::turret_ammo_gun(turret);
  // Building_TurretGunCE.SpawnSetup: a turret that is not the player's starts
  // with a full magazine.
  CHECK_EQ(ce::cur_mag_count(gun), 100);
  ce::set_cur_mag_count(fight.world, gun, 10);
  empty_pirate_turret(fight, {8, 10});
  const ThingDef& round = *ce::selected_ammo(gun);
  Thing& floor = make_thing(fight.world, &round);
  floor.stack_count = 200;
  fight.sim.spawn(floor, {34, 13});
  fight.sim.start();

  // The turret fires its 10 rounds and stops, empty (an unmanned
  // Building_TurretGunCE with no round starts no burst).
  for (int i = 0; i < 2000 && ce::cur_mag_count(gun) > 0; ++i) fight.sim.tick();
  REQUIRE(ce::cur_mag_count(gun) == 0);
  CHECK_EQ(launched_by(fight, turret).size(), 10u);
  for (int i = 0; i < 300; ++i) fight.sim.tick();
  CHECK_EQ(launched_by(fight, turret).size(), 10u);

  // An outlander guard with a loaded rifle comes to defend the point beside
  // it; the Defend duty runs JobGiver_DefenderReloadTurret first. The guard
  // takes the reload job (JobGiverUtils_Reload.MakeReloadJob: the missing 100
  // rounds of the floor's 200), carries them to the turret, marks it
  // reloading while it waits, and loads them.
  Pawn& guard = armed(fight, fight.outlanders, {33, 10}, "Gun_AssaultRifle");
  ce::reset_ammo_count(fight.world, *primary(guard));
  carry(fight, guard, fight.def("Ammo_556x45mmNATO_FMJ"), 90);
  fight.defenders.push_back(&guard);
  make_lord(fight.world, fight.sim.ai(), *fight.outlanders, std::make_unique<LordJob_DefendPoint>(Cell(32, 10)),
            fight.defenders);
  const JobDef& reload = fight.job("ReloadTurret");
  bool reloading_seen = false;
  bool job_seen = false;
  for (int i = 0; i < 6000 && ce::cur_mag_count(gun) == 0; ++i) {
    fight.sim.tick();
    if (on_job(guard, reload)) {
      job_seen = true;
      CHECK_EQ(guard.ai.cur_job->count, 100);
    }
    reloading_seen = reloading_seen || ce::turret_reloading(turret);
  }
  CHECK(job_seen);
  CHECK(reloading_seen);
  CHECK_EQ(ce::cur_mag_count(gun), 100);
  CHECK(!ce::turret_reloading(turret));
  CHECK(floor.spawned);
  CHECK_EQ(floor.stack_count, 100);
  CHECK(guard.carried == nullptr);
  // Loaded again, the turret fires at a fresh empty pirate turret.
  empty_pirate_turret(fight, {9, 14});
  for (int i = 0; i < 2000 && launched_by(fight, turret).size() == 10u; ++i) fight.sim.tick();
  CHECK(launched_by(fight, turret).size() > 10u);
}

TEST_CASE("ce ammo: a raider's empty launcher with no rounds goes into its inventory before it aims, its job resumed") {
  Fight fight(game_test::ce_pack(), {40, 21}, 59);
  // A pirate with an empty M79 (CE_GrenadeLauncher, magazine 1) and no rounds
  // to load, 12 cells from a colony wall.
  Pawn& raider = armed(fight, fight.pirates, {10, 10}, "CE_GrenadeLauncher");
  Thing& launcher = *primary(raider);
  ce::set_cur_mag_count(fight.world, launcher, 0);
  Thing& wall = make_thing(fight.world, &fight.def("Wall"), &fight.def("WoodLog"));
  wall.faction = fight.colony->id;
  fight.sim.spawn(wall, {22, 10});
  fight.sim.start();
  // TrashUtility.TrashJob: UseVerbOnThing at the wall with the launcher's
  // verb (ai_IsBuildingDestroyer).
  const VerbRef verb{launcher.id, VerbSource::Equipment, 0, -1};
  Job trash = make_job(fight.sim.ai(), fight.job("UseVerbOnThing"), LocalTarget(&wall));
  trash.verb_to_use = verb;
  start_job(fight.world, fight.sim.ai(), raider, std::move(trash));
  const int trash_id = raider.ai.cur_job->load_id;
  const auto in_inventory = [&] {
    return std::ranges::find(raider.inventory, &launcher) != raider.inventory.end();
  };

  // CE's tactical AI checks the cast before the warmup
  // (Harmony_Verb_TryStartCastOn): CompReload finds the magazine empty and no
  // rounds to load (UseAmmo, !HasAmmo), so CompInventory.SwitchToNextViableWeapon
  // (fists allowed, the job kept) suspends the trash job and puts the
  // launcher into the inventory, and the cast does not start.
  bool warmed_up = false;
  for (int i = 0; i < 600 && !in_inventory(); ++i) {
    fight.sim.tick();
    warmed_up = warmed_up || raider.combat.stance.kind == StanceKind::Warmup;
  }
  REQUIRE(in_inventory());
  CHECK(!warmed_up);
  CHECK(primary(raider) == nullptr);

  // The job resumes from the queue at the next think and keeps its verb: the
  // launcher's verbs still have the raider as their caster
  // (Notify_EquipmentRemoved leaves Verb.caster), and CompAmmoUser.Wielder is
  // that caster while its own inventory holds the gun, so the gun counts as
  // equipped. Its cast meets CompReload again: TryStartReload finds no rounds
  // and DoOutOfAmmoAction's SwitchToNextViableWeapon suspends the job anew, in
  // the same tick. The raider never aims, and the job, resumed from the queue
  // (which Pawn_JobTracker.StartJob does not count), stays queued between
  // ticks.
  for (int i = 0; i < 600; ++i) {
    fight.sim.tick();
    CHECK(raider.combat.stance.kind != StanceKind::Warmup);
  }
  CHECK(!raider.ai.cur_job.has_value());
  REQUIRE(raider.ai.job_queue.size() == 1u);
  CHECK_EQ(raider.ai.job_queue.front().job.load_id, trash_id);
  CHECK(raider.ai.job_queue.front().job.verb_to_use == verb);
  CHECK(in_inventory());
  CHECK(primary(raider) == nullptr);
  CHECK_EQ(ce::cur_mag_count(launcher), 0);
  CHECK(launched_by(fight, raider).empty());
}

TEST_CASE("ce ammo: a trash job resumed after TrySwitchToWeapon dropped its empty launcher casts the dropped launcher") {
  Fight fight(game_test::ce_pack(), {40, 21}, 59);
  // The raider of the case above, now with a loaded pistol among its gear
  // and a load over its bulk and weight. CompTacticalManager's CompReload
  // refuses the trash job's cast on the empty M79 and, out of rounds,
  // SwitchToNextViableWeapon finds the pistol and starts EquipFromInventory,
  // resuming the trash job afterwards; its CompInventory.TrySwitchToWeapon
  // finds no room for the launcher (CanFitInInventory with the equipment
  // counted out) and Pawn_EquipmentTracker.MakeRoomFor drops it, unforbidden.
  Pawn& raider = armed(fight, fight.pirates, {10, 10}, "CE_GrenadeLauncher");
  Thing& launcher = *primary(raider);
  ce::set_cur_mag_count(fight.world, launcher, 0);
  Thing& pistol = make_thing(fight.world, &fight.def("Gun_Autopistol"));
  ce::reset_ammo_count(fight.world, pistol);
  ce::inventory_add(fight.world, raider, pistol);
  carry(fight, raider, *ce::selected_ammo(pistol), 30);
  for (int i = 0; i < 12 && ce::can_fit_in_inventory(fight.world, raider, launcher, true) > 0; ++i) {
    Thing& load = make_thing(fight.world, &fight.def("Gun_LMG"));
    ce::inventory_add(fight.world, raider, load);
  }
  REQUIRE(ce::can_fit_in_inventory(fight.world, raider, launcher, true) == 0);
  Thing& wall = make_thing(fight.world, &fight.def("Wall"), &fight.def("WoodLog"));
  wall.faction = fight.colony->id;
  fight.sim.spawn(wall, {22, 10});
  fight.sim.start();
  const VerbRef verb{launcher.id, VerbSource::Equipment, 0, -1};
  Job trash = make_job(fight.sim.ai(), fight.job("UseVerbOnThing"), LocalTarget(&wall));
  trash.verb_to_use = verb;
  const int trash_id = trash.load_id;
  start_job(fight.world, fight.sim.ai(), raider, std::move(trash));

  for (int i = 0; i < 600 && !launcher.spawned; ++i) fight.sim.tick();
  REQUIRE(launcher.spawned);
  CHECK(!launcher.forbidden);
  CHECK(launcher.verb_caster == &raider);
  CHECK(primary(raider) == &pistol);

  // The trash job resumes from the queue naming the launcher's verb. The
  // game's Verb objects keep their caster (Notify_EquipmentRemoved leaves
  // Verb.caster), so the verb of the launcher lying on the ground still
  // resolves for the raider (the sim threw there before): GotoCastPosition
  // finds a cast position for it and CastVerb tries it, where CompReload
  // refuses the empty launcher's cast. The launcher is no longer the
  // raider's weapon, so CompAmmoUser.TryStartReload runs out of ammunition
  // (DoOutOfAmmoAction): no other viable weapon is carried, so
  // SwitchToNextViableWeapon suspends the job and puts the pistol away; the
  // next resumption's DoOutOfAmmoAction finds the pistol and equips it again
  // (each EquipFromInventory resuming the trash job), and so on. No shot
  // leaves.
  const auto queued_trash = [&]() -> const Job* {
    if (raider.ai.cur_job.has_value() && raider.ai.cur_job->load_id == trash_id) return &*raider.ai.cur_job;
    for (const QueuedJob& queued : raider.ai.job_queue) {
      if (!queued.null_job() && queued.job.load_id == trash_id) return &queued.job;
    }
    return nullptr;
  };
  int pistol_put_away = 0;
  int pistol_equipped = 0;
  const Thing* last = primary(raider);
  for (int i = 0; i < 40; ++i) {
    fight.sim.tick();
    const Thing* held = primary(raider);
    if (last == &pistol && held == nullptr) ++pistol_put_away;
    if (last == nullptr && held == &pistol) ++pistol_equipped;
    last = held;
    const Job* job = queued_trash();
    REQUIRE(job != nullptr);
    CHECK(job->verb_to_use == verb);
  }
  CHECK(pistol_put_away >= 4);
  CHECK(pistol_equipped >= 4);
  CHECK(launcher.spawned);
  CHECK_EQ(ce::cur_mag_count(launcher), 0);
  CHECK(launched_by(fight, raider).empty());
}

namespace {

// A tap that kills the pawn the next time its stance changes, standing in for
// the Combat Extended riposte that kills a pawn whose cancelled busy stance
// let JobDriver_Wait.CheckForAutoAttack strike an adjacent enemy (the policy
// soak's ce_duel_cover seed 176 and ce_squad_4v4_fireteam seed 156).
struct KillOnStanceChange : WorldListener {
  Pawn* victim = nullptr;
  void stance_changed(World& world, Pawn& pawn) override {
    if (&pawn != victim) return;
    victim = nullptr;
    health::kill(world, pawn, nullptr);
  }
};

}  // namespace

TEST_CASE("ce ammo: a reload queued before lost Manipulation dropped the gun errors into the error recover job") {
  Fight fight(game_test::ce_pack(), {40, 21}, 41);
  Pawn& pawn = armed(fight, fight.colony, {6, 10}, "Gun_AssaultRifle");
  Thing& rifle = *primary(pawn);
  ce::set_cur_mag_count(fight.world, rifle, 3);
  carry(fight, pawn, fight.def("Ammo_556x45mmNATO_FMJ"), 60);
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  fight.sim.tick();
  const JobDef& wait_combat = fight.job("Wait_Combat");
  REQUIRE(on_job(pawn, wait_combat));
  // A reload of the rifle waits first in the queue.
  pawn.ai.job_queue.insert(pawn.ai.job_queue.begin(),
                           QueuedJob{make_job(fight.sim.ai(), fight.job("ReloadWeapon"), LocalTarget(&pawn),
                                              LocalTarget(&rifle)),
                                     {}});
  // Both arms gone, healed long ago (no pain, no bleeding): Manipulation is
  // lost, and Pawn_HealthTracker.CheckForStateChange drops the rifle
  // (TryDropEquipment) while the pawn stands and keeps its queue.
  const HediffDef& missing = fight.pack->get<HediffDef>("MissingBodyPart");
  for (const BodyPartRecord* part : health::body(pawn).all_parts) {
    if (part->custom_label == "left shoulder" || part->custom_label == "right shoulder") {
      health::add_hediff(fight.world, pawn, missing, part);
    }
  }
  REQUIRE(!pawn.downed());
  REQUIRE(primary(pawn) == nullptr);
  REQUIRE(rifle.spawned);
  REQUIRE(pawn.ai.job_queue.size() == 1u);

  // The queued reload starts once the wait ends (ThinkNode_QueuedJob).
  // JobDriver_Reload.MakeNewToils logs that the pawn holds no rifle and
  // yields a null toil; JobDriver.SetupToils' catch starts the error recover
  // job (JobUtility.TryStartErrorRecoverJob: the reload ends Errored, Wait
  // 150 starts), and StartJob's ReadyForNextToil, reading curDriver again,
  // moves that wait past its only toil: it ends Succeeded at once, and
  // EndCurrentJob gives the standing pawn its one-tick Wait_MaintainPosture.
  end_current_job(fight.world, fight.sim.ai(), pawn, JobCondition::InterruptForced);
  REQUIRE(pawn.ai.cur_job.has_value());
  CHECK_EQ(pawn.ai.cur_job->def->def_name, "Wait_MaintainPosture");
  CHECK_EQ(pawn.ai.cur_job->expiry_interval, 1);
  CHECK(pawn.ai.job_queue.empty());
  CHECK(rifle.spawned);
  CHECK_EQ(ce::cur_mag_count(rifle), 3);
  // Then the tree gives the drafted pawn its wait again.
  fight.sim.run(30);
  CHECK(on_job(pawn, wait_combat));
}

TEST_CASE("ce ammo: a reload whose cancelled stance gets its pawn killed raises the game's NullReferenceException") {
  Fight fight(game_test::ce_pack(), {40, 21}, 43);
  Pawn& pawn = armed(fight, fight.colony, {6, 10}, "Gun_AssaultRifle");
  Thing& rifle = *primary(pawn);
  ce::set_cur_mag_count(fight.world, rifle, 10);
  carry(fight, pawn, fight.def("Ammo_556x45mmNATO_FMJ"), 60);
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  fight.sim.tick();
  REQUIRE(on_job(pawn, fight.job("Wait_Combat")));
  // A melee blow's cooldown: Pawn_StanceTracker.FullBodyBusy.
  const std::optional<VerbRef> melee = combat::try_get_melee_verb(fight.world, pawn, nullptr);
  REQUIRE(melee.has_value());
  Stance blow;
  blow.kind = StanceKind::Cooldown;
  blow.ticks_left = 40;
  blow.started_tick = fight.world.tick();
  blow.verb = *melee;
  pawn.combat.stance = blow;
  KillOnStanceChange tap;
  tap.victim = &pawn;
  fight.sim.set_tap(&tap);

  // CompAmmoUser.TryStartReload unloads the magazine into the inventory, then
  // starts ReloadWeapon with cancelBusyStances: CancelBusyStanceHard tells the
  // current driver, and the pawn dies there. StartJob goes on for the dead
  // pawn, whose job tracker Pawn.Kill took, and its next read of it raises
  // the game's NullReferenceException (JobDriver.SetInitialPosture).
  CHECK_THROWS_AS(ce::try_start_reload(fight.world, rifle), GameNullReference);
  fight.sim.set_tap(nullptr);
  CHECK(pawn.dead());
  CHECK(!pawn.ai.cur_job.has_value());
  CHECK(pawn.ai.job_queue.empty());
  CHECK_EQ(ce::cur_mag_count(rifle), 0);
  CHECK(!rifle.destroyed);
  fight.sim.run(5);
}
