// RimWorld.Building_TurretGun and Building_Turret: the turret's gun, its
// target search on the 15-tick hash interval, the burst warmup, the burst
// through the gun's verb, the burst cooldown, and the power, fuel, manning
// and stun gates; the turret's CompExplosive and the shared projectile rules.

#include <cstdint>
#include <string_view>
#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/power_trader.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

// ThingMaker.MakeThing, the faction (set before GenSpawn.Spawn so the attack
// target cache and the building listers file it under its owner), then the spawn.
Building& spawn_turret(Scene& scene, std::string_view def, Cell cell, const Faction* faction,
                       std::string_view stuff = {}) {
  Thing& thing = scene.make(def, stuff);
  thing.faction = faction != nullptr ? faction->id : kNoFaction;
  spawn(scene.world, thing, cell);
  return *as_building(thing);
}

// The first tick from `from` on that Thing.IsHashIntervalTick(15) holds for the turret.
int first_hash_tick(int from, const Thing& turret) {
  int tick = from;
  while (!gen::is_hash_interval_tick(tick, static_cast<int>(turret.id), 15)) ++tick;
  return tick;
}

// The world's projectiles in spawn order.
std::vector<Projectile*> projectiles(Scene& scene) {
  std::vector<Projectile*> result;
  for (ThingId id : scene.listener.spawned_projectiles) result.push_back(as_projectile(*scene.world.find(id)));
  return result;
}

// Ticks the world until `tick`, destroying each projectile as it spawns, so a
// turret's timing can be read without its bullets hitting anyone.
void tick_until_without_bullets(Scene& scene, int tick) {
  while (scene.world.tick() < tick) {
    scene.tick_world();
    for (Projectile* projectile : projectiles(scene)) {
      if (!projectile->destroyed) destroy(scene.world, *projectile);
    }
  }
}

// TryStartShootSomething's warmup on the turret's kTurret stream of the tick
// it acquires a lone target: TryFindNewTarget's discarded Rand.Value, no draw
// for a single available target (GenCollection.TryRandomElementByWeight of
// one element), then turretBurstWarmupTime.RandomInRange in ticks.
int warmup_ticks(const Scene& scene, const Thing& turret, int tick, float min_seconds, float max_seconds) {
  Rand rand(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(tick), static_cast<std::uint32_t>(turret.id),
                                             combat::rng::kTurret, 0});
  static_cast<void>(rand.value());
  return ticks::seconds_to_ticks(rand.range(min_seconds, max_seconds));
}

DamageInfo damage(const Scene& scene, const char* def, float amount, Thing* instigator) {
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>(def);
  dinfo.amount = amount;
  dinfo.instigator = instigator;
  return dinfo;
}

}  // namespace

