// Combat Extended's fire and aim modes as choices (combat/ce_fire_modes.hpp)
// on the CE pack set: the modes CompFireModes offers, the legality query of
// each attack mode for a pawn and its target now, and the modes
// CompFireSelection.OptimizeModes picks. The numbers come from CE's C#
// (CombatExtended 1.6.7.4.0) and the CE pack, with the derivations beside
// them.

#include <algorithm>
#include <stdexcept>
#include <vector>

#include "ce_fixture.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::CeScene;

namespace {

namespace ce = combat::ce;

using Mode = ce::AttackMode;
using Refusal = ce::AttackModeRefusal;

Refusal refusal(CeScene& scene, Pawn& pawn, Mode mode, const Thing& target) {
  return ce::attack_mode_refusal(scene.world, pawn, mode, LocalTarget(const_cast<Thing*>(&target)));
}

// CompFireSelection.OptimizeModes for the pawn's weapon verb at the target,
// by day with a plain night vision efficiency (read only at night).
FireModesState optimized(CeScene& scene, Pawn& pawn, Thing& weapon, Thing& target) {
  ce::optimize_modes(scene.world, pawn, scene.weapon_verb(pawn), LocalTarget(&target), [] { return 0.0f; });
  return *weapon.fire_modes;
}

// The other pawn walks toward the cell (Pawn_PathFollower.moving with that
// destination), as AI_Utility.EdgingCloser reads it.
void walk_toward(Pawn& pawn, Cell cell) {
  pawn.pather.moving = true;
  pawn.pather.destination = LocalTarget(cell);
}

}  // namespace

TEST_CASE("ce attack modes: a rifleman may aim, snap or suppress at a pirate in sight, and melee it") {
  CeScene scene;
  Pawn& rifleman = scene.spawn_human(scene.colony, {5, 10});
  Thing& rifle = scene.arm(rifleman, "Gun_AssaultRifle");
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 10});
  // CompFireModes.InitAvailableFireModes for the assault rifle:
  // burstShotCount 6 offers AutoFire, aimedBurstShotCount 3 BurstFire, and
  // without noSingleShot SingleFire; AimedShot always, Snapshot and
  // SuppressFire without noSnapshot.
  CHECK((ce::available_fire_modes(rifle) ==
         std::vector<FireMode>{FireMode::AutoFire, FireMode::BurstFire, FireMode::SingleFire}));
  CHECK((ce::available_aim_modes(rifle) ==
         std::vector<AimMode>{AimMode::AimedShot, AimMode::Snapshot, AimMode::SuppressFire}));
  for (const Mode mode : {Mode::AimedShot, Mode::Snapshot, Mode::SuppressFire, Mode::Melee}) {
    CHECK_EQ(refusal(scene, rifleman, mode, pirate), Refusal::None);
  }
  // The query changes nothing: the modes stay ResetModes' (the first fire
  // mode and the def's aiAimMode, AimedShot).
  CHECK(rifle.fire_modes->current_fire_mode == FireMode::AutoFire);
  CHECK(rifle.fire_modes->current_aim_mode == AimMode::AimedShot);

  // An empty magazine refuses every shot (CompAmmoUser.CanBeFiredNow; the
  // cast would start CompReload's reload instead); the stock still hits.
  ce::set_cur_mag_count(scene.world, rifle, 0);
  for (const Mode mode : {Mode::AimedShot, Mode::Snapshot, Mode::SuppressFire}) {
    CHECK_EQ(refusal(scene, rifleman, mode, pirate), Refusal::CannotFireNow);
  }
  CHECK_EQ(refusal(scene, rifleman, Mode::Melee, pirate), Refusal::None);

  // Hunkering (CompSuppressable.IsHunkering: suppressed past ten times the
  // threshold) refuses them all.
  ce::set_cur_mag_count(scene.world, rifle, 30);
  CompSuppressableState& comp = ce::suppressable_state(rifleman);
  comp.is_suppressed = true;
  comp.current_suppression = ce::suppression_threshold(scene.world, rifleman) * 10.0f + 1.0f;
  for (const Mode mode : {Mode::AimedShot, Mode::Snapshot, Mode::SuppressFire, Mode::Melee}) {
    CHECK_EQ(refusal(scene, rifleman, mode, pirate), Refusal::Hunkering);
  }
}

