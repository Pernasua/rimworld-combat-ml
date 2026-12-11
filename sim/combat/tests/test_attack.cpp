// Verb.TryStartCastOn and the cast lifecycle (Stance_Warmup, the burst,
// Stance_Cooldown) for a ranged weapon, in Pawn.Tick's order.

#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

struct ShotTrace {
  std::vector<int> shot_ticks;
  // The stance at the end of each shot's tick.
  std::vector<Stance> stances;
};

ShotTrace run_burst(Scene& scene, Pawn& shooter, Pawn& target, int shots, int max_ticks = 400) {
  ShotTrace trace;
  std::size_t seen = scene.listener.spawned_projectiles.size();
  for (int i = 0; i < max_ticks && static_cast<int>(trace.shot_ticks.size()) < shots; ++i) {
    scene.tick({&shooter, &target});
    if (scene.listener.spawned_projectiles.size() > seen) {
      seen = scene.listener.spawned_projectiles.size();
      trace.shot_ticks.push_back(scene.world.tick());
      trace.stances.push_back(shooter.combat.stance);
    }
  }
  return trace;
}

}  // namespace

TEST_CASE("an assault rifle warms up for 60 ticks, fires at T, T+9 and T+19, then cools down for 102") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {25, 10});
  Thing& rifle = scene.equip(shooter, "Gun_AssaultRifle");
  scene.world.set_tick(100);

  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, shooter, &target);
  REQUIRE(verb.has_value());
  CHECK_EQ(verb->owner, rifle.id);
  // Gun_AssaultRifle: warmupTime 1.0 s, burstShotCount 3, ticksBetweenBurstShots
  // 10, RangedWeapon_Cooldown 1.7 s. A plain colonist's AimingDelayFactor and
  // RangedCooldownFactor are 1 and a Normal rifle's warmup multiplier is 1, so
  // the warmup is SecondsToTicks(1.0) = 60 and the cooldown SecondsToTicks(1.7) = 102.
  CHECK_NEAR(scene.stat(shooter, "AimingDelayFactor"), 1.0f, 1e-6f);
  CHECK_NEAR(scene.stat(rifle, "RangedWeapon_WarmupMultiplier"), 1.0f, 1e-6f);
  CHECK_NEAR(scene.stat(rifle, "RangedWeapon_Cooldown"), 1.7f, 1e-6f);
  const std::optional<combat::VerbInfo> info = combat::verb_info(scene.world, shooter, *verb, &target);
  REQUIRE(info.has_value());
  CHECK_EQ(info->warmup_ticks, 60);
  CHECK_EQ(info->cooldown_ticks, 102);

  // TryStartCastOn runs from a job driver, after the pawn's stance ticked on
  // tick 100: Stance_Warmup(60) starts counting on tick 101.
  REQUIRE(combat::start_attack(scene.world, shooter, *verb, &target));
  CHECK_EQ(shooter.combat.stance.kind, StanceKind::Warmup);
  CHECK_EQ(shooter.combat.stance.ticks_left, 60);
  CHECK(shooter.combat.stance.focus.thing == &target);
  CHECK(shooter.combat.full_body_busy());

  const ShotTrace trace = run_burst(scene, shooter, target, 3);
  // The warmup reaches 0 in StanceTick on tick 160 and Stance_Warmup.Expire
  // fires the first shot (Verb.WarmupComplete) with ticksToNextBurstShot = 10
  // and Stance_Cooldown(11). The rifle's VerbsTick runs later in the same
  // Pawn.Tick (Pawn_EquipmentTracker.EquipmentTrackerTick follows the stance
  // tracker), so its first decrement is on tick 160 itself: the second shot
  // comes at 169, and the third 10 VerbTicks after that, at 179.
  REQUIRE(trace.shot_ticks.size() == 3u);
  CHECK_EQ(trace.shot_ticks[0], 160);
  CHECK_EQ(trace.shot_ticks[1], 169);
  CHECK_EQ(trace.shot_ticks[2], 179);
  for (int i = 0; i < 2; ++i) {
    CHECK_EQ(trace.stances[static_cast<std::size_t>(i)].kind, StanceKind::Cooldown);
    CHECK_EQ(trace.stances[static_cast<std::size_t>(i)].ticks_left, 11);
  }
  // After the last shot the verb is idle and the pawn cools down for the
  // verb's AdjustedCooldownTicks.
  CHECK_EQ(trace.stances[2].kind, StanceKind::Cooldown);
  CHECK_EQ(trace.stances[2].ticks_left, 102);
  const VerbInstance& instance = *std::ranges::find_if(shooter.combat.verbs, [&](const VerbInstance& v) {
    return v.ref == *verb;
  });
  CHECK_EQ(instance.state, VerbState::Idle);
  CHECK_EQ(instance.last_shot_tick, 179);
  // Stance_Cooldown(102) set on tick 179 counts down from tick 180 and
  // expires on tick 281.
  while (scene.world.tick() < 280) scene.tick({&shooter, &target});
  CHECK_EQ(shooter.combat.stance.kind, StanceKind::Cooldown);
  CHECK_EQ(shooter.combat.stance.ticks_left, 1);
  scene.tick({&shooter, &target});
  CHECK_EQ(shooter.combat.stance.kind, StanceKind::Mobile);
  CHECK(!shooter.combat.full_body_busy());
}

