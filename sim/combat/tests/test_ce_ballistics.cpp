// Combat Extended's shooting and projectile flight (combat/ce_shooting.hpp,
// combat/ce_projectile.hpp, combat/ce_collision.hpp, combat/ce_trajectory.hpp)
// on the Combat Extended pack set: the trajectory's height and range, the
// shift vector's sway, recoil and spread, buckshot's pellets, a wall that
// blocks, a target hit after it left the map, a shot over low cover, and
// standing against crouching behind sandbags and an embrasure over many
// shots. The numbers come from CE's C# (CombatExtended 1.6.7.4.0) and the CE
// pack, with the derivations beside them.

#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "ce_fixture.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_trajectory.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::CeScene;

namespace {

const VerbInstance& verb_instance(const Pawn& pawn, VerbRef ref) {
  for (const VerbInstance& verb : pawn.combat.verbs) {
    if (verb.ref == ref) return verb;
  }
  throw std::logic_error("the pawn has no instance of the verb");
}

// A colonist at (5, 10) with the weapon in the fire and aim mode, its
// magazine full.
Pawn& shooter(CeScene& scene, std::string_view weapon, FireMode fire, AimMode aim, Cell cell = {5, 10}) {
  Pawn& pawn = scene.spawn_human(scene.colony, cell);
  Thing& gun = scene.arm(pawn, weapon);
  combat::ce::try_set_fire_mode(gun, fire);
  combat::ce::try_set_aim_mode(gun, aim);
  return pawn;
}

// Ticks until the projectiles made from `first` on have all landed or left,
// at most `limit` ticks; returns the ones made.
std::vector<Thing*> run_until_landed(CeScene& scene, std::size_t first, int limit = 600) {
  for (int i = 0; i < limit; ++i) {
    scene.tick_world();
    const std::vector<Thing*> made = scene.ce_projectiles();
    if (made.size() <= first) continue;
    bool flying = false;
    for (std::size_t j = first; j < made.size(); ++j) flying = flying || !made[j]->destroyed;
    if (!flying) return {made.begin() + static_cast<std::ptrdiff_t>(first), made.end()};
  }
  throw std::logic_error("the shot did not land in time");
}

}  // namespace

TEST_CASE("ce trajectory: the lerped flight's height by tick, flight time and range") {
  // LerpedTrajectoryWorker.GetHeightAtTicks: shotHeight + speed * sin(angle)
  // * t - GravityPerWidth * t^2 / 2 with t = ticks / 60, GravityPerWidth =
  // 9.8 / 5 = 1.96, rounded to three decimals. Level from 0.85 after 30 ticks:
  // 0.85 - 1.96 * 0.25 / 2 = 0.605.
  CHECK_EQ(combat::ce::height_at_ticks(0.85f, 168.0f, 0.0f, 30, 1.96f), 0.605f);
  // 0.05 rad up at 168 cells/s: 0.85 + 168 * sin(0.05) * 0.5 - 0.245 =
  // 4.80325..., rounded to 4.803.
  CHECK_EQ(combat::ce::height_at_ticks(0.85f, 168.0f, 0.05f, 30, 1.96f), 4.803f);
  // A level shot from 0.85 falls in sqrt(2 * 0.85 / 1.96) = 0.93131 s, flying
  // 168 * 0.93131 = 156.46 cells.
  CHECK_NEAR(combat::ce::flight_time(0.0f, 168.0f, 1.96f, 0.85f), 0.93131f, 1e-4f);
  CHECK_NEAR(combat::ce::max_projectile_range(0.85f, 168.0f, 0.0f, 1.96f), 156.461f, 1e-2f);
  // BaseTrajectoryWorker.ShotRotation: east of the source is -90 degrees, north 0.
  CHECK_EQ(combat::ce::shot_rotation(Vector3(5.5f, 0.0f, 10.5f), Vector3(20.5f, 0.0f, 10.5f)), -90.0f);
  CHECK_EQ(combat::ce::shot_rotation(Vector3(5.5f, 0.0f, 10.5f), Vector3(5.5f, 0.0f, 20.5f)), 0.0f);
}