TEST_CASE("ce attack modes: a pistol offers suppressive fire, a frag grenade only snaps and a knife only melees") {
  CeScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 10});
  // CompFireModes.InitAvailableFireModes adds SuppressFire with Snapshot to
  // every weapon without noSnapshot (only the turret guns set it), so the
  // autopistol offers all three aim modes; its single shot (burstShotCount
  // 1, no aimedBurstShotCount) is its only fire mode.
  Pawn& gunslinger = scene.spawn_human(scene.colony, {12, 10});
  Thing& pistol = scene.arm(gunslinger, "Gun_Autopistol");
  CHECK((ce::available_aim_modes(pistol) ==
         std::vector<AimMode>{AimMode::AimedShot, AimMode::Snapshot, AimMode::SuppressFire}));
  CHECK(ce::available_fire_modes(pistol) == std::vector<FireMode>{FireMode::SingleFire});
  CHECK_EQ(refusal(scene, gunslinger, Mode::SuppressFire, pirate), Refusal::None);

  // A frag grenade has no CompFireModes: Verb_ShootCE.ShouldAim is false
  // without the comp, so it only throws plain snapshots (range 10, minRange
  // 4: the pirate 8 cells off is in reach).
  Pawn& grenadier = scene.spawn_human(scene.colony, {12, 12});
  scene.arm(grenadier, "Weapon_GrenadeFrag");
  CHECK_EQ(refusal(scene, grenadier, Mode::Snapshot, pirate), Refusal::None);
  CHECK_EQ(refusal(scene, grenadier, Mode::AimedShot, pirate), Refusal::ModeNotOffered);
  CHECK_EQ(refusal(scene, grenadier, Mode::SuppressFire, pirate), Refusal::ModeNotOffered);

  // A knife and bare fists have no ranged verb: melee only.
  Pawn& knifeman = scene.spawn_human(scene.colony, {12, 8});
  scene.arm(knifeman, "MeleeWeapon_Knife", "Steel");
  Pawn& brawler = scene.spawn_human(scene.colony, {14, 8});
  for (Pawn* fighter : {&knifeman, &brawler}) {
    for (const Mode mode : {Mode::AimedShot, Mode::Snapshot, Mode::SuppressFire}) {
      CHECK_EQ(refusal(scene, *fighter, mode, pirate), Refusal::NoRangedVerb);
    }
    CHECK_EQ(refusal(scene, *fighter, Mode::Melee, pirate), Refusal::None);
  }
  // Nothing that is not a target: the pawn itself.
  CHECK_EQ(refusal(scene, knifeman, Mode::Melee, knifeman), Refusal::InvalidTarget);
}

TEST_CASE("ce attack modes: the query is Combat Extended's and a vanilla world refuses it") {
  combat_test::Scene scene;
  Pawn& colonist = scene.spawn_human(scene.colony, {5, 10});
  scene.equip(colonist, "Gun_AssaultRifle");
  Pawn& pirate = scene.spawn_human(scene.pirates, {15, 10});
  CHECK_THROWS_AS(ce::attack_mode_refusal(scene.world, colonist, Mode::AimedShot, LocalTarget(&pirate)),
                  std::logic_error);
}