TEST_CASE("each shot that goes off notifies the mind state and draws the attack sound chance") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {25, 10});
  scene.equip(shooter, "Gun_Revolver");
  shooter.ai.mind.enemy_target = &target;
  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, shooter, &target);
  REQUIRE(verb.has_value());
  REQUIRE(combat::start_attack(scene.world, shooter, *verb, &target));
  scene.listener.events.clear();
  run_burst(scene, shooter, target, 1);
  // Stance_Warmup.StanceTick reports engaging the enemy target on each aiming
  // tick; the shot then reports engaging it and attacking it
  // (Verb.TryCastNextBurstShot).
  REQUIRE(scene.listener.events.size() >= 2u);
  const std::string id = std::to_string(shooter.id);
  CHECK_EQ(scene.listener.events[scene.listener.events.size() - 2], "engaged " + id);
  CHECK_EQ(scene.listener.events.back(), "attacked " + id);
  // Pawn.Notify_UsedVerb opened the caster's sound-chance stream on the shot's tick.
  CHECK_EQ(shooter.combat_rng.tick, scene.world.tick());
}

TEST_CASE("a warmup ends when the target goes down or the shot line is lost, and pauses while stunned") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {15, 10});
  scene.equip(shooter, "Gun_AssaultRifle");
  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, shooter, &target);
  REQUIRE(verb.has_value());

  REQUIRE(combat::start_attack(scene.world, shooter, *verb, &target));
  scene.tick({&shooter, &target});
  CHECK_EQ(shooter.combat.stance.ticks_left, 59);
  // Stance_Busy.StanceTick holds the countdown while stunned, and
  // Stance_Warmup skips its checks. StunHandlerTick runs first in
  // StanceTrackerTick, so a 5-tick stun freezes 4 stance ticks: on the fifth
  // the stun reaches 0 before the stance ticks.
  combat::stun_for(shooter, 5);
  for (int i = 0; i < 4; ++i) scene.tick({&shooter, &target});
  CHECK_EQ(shooter.combat.stance.kind, StanceKind::Warmup);
  CHECK_EQ(shooter.combat.stance.ticks_left, 59);
  scene.tick({&shooter, &target});
  CHECK_EQ(shooter.combat.stunner.stun_ticks_left, 0);
  CHECK_EQ(shooter.combat.stance.ticks_left, 58);

  // A target that was standing when the aim began and is now downed ends it.
  target.health.state = PawnHealthState::Down;
  scene.tick({&shooter, &target});
  CHECK_EQ(shooter.combat.stance.kind, StanceKind::Mobile);
  target.health.state = PawnHealthState::Mobile;

  // A wall raised between them ends the next warmup at its first tick.
  REQUIRE(combat::start_attack(scene.world, shooter, *verb, &target));
  scene.spawn_building("Wall", {10, 9}, "Steel");
  scene.spawn_building("Wall", {10, 10}, "Steel");
  scene.spawn_building("Wall", {10, 11}, "Steel");
  scene.tick({&shooter, &target});
  CHECK_EQ(shooter.combat.stance.kind, StanceKind::Mobile);
  CHECK(!combat::start_attack(scene.world, shooter, *verb, &target));
}