TEST_CASE("a turret is made with its gun, which takes the next id, and reads its gun's primary verb") {
  Scene scene({40, 20});
  // Building_TurretGun.PostMake: burstCooldownTicksLeft = turretInitialCooldownTime (0 for the mini-turret)
  // in ticks, then MakeGun makes Gun_MiniTurret with the next thing id. The gun is never spawned.
  Building& turret = spawn_turret(scene, "Turret_MiniTurret", {5, 10}, scene.colony, "Steel");
  REQUIRE(turret.turret.has_value());
  const Thing* gun = turret.turret->gun;
  REQUIRE(gun != nullptr);
  CHECK_EQ(gun->def->def_name, "Gun_MiniTurret");
  CHECK_EQ(gun->id, turret.id + 1);
  CHECK(!gun->spawned);
  CHECK(gun->holder == nullptr);
  CHECK_EQ(turret.turret->burst_cooldown_ticks_left, 0);
  CHECK(!turret.turret->target.is_valid());
  REQUIRE(turret.stunner.has_value());
  CHECK_EQ(turret.stunner->stun_ticks_left, 0);
  // Gun_MiniTurret's one verb is primary: range 28.9, no minimum range; the cooldown is the turret's
  // turretBurstCooldownTime 4.8 s.
  const VerbRef attack = combat::turret_attack_verb(scene.world, turret);
  CHECK(attack == (VerbRef{gun->id, VerbSource::Equipment, 0}));
  CHECK_NEAR(combat::turret_effective_range(scene.world, turret), 28.9f, 1e-5f);
  CHECK_EQ(combat::turret_effective_min_range(scene.world, turret), 0.0f);
  CHECK_EQ(combat::turret_burst_cooldown_time(scene.world, turret), 4.8f);
  CHECK(combat::turret_active(scene.world, turret));
  CHECK(!combat::is_mortar(*turret.def));
  // Gun_AutocannonTurret: minRange 8.9 within its range 32.9.
  Building& autocannon = spawn_turret(scene, "Turret_Autocannon", {20, 4}, scene.colony);
  CHECK_NEAR(combat::turret_effective_range(scene.world, autocannon), 32.9f, 1e-5f);
  CHECK_NEAR(combat::turret_effective_min_range(scene.world, autocannon), 8.9f, 1e-6f);
  // Turret_AutoMortar starts its burst cooldown at turretInitialCooldownTime 120 s = 7200 ticks, and is a
  // mortar: its gun's projectile flies overhead. Turret_Mortar's gun takes shells (CompChangeableProjectile).
  Thing& auto_mortar = scene.make("Turret_AutoMortar");
  CHECK_EQ(as_building(auto_mortar)->turret->burst_cooldown_ticks_left, 7200);
  CHECK(combat::is_mortar(*auto_mortar.def));
  CHECK(combat::is_mortar(scene.def("Turret_Mortar")));
}