TEST_CASE("ce projectile: a launched bullet flies the lerped arc and lands at its flight time") {
  CeScene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 10});
  Thing& bullet = make_thing(scene.world, &scene.def("Bullet_556x45mmNATO_FMJ"));
  spawn(scene.world, bullet, {5, 10});
  combat::ce::CeLaunchParams params;
  params.launcher = &pawn;
  params.origin = Vector2(5.5f, 10.5f);
  params.shot_angle = 0.0f;
  params.shot_rotation = -90.0f;
  params.shot_height = 0.85f;
  Rand rand(1, RngStreamKey{});
  combat::ce::launch(scene.world, bullet, params, rand);
  const ProjectileCeState& state = *bullet.projectile_ce;
  // Speed 168 (no CompCharges): the arc of the level shot above, eastward.
  CHECK_NEAR(state.starting_ticks_to_impact, 55.879f, 1e-2f);
  CHECK_EQ(state.ticks_to_impact, 56);
  CHECK_NEAR(state.destination.x, 5.5f + 156.461f, 2e-2f);
  CHECK_NEAR(state.destination.y, 10.5f, 1e-3f);
  CHECK_EQ(state.exact_position.y, 0.85f);
  // Ten ticks on, the bullet is 10/55.879 of the way east at the arc's
  // height for tick 10: 0.85 - 1.96 * (10/60)^2 / 2 = 0.82278 -> 0.823.
  scene.tick_world(10);
  CHECK_NEAR(state.exact_position.x, 5.5f + 156.461f * 10.0f / 55.879f, 2e-2f);
  CHECK_EQ(state.exact_position.y, 0.823f);
  CHECK_EQ(bullet.position, state.exact_position.to_cell());
}

TEST_CASE("ce shooting: sway, recoil and spread enter each shot of a burst as ShiftTarget adds them") {
  CeScene scene;
  Pawn& pawn = shooter(scene, "Gun_AssaultRifle", FireMode::AutoFire, AimMode::Snapshot);
  Pawn& target = scene.spawn_human(scene.pirates, {30, 10});
  const VerbRef verb = scene.weapon_verb(pawn);
  const Thing& rifle = *pawn.equipment.front();
  // Verb_LaunchProjectileCE.SwayAmplitude: (4.5 - ShootingAccuracy) *
  // SwayFactor (1.33 for the rifle); a snapshot is not aimed, so
  // Verb_ShootCE keeps it.
  const float accuracy = combat::ce::shooting_accuracy(scene.world, pawn, verb);
  const float sway = combat::ce::sway_amplitude(scene.world, pawn, verb);
  CHECK_NEAR(sway, (4.5f - accuracy) * scene.stats.stat_value(rifle, scene.pack->get<StatDef>("SwayFactor"), true),
             1e-5f);
  // RecoilAmount: recoilAmount 1.5 with the multipliers at 1. Spread:
  // ShotSpread 0.07 times the FMJ round's spreadMult 1.
  const float recoil = combat::ce::recoil_amount(scene.world, pawn, verb);
  CHECK_EQ(recoil, 1.5f);
  const float spread = scene.stats.stat_value(rifle, scene.pack->get<StatDef>("ShotSpread"), true);
  // AutoFire: the verb's burstShotCount 6.
  CHECK_EQ(combat::ce::shots_per_burst(scene.world, pawn, verb), 6);

  REQUIRE(combat::start_attack(scene.world, pawn, verb, LocalTarget(&target)));
  int shots = 0;
  float first_rotation = 0.0f;
  for (int i = 0; i < 200 && shots < 6; ++i) {
    scene.tick_world();
    const VerbInstance& instance = verb_instance(pawn, verb);
    if (instance.last_shot_tick != scene.world.tick()) continue;
    const CeVerbState& ce = *instance.ce;
    const int fired_before = ce.num_shots_fired - 1;
    // GetSwayVec: the phase is TicksAbs (TicksGame) plus the shooter's id.
    const float ticks = static_cast<float>(scene.world.tick() + static_cast<int>(pawn.id));
    const float sway_rotation = sway * mathf::sin(ticks * 0.022f);
    // GetRecoilVec: Pow(5 - ShootingAccuracy, Min(10, shots fired) / 6.25)
    // times Rand.Range(-recoil / 2, recoil / 2); none on the burst's first.
    const float magnitude =
        fired_before == 0 ? 0.0f : mathf::pow(5.0f - accuracy, static_cast<float>(fired_before) / 6.25f);
    if (fired_before == 0) {
      CHECK_EQ(ce.rotation_degrees, sway_rotation);
      first_rotation = ce.last_shot_rotation;
    } else {
      const float recoil_part = ce.rotation_degrees - sway_rotation;
      CHECK(recoil_part >= -magnitude * recoil * 0.5f - 1e-4f);
      CHECK(recoil_part <= magnitude * recoil * 0.5f + 1e-4f);
      // LockRotationAndAngle: mid-burst the base rotation stays the first shot's.
      CHECK_EQ(ce.last_shot_rotation, first_rotation);
    }
    // GetRandSpreadVec: Rand.InsideUnitCircle * spreadDegrees on top.
    const float spread_part = std::fmod(ce.shot_rotation - ce.last_shot_rotation - ce.rotation_degrees, 360.0f);
    CHECK(mathf::abs(spread_part) <= spread + 1e-3f);
    ++shots;
  }
  CHECK_EQ(shots, 6);
}