TEST_CASE("a stun ends a running burst and the shield belt blocks ranged casting") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {25, 10});
  scene.equip(shooter, "Gun_AssaultRifle");
  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, shooter, &target);
  REQUIRE(verb.has_value());
  REQUIRE(combat::start_attack(scene.world, shooter, *verb, &target));
  const ShotTrace first = run_burst(scene, shooter, target, 1);
  REQUIRE(first.shot_ticks.size() == 1u);
  // Verb.VerbTick resets a bursting verb whose pawn is stunned.
  combat::stun_for(shooter, 30);
  const std::size_t shots = scene.listener.spawned_projectiles.size();
  for (int i = 0; i < 25; ++i) scene.tick({&shooter, &target});
  CHECK_EQ(scene.listener.spawned_projectiles.size(), shots);
  const VerbInstance& instance = *std::ranges::find_if(shooter.combat.verbs, [&](const VerbInstance& v) {
    return v.ref == *verb;
  });
  CHECK_EQ(instance.state, VerbState::Idle);
  CHECK_EQ(instance.burst_shots_left, 0);

  // CompShield.CompAllowVerbCast refuses Verb_LaunchProjectile verbs, so
  // Verb.CanHitTargetFrom fails and the cast does not start.
  Pawn& belted = scene.spawn_human(scene.colony, {5, 12});
  scene.equip(belted, "Gun_AssaultRifle");
  Thing& belt = make_thing(scene.world, &scene.def("Apparel_ShieldBelt"));
  belted.apparel.push_back(&belt);
  belt.holder = &belted;
  const std::optional<VerbRef> belted_verb = combat::try_get_attack_verb(scene.world, belted, &target);
  REQUIRE(belted_verb.has_value());
  CHECK(!combat::can_hit_target(scene.world, belted, *belted_verb, &target));
  CHECK(!combat::start_attack(scene.world, belted, *belted_verb, &target));
}

TEST_CASE("Pawn.TryStartAttack picks the primary weapon and refuses a busy or non-violent pawn") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {15, 10});
  scene.equip(shooter, "Gun_Revolver");
  CHECK(combat::try_start_attack(scene.world, shooter, &target));
  CHECK_EQ(shooter.combat.stance.kind, StanceKind::Warmup);
  // Pawn_StanceTracker.FullBodyBusy.
  CHECK(!combat::try_start_attack(scene.world, shooter, &target));
  // A deferred projectile class (Projectile_HellsphereCannon) is rejected
  // before anything changes.
  Pawn& gunner = scene.spawn_human(scene.colony, {5, 12});
  scene.equip(gunner, "Gun_HellsphereCannon");
  const std::optional<VerbRef> cannon = combat::try_get_attack_verb(scene.world, gunner, &target);
  REQUIRE(cannon.has_value());
  CHECK_THROWS_AS(combat::start_attack(scene.world, gunner, *cannon, &target), std::logic_error);
  CHECK_EQ(gunner.combat.stance.kind, StanceKind::Mobile);
}