TEST_CASE("a mini-turret acquires a hostile pawn on its hash tick, warms up, bursts twice 8 ticks apart and cools down") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, "Turret_MiniTurret", {5, 10}, scene.colony, "Steel");
  Pawn& pirate = scene.spawn_human(scene.pirates, {15, 10});
  // The turret ticks from 101 (TickList registers it at the next tick). With no cooldown it looks for a
  // target only where IsHashIntervalTick(15) holds: TryStartShootSomething finds the pirate 10 cells away
  // (BestShootTargetFromCurrentPosition: the only hostile threat it can see and hit) and draws the warmup
  // from turretBurstWarmupTime, which the mini-turret leaves at its default 0.25 to 0.75 s.
  const int acquire = first_hash_tick(101, turret);
  tick_until_without_bullets(scene, acquire - 1);
  CHECK(!turret.turret->target.is_valid());
  CHECK_EQ(turret.turret->burst_warmup_ticks_left, 0);
  tick_until_without_bullets(scene, acquire);
  const int warmup = warmup_ticks(scene, turret, acquire, 0.25f, 0.75f);
  CHECK(warmup >= 15);
  CHECK(warmup <= 45);
  CHECK(turret.turret->target == LocalTarget(&pirate));
  CHECK_EQ(turret.turret->burst_warmup_ticks_left, warmup);
  CHECK(scene.listener.spawned_projectiles.empty());

  // The warmup counts down from the next tick; at 0 BeginBurst casts Gun_MiniTurret's Verb_Shoot with the
  // turret as Verb.caster: no warmup stance for a caster that is not a pawn (Verb.TryStartCastOn), so the
  // first shot goes off at once. Building_Turret.OnAttackedTarget records the pirate.
  const int first_shot = acquire + warmup;
  tick_until_without_bullets(scene, first_shot - 1);
  CHECK(scene.listener.spawned_projectiles.empty());
  tick_until_without_bullets(scene, first_shot);
  REQUIRE(scene.listener.spawned_projectiles.size() == 1u);
  const Projectile& bullet = *projectiles(scene)[0];
  CHECK_EQ(bullet.def->def_name, "Bullet_MiniTurret");
  // The helper destroys each bullet on the tick it spawned.
  CHECK_EQ(bullet.despawned_tick, first_shot);
  CHECK(bullet.projectile.launcher == &turret);
  CHECK(bullet.projectile.equipment == turret.turret->gun);
  CHECK(bullet.projectile.intended_target == LocalTarget(&pirate));
  CHECK(turret.turret->last_attacked_target == LocalTarget(&pirate));
  CHECK_EQ(turret.turret->last_attack_target_tick, first_shot);
  // Verb.TryCastNextBurstShot spends consumeFuelPerShot 1 of the 60-shot barrel.
  CHECK_EQ(*turret.fuel, 59.0f);
  const VerbInstance& verb = turret.turret->verbs[0];
  CHECK(verb.state == VerbState::Bursting);
  CHECK_EQ(verb.burst_shots_left, 1);
  CHECK_EQ(verb.ticks_to_next_burst_shot, 8);

  // VerbsTick runs at the start of the turret's tick, so the 8 ticks between shots count from the next tick:
  // the second and last shot is 8 ticks after the first. Its castCompleteCallback, BurstComplete, sets the
  // cooldown to SecondsToTicks(4.8) = 288, and the same tick's cooldown step takes it to 287.
  tick_until_without_bullets(scene, first_shot + 7);
  CHECK_EQ(scene.listener.spawned_projectiles.size(), 1u);
  tick_until_without_bullets(scene, first_shot + 8);
  REQUIRE(scene.listener.spawned_projectiles.size() == 2u);
  CHECK_EQ(projectiles(scene)[1]->despawned_tick, first_shot + 8);
  CHECK_EQ(*turret.fuel, 58.0f);
  CHECK(turret.turret->verbs[0].state == VerbState::Idle);
  CHECK_EQ(turret.turret->burst_cooldown_ticks_left, 287);

  // The cooldown reaches 0 on tick first_shot + 8 + 287; the next search waits for a hash tick on or after it.
  const int cooled = first_shot + 8 + 287;
  const int reacquire = first_hash_tick(cooled, turret);
  tick_until_without_bullets(scene, cooled);
  CHECK_EQ(turret.turret->burst_cooldown_ticks_left, 0);
  tick_until_without_bullets(scene, reacquire - 1);
  CHECK_EQ(turret.turret->burst_warmup_ticks_left, 0);
  tick_until_without_bullets(scene, reacquire);
  CHECK_EQ(turret.turret->burst_warmup_ticks_left, warmup_ticks(scene, turret, reacquire, 0.25f, 0.75f));
  CHECK(turret.turret->target == LocalTarget(&pirate));
  CHECK_EQ(scene.listener.spawned_projectiles.size(), 2u);
}

