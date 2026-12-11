// Combat Extended's tactical AI and bipods through the Simulation on the
// vanilla pack with the Combat Extended overlay (ai/ce_tactics.hpp,
// combat/ce_bipod.hpp): a raider's cast takes CompFireSelection's modes while
// a colonist's keeps the player's; CompReload reloads an empty magazine
// before the aim and draws a sidearm when the rounds are gone;
// CompOpportunisticSwitch throws a carried grenade at a close enemy through
// JobDriver_AttackOpportunistic; a drafted LMG gunner sets its bipod up while
// waiting and folds it walking; JobGiver_TakeAndEquip arms an unarmed raider
// from the floor; holding fire ends a colonist's attack jobs; and two squads
// of the game's AI fight to an end, replay, and use all three aim modes. The
// numbers come from CE's C# (CombatExtended 1.6.7.4.0) and the CE pack.

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/ce_tactics.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_bipod.hpp"
#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

namespace ce = combat::ce;

// A human of the faction holding the weapon with a full magazine of its
// selected round (CompAmmoUser.ResetAmmoCount, as a generated gun is
// loaded), spawned at the cell.
Pawn& armed(Fight& fight, const Faction* faction, Cell cell, std::string_view weapon) {
  Pawn& pawn = fight.make_human(faction);
  Thing& gun = fight.equip(pawn, weapon);
  if (ce::has_ammo_user(gun)) ce::reset_ammo_count(fight.world, gun);
  fight.sim.spawn(pawn, cell);
  return pawn;
}

// A stack of the thing in the pawn's inventory (ThingOwner.TryAdd).
Thing& carry(Fight& fight, Pawn& pawn, const ThingDef& def, int count) {
  Thing& thing = make_thing(fight.world, &def);
  thing.stack_count = count;
  ce::inventory_add(fight.world, pawn, thing);
  return thing;
}

VerbRef weapon_verb(Fight& fight, Pawn& pawn) {
  for (const VerbRef ref : combat::available_verbs(fight.world, pawn)) {
    if (ref.source == VerbSource::Equipment) return ref;
  }
  throw std::logic_error("the pawn has no weapon verb");
}

bool on_job(const Pawn& pawn, const JobDef& def) { return pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def == &def; }

void attack(Fight& fight, Pawn& pawn, Thing& target) {
  Job job = make_job(fight.sim.ai(), fight.job("AttackStatic"), LocalTarget(&target));
  start_job(fight.world, fight.sim.ai(), pawn, std::move(job));
}

float stat(const Fight& fight, const Thing& thing, std::string_view name) {
  return fight.world.stats->stat_value(thing, fight.pack->get<StatDef>(name), true);
}

}  // namespace

TEST_CASE("ce tactics: a raider's cast takes CompFireSelection's modes, a colonist's keeps the player's") {
  Fight fight(game_test::ce_pack(), {60, 21}, 51);
  // A pirate rifleman set to snapshots on single fire, 40 cells from an
  // unarmed colonist. Its cast (AttackStatic) runs
  // CompTacticalManager.TryStartCastChecks before the warmup, whose
  // CompFireSelection.OptimizeModes picks aimed bursts: 30 rounds, under one
  // and a half magazines, past 35 cells (combat's fire selection test
  // derives the table).
  Pawn& raider = armed(fight, fight.pirates, {3, 6}, "Gun_AssaultRifle");
  Thing& rifle = *primary(raider);
  ce::try_set_aim_mode(rifle, AimMode::Snapshot);
  ce::try_set_fire_mode(rifle, FireMode::SingleFire);
  Pawn& target = fight.spawn_human(fight.colony, {43, 6});
  // A drafted colonist set the same way aims at a pirate 40 cells off: the
  // player's modes stay (CompFireSelection.ShouldRun is false for the
  // player's pawns).
  Pawn& colonist = armed(fight, fight.colony, {3, 16}, "Gun_AssaultRifle");
  Thing& colonist_rifle = *primary(colonist);
  ce::try_set_aim_mode(colonist_rifle, AimMode::Snapshot);
  ce::try_set_fire_mode(colonist_rifle, FireMode::SingleFire);
  Pawn& pirate = fight.spawn_human(fight.pirates, {43, 16});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), target, true);
  set_drafted(fight.world, fight.sim.ai(), colonist, true);
  attack(fight, raider, target);
  REQUIRE(order_attack(fight.world, fight.sim.ai(), colonist, pirate));
  for (int i = 0; i < 60 && raider.combat.stance.kind != StanceKind::Warmup; ++i) fight.sim.tick();
  REQUIRE(raider.combat.stance.kind == StanceKind::Warmup);
  CHECK(rifle.fire_modes->current_aim_mode == AimMode::AimedShot);
  CHECK(rifle.fire_modes->current_fire_mode == FireMode::BurstFire);
  for (int i = 0; i < 60 && colonist.combat.stance.kind != StanceKind::Warmup; ++i) fight.sim.tick();
  REQUIRE(colonist.combat.stance.kind == StanceKind::Warmup);
  CHECK(colonist_rifle.fire_modes->current_aim_mode == AimMode::Snapshot);
  CHECK(colonist_rifle.fire_modes->current_fire_mode == FireMode::SingleFire);
}

