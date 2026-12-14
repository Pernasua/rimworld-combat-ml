// RimWorld.CompProjectileInterceptor: the burnout low-shield
// (BroadshieldProjector) and the skipshield (BulletShieldPsychic) against
// incoming and outgoing fire, a legionary's shield losing its hit points and
// recharging, EMP disarming a shield, activation, and the shields burning out
// (CompDestroyAfterDelay).

#include <memory>
#include <optional>
#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

Thing& spawn_shield(Scene& scene, const char* def, Cell cell) {
  // Verb_DeployBroadshield and CompAbilityEffect_Spawn spawn the shield with
  // GenSpawn.Spawn(def, cell, map): no faction.
  Thing& shield = scene.make(def);
  spawn(scene.world, shield, cell);
  return shield;
}

// A projectile of the def launched from the shooter's draw position at a
// cell, as Verb_LaunchProjectile launches one, hitting only the world (no
// pawn takes it on the way).
Projectile& fire_at(Scene& scene, Pawn& shooter, Cell cell, const char* def = "Bullet_AssaultRifle",
                    std::uint16_t sub = 50) {
  Projectile& bullet = *as_projectile(scene.make(def));
  spawn(scene.world, bullet, shooter.position);
  combat::LaunchParams params;
  params.launcher = &shooter;
  params.origin = combat::draw_pos(scene.world, shooter);
  params.used_target = LocalTarget(cell);
  params.intended_target = LocalTarget(cell);
  params.hit_flags = ProjectileHitFlags::NonTargetWorld;
  Rand rand = scene.world.rand(combat::rng::kProjectileShot, shooter.id, sub);
  combat::launch(scene.world, bullet, params, rand);
  return bullet;
}

// The projectiles a pawn launched, in spawn order.
std::vector<Projectile*> shots_of(Scene& scene, const Thing& launcher) {
  std::vector<Projectile*> shots;
  for (ThingId id : scene.listener.spawned_projectiles) {
    Projectile* projectile = as_projectile(*scene.world.find(id));
    if (projectile->projectile.launcher == &launcher) shots.push_back(projectile);
  }
  return shots;
}

void tick_until_gone(Scene& scene, const std::vector<Projectile*>& shots, int max_ticks = 200) {
  for (int i = 0; i < max_ticks; ++i) {
    bool all = true;
    for (const Projectile* shot : shots) all = all && shot->destroyed;
    if (all && scene.spawned<Explosion>(ThingKind::Explosion).empty()) return;
    scene.tick_world();
  }
}

// Both pawns aim their assault rifles at each other at once.
void exchange_bursts(Scene& scene, Pawn& a, Pawn& b) {
  const std::optional<VerbRef> a_verb = combat::try_get_attack_verb(scene.world, a, &b);
  const std::optional<VerbRef> b_verb = combat::try_get_attack_verb(scene.world, b, &a);
  REQUIRE(a_verb.has_value());
  REQUIRE(b_verb.has_value());
  REQUIRE(combat::start_attack(scene.world, a, *a_verb, &b));
  REQUIRE(combat::start_attack(scene.world, b, *b_verb, &a));
  // Warmup 60 ticks, then three shots 10 ticks apart (Gun_AssaultRifle).
  scene.tick_world(140);
  std::vector<Projectile*> shots = shots_of(scene, a);
  for (Projectile* shot : shots_of(scene, b)) shots.push_back(shot);
  tick_until_gone(scene, shots);
}

}  // namespace