TEST_CASE("ce shooting: buckshot fires pelletCount pellets whose spread widens with distance") {
  CeScene scene;
  Pawn& pawn = shooter(scene, "Gun_PumpShotgun", FireMode::SingleFire, AimMode::Snapshot);
  Pawn& target = scene.spawn_human(scene.pirates, {18, 10});
  const VerbRef verb = scene.weapon_verb(pawn);
  REQUIRE(combat::start_attack(scene.world, pawn, verb, LocalTarget(&target)));
  std::vector<Thing*> pellets;
  for (int i = 0; i < 200 && pellets.empty(); ++i) {
    scene.tick_world();
    pellets = scene.ce_projectiles();
  }
  // Bullet_12Gauge_Buck: pelletCount 9, every pellet from one ShiftVecReport.
  REQUIRE(pellets.size() == 9u);
  const VerbInstance& instance = verb_instance(pawn, verb);
  // The pellets after the first take ShiftTarget's mechanical part alone:
  // the first's sway and recoil and a spread of their own, within
  // ShotSpread 0.14 * spreadMult 8.9 = 1.246 degrees.
  const float spread = 0.14f * 8.9f;
  const float base = instance.ce->last_shot_rotation + instance.ce->rotation_degrees;
  for (const Thing* pellet : pellets) {
    CHECK(mathf::abs(std::fmod(pellet->projectile_ce->shot_rotation - base, 360.0f)) <= spread + 1e-3f);
  }
  // The lateral spread (z, across the eastward shot) grows with the distance
  // flown: sampled 2 and 6 flight ticks out, before any pellet reaches the
  // target 13 cells away (83 cells/s is 1.38 cells a tick).
  const auto lateral_spread = [&] {
    float low = 1e9f;
    float high = -1e9f;
    for (const Thing* pellet : pellets) {
      low = mathf::min(low, pellet->projectile_ce->exact_position.z);
      high = mathf::max(high, pellet->projectile_ce->exact_position.z);
    }
    return high - low;
  };
  scene.tick_world(2);
  const float near = lateral_spread();
  scene.tick_world(4);
  const float far = lateral_spread();
  CHECK(near > 0.0f);
  // Three times the distance, three times the spread (the flights' lengths
  // differ a little with their angles).
  CHECK_NEAR(far / near, 3.0f, 0.1f);
}