TEST_CASE("ce tactics: a raider reloads an empty magazine before it aims and draws its sidearm once out of rounds") {
  Fight fight(game_test::ce_pack(), {40, 21}, 53);
  const JobDef& reload = fight.job("ReloadWeapon");
  // A pirate whose assault rifle is empty, with two magazines of ball rounds
  // carried. CompReload.StartCastChecks: an empty magazine of a gun with
  // rounds starts the reload (CompAmmoUser.TryStartReload, InterruptForced,
  // the attack resumed after) and the cast does not start, so no warmup
  // comes before the reload.
  Pawn& raider = armed(fight, fight.pirates, {3, 6}, "Gun_AssaultRifle");
  Thing& rifle = *primary(raider);
  const ThingDef& ball = *ce::selected_ammo(rifle);
  ce::set_cur_mag_count(fight.world, rifle, 0);
  carry(fight, raider, ball, 60);
  Pawn& target = fight.spawn_human(fight.colony, {23, 6});
  // Another pirate, its rifle empty and no rounds carried, has a loaded
  // autopistol in its inventory: CompReload switches to the next viable
  // weapon (CompInventory.SwitchToNextViableWeapon with fists allowed and
  // area weapons for the game's AI, through an EquipFromInventory job).
  Pawn& gunslinger = armed(fight, fight.pirates, {3, 14}, "Gun_AssaultRifle");
  Thing& empty_rifle = *primary(gunslinger);
  ce::set_cur_mag_count(fight.world, empty_rifle, 0);
  Thing& pistol = make_thing(fight.world, &fight.def("Gun_Autopistol"));
  ce::reset_ammo_count(fight.world, pistol);
  ce::inventory_add(fight.world, gunslinger, pistol);
  Pawn& other_target = fight.spawn_human(fight.colony, {13, 14});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), target, true);
  set_drafted(fight.world, fight.sim.ai(), other_target, true);
  attack(fight, raider, target);
  attack(fight, gunslinger, other_target);

  bool warmed_up = false;
  for (int i = 0; i < 30 && !on_job(raider, reload); ++i) {
    fight.sim.tick();
    warmed_up = warmed_up || raider.combat.stance.kind == StanceKind::Warmup;
  }
  REQUIRE(on_job(raider, reload));
  CHECK(!warmed_up);
  // The reload fills the magazine from the carried rounds, and the attack
  // resumes with an aim.
  for (int i = 0; i < 1000 && ce::cur_mag_count(rifle) < 30; ++i) fight.sim.tick();
  CHECK_EQ(ce::cur_mag_count(rifle), 30);
  CHECK_EQ(ce::ammo_count_of_def(raider, ball), 30);
  for (int i = 0; i < 300 && raider.combat.stance.kind != StanceKind::Warmup; ++i) fight.sim.tick();
  CHECK(raider.combat.stance.kind == StanceKind::Warmup);

  for (int i = 0; i < 600 && primary(gunslinger) != &pistol; ++i) fight.sim.tick();
  CHECK(primary(gunslinger) == &pistol);
  CHECK(std::ranges::find(gunslinger.inventory, &empty_rifle) != gunslinger.inventory.end());
}