TEST_CASE("a turret's shot rolls its aim with ShootingAccuracyTurret and its gun's accuracy") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, "Turret_MiniTurret", {5, 10}, scene.colony, "Steel");
  Pawn& pirate = scene.spawn_human(scene.pirates, {15, 10});
  // ShotReport.HitReportFor with the turret as caster: HitFactorFromShooter is ShootingAccuracyTurret
  // (0.96) to the power of the distance 10, with no pawn band factor; the gun's accuracy lerps AccuracyTouch
  // 0.77 to AccuracyShort 0.70 by (10 - 3) / 9; no weather, a standing human of body size 1, no cover:
  // 0.96^10 * 0.715556 = 0.664833 * 0.715556 = 0.475726.
  CHECK_EQ(scene.stat(turret, "ShootingAccuracyTurret"), 0.96f);
  const float shooter = mathf::pow(0.96f, 10.0f);
  const float weapon = mathf::lerp(0.77f, 0.70f, 7.0f / 9.0f);
  const float aim = shooter * weapon;
  CHECK_NEAR(aim, 0.475726f, 1e-5f);
  const VerbProperties& verb = scene.def("Gun_MiniTurret").verbs[0];
  const ShotReport report = hit_report_for(scene.world, turret, LocalTarget(&pirate), verb, turret.turret->gun,
                                           combat::turret_effective_range(scene.world, turret), 0.0f);
  CHECK_EQ(report.factor_from_shooter_and_distance, shooter);
  CHECK_NEAR(report.factor_from_equipment, weapon, 1e-6f);
  CHECK_NEAR(report.aim_on_target_chance_ignoring_posture, aim, 1e-6f);
  CHECK_EQ(report.pass_cover_chance, 1.0f);

  // Verb_LaunchProjectile.TryCastShot on the turret's kProjectileShot stream of each shot's tick: no
  // forced miss, no cover to pick (no draw), then Rand.Chance(0.475726) for the aim. A hit flies at the
  // pirate (IntendedTarget and NonTargetPawns, a pawn is not full fill); a miss goes wild to a cell. Two
  // bursts (the helper destroys each bullet on its spawn tick, so the pirate stays a target): with seed 7
  // the first burst misses twice and the second hits once.
  tick_until_without_bullets(scene, 1000);
  REQUIRE(scene.listener.spawned_projectiles.size() >= 4u);
  int hits = 0;
  int misses = 0;
  for (const Projectile* bullet : projectiles(scene)) {
    const int tick = bullet->despawned_tick;
    Rand rand(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(tick), static_cast<std::uint32_t>(turret.id),
                                               combat::rng::kProjectileShot, 0});
    if (rand.value() < aim) {
      ++hits;
      CHECK(bullet->projectile.used_target == LocalTarget(&pirate));
      CHECK(bullet->projectile.desired_hit_flags ==
            (ProjectileHitFlags::IntendedTarget | ProjectileHitFlags::NonTargetPawns));
    } else {
      ++misses;
      CHECK(bullet->projectile.used_target.thing == nullptr);
      CHECK(bullet->projectile.used_target.cell.is_valid());
    }
  }
  CHECK(hits > 0);
  CHECK(misses > 0);
}

TEST_CASE("a turret ignores friendly pawns, downed pawns and hostile pawns out of sight") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, "Turret_MiniTurret", {5, 10}, scene.colony, "Steel");
  scene.spawn_human(scene.colony, {15, 10});
  // Pawn.ThreatDisabled holds for a downed pawn, which NeedThreat refuses; GenHostility.HostileTo is false
  // for the colonist; the pirate behind the wall fails NeedLOSToAll (AttackTargetFinder.CanSee).
  Pawn& downed = scene.spawn_human(scene.pirates, {13, 12});
  downed.health.state = PawnHealthState::Down;
  scene.spawn_human(scene.pirates, {15, 4});
  for (int x = 8; x <= 12; ++x) scene.spawn_building("Wall", {x, 5}, "Steel");
  for (int x = 8; x <= 12; ++x) scene.spawn_building("Wall", {x, 6}, "Steel");
  for (int z = 2; z <= 6; ++z) scene.spawn_building("Wall", {12, z}, "Steel");
  const int searches = first_hash_tick(101, turret);
  tick_until_without_bullets(scene, searches + 60);
  CHECK(!turret.turret->target.is_valid());
  CHECK_EQ(turret.turret->burst_warmup_ticks_left, 0);
  CHECK(scene.listener.spawned_projectiles.empty());

  // A standing pirate in sight is taken at the next search.
  Pawn& pirate = scene.spawn_human(scene.pirates, {17, 10});
  const int next = first_hash_tick(scene.world.tick() + 1, turret);
  tick_until_without_bullets(scene, next);
  CHECK(turret.turret->target == LocalTarget(&pirate));
}