TEST_CASE("a burnout low-shield stops a hostile rifle burst from outside and lets the burst from inside out") {
  // BroadshieldProjector: radius 4.9 around (20.5, 10.5), interceptOutgoingProjectiles false, no faction.
  // The pirate's bullets fly west from x 30.5: each crosses the outline near x 25.4, where
  // CheckIntercept stops it (Impact with blockedByShield) before it can reach the colonist at x 21. The
  // colonist's bullets start inside the radius: the tick each leaves it, its last exact position is still
  // inside, so the shield lets it pass, and outside the circle it only moves away.
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Thing& projector = spawn_shield(scene, "BroadshieldProjector", {20, 10});
  Pawn& colonist = scene.spawn_human(scene.colony, {21, 10}, 20);
  Pawn& pirate = scene.spawn_human(scene.pirates, {30, 10}, 20);
  scene.equip(colonist, "Gun_AssaultRifle");
  scene.equip(pirate, "Gun_AssaultRifle");
  CHECK(combat::interceptor_active(scene.world, projector));
  exchange_bursts(scene, pirate, colonist);

  const std::vector<Projectile*> incoming = shots_of(scene, pirate);
  REQUIRE(incoming.size() == 3u);
  // Stopped outside the bubble: the cell of a last exact position outside radius 4.9 of (20.5, 10.5) lies
  // at least 4.9 - 0.5 * sqrt(2) from (20, 10).
  for (const Projectile* shot : incoming) {
    CHECK(shot->destroyed);
    CHECK(shot->position.distance_to({20, 10}) >= 4.0f);
  }
  CHECK(colonist.health.hediffs.empty());
  CHECK(projector.interceptor->last_intercept_ticks > 100);
  const std::vector<Projectile*> outgoing = shots_of(scene, colonist);
  REQUIRE(outgoing.size() == 3u);
  for (const Projectile* shot : outgoing) {
    CHECK(shot->destroyed);
    CHECK(shot->position.distance_to({20, 10}) >= 7.0f);
  }

  // Without the shield the same burst reaches the colonist.
  Scene open({40, 20});
  open.world.set_tick(100);
  Pawn& open_colonist = open.spawn_human(open.colony, {21, 10}, 20);
  Pawn& open_pirate = open.spawn_human(open.pirates, {30, 10}, 20);
  open.equip(open_colonist, "Gun_AssaultRifle");
  open.equip(open_pirate, "Gun_AssaultRifle");
  exchange_bursts(open, open_pirate, open_colonist);
  CHECK(!open_colonist.health.hediffs.empty());
}

TEST_CASE("a skipshield stops projectiles both ways, whoever fired them") {
  // BulletShieldPsychic: radius 4.9, interceptOutgoingProjectiles and interceptNonHostileProjectiles, no
  // faction. A bullet leaving the bubble crosses its outline (inside to outside) and is stopped there.
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Thing& skipshield = spawn_shield(scene, "BulletShieldPsychic", {20, 10});
  Pawn& colonist = scene.spawn_human(scene.colony, {21, 10}, 20);
  Pawn& pirate = scene.spawn_human(scene.pirates, {30, 10}, 20);
  Projectile& out = fire_at(scene, colonist, {35, 10});
  Projectile& in = fire_at(scene, pirate, {15, 10});
  Pawn& ally = scene.spawn_human(scene.colony, {32, 12}, 20);
  Projectile& friendly = fire_at(scene, ally, {15, 10});
  tick_until_gone(scene, {&out, &in, &friendly});
  CHECK(out.destroyed);
  CHECK(out.position.x <= 25);
  CHECK(in.position.x >= 25);
  CHECK(friendly.position.x >= 25);
  CHECK(skipshield.interceptor->last_intercept_ticks > 100);
}

TEST_CASE("a legionary's shield loses each bullet's damage, goes down at 0 and comes back full after its charge") {
  // Mech_Legionary: radius 3, 200 hit points, chargeDurationTicks 5400, hitPointsRestoreInstantlyAfterCharge,
  // a hit point back every 240 hash ticks while not charging. Bullet_AssaultRifle deals 11: 18 bullets leave
  // 200 - 198 = 2, the 19th takes it to 0, which starts the charge and drops the shield.
  Scene scene({40, 20});
  Pawn& shooter = scene.spawn_human(scene.colony, {35, 10});
  Pawn& legionary = *as_pawn(scene.make("Mech_Legionary"));
  legionary.kind_def = &scene.pack->get<PawnKindDef>("Mech_Legionary");
  legionary.faction = scene.pirates->id;
  spawn(scene.world, legionary, {20, 10});
  REQUIRE(legionary.interceptor.has_value());
  CHECK_EQ(legionary.interceptor->current_hit_points, 200);
  CHECK_EQ(combat::interceptor_hit_points_max(legionary), 200);
  // Fire from a tick with no recharge tick in the next 60, so the count is exact.
  int launch = 100;
  const auto recharge_within = [&](int from) {
    for (int t = from; t <= from + 60; ++t) {
      if (gen::is_hash_interval_tick(t, static_cast<int>(legionary.id), 240)) return true;
    }
    return false;
  };
  while (recharge_within(launch)) ++launch;
  scene.world.set_tick(launch);
  std::vector<Projectile*> volley;
  for (int i = 0; i < 19; ++i) volley.push_back(&fire_at(scene, shooter, {5, 10}, "Bullet_AssaultRifle", static_cast<std::uint16_t>(100 + i)));
  int down = -1;
  for (int i = 0; i < 60 && down < 0; ++i) {
    scene.tick_world();
    if (legionary.interceptor->current_hit_points == 0) down = scene.world.tick();
  }
  REQUIRE(down > 0);
  for (const Projectile* shot : volley) {
    CHECK(shot->destroyed);
    CHECK(shot->position.x >= 22);
  }
  CHECK_EQ(legionary.interceptor->started_charging_tick, down);
  CHECK(!combat::interceptor_active(scene.world, legionary));
  CHECK_EQ(combat::interceptor_charging_ticks_left(scene.world, legionary), 5400);
  CHECK(legionary.health.hediffs.empty());

  // While it charges, a bullet flies through the bubble (no pawn on its way can take it).
  const int intercepted = legionary.interceptor->last_intercept_ticks;
  Projectile& through = fire_at(scene, shooter, {5, 10}, "Bullet_AssaultRifle", 200);
  tick_until_gone(scene, {&through});
  CHECK(through.position.x <= 6);
  CHECK_EQ(legionary.interceptor->last_intercept_ticks, intercepted);

  // CompTick on tick down + 5400: ChargingTicksLeft is 0, so the hit points come back at once and the
  // charge cycle ends.
  while (scene.world.tick() < down + 5399) scene.tick_world();
  CHECK_EQ(legionary.interceptor->current_hit_points, 0);
  CHECK(!combat::interceptor_active(scene.world, legionary));
  scene.tick_world();
  CHECK_EQ(legionary.interceptor->current_hit_points, 200);
  CHECK_EQ(legionary.interceptor->started_charging_tick, -1);
  CHECK(combat::interceptor_active(scene.world, legionary));
}