TEST_CASE("ce tactics: a raider throws its carried frag grenade at a close enemy through an opportunistic attack") {
  Fight fight(game_test::ce_pack(), {40, 21}, 57);
  Pawn& raider = armed(fight, fight.pirates, {10, 10}, "Gun_AssaultRifle");
  Thing& rifle = *primary(raider);
  const ThingDef& frag = fight.def("Weapon_GrenadeFrag");
  carry(fight, raider, frag, 2);
  fight.sim.start();
  // A defend point holds the raider where it stands (a pirate without a lord
  // would leave the map).
  const std::vector<Pawn*> held{&raider};
  make_lord(fight.world, fight.sim.ai(), *fight.pirates, std::make_unique<LordJob_DefendPoint>(Cell(10, 10)), held);
  // CompOpportunisticSwitch.OpportunisticallySwitchedRecently compares the
  // tick with lastOpportunisticSwitch, which starts long ago (the fight-start
  // convention), so the 1400 ticks run here change nothing for the comp.
  fight.sim.run(1400);
  Pawn& target = fight.make_human(fight.colony);
  fight.sim.spawn(target, raider.position + Cell(6, 0));
  set_drafted(fight.world, fight.sim.ai(), target, true);
  // By day the cast needs no flare. Six cells off, the colonist is no pawn
  // target past 8 cells, so CompOpportunisticSwitch.TryUseAOE goes on a
  // Rand.Chance(0.1) per cast check, and the frag grenade (range 10) reaches
  // the 3 cells past it that its predicate asks. A passed check lets the
  // cast start (and CompFireSelection set the rifle's modes); the one that
  // finds the grenade starts OpportunisticAttack instead.
  const VerbRef verb = weapon_verb(fight, raider);
  int checks = 0;
  while (checks < 200 && ai_on_ce_try_start_cast_checks(fight.world, fight.sim.ai(), raider, verb,
                                                         LocalTarget(&target), LocalTarget(&target))) {
    ++checks;
  }
  REQUIRE(on_job(raider, fight.job("OpportunisticAttack")));
  CHECK(raider.ai.cur_job->target_a.thing->def == &frag);
  CHECK(raider.ai.cur_job->target_b.thing == &target);
  // The driver takes a grenade from the inventory, throws it once
  // (maxNumStaticAttacks 1) and puts the rifle back.
  const ThingDef& projectile = fight.def("Proj_GrenadeFrag");
  bool thrown = false;
  for (int i = 0; i < 600 && !thrown; ++i) {
    fight.sim.tick();
    thrown = std::ranges::any_of(fight.world.things(), [&](const auto& thing) {
      return thing->def == &projectile && thing->projectile_ce.has_value() && thing->projectile_ce->launcher == &raider;
    });
  }
  CHECK(thrown);
  // The job ends after its one attack, and its finish action equips the rifle
  // again; the other grenade stays carried.
  const JobDef& opportunistic = fight.job("OpportunisticAttack");
  for (int i = 0; i < 300 && on_job(raider, opportunistic); ++i) fight.sim.tick();
  CHECK(!on_job(raider, opportunistic));
  CHECK(primary(raider) == &rifle);
  CHECK_EQ(ce::ammo_count_of_def(raider, frag), 1);
}

TEST_CASE("ce tactics: holding fire ends a drafted colonist's attack jobs, queued and current") {
  Fight fight(game_test::ce_pack(), {40, 21}, 63);
  Pawn& colonist = armed(fight, fight.colony, {5, 10}, "Gun_AssaultRifle");
  Pawn& pirate = fight.spawn_human(fight.pirates, {25, 10});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), colonist, true);
  const JobDef& attack_static = fight.job("AttackStatic");
  REQUIRE(order_attack(fight.world, fight.sim.ai(), colonist, pirate));
  REQUIRE(on_job(colonist, attack_static));
  colonist.ai.job_queue.push_back(
      QueuedJob{make_job(fight.sim.ai(), attack_static, LocalTarget(&pirate)), std::nullopt});
  // Pawn_DraftController.FireAtWill = false, with Combat Extended's
  // Harmony_Pawn_DraftController_StopAttackJobsOnHoldFire: the queued
  // AttackStatic and the current one end Incompletable (vanilla keeps them
  // and only cancels the aim).
  set_fire_at_will(fight.world, colonist, false);
  CHECK(!on_job(colonist, attack_static));
  CHECK(std::ranges::none_of(colonist.ai.job_queue,
                             [&](const QueuedJob& queued) { return queued.job.def == &attack_static; }));
}