TEST_CASE("ce collision: a wall between shooter and target blocks the line and stops the bullet") {
  CeScene scene;
  Pawn& pawn = shooter(scene, "Gun_AssaultRifle", FireMode::SingleFire, AimMode::Snapshot);
  Pawn& target = scene.spawn_human(scene.pirates, {25, 10});
  Building& wall = scene.spawn_building("Wall", {15, 10}, "BlocksGranite");
  const VerbRef verb = scene.weapon_verb(pawn);
  // CanHitCellFromCellIgnoringRange: the wall's cover height 2
  // (CollisionVertical of a Full building) is above the shot height 0.85,
  // and the level line meets its bounds.
  CHECK(!combat::can_hit_target_from(scene.world, pawn, verb, pawn.position, LocalTarget(&target)));
  // A level bullet fired east through the wall hits its west face.
  Thing& bullet = make_thing(scene.world, &scene.def("Bullet_556x45mmNATO_FMJ"));
  spawn(scene.world, bullet, pawn.position);
  combat::ce::CeLaunchParams params;
  params.launcher = &pawn;
  params.origin = Vector2(5.5f, 10.5f);
  params.shot_rotation = -90.0f;
  params.shot_height = 0.85f;
  Rand rand(3, RngStreamKey{});
  combat::ce::launch(scene.world, bullet, params, rand);
  bullet.projectile_ce->intended_target = LocalTarget(&target);
  const int wall_hit_points = wall.hit_points;
  const std::vector<Thing*> landed = run_until_landed(scene, 0);
  REQUIRE(landed.size() == 1u);
  CHECK_NEAR(landed.front()->projectile_ce->exact_position.x, 15.0f, 1e-3f);
  CHECK(wall.hit_points < wall_hit_points);
  CHECK(target.health.hediffs.empty());
}

TEST_CASE("ce collision: a bullet hits its intended target after the target left the map") {
  CeScene scene;
  Pawn& pawn = shooter(scene, "Gun_AssaultRifle", FireMode::SingleFire, AimMode::Snapshot);
  Pawn& target = scene.spawn_human(scene.pirates, {15, 10});
  Thing& bullet = make_thing(scene.world, &scene.def("Bullet_556x45mmNATO_FMJ"));
  spawn(scene.world, bullet, pawn.position);
  combat::ce::CeLaunchParams params;
  params.launcher = &pawn;
  params.origin = Vector2(5.5f, 10.5f);
  params.shot_rotation = -90.0f;
  params.shot_height = 0.85f;
  Rand rand(3, RngStreamKey{});
  combat::ce::launch(scene.world, bullet, params, rand);
  bullet.projectile_ce->intended_target = LocalTarget(&target);
  despawn(scene.world, target);
  // ProjectileCE.CheckForCollisionBetween tries the intended target after
  // the crossed cells' things, with no Spawned check, and the unspawned
  // pawn's bounds stand on the cell it left (CE_Utility.GetBoundsFor: its
  // DrawPos, PawnTweener.TweenedPosRoot's Position when unspawned). The
  // level bullet meets the body's west side and the damage applies.
  const std::vector<Thing*> landed = run_until_landed(scene, 0);
  REQUIRE(landed.size() == 1u);
  const float x = landed.front()->projectile_ce->exact_position.x;
  CHECK(x > 15.0f);
  CHECK(x < 15.5f);
  CHECK(!target.spawned);
  CHECK(!target.health.hediffs.empty());
}