TEST_CASE("ce fire selection: an assault rifle aims, aims bursts far off, suppresses and snaps at a closing enemy") {
  CeScene scene({70, 20});
  Pawn& rifleman = scene.spawn_human(scene.pirates, {2, 10});
  Thing& rifle = scene.arm(rifleman, "Gun_AssaultRifle");
  const VerbRef verb = scene.weapon_verb(rifleman);
  // The inputs: Verb_LaunchProjectileCE.RecoilAmount is the verb's
  // recoilAmount 1.5 (no recoil multipliers on the gun or the FMJ round) and
  // EffectiveRange the range 55; a full magazine of 30 and nothing carried
  // (CompAmmoUser.MagsLeft counts carried rounds).
  REQUIRE(ce::recoil_amount(scene.world, rifleman, verb) == 1.5f);
  REQUIRE(combat::verb_info(scene.world, rifleman, verb, LocalTarget::invalid())->effective_range == 55.0f);
  REQUIRE(ce::cur_mag_count(rifle) == 30);
  REQUIRE(ce::mags_left(scene.world, rifle) == 0);

  // Ten cells off, standing: recoil 1.5 * (0.6 + 10/55) = 1.17 is over 0.6
  // (no snapshots) and under 3.5; 30 rounds are under 1.5 magazines but 10
  // cells are not past 35, so the default: aimed, full auto.
  Pawn& near = scene.spawn_human(scene.colony, {12, 10});
  FireModesState modes = optimized(scene, rifleman, rifle, near);
  CHECK(modes.current_aim_mode == AimMode::AimedShot);
  CHECK(modes.current_fire_mode == FireMode::AutoFire);

  // Forty cells off: recoil 1.5 * (0.6 + 40/55) = 1.99 decides nothing, and
  // 30 rounds under 45 past 35 cells aim bursts.
  Pawn& far = scene.spawn_human(scene.colony, {42, 10});
  modes = optimized(scene, rifleman, rifle, far);
  CHECK(modes.current_aim_mode == AimMode::AimedShot);
  CHECK(modes.current_fire_mode == FireMode::BurstFire);

  // Short of rounds farther off: 10 in the magazine and none carried, 52
  // cells away (recoil 1.5 * (0.6 + 52/55) = 2.32 decides nothing): under
  // one magazine past 50 cells, aimed single shots.
  ce::set_cur_mag_count(scene.world, rifle, 10);
  Pawn& distant = scene.spawn_human(scene.colony, {54, 10});
  modes = optimized(scene, rifleman, rifle, distant);
  CHECK(modes.current_aim_mode == AimMode::AimedShot);
  CHECK(modes.current_fire_mode == FireMode::SingleFire);

  // A full magazine and 60 rounds carried (90 in all): the shot at forty
  // cells is aimed full auto.
  ce::set_cur_mag_count(scene.world, rifle, 30);
  Thing& rounds = make_thing(scene.world, ce::selected_ammo(rifle));
  rounds.stack_count = 60;
  ce::inventory_add(scene.world, rifleman, rounds);
  modes = optimized(scene, rifleman, rifle, far);
  CHECK(modes.current_aim_mode == AimMode::AimedShot);
  CHECK(modes.current_fire_mode == FireMode::AutoFire);

  // An enemy closing in (AI_Utility.EdgingCloser: it walks to a cell nearer
  // the shooter): suppressive full auto within 15 cells, snapshots within 30.
  walk_toward(near, {8, 10});
  modes = optimized(scene, rifleman, rifle, near);
  CHECK(modes.current_aim_mode == AimMode::SuppressFire);
  CHECK(modes.current_fire_mode == FireMode::AutoFire);
  Pawn& closing = scene.spawn_human(scene.colony, {27, 12});
  walk_toward(closing, {20, 12});
  modes = optimized(scene, rifleman, rifle, closing);
  CHECK(modes.current_aim_mode == AimMode::Snapshot);
  CHECK(modes.current_fire_mode == FireMode::AutoFire);
}

TEST_CASE("ce fire selection: a shotgun snaps within 20 cells and a turret is snapped at near and aimed at far") {
  CeScene scene({70, 20});
  // A shotgun's pellets (pelletCount over 1) within 20 cells: snapshots.
  Pawn& shotgunner = scene.spawn_human(scene.pirates, {2, 4});
  Thing& shotgun = scene.arm(shotgunner, "Gun_PumpShotgun");
  Pawn& target = scene.spawn_human(scene.colony, {14, 4});
  FireModesState modes = optimized(scene, shotgunner, shotgun, target);
  CHECK(modes.current_aim_mode == AimMode::Snapshot);

  // A turret is no pawn: snapshots on full auto within 40 cells, aimed
  // bursts beyond.
  Pawn& rifleman = scene.spawn_human(scene.pirates, {2, 10});
  Thing& rifle = scene.arm(rifleman, "Gun_AssaultRifle");
  Building& near_turret = scene.spawn_building("Turret_MiniTurret", {22, 14}, "Steel", scene.colony);
  modes = optimized(scene, rifleman, rifle, near_turret);
  CHECK(modes.current_aim_mode == AimMode::Snapshot);
  CHECK(modes.current_fire_mode == FireMode::AutoFire);
  Building& far_turret = scene.spawn_building("Turret_MiniTurret", {50, 14}, "Steel", scene.colony);
  modes = optimized(scene, rifleman, rifle, far_turret);
  CHECK(modes.current_aim_mode == AimMode::AimedShot);
  CHECK(modes.current_fire_mode == FireMode::BurstFire);
}