TEST_CASE("ce bipod: a drafted LMG gunner sets the bipod up while waiting, steadier and farther; walking folds it") {
  Fight fight(game_test::ce_pack(), {40, 21}, 59);
  Pawn& gunner = fight.make_human(fight.colony);
  // The LMG lies on the map before the gunner holds it:
  // BipodComp.PostSpawnSetup finds its CompFireModes (a gun generated into a
  // pawn's hands never spawns and only sets up through the deploy gizmo) and
  // applies the not set up penalties (SetUpInvert).
  Thing& lmg = make_thing(fight.world, &fight.def("Gun_LMG"));
  fight.sim.spawn(lmg, {10, 4});
  despawn(fight.world, lmg);
  gunner.equipment.push_back(&lmg);
  lmg.holder = &gunner;
  combat::notify_equipped(gunner, lmg);
  ce::reset_ammo_count(fight.world, lmg);
  fight.sim.spawn(gunner, {10, 10});
  REQUIRE(lmg.bipod.has_value());
  const VerbRef verb = weapon_verb(fight, gunner);
  const auto range = [&] {
    return combat::verb_info(fight.world, gunner, verb, LocalTarget::invalid())->effective_range;
  };
  // bipodLMG: not set up, Bipod_Sway_StatPart multiplies SwayFactor 1.37 by
  // swayPenalty 1.4 and Bipod_Recoil_StatPart Recoil 1.38 by recoilMultoff
  // 1.5; the range is the verb's 62.
  CHECK(!lmg.bipod->is_set_up_rn);
  CHECK_EQ(stat(fight, lmg, "SwayFactor"), 1.37f * 1.4f);
  CHECK_EQ(stat(fight, lmg, "Recoil"), 1.38f * 1.5f);
  CHECK_EQ(range(), 62.0f);

  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), gunner, true);
  // On Wait_Combat (a job with JobDefBipodCancelExtension), standing, with
  // the LMG's aim mode not Snapshot (bipodLMG does not use autosetMode),
  // Verb_ShootCE.VerbTickCE's every fifth BipodComp.SetUpStart starts
  // JobDef_SetUpBipod: a wait of ticksToSetUp 240 over half the gunner's
  // ShootingAccuracyPawn, then SetUpEnd.
  const JobDef& set_up = fight.pack->get<JobDef>("JobDef_SetUpBipod");
  int started = -1;
  for (int i = 0; i < 30 && started < 0; ++i) {
    fight.sim.tick();
    if (on_job(gunner, set_up)) started = fight.world.tick();
  }
  REQUIRE(started >= 0);
  const float skill = stat(fight, gunner, "ShootingAccuracyPawn") * 0.5f;
  const int wait = std::clamp(static_cast<int>(240.0f / skill), 1, 720);
  CHECK_EQ(ce::set_up_ticks(fight.world, gunner, lmg), wait);
  int done = -1;
  for (int i = 0; i < wait + 10 && done < 0; ++i) {
    fight.sim.tick();
    if (lmg.bipod->is_set_up_rn) done = fight.world.tick();
  }
  REQUIRE(done >= 0);
  CHECK(done - started >= wait);
  CHECK(done - started <= wait + 1);
  // Set up: swayMult 0.9 and recoilMulton 0.9, and the clone's range gains
  // additionalrange 7.
  CHECK_EQ(stat(fight, lmg, "SwayFactor"), 1.37f * 0.9f);
  CHECK_EQ(stat(fight, lmg, "Recoil"), 1.38f * 0.9f);
  CHECK_EQ(range(), 69.0f);

  // Walking away: SetUpStart's next fifth call sees the pather moving and
  // folds the bipod (SetUpInvert).
  REQUIRE(order_goto(fight.world, fight.sim.ai(), gunner, {30, 10}));
  for (int i = 0; i < 30 && lmg.bipod->is_set_up_rn; ++i) fight.sim.tick();
  CHECK(!lmg.bipod->is_set_up_rn);
  CHECK(gunner.pather.moving);
  CHECK_EQ(stat(fight, lmg, "SwayFactor"), 1.37f * 1.4f);
  CHECK_EQ(range(), 62.0f);
}