TEST_CASE("ce collision: crouching behind sandbags and an embrasure lowers the body above the cover") {
  CeScene scene;
  Pawn& behind_sandbags = scene.spawn_human(scene.pirates, {25, 5});
  scene.spawn_building("Sandbags", {24, 5}, "Steel");
  Pawn& behind_embrasure = scene.spawn_human(scene.pirates, {25, 12});
  scene.spawn_building("CE_Embrasure", {24, 12}, "BlocksGranite");
  // Standing: BoundsInjector.ForPawn's (0.5, 1) for a humanlike, 0 to 1.
  CHECK_EQ(combat::ce::collision_vertical(scene.world, &behind_sandbags).max(), 1.0f);
  CHECK_EQ(combat::ce::collision_vertical(scene.world, &behind_embrasure).max(), 1.0f);
  // Crouching (Wait_Combat's isCrouchJob): down to the highest partial cover
  // around, at least 0.45 of the height, plus 0.01 and the shot offset
  // 1 - 0.85 = 0.15: sandbags (fillPercent 0.6) give 0.76, the embrasure
  // (0.7) 0.86.
  scene.set_job(behind_sandbags, "Wait_Combat");
  scene.set_job(behind_embrasure, "Wait_Combat");
  CHECK_NEAR(combat::ce::collision_vertical(scene.world, &behind_sandbags).max(), 0.76f, 1e-6f);
  CHECK_NEAR(combat::ce::collision_vertical(scene.world, &behind_embrasure).max(), 0.86f, 1e-6f);
  // The shot height stays the body's top less the offset: 0.61 and 0.71,
  // just over the cover.
  CHECK_NEAR(combat::ce::collision_vertical(scene.world, &behind_sandbags).shot_height, 0.61f, 1e-6f);
  CHECK_NEAR(combat::ce::collision_vertical(scene.world, &behind_embrasure).shot_height, 0.71f, 1e-6f);
}

namespace {

struct Outcomes {
  int shots = 0;
  int target_hits = 0;
  int cover_hits = 0;
  // BodyPartHeight of the parts the hits injured.
  std::vector<BodyPartHeight> hit_heights;
};

// Single shots in the aim mode of a colonist at (5, 10) with an assault rifle
// at a pirate `distance` cells east, behind the cover beside it (none for an
// empty def), standing or crouching (Wait_Combat); each shot at a fresh
// pirate and the cover repaired, so a shot's outcome is whether it hurt the
// pirate, the cover or neither.
Outcomes fire_at_covered_target(std::string_view cover_def, std::string_view stuff, bool crouching, int shots,
                                std::uint64_t seed, AimMode aim = AimMode::AimedShot, int distance = 20) {
  CeScene scene({40, 20}, seed);
  Pawn& pawn = shooter(scene, "Gun_AssaultRifle", FireMode::SingleFire, aim);
  const Cell target_cell(5 + distance, 10);
  Building* cover =
      cover_def.empty() ? nullptr : &scene.spawn_building(cover_def, target_cell + Cell(-1, 0), stuff);
  const int cover_hit_points = cover != nullptr ? cover->hit_points : 0;
  const VerbRef verb = scene.weapon_verb(pawn);
  Outcomes outcomes;
  for (int i = 0; i < shots; ++i) {
    // The last pirate and anything it left go.
    for (const auto& thing : scene.world.things()) {
      if (thing->spawned && (as_pawn(*thing) != nullptr || thing->kind == ThingKind::Corpse) && thing.get() != &pawn) {
        destroy(scene.world, *thing);
      }
    }
    if (cover != nullptr) cover->hit_points = cover_hit_points;
    Pawn& target = scene.spawn_human(scene.pirates, target_cell);
    if (crouching) scene.set_job(target, "Wait_Combat");
    const std::size_t first = scene.ce_projectiles().size();
    // A colonist that just fired stands in its cooldown; the next order waits.
    // Each shot comes from a full magazine (the scene runs no reload job).
    while (pawn.combat.stance.kind != StanceKind::Mobile) scene.tick_world();
    combat::ce::reset_ammo_count(scene.world, *pawn.equipment.front());
    REQUIRE(combat::start_attack(scene.world, pawn, verb, LocalTarget(&target)));
    run_until_landed(scene, first);
    ++outcomes.shots;
    if (!target.health.hediffs.empty()) {
      ++outcomes.target_hits;
      for (const HediffRecord& hediff : target.health.hediffs) {
        if (hediff.part_index < 0) continue;
        const BodyPartRecord& part = *health::body(target).all_parts[static_cast<std::size_t>(hediff.part_index)];
        outcomes.hit_heights.push_back(part.height);
      }
    }
    if (cover != nullptr && cover->hit_points < cover_hit_points) ++outcomes.cover_hits;
  }
  return outcomes;
}

}  // namespace