TEST_CASE("an EMP blast disarms a low-shield for 600 ticks, and an EMP shell it stops disarms it too") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Thing& projector = spawn_shield(scene, "BroadshieldProjector", {20, 10});
  // An EMP blast of radius 3.5 centred two cells south: the projector's cell is affected 3 ticks after the
  // blast (1.5 ticks a cell), and CompProjectileInterceptor.PostPreApplyDamage passes the EMP damage to the
  // comp's StunHandler with amount disarmedByEmpForTicks / 30 = 20: stunned 20 * 30 = 600 ticks (EMP has
  // no constant duration; EMPResistance is 0).
  combat::ExplosionParams blast;
  blast.center = {20, 12};
  blast.radius = 3.5f;
  blast.dam_type = &scene.pack->get<DamageDef>("EMP");
  combat::do_explosion(scene.world, blast);
  scene.tick_world(3);
  CHECK_EQ(projector.interceptor->stunner.stun_ticks_left, 600);
  CHECK(projector.interceptor->stunner.stun_from_emp);
  CHECK(!combat::interceptor_active(scene.world, projector));
  // The stun counts down in CompTick from the next tick; the shield is back once it reaches 0.
  scene.tick_world(599);
  CHECK(!combat::interceptor_active(scene.world, projector));
  scene.tick_world();
  CHECK_EQ(projector.interceptor->stunner.stun_ticks_left, 0);
  CHECK(combat::interceptor_active(scene.world, projector));

  // An EMP launcher shell from outside: CheckIntercept stops it (its damage def is EMP), BreakShieldEmp
  // disarms the shield for 600 ticks, and Projectile_Explosive.Impact with blockedByShield explodes it at
  // once where it was stopped, outside the bubble. A rifle bullet right after flies through, past the
  // projector's cell (which it could hit as a world thing).
  Pawn& pirate = scene.spawn_human(scene.pirates, {32, 10});
  Projectile& shell = fire_at(scene, pirate, {20, 10}, "Bullet_EMPLauncher", 60);
  int stopped = -1;
  for (int i = 0; i < 60 && stopped < 0; ++i) {
    scene.tick_world();
    if (shell.destroyed) stopped = scene.world.tick();
  }
  REQUIRE(stopped > 0);
  CHECK(shell.position.x >= 25);
  CHECK_EQ(projector.interceptor->last_intercept_ticks, stopped);
  CHECK_EQ(projector.interceptor->stunner.stun_ticks_left, 600);
  CHECK_EQ(scene.spawned<Explosion>(ThingKind::Explosion).size(), 1u);
  Projectile& bullet = fire_at(scene, pirate, {15, 13}, "Bullet_AssaultRifle", 61);
  tick_until_gone(scene, {&bullet});
  CHECK(bullet.position.x <= 16);
  CHECK_EQ(projector.interceptor->last_intercept_ticks, stopped);
}