TEST_CASE("ce take and equip: an unarmed raider picks up a rifle whose rounds lie near it, then takes rounds") {
  Fight fight(game_test::ce_pack(), {40, 21}, 61);
  Pawn& raider = fight.make_human(fight.pirates);
  fight.sim.spawn(raider, {10, 10});
  // A charge rifle: the CE pack prices most guns under 500 (an assault rifle
  // at 385), the charge rifle at 840.
  Thing& rifle = make_thing(fight.world, &fight.def("Gun_ChargeRifle"));
  fight.sim.spawn(rifle, {16, 10});
  const ThingDef& ball = *ce::selected_ammo(rifle);
  Thing& rounds = make_thing(fight.world, &ball);
  rounds.stack_count = 100;
  fight.sim.spawn(rounds, {16, 13});
  // JobGiver_TakeAndEquip's weapon search: the rifle is worth over 500 and
  // lies within 25 cells, and a stack of its set's rounds over two
  // magazines lies within 25 cells of the raider.
  REQUIRE(stat(fight, rifle, "MarketValue") > 500.0f);
  fight.sim.start();
  const std::vector<Pawn*> held{&raider};
  make_lord(fight.world, fight.sim.ai(), *fight.pirates, std::make_unique<LordJob_DefendPoint>(Cell(10, 10)), held);
  // Each 30-tick pass of the constant tree draws the MTB of 300 ticks
  // (Rand.MTBEventOccurs(60, 5, 30): a tenth); the Weapon priority sends it
  // to Equip the rifle.
  const JobDef& equip = fight.job("Equip");
  bool equipping = false;
  for (int i = 0; i < 6000 && primary(raider) != &rifle; ++i) {
    fight.sim.tick();
    equipping = equipping || (on_job(raider, equip) && raider.ai.cur_job->target_a.thing == &rifle);
  }
  CHECK(equipping);
  REQUIRE(primary(raider) == &rifle);
  // Holding a gun with no rounds carried (under one magazine): LowAmmo sends
  // it to take four fifths of the rounds that fit (TakeInventory).
  for (int i = 0; i < 6000 && ce::ammo_count_of_def(raider, ball) == 0; ++i) fight.sim.tick();
  CHECK(ce::ammo_count_of_def(raider, ball) > 0);
}

namespace {

struct SquadFight {
  std::vector<std::uint64_t> hashes;
  bool decided = false;
  // The aim modes of the casts: each gun's CompFireModes while its holder
  // warms up (CompFireSelection sets them as the cast starts).
  std::set<AimMode> aim_modes;
};

// Two pirate riflemen and two pirates with knives on LordJob_AssaultColony
// against three outlander riflemen on LordJob_DefendPoint, every rifle with a
// full magazine and three more carried, all of them the game's AI.
SquadFight run_squads(std::uint64_t seed) {
  Fight fight(game_test::ce_pack(), {50, 21}, seed);
  const auto rifleman = [&](const Faction* faction, Cell cell) -> Pawn& {
    Pawn& pawn = armed(fight, faction, cell, "Gun_AssaultRifle");
    carry(fight, pawn, *ce::selected_ammo(*primary(pawn)), 90);
    return pawn;
  };
  fight.raiders.push_back(&rifleman(fight.pirates, {3, 8}));
  fight.raiders.push_back(&rifleman(fight.pirates, {3, 12}));
  for (const Cell cell : {Cell(4, 6), Cell(4, 14)}) {
    Pawn& knifeman = fight.make_human(fight.pirates);
    fight.equip(knifeman, "MeleeWeapon_Knife", "Steel");
    fight.sim.spawn(knifeman, cell);
    fight.raiders.push_back(&knifeman);
  }
  for (const Cell cell : {Cell(44, 7), Cell(44, 10), Cell(44, 13)}) {
    fight.defenders.push_back(&rifleman(fight.outlanders, cell));
  }
  fight.sim.start();
  fight.make_lords(Cell(43, 10));
  SquadFight record;
  record.hashes.push_back(fight.sim.state_hash());
  for (int i = 0; i < 10000 && !fight.decided(); ++i) {
    fight.sim.tick();
    record.hashes.push_back(fight.sim.state_hash());
    for (const std::vector<Pawn*>* side : {&fight.raiders, &fight.defenders}) {
      for (const Pawn* pawn : *side) {
        const Thing* gun = primary(*pawn);
        if (pawn->combat.stance.kind == StanceKind::Warmup && gun != nullptr && gun->fire_modes.has_value()) {
          record.aim_modes.insert(gun->fire_modes->current_aim_mode);
        }
      }
    }
  }
  record.decided = fight.decided();
  return record;
}

}  // namespace

TEST_CASE("ce tactics: two squads of the game's AI fight to an end, replay, and aim, snap and suppress") {
  const SquadFight first = run_squads(74);
  CHECK(first.decided);
  // The riflemen aim at a standing enemy, snap at one closing in within 30
  // cells and suppress one closing in within 15 (the knifemen charging). A
  // fight's course follows its seed: in some no enemy closes in within 15
  // cells while a rifle starts its cast.
  CHECK((first.aim_modes == std::set<AimMode>{AimMode::AimedShot, AimMode::Snapshot, AimMode::SuppressFire}));
  const SquadFight second = run_squads(74);
  CHECK_EQ(first.hashes.size(), second.hashes.size());
  CHECK(first.hashes == second.hashes);
}