TEST_CASE("ce collision: a shot over low cover hits a standing target's upper body") {
  // Behind sandbags 0.6 high a standing human (0 to 1) shows only its body
  // above 0.6, so every hit lands at a height of at least 0.6, above
  // BodyRegionBottomHeight 0.45: CollisionVertical.GetCollisionBodyHeight is
  // Middle (below 0.85) or Top, never Bottom, and the injury is to a part of
  // that height.
  const Outcomes outcomes = fire_at_covered_target("Sandbags", "Steel", false, 40, 11);
  REQUIRE(outcomes.target_hits > 0);
  CHECK(!outcomes.hit_heights.empty());
  for (const BodyPartHeight height : outcomes.hit_heights) CHECK(height != BodyPartHeight::Bottom);
}

TEST_CASE("ce collision: crouching behind sandbags or an embrasure trades hits on the body for hits on the cover") {
  // 300 snapshots (AimMode.SnapShot: Verb_ShootCE.ShouldAim is false, so the
  // sway keeps its full amplitude) from 12 cells at a pirate standing, then
  // crouching, behind each cover. Standing, the pirate shows 0.6 to 1 above
  // the sandbags (fillPercent 0.6) and 0.7 to 1 above the embrasure (0.7);
  // crouching, 0.6 to 0.76 and 0.7 to 0.86 (the body test above): a band 0.16
  // tall instead of 0.4 or 0.3. GetTargetHeight aims into that band, nearer
  // the cover's top, so the same errors meet the pirate less often and the
  // shots that err low meet the cover. With seed 21 the counts are 84 hits
  // and 0 on the sandbags standing against 28 and 62 crouching, and 76 and 6
  // behind the embrasure against 27 and 63; the checks keep a margin.
  constexpr int kShots = 300;
  for (const auto& [cover, stuff] : {std::pair<std::string_view, std::string_view>{"Sandbags", "Steel"},
                                     std::pair<std::string_view, std::string_view>{"CE_Embrasure", "BlocksGranite"}}) {
    const Outcomes standing = fire_at_covered_target(cover, stuff, false, kShots, 21, AimMode::Snapshot, 12);
    const Outcomes crouching = fire_at_covered_target(cover, stuff, true, kShots, 21, AimMode::Snapshot, 12);
    CHECK_EQ(standing.shots, kShots);
    CHECK_EQ(crouching.shots, kShots);
    CHECK(crouching.target_hits * 2 < standing.target_hits);
    CHECK(crouching.cover_hits >= standing.cover_hits + 30);
  }
}

namespace {

// The scene's listener that also counts the damage a pawn takes (every hit,
// deflected or not, reaches Pawn.PreApplyDamage).
struct HitCounter : combat_test::CombatListener {
  ThingId target = kNoThing;
  int hits = 0;
  bool apparel_pre_absorb_damage(World& world, Pawn& pawn, DamageInfo& dinfo) override {
    if (pawn.id == target) ++hits;
    return combat_test::CombatListener::apparel_pre_absorb_damage(world, pawn, dinfo);
  }
};

}  // namespace