TEST_CASE("a turret targets a powered hostile turret and not an unpowered one") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, "Turret_MiniTurret", {5, 10}, scene.colony, "Steel");
  // Building_Turret.ThreatDisabled: an enemy turret without power is no threat.
  Building& dark = spawn_turret(scene, "Turret_MiniTurret", {12, 10}, scene.pirates, "Steel");
  set_power_on(dark, false);
  tick_until_without_bullets(scene, first_hash_tick(101, turret) + 15);
  CHECK(!turret.turret->target.is_valid());
  Building& live = spawn_turret(scene, "Turret_MiniTurret", {16, 10}, scene.pirates, "Steel");
  tick_until_without_bullets(scene, first_hash_tick(scene.world.tick() + 1, turret));
  CHECK(turret.turret->target == LocalTarget(&live));
}

TEST_CASE("cutting a turret's power stops it, and restoring it resumes the search") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, "Turret_MiniTurret", {5, 10}, scene.colony, "Steel");
  Pawn& pirate = scene.spawn_human(scene.pirates, {15, 10});
  const int acquire = first_hash_tick(101, turret);
  tick_until_without_bullets(scene, acquire);
  REQUIRE(turret.turret->burst_warmup_ticks_left > 1);
  // Building_TurretGun.Active is false without power: the next tick drops the target and the warmup
  // (ResetCurrentTarget) and nothing fires, however long it stays dark.
  set_power_on(turret, false);
  CHECK(!combat::turret_active(scene.world, turret));
  tick_until_without_bullets(scene, acquire + 200);
  CHECK(!turret.turret->target.is_valid());
  CHECK_EQ(turret.turret->burst_warmup_ticks_left, 0);
  CHECK(scene.listener.spawned_projectiles.empty());
  // With power back the turret searches again on its next hash tick and fires after the new warmup.
  set_power_on(turret, true);
  const int again = first_hash_tick(acquire + 201, turret);
  tick_until_without_bullets(scene, again);
  CHECK(turret.turret->target == LocalTarget(&pirate));
  const int warmup = warmup_ticks(scene, turret, again, 0.25f, 0.75f);
  tick_until_without_bullets(scene, again + warmup);
  CHECK_EQ(scene.listener.spawned_projectiles.size(), 1u);

  // A power cut freezes the burst cooldown: the countdown runs only while the turret is active.
  tick_until_without_bullets(scene, again + warmup + 8);
  REQUIRE(scene.listener.spawned_projectiles.size() == 2u);
  const int cooldown = turret.turret->burst_cooldown_ticks_left;
  CHECK_EQ(cooldown, 287);
  set_power_on(turret, false);
  tick_until_without_bullets(scene, again + warmup + 108);
  CHECK_EQ(turret.turret->burst_cooldown_ticks_left, cooldown);
  set_power_on(turret, true);
  tick_until_without_bullets(scene, again + warmup + 118);
  CHECK_EQ(turret.turret->burst_cooldown_ticks_left, cooldown - 10);
}

TEST_CASE("an autocannon turret whose barrel runs out ends its burst and stops") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, "Turret_Autocannon", {5, 10}, scene.colony);
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 10});
  // Two shots of barrel left (minimumFueledThreshold 1, consumeFuelPerShot 1).
  *turret.fuel = 2.0f;
  const int acquire = first_hash_tick(101, turret);
  tick_until_without_bullets(scene, acquire);
  REQUIRE(turret.turret->target == LocalTarget(&pirate));
  const int first_shot = acquire + warmup_ticks(scene, turret, acquire, 0.25f, 0.75f);
  // Gun_AutocannonTurret bursts 3 shots 17 ticks apart. The first two spend the barrel to 0
  // (CompRefuelable.Notify_RanOutOfFuel: the turret's CompPowerTrader never output power, so it stays on);
  // at the third Verb.Available refuses (0 < consumeFuelPerShot 1), the burst ends there and BurstComplete
  // sets the 3.5 s cooldown, 210 ticks, which the same tick's cooldown step takes to 209.
  tick_until_without_bullets(scene, first_shot + 17);
  CHECK_EQ(scene.listener.spawned_projectiles.size(), 2u);
  CHECK_EQ(*turret.fuel, 0.0f);
  CHECK(turret.power_on == std::optional<bool>(true));
  CHECK(turret.turret->verbs[0].state == VerbState::Bursting);
  tick_until_without_bullets(scene, first_shot + 34);
  CHECK_EQ(scene.listener.spawned_projectiles.size(), 2u);
  CHECK(turret.turret->verbs[0].state == VerbState::Idle);
  CHECK_EQ(turret.turret->burst_cooldown_ticks_left, 209);
  // After the cooldown TryStartShootSomething finds the verb unavailable and resets the target each time.
  tick_until_without_bullets(scene, first_shot + 34 + 400);
  CHECK(!turret.turret->target.is_valid());
  CHECK_EQ(scene.listener.spawned_projectiles.size(), 2u);
}