TEST_CASE("a shot resolves as a wild miss, a miss into cover or a hit on target, rolled in that order") {
  // Verb_LaunchProjectile.TryCastShot on the caster's shot stream: one cover
  // thing makes GetRandomCoverToMissInto pick without a draw; the first draw
  // is the aim roll against AimOnTargetChance_IgnoringPosture (a wild miss
  // launches at a cell), the second the cover roll against PassCoverChance (a
  // miss into the sandbags), else the shot goes at the target. Shooting 6 at
  // 10 cells and sandbags (fillPercent 0.55) straight in front of the target
  // give an aim chance of about 0.46 and a pass-cover chance of 0.45.
  int wild = 0;
  int cover = 0;
  int on_target = 0;
  for (std::uint64_t seed = 1; seed <= 60; ++seed) {
    Scene scene(IntVec2{30, 20}, seed);
    Pawn& shooter = scene.spawn_human(scene.colony, {5, 10}, 6);
    Pawn& target = scene.spawn_human(scene.pirates, {15, 10});
    Building& sandbags = scene.spawn_building("Sandbags", {14, 10}, "Cloth");
    Thing& revolver = scene.equip(shooter, "Gun_Revolver");
    const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, shooter, &target);
    REQUIRE(verb.has_value());
    const std::optional<combat::VerbInfo> info = combat::verb_info(scene.world, shooter, *verb, &target);
    REQUIRE(info.has_value());
    const ShotReport report = hit_report_for(scene.world, shooter, &target, *info->properties, &revolver,
                                             info->effective_range, info->effective_min_range);
    REQUIRE(report.covers.size() == 1u);
    REQUIRE(combat::start_attack(scene.world, shooter, *verb, &target));
    run_burst(scene, shooter, target, 1);
    REQUIRE(scene.listener.spawned_projectiles.size() == 1u);
    const Projectile& bullet = *as_projectile(*scene.world.find(scene.listener.spawned_projectiles[0]));
    Rand rolls(seed, RngStreamKey{static_cast<std::uint32_t>(scene.world.tick()),
                                  static_cast<std::uint32_t>(shooter.id), combat::rng::kProjectileShot, 0});
    if (rolls.value() >= report.aim_on_target_chance_ignoring_posture) {
      CHECK(bullet.projectile.used_target.thing == nullptr);
      CHECK(!has_flag(bullet.projectile.desired_hit_flags, ProjectileHitFlags::IntendedTarget));
      ++wild;
    } else if (rolls.value() >= report.pass_cover_chance) {
      CHECK(bullet.projectile.used_target.thing == &sandbags);
      CHECK(bullet.projectile.desired_hit_flags == (ProjectileHitFlags::NonTargetWorld |
                                                    ProjectileHitFlags::NonTargetPawns));
      ++cover;
    } else {
      CHECK(bullet.projectile.used_target.thing == &target);
      CHECK(bullet.projectile.desired_hit_flags == (ProjectileHitFlags::IntendedTarget |
                                                    ProjectileHitFlags::NonTargetPawns));
      ++on_target;
    }
    CHECK(bullet.projectile.intended_target.thing == &target);
    CHECK(bullet.projectile.target_cover_def == sandbags.def);
  }
  CHECK(wild > 0);
  CHECK(cover > 0);
  CHECK(on_target > 0);
}

TEST_CASE("a forced-miss weapon lands on a radial cell around the target, then flips for the hit flags") {
  // Verb_LaunchProjectile.GetForcedMissTarget: Rand.Range(0, NumCellsInRadius(r))
  // indexes GenRadial.RadialPattern around the target cell; at 10 cells
  // (squared 100, at least 49) CalculateAdjustedForcedMiss keeps the full
  // radius 3. Off the target cell, the flags are NonTargetWorld, or All on a
  // Rand.Chance(0.5).
  int forced = 0;
  for (std::uint64_t seed = 1; seed <= 30; ++seed) {
    Scene scene(IntVec2{30, 20}, seed);
    ThingDef scattergun = scene.def("Gun_Revolver");
    scattergun.verbs[0].forced_miss_radius = 3.0f;
    Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
    Pawn& target = scene.spawn_human(scene.pirates, {15, 10});
    Thing& gun = make_thing(scene.world, &scattergun);
    shooter.equipment.push_back(&gun);
    gun.holder = &shooter;
    const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, shooter, &target);
    REQUIRE(verb.has_value());
    REQUIRE(combat::start_attack(scene.world, shooter, *verb, &target));
    run_burst(scene, shooter, target, 1);
    REQUIRE(scene.listener.spawned_projectiles.size() == 1u);
    const Projectile& bullet = *as_projectile(*scene.world.find(scene.listener.spawned_projectiles[0]));
    Rand rolls(seed, RngStreamKey{static_cast<std::uint32_t>(scene.world.tick()),
                                  static_cast<std::uint32_t>(shooter.id), combat::rng::kProjectileShot, 0});
    const int index = rolls.range(0, gen_radial::num_cells_in_radius(3.0f));
    const Cell miss = target.position + gen_radial::radial_pattern()[static_cast<std::size_t>(index)];
    if (miss == target.position) continue;
    ++forced;
    CHECK(bullet.projectile.used_target == LocalTarget(miss));
    const ProjectileHitFlags flags =
        rolls.chance(0.5f) ? ProjectileHitFlags::All : ProjectileHitFlags::NonTargetWorld;
    CHECK(bullet.projectile.desired_hit_flags == flags);
  }
  CHECK(forced > 0);
}