TEST_CASE("ce estimate: the per-mode sway, the aim and the repeated cast's warmup share") {
  CeScene scene;
  Pawn& pawn = shooter(scene, "Gun_AssaultRifle", FireMode::AutoFire, AimMode::Snapshot);
  const VerbRef verb = scene.weapon_verb(pawn);
  namespace ce = combat::ce;
  // SwayAmplitudeFor: the aimed shot's sway is the base times (1 -
  // AimingAccuracy) over max(1, SightsEfficiency 1); a snapshot's the base;
  // the gun's own mode (Snapshot) matches.
  const float base = ce::sway_amplitude(scene.world, pawn, verb);
  const float aiming = ce::aiming_accuracy(scene.world, pawn, verb);
  CHECK(ce::should_aim_for(scene.world, pawn, verb, AimMode::AimedShot));
  CHECK(!ce::should_aim_for(scene.world, pawn, verb, AimMode::SuppressFire));
  CHECK_EQ(ce::sway_amplitude_for(scene.world, pawn, verb, AimMode::Snapshot), base);
  CHECK_EQ(ce::sway_amplitude_for(scene.world, pawn, verb, AimMode::SuppressFire), base);
  CHECK_NEAR(ce::sway_amplitude_for(scene.world, pawn, verb, AimMode::AimedShot), base * (1.0f - aiming), 1e-5f);
  // WarmupComplete's aim: Lerp(30, 240, distance / 100).
  CHECK_EQ(ce::aim_ticks(0.0f), 30);
  CHECK_EQ(ce::aim_ticks(50.0f), 135);
  CHECK_EQ(ce::aim_ticks(150.0f), 240);
  // RecalculateWarmupTicks: suppressive fire keeps 0.1 of a repeated cast's
  // warmup, the other modes 0.25, unless the last burst's expected recoil
  // over 45 degrees is more: the six-round burst's sum of (5 -
  // ShootingAccuracy) ^ (min(10, n + 1) / 6.25) * 1.5 / 3.
  const float accuracy = ce::shooting_accuracy(scene.world, pawn, verb);
  float recoil = 0.0f;
  for (int n = 0; n < 6; ++n) recoil += mathf::pow(5.0f - accuracy, static_cast<float>(n + 1) / 6.25f) * 1.5f / 3.0f;
  CHECK_NEAR(ce::repeat_warmup_share(scene.world, pawn, verb, AimMode::SuppressFire), mathf::max(0.1f, recoil / 45.0f),
             1e-6f);
  CHECK_NEAR(ce::repeat_warmup_share(scene.world, pawn, verb, AimMode::Snapshot), mathf::max(0.25f, recoil / 45.0f),
             1e-6f);
  CHECK(ce::repeat_warmup_share(scene.world, pawn, verb, AimMode::SuppressFire) <
        ce::repeat_warmup_share(scene.world, pawn, verb, AimMode::Snapshot));
}

TEST_CASE("ce estimate: the burst hit chance tracks the shots CE fires, aimed and snapped, open and behind cover") {
  // Single shots (the estimate's burst is one shot on SingleFire) from the
  // colonist's rifle at a pirate, 300 a configuration: the estimate stays
  // within 0.07 of the share that hit. CE's own tooltip estimate
  // (ShiftVecReport.HitChance) gives 0.78 where 0.43 of the snapshots at 8
  // cells hit, and 0.81 where 0.46 of the aimed shots at 30 do.
  struct Case {
    std::string_view cover;
    std::string_view stuff;
    bool crouching;
    AimMode mode;
    int distance;
  };
  const Case cases[] = {{"", "", false, AimMode::Snapshot, 8},         {"", "", false, AimMode::Snapshot, 20},
                        {"", "", false, AimMode::AimedShot, 20},       {"", "", false, AimMode::AimedShot, 30},
                        {"Sandbags", "Steel", true, AimMode::Snapshot, 12},
                        {"Sandbags", "Steel", true, AimMode::AimedShot, 30}};
  for (const Case& c : cases) {
    CeScene scene({40, 20}, 21);
    Pawn& pawn = shooter(scene, "Gun_AssaultRifle", FireMode::SingleFire, c.mode);
    const Cell target_cell(5 + c.distance, 10);
    if (!c.cover.empty()) scene.spawn_building(c.cover, target_cell + Cell(-1, 0), c.stuff);
    Pawn& target = scene.spawn_human(scene.pirates, target_cell);
    if (c.crouching) scene.set_job(target, "Wait_Combat");
    const float estimate = combat::ce::burst_hit_chance(
        scene.world, pawn, scene.weapon_verb(pawn), c.mode, pawn.position, target, target.position,
        combat::ce::bounds_for(scene.world, &target), combat::ce::collision_vertical(scene.world, &target));
    const Outcomes outcomes = fire_at_covered_target(c.cover, c.stuff, c.crouching, 300, 21, c.mode, c.distance);
    const float share = static_cast<float>(outcomes.target_hits) / static_cast<float>(outcomes.shots);
    CHECK_NEAR(estimate, share, 0.07f);
  }
}