TEST_CASE("EMP stuns a turret through CompStunnable and stops its tick for the stun") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, "Turret_MiniTurret", {5, 10}, scene.colony, "Steel");
  Pawn& pirate = scene.spawn_human(scene.pirates, {15, 10});
  const int acquire = first_hash_tick(101, turret);
  tick_until_without_bullets(scene, acquire);
  REQUIRE(turret.turret->target == LocalTarget(&pirate));
  // NerveStun is not among the comp's affectedDamageDefs (Stun, EMP): no stun.
  combat::take_damage(scene.world, turret, damage(scene, "NerveStun", 10.0f, &pirate));
  CHECK_EQ(turret.stunner->stun_ticks_left, 0);
  // Building.PreApplyDamage gives EMP 50 to CompStunnable.ApplyDamage: StunHandler.Notify_DamageApplied
  // stuns for 50 * 30 = 1500 ticks times 1 - EMPResistance (0 for a building); EMP does not harm health, so
  // the turret keeps its hit points.
  const int hit_points = turret.hit_points;
  combat::take_damage(scene.world, turret, damage(scene, "EMP", 50.0f, &pirate));
  CHECK_EQ(turret.stunner->stun_ticks_left, 1500);
  CHECK(turret.stunner->stun_from_emp);
  CHECK_EQ(turret.hit_points, hit_points);
  CHECK(combat::turret_stunned(turret));
  // CompStunnable.CompTick (in ThingWithComps.Tick, before the turret's own work) counts the stun down;
  // while it lasts the turret drops its target and does nothing.
  const int emp_tick = scene.world.tick();
  tick_until_without_bullets(scene, emp_tick + 1);
  CHECK_EQ(turret.stunner->stun_ticks_left, 1499);
  CHECK(!turret.turret->target.is_valid());
  tick_until_without_bullets(scene, emp_tick + 1499);
  CHECK_EQ(turret.stunner->stun_ticks_left, 1);
  CHECK(!turret.turret->target.is_valid());
  CHECK(scene.listener.spawned_projectiles.empty());
  // The stun ends on tick emp_tick + 1500; the turret searches on its first hash tick from then.
  const int resume = first_hash_tick(emp_tick + 1500, turret);
  tick_until_without_bullets(scene, resume - 1);
  CHECK(!turret.turret->target.is_valid());
  tick_until_without_bullets(scene, resume);
  CHECK_EQ(turret.stunner->stun_ticks_left, 0);
  CHECK(turret.turret->target == LocalTarget(&pirate));
}