TEST_CASE("the low-shield burns out 1800 ticks after it spawns and the skipshield vanishes after 900") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Thing& projector = spawn_shield(scene, "BroadshieldProjector", {10, 10});
  Thing& skipshield = spawn_shield(scene, "BulletShieldPsychic", {30, 10});
  // CompDestroyAfterDelay.CompTick: destroyed once spawnTick + delayTicks - TicksGame reaches 0.
  scene.tick_world(899);
  CHECK(skipshield.spawned);
  scene.tick_world();
  CHECK_EQ(scene.world.tick(), 1000);
  CHECK(skipshield.destroyed);
  CHECK(projector.spawned);
  scene.tick_world(899);
  CHECK(combat::interceptor_active(scene.world, projector));
  scene.tick_world();
  CHECK_EQ(scene.world.tick(), 1900);
  CHECK(projector.destroyed);
  CHECK(!combat::interceptor_active(scene.world, projector));
  CHECK(scene.map->lister_things().things_in_group(ThingRequestGroup::ProjectileInterceptor).empty());
}

TEST_CASE("an activated shield is up for its active duration, then charges; Deactivate ends it at once") {
  // A copy of the low-shield's def whose interceptor is activated for 100 ticks, with 50 hit points that
  // recharge over 60 ticks (the properties of an activated shield, as Odyssey's gravship shield has them).
  Scene scene({40, 20});
  ThingDef def = scene.def("BroadshieldProjector");
  auto props = std::make_shared<CompProperties_ProjectileInterceptor>(
      *def.comp_properties<CompProperties_ProjectileInterceptor>());
  props->activated = true;
  props->active_duration = 100;
  props->hit_points = 50;
  props->charge_duration_ticks = 60;
  props->recharge_hit_points_interval_ticks = 100000;
  def.comps[0] = props;
  scene.world.set_tick(100);
  Thing& shield = make_thing(scene.world, &def);
  spawn(scene.world, shield, {20, 10});
  // Never activated: activatedTick -999999 + 100 lies long past.
  CHECK(!combat::interceptor_active(scene.world, shield));
  scene.tick_world(100);
  combat::interceptor_activate(scene.world, shield);
  CHECK_EQ(combat::interceptor_remaining_ticks(scene.world, shield), 100);
  CHECK(combat::interceptor_active(scene.world, shield));
  // Active through TicksGame 300 = activatedTick + activeDuration, whose CompTick starts a charge.
  scene.tick_world(100);
  CHECK_EQ(scene.world.tick(), 300);
  CHECK_EQ(shield.interceptor->started_charging_tick, 300);
  CHECK(combat::interceptor_active(scene.world, shield));
  scene.tick_world();
  CHECK(!combat::interceptor_active(scene.world, shield));
  CHECK(combat::interceptor_charging(scene.world, shield));
  // The charge ends 60 ticks on (ChargingTicksLeft 0 clears it); the active window has passed.
  scene.tick_world(59);
  CHECK_EQ(shield.interceptor->started_charging_tick, -1);
  CHECK(!combat::interceptor_active(scene.world, shield));
  combat::interceptor_activate(scene.world, shield);
  CHECK(combat::interceptor_active(scene.world, shield));
  combat::interceptor_deactivate(scene.world, shield);
  CHECK_EQ(shield.interceptor->started_charging_tick, scene.world.tick());
  CHECK_EQ(combat::interceptor_remaining_ticks(scene.world, shield), 0);
  scene.tick_world();
  CHECK(!combat::interceptor_active(scene.world, shield));
}

TEST_CASE("a damageless spawns-pawn projectile hitting a hitpoint shield subtracts 1 hp instead of throwing") {
  Scene scene({40, 20});
  Pawn& legionary = *as_pawn(scene.make("Mech_Legionary"));
  legionary.kind_def = &scene.pack->get<PawnKindDef>("Mech_Legionary");
  legionary.faction = scene.colony->id;
  spawn(scene.world, legionary, {20, 10});
  REQUIRE(legionary.interceptor.has_value());
  int launch = 100;
  const auto recharge_within = [&](int from) {
    for (int t = from; t <= from + 60; ++t) {
      if (gen::is_hash_interval_tick(t, static_cast<int>(legionary.id), 240)) return true;
    }
    return false;
  };
  while (recharge_within(launch)) ++launch;
  scene.world.set_tick(launch);
  legionary.interceptor->current_hit_points = 1;
  Pawn& shooter = scene.spawn_human(scene.pirates, {30, 10});
  const ThingDef& hunter_def = scene.def("Grenade_HunterPack");
  CHECK_EQ(combat::projectile_damage_amount(scene.world, hunter_def, nullptr), 1);

  Projectile& capsule = fire_at(scene, shooter, {5, 10}, "Grenade_HunterPack", 77);
  tick_until_gone(scene, {&capsule});
  CHECK(capsule.destroyed);
  CHECK(legionary.interceptor->last_intercept_ticks > launch);
  CHECK_EQ(legionary.interceptor->current_hit_points, 0);
  CHECK(!combat::interceptor_active(scene.world, legionary));
}