TEST_CASE("ce estimate: a burst's later shots add their recoil, and the estimate tracks the share that hit") {
  // Six-round bursts (AutoFire) at an armored pirate whose power armor turns
  // every round, so no hit downs it and every shot of a burst is fired at
  // it standing; 60 bursts a configuration, each hit counted as it reaches
  // Pawn.PreApplyDamage. The estimate's later shots spread wider with their
  // recoil, so a burst's mean is below its first shot's.
  for (const auto& [mode, distance] : {std::pair{AimMode::Snapshot, 12}, std::pair{AimMode::AimedShot, 20}}) {
    CeScene scene({40, 20}, 21);
    HitCounter counter;
    scene.world.listener = &counter;
    Pawn& pawn = shooter(scene, "Gun_AssaultRifle", FireMode::AutoFire, mode);
    const VerbRef verb = scene.weapon_verb(pawn);
    const Cell target_cell(5 + distance, 10);
    float estimate = 0.0f;
    int shots = 0;
    for (int burst = 0; burst < 60; ++burst) {
      for (const auto& thing : scene.world.things()) {
        if (thing->spawned && (as_pawn(*thing) != nullptr || thing->kind == ThingKind::Corpse) && thing.get() != &pawn) {
          destroy(scene.world, *thing);
        }
      }
      Pawn& target = scene.spawn_human(scene.pirates, target_cell);
      for (const char* apparel : {"Apparel_PowerArmor", "Apparel_PowerArmorHelmet"}) {
        Thing& worn = make_thing(scene.world, &scene.def(apparel));
        target.apparel.push_back(&worn);
        worn.holder = &target;
      }
      counter.target = target.id;
      if (burst == 0) {
        estimate = combat::ce::burst_hit_chance(scene.world, pawn, verb, mode, pawn.position, target, target.position,
                                                combat::ce::bounds_for(scene.world, &target),
                                                combat::ce::collision_vertical(scene.world, &target));
        // One shot of the same: no recoil.
        combat::ce::try_set_fire_mode(*pawn.equipment.front(), FireMode::SingleFire);
        const float first = combat::ce::burst_hit_chance(
            scene.world, pawn, verb, mode, pawn.position, target, target.position,
            combat::ce::bounds_for(scene.world, &target), combat::ce::collision_vertical(scene.world, &target));
        combat::ce::try_set_fire_mode(*pawn.equipment.front(), FireMode::AutoFire);
        CHECK(estimate < first);
      }
      const std::size_t first_projectile = scene.ce_projectiles().size();
      while (pawn.combat.stance.kind != StanceKind::Mobile) scene.tick_world();
      combat::ce::reset_ammo_count(scene.world, *pawn.equipment.front());
      REQUIRE(combat::start_attack(scene.world, pawn, verb, LocalTarget(&target)));
      shots += static_cast<int>(run_until_landed(scene, first_projectile, 1200).size());
      CHECK(!target.downed());
    }
    CHECK_NEAR(estimate, static_cast<float>(counter.hits) / static_cast<float>(shots), 0.07f);
  }
}

TEST_CASE("ce collision: an airborne Drone_Wasp shifts its vertical collision range and shot height up by 1m") {
  CeScene scene;
  const PawnKindDef& kind = scene.pack->get<PawnKindDef>("Drone_Wasp");
  Pawn& wasp = *as_pawn(make_thing(scene.world, kind.race));
  wasp.kind_def = &kind;
  wasp.faction = scene.pirates->id;
  wasp.age_biological_ticks = ticks::kPerYear;
  spawn(scene.world, wasp, {12, 10});

  const combat::ce::CollisionVertical grounded = combat::ce::collision_vertical(scene.world, &wasp);
  wasp.flight.start();
  REQUIRE(wasp.flight.airborne());
  const combat::ce::CollisionVertical airborne = combat::ce::collision_vertical(scene.world, &wasp);

  CHECK_NEAR(airborne.height_range.min, grounded.height_range.min + 1.0f, 1e-6f);
  CHECK_NEAR(airborne.height_range.max, grounded.height_range.max + 1.0f, 1e-6f);
  CHECK_NEAR(airborne.shot_height, grounded.shot_height + 1.0f, 1e-6f);
}