TEST_CASE("an EMP blast stuns the turrets it reaches and not the pawns of flesh") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, "Turret_MiniTurret", {10, 10}, scene.colony, "Steel");
  Building& autocannon = spawn_turret(scene, "Turret_Autocannon", {12, 12}, scene.colony);
  Building& far = spawn_turret(scene, "Turret_MiniTurret", {20, 10}, scene.colony, "Steel");
  Pawn& colonist = scene.spawn_human(scene.colony, {9, 9});
  // GenExplosion.DoExplosion of EMP (default damage 50) with the EMP grenade's radius 3.5 at (10, 10):
  // DamageWorker.ExplosionDamageThing hands each building in reach 50 EMP, which Building.PreApplyDamage
  // gives to CompStunnable: 1500 ticks. The far turret is out of reach; the human is flesh (no stun).
  combat::ExplosionParams params;
  params.center = {10, 10};
  params.radius = 3.5f;
  params.dam_type = &scene.pack->get<DamageDef>("EMP");
  combat::do_explosion(scene.world, params);
  scene.tick_world(4);
  // Explosion.Tick runs from tick 101, after the turrets, which joined the tick list first. The centre's
  // affect tick is 100 (distance 0), so the mini-turret is stunned on tick 101 and counts down on 102 to
  // 104: 1497. Of the autocannon's cells only (12, 12) is within 3.5 (distance 2.83, affect tick
  // 100 + (int)(2.83 * 1.5) = 104): stunned on tick 104, after its own tick.
  CHECK_EQ(turret.stunner->stun_ticks_left, 1497);
  CHECK(turret.stunner->stun_from_emp);
  CHECK_EQ(autocannon.stunner->stun_ticks_left, 1500);
  CHECK_EQ(far.stunner->stun_ticks_left, 0);
  CHECK_EQ(colonist.combat.stunner.stun_ticks_left, 0);
  CHECK(combat::turret_stunned(turret));
}

TEST_CASE("mortars stay idle while unmanned or out of shells") {
  Scene scene({60, 20});
  scene.world.set_tick(100);
  Building& mortar = spawn_turret(scene, "Turret_Mortar", {5, 10}, scene.colony, "Steel");
  scene.spawn_human(scene.pirates, {50, 10});
  // Building_TurretGun.Tick: a CompMannable turret that nobody mans resets its target and does nothing else.
  REQUIRE(mortar.mannable.has_value());
  tick_until_without_bullets(scene, 200);
  CHECK(!mortar.turret->target.is_valid());
  CHECK(scene.listener.spawned_projectiles.empty());
  Pawn& crew = scene.spawn_human(scene.colony, {5, 9});
  man_for_a_tick(scene.world, mortar, crew);
  scene.world.set_tick(scene.world.tick() + 1);
  combat::turret_tick(scene.world, mortar);
  CHECK(!mortar.turret->target.is_valid());
  CHECK(scene.listener.spawned_projectiles.empty());
}

TEST_CASE("the foam turret and the rocketswarm launcher wait for an activation, and cluster turrets are deferred") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& foam = spawn_turret(scene, "Turret_FoamTurret", {5, 10}, scene.colony, "Steel");
  Building& rockets = spawn_turret(scene, "Turret_RocketswarmLauncher", {5, 4}, scene.colony);
  scene.spawn_human(scene.pirates, {15, 10});
  // CompInteractable: Building_TurretGun.Active needs burstActivated, which only TryActivateBurst sets.
  CHECK(!combat::turret_active(scene.world, foam));
  CHECK(!combat::turret_active(scene.world, rockets));
  tick_until_without_bullets(scene, 200);
  CHECK(!foam.turret->target.is_valid());
  CHECK(!rockets.turret->target.is_valid());
  CHECK(scene.listener.spawned_projectiles.empty());
  // A mechanoid cluster turret wakes through CompWakeUpDormant, which is not modelled.
  Building& cluster = spawn_turret(scene, "Turret_AutoMiniTurret", {30, 10}, nullptr);
  scene.world.set_tick(scene.world.tick() + 1);
  CHECK_THROWS_AS(combat::turret_tick(scene.world, cluster), std::logic_error);
}

TEST_CASE("a killing blow detonates a mini-turret's CompExplosive, whose blast damages the things beside it") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Pawn& pirate = scene.spawn_human(scene.pirates, {30, 10});
  Building& turret = spawn_turret(scene, "Turret_MiniTurret", {10, 10}, scene.colony, "Steel");
  Building& sandbags = scene.spawn_building("Sandbags", {11, 10}, "Steel");
  Pawn& colonist = scene.spawn_human(scene.colony, {10, 11});
  // CompExplosive.CanEverExplodeFromDamage: the turret id's seeded Rand.Value against
  // chanceNeverExplodeFromDamage 0.5.
  REQUIRE(combat::can_ever_explode_from_damage(turret));
  // A Bullet of 120 against the turret's 100 hit points: PostPreApplyDamage detonates at once (external
  // violence at least the hit points), keeping the pirate as instigator (the turret is the player's). The
  // detonation does not destroy the turret (destroyThingOnExplosionSize 9999), so the bullet then kills it.
  CHECK_EQ(turret.hit_points, 100);
  // Mid-warmup on the pirate, as TryStartShootSomething would leave it.
  turret.turret->target = LocalTarget(&pirate);
  turret.turret->burst_warmup_ticks_left = 20;
  combat::take_damage(scene.world, turret, damage(scene, "Bullet", 120.0f, &pirate));
  CHECK(turret.destroyed);
  // Building_TurretGun.DeSpawn's ResetCurrentTarget.
  CHECK(!turret.turret->target.is_valid());
  CHECK_EQ(turret.turret->burst_warmup_ticks_left, 0);
  const std::vector<Explosion*> explosions = scene.spawned<Explosion>(ThingKind::Explosion);
  REQUIRE(explosions.size() == 1u);
  const Explosion& blast = *explosions[0];
  CHECK(blast.position == Cell(10, 10));
  CHECK_EQ(blast.explosion.radius, 3.9f);
  CHECK(blast.explosion.dam_type == &scene.pack->get<DamageDef>("Bomb"));
  CHECK_EQ(blast.explosion.dam_amount, 50);
  CHECK(blast.explosion.instigator == &pirate);
  // The blast reaches the cells next to the centre on the tick after DoExplosion: the sandbags
  // (PassThroughOnly, no damage multiplier) take Bomb 50 times buildingDamageFactorPassable 2 = 100, and
  // the colonist is wounded.
  const int sandbags_hit_points = sandbags.hit_points;
  REQUIRE(sandbags_hit_points > 100);
  scene.tick_world(3);
  CHECK_EQ(sandbags.hit_points, sandbags_hit_points - 100);
  CHECK(!colonist.health.hediffs.empty());
}

TEST_CASE("a pawn in a turret's line of fire within 5 cells is never intercepted") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, "Turret_MiniTurret", {5, 10}, scene.colony, "Steel");
  Pawn& colonist = scene.spawn_human(scene.colony, {8, 10});
  Pawn& pirate = scene.spawn_human(scene.pirates, {15, 10});
  // VerbUtility.InterceptChanceFactorFromDistance from the launch origin, the turret's TrueCenter (5.5, 10.5),
  // to the colonist's cell centre (8.5, 10.5): squared distance 9, within 25, so the factor is 0 and
  // Projectile.CheckForFreeIntercept skips the cell.
  const Vector3 origin = combat::draw_pos(scene.world, turret);
  CHECK_EQ(origin.x, 5.5f);
  CHECK_EQ(origin.z, 10.5f);
  CHECK_EQ(combat::intercept_chance_factor_from_distance(origin, colonist.position), 0.0f);
  // Four bursts fly through the colonist's cell, on target or wild; with seed 7 several may hit any pawn
  // (NonTargetPawns), and none stops at the colonist.
  scene.tick_world(1200);
  REQUIRE(scene.listener.spawned_projectiles.size() == 8u);
  int can_hit_pawns = 0;
  for (const Projectile* bullet : projectiles(scene)) {
    CHECK(bullet->destroyed);
    if (has_flag(bullet->projectile.desired_hit_flags, ProjectileHitFlags::NonTargetPawns)) ++can_hit_pawns;
  }
  CHECK(can_hit_pawns > 0);
  CHECK(colonist.health.hediffs.empty());
  CHECK(!pirate.health.hediffs.empty());
}
