// A pawn's gear at downing and death (Pawn.DropAndForbidEverything), what
// picks a dropped weapon up again (the vanilla AI's JobGiver_PickupDroppedWeapon
// and JobGiver_PickUpOpportunisticWeapon) and the player's weapon orders
// (ai/equip.hpp: the Equip order, the switch to a carried weapon, the
// pick-up), under both rulesets.

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/ce_tactics.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/equip.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

namespace ce = combat::ce;

// A stack the pawn carries in its inventory (through CompInventory under
// Combat Extended).
Thing& carry(Fight& fight, Pawn& pawn, std::string_view def, int count = 1, std::string_view stuff = {}) {
  Thing& item = make_thing(fight.world, &fight.def(def), stuff.empty() ? nullptr : &fight.def(stuff));
  item.stack_count = count;
  if (ce::has_ammo_user(item)) ce::reset_ammo_count(fight.world, item);
  if (ce::has_inventory(pawn)) {
    ce::inventory_add(fight.world, pawn, item);
  } else {
    pawn.inventory.push_back(&item);
    item.holder = &pawn;
  }
  return item;
}

// A weapon lying on the cell.
Thing& lying(Fight& fight, std::string_view def, Cell cell, std::string_view stuff = {}) {
  Thing& weapon = make_thing(fight.world, &fight.def(def), stuff.empty() ? nullptr : &fight.def(stuff));
  if (ce::has_ammo_user(weapon)) ce::reset_ammo_count(fight.world, weapon);
  fight.sim.spawn(weapon, cell);
  return weapon;
}

// The anesthetic HealthUtility.TryAnesthetize gave, removed: the pawn stands
// up (Pawn_HealthTracker.MakeUndowned).
void wake(Fight& fight, Pawn& pawn) {
  int load_id = -1;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def->def_name == "Anesthetic") load_id = hediff.load_id;
  }
  REQUIRE(load_id >= 0);
  health::remove_hediff(fight.world, pawn, load_id);
}

bool adjacent(Cell a, Cell b) { return a != b && std::max(std::abs(a.x - b.x), std::abs(a.z - b.z)) == 1; }

const BackstoryDef* violence_disabling_backstory(const DataPack& pack) {
  for (const BackstoryDef& backstory : pack.defs<BackstoryDef>()) {
    if (backstory.slot == BackstorySlot::Adulthood &&
        (backstory.work_disables & WorkTags::Violent) != WorkTags::None) {
      return &backstory;
    }
  }
  return nullptr;
}

}  // namespace

TEST_CASE("gear drops: a downed raider drops its weapon and inventory beside it, forbidden, and remembers the weapon") {
  Fight fight;
  Pawn& raider = fight.raider({10, 10}, "Gun_Autopistol");
  Thing& gun = *primary(raider);
  Thing& medicine = carry(fight, raider, "MedicineIndustrial", 2);
  fight.sim.start();
  const Cell cell = raider.position;
  REQUIRE(health::try_anesthetize(fight.world, raider));
  REQUIRE(raider.downed());

  // Pawn_HealthTracker.MakeDowned: DropAndForbidEverything(rememberPrimary).
  // DropAllEquipment forbids the weapon; DropAllNearPawn forbids each item
  // outside the home area, which a sim map has none of. The downed pawn's own
  // cell is a Bad spot (GenPlace.PlaceSpotQualityAt), so both land beside it,
  // the weapon first.
  CHECK(raider.equipment.empty());
  CHECK(raider.inventory.empty());
  REQUIRE(gun.spawned);
  CHECK(gun.forbidden);
  CHECK(adjacent(gun.position, cell));
  REQUIRE(medicine.spawned);
  CHECK(medicine.forbidden);
  CHECK(adjacent(medicine.position, cell));
  CHECK(medicine.position != gun.position);
  // Pawn_MindState.droppedWeapon (the colonists' JobGiver_PickupDroppedWeapon
  // reads it).
  CHECK(raider.ai.mind.dropped_weapon == &gun);
  // Only the player's faction minds the flag (Thing.IsForbidden(Faction)).
  Pawn& other = fight.raider({20, 10}, "Gun_Autopistol");
  CHECK(!thing_is_forbidden(fight.world, gun, other));
}

TEST_CASE("gear drops: a killed raider's gear lies around the cell its corpse takes") {
  Fight fight;
  Pawn& raider = fight.raider({10, 10}, "Gun_Autopistol");
  Thing& gun = *primary(raider);
  Thing& drug = carry(fight, raider, "GoJuice", 1);
  fight.sim.start();
  const Cell cell = raider.position;
  health::kill(fight.world, raider, nullptr);

  // Pawn.Kill drops the gear (DropAndForbidEverything) once the corpse holds
  // the cell; the sim makes no corpse and keeps its cell for it, so the drops
  // land around it.
  REQUIRE(gun.spawned);
  CHECK(gun.forbidden);
  CHECK(adjacent(gun.position, cell));
  REQUIRE(drug.spawned);
  CHECK(drug.forbidden);
  CHECK(adjacent(drug.position, cell));
  CHECK(fight.map->thing_grid().things_list_at(cell).empty());
}

TEST_CASE("ce gear drops: a downed raider drops its gun, sidearm and rounds, each forbidden, and CompInventory empties") {
  Fight fight(game_test::ce_pack(), {40, 21}, 7);
  Pawn& raider = fight.raider({10, 10}, "Gun_AssaultRifle");
  Thing& rifle = *primary(raider);
  ce::reset_ammo_count(fight.world, rifle);
  ce::update_inventory(fight.world, raider);
  Thing& pistol = carry(fight, raider, "Gun_Autopistol");
  Thing& rounds = carry(fight, raider, "Ammo_556x45mmNATO_FMJ", 60);
  REQUIRE(raider.combat.ce.inventory_bulk > 0.0f);
  fight.sim.start();
  REQUIRE(health::try_anesthetize(fight.world, raider));

  for (Thing* thing : {&rifle, &pistol, &rounds}) {
    REQUIRE(thing->spawned);
    CHECK(thing->forbidden);
    CHECK(adjacent(thing->position, raider.position));
  }
  // The guns keep their magazines; the inventory's bulk and weight are its
  // gear's, none left (Harmony_ThingOwner's CompInventory update).
  CHECK(ce::cur_mag_count(rifle) > 0);
  CHECK(raider.equipment.empty());
  CHECK(raider.inventory.empty());
  CHECK_EQ(raider.combat.ce.inventory_bulk, 0.0f);
  CHECK(raider.ai.mind.dropped_weapon == &rifle);
}

TEST_CASE("gear drops: a colonist who stands up again equips the weapon its downing dropped, forbidden as it is") {
  Fight fight;
  Pawn& colonist = fight.spawn_human(fight.colony, {10, 10}, "Gun_Autopistol");
  Thing& gun = *primary(colonist);
  fight.sim.start();
  REQUIRE(health::try_anesthetize(fight.world, colonist));
  REQUIRE(gun.spawned);
  REQUIRE(gun.forbidden);
  REQUIRE(thing_is_forbidden(fight.world, gun, colonist));
  REQUIRE(colonist.ai.mind.dropped_weapon == &gun);

  wake(fight, colonist);
  REQUIRE(!colonist.downed());
  // The Humanlike tree's colonist branch: JobGiver_PickupDroppedWeapon
  // (ignoreForbidden) gives an Equip job on it.
  bool equip_job = false;
  for (int i = 0; i < 600 && primary(colonist) != &gun; ++i) {
    fight.sim.tick();
    if (Fight::job_name(colonist) == "Equip") {
      equip_job = true;
      CHECK(colonist.ai.cur_job->target_a.thing == &gun);
      CHECK(colonist.ai.cur_job->ignore_forbidden);
    }
  }
  CHECK(equip_job);
  CHECK(primary(colonist) == &gun);
  CHECK(colonist.ai.mind.dropped_weapon == nullptr);
}

TEST_CASE("gear drops: a raider whose lord picks weapons up takes the nearest one it can equip, not another's biocoded one") {
  Fight fight;
  Pawn& raider = fight.raider({10, 10}, "");
  Pawn& owner = fight.raider({30, 18}, "Gun_Autopistol");
  // A gun biocoded for the other raider lies closer than one free to take.
  Thing& coded = lying(fight, "Gun_Autopistol", {12, 10});
  coded.biocoded_for = &owner;
  Thing& free = lying(fight, "Gun_Autopistol", {14, 10});
  fight.sim.start();
  make_lord(fight.world, fight.sim.ai(), *fight.pirates,
            std::make_unique<LordJob_AssaultColony>(fight.pirates, false, true, false, false, false, false, true),
            fight.raiders);

  // The AssaultColony duty's constant node (ThinkNode_ConditionalCanPickupOpportunisticWeapon):
  // an Equip job that expires after 60 ticks on the best weapon within 8
  // cells it can equip (EquipmentUtility.CanEquip).
  bool equip_job = false;
  for (int i = 0; i < 600 && primary(raider) == nullptr; ++i) {
    fight.sim.tick();
    if (Fight::job_name(raider) == "Equip") {
      equip_job = true;
      CHECK(raider.ai.cur_job->target_a.thing == &free);
      CHECK_EQ(raider.ai.cur_job->expiry_interval, 60);
    }
  }
  CHECK(equip_job);
  CHECK(primary(raider) == &free);
  CHECK(coded.spawned);
}

TEST_CASE("weapon orders: the Equip order unforbids a weapon on the ground and equips it, dropping the held one") {
  Fight fight;
  Pawn& colonist = fight.spawn_human(fight.colony, {10, 10}, "Gun_Autopistol");
  Thing& pistol = *primary(colonist);
  Thing& rifle = lying(fight, "Gun_AssaultRifle", {14, 10});
  set_forbidden(rifle, true);
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), colonist, true);

  // Forbidden is no refusal: the option unforbids the weapon (SetForbidden(false)).
  CHECK(equip_refusal(fight.world, colonist, rifle) == WeaponOrderRefusal::None);
  REQUIRE(order_equip(fight.world, fight.sim.ai(), colonist, rifle) == WeaponOrderRefusal::None);
  CHECK(!rifle.forbidden);
  CHECK(Fight::job_name(colonist) == "Equip");
  for (int i = 0; i < 300 && primary(colonist) != &rifle; ++i) fight.sim.tick();
  REQUIRE(primary(colonist) == &rifle);
  // Pawn_EquipmentTracker.MakeRoomFor drops the held weapon where the pawn
  // stands, unforbidden.
  REQUIRE(pistol.spawned);
  CHECK(!pistol.forbidden);
  CHECK(pistol.position == colonist.position);
  CHECK(pistol.verb_caster == &colonist);
}

TEST_CASE("weapon orders: a weapon another pawn takes in the tick the ordered pawn arrives leaves it unarmed") {
  // The colonist walks to the rifle; in one run it equips it, in the other a
  // raider takes the rifle into its equipment just before the colonist's
  // arrival tick. The Equip toil then finds it held: Thing.DeSpawn logs,
  // MakeRoomFor drops the colonist's pistol, and ThingOwner.TryAdd refuses a
  // thing in another container, so the colonist ends with no primary.
  struct Run {
    Fight fight;
    Pawn* colonist = nullptr;
    Pawn* raider = nullptr;
    Thing* pistol = nullptr;
    Thing* rifle = nullptr;
    int end_tick = 0;
  };
  const auto play = [](Run& run, int take_before_tick) {
    Fight& fight = run.fight;
    run.colonist = &fight.spawn_human(fight.colony, {10, 10}, "Gun_Autopistol");
    run.pistol = primary(*run.colonist);
    run.raider = &fight.spawn_human(fight.pirates, {30, 10});
    run.rifle = &lying(fight, "Gun_AssaultRifle", {16, 10});
    fight.sim.start();
    set_drafted(fight.world, fight.sim.ai(), *run.colonist, true);
    REQUIRE(order_equip(fight.world, fight.sim.ai(), *run.colonist, *run.rifle) == WeaponOrderRefusal::None);
    for (int i = 0; i < 300 && Fight::job_name(*run.colonist) == "Equip"; ++i) {
      if (fight.world.tick() + 1 == take_before_tick) {
        despawn(fight.world, *run.rifle);
        combat::add_equipment(fight.world, *run.raider, *run.rifle);
      }
      fight.sim.tick();
    }
    run.end_tick = fight.world.tick();
  };
  Run first;
  play(first, -1);
  REQUIRE(primary(*first.colonist) == first.rifle);

  Run second;
  play(second, first.end_tick);
  CHECK_EQ(second.end_tick, first.end_tick);
  CHECK(primary(*second.colonist) == nullptr);
  CHECK(primary(*second.raider) == second.rifle);
  CHECK(second.pistol->spawned);
  CHECK(second.pistol->position == second.colonist->position);
}

TEST_CASE("weapon orders: the Equip order's refusals follow the float menu's checks") {
  Fight fight;
  Pawn& colonist = fight.spawn_human(fight.colony, {10, 10}, "Gun_Autopistol");
  Pawn& raider = fight.raider({30, 10}, "Gun_Autopistol");
  Thing& coded = lying(fight, "Gun_Autopistol", {12, 10});
  coded.biocoded_for = &raider;
  Thing& burning = lying(fight, "Gun_Autopistol", {12, 14});
  const Cell walled(20, 5);
  Thing& enclosed = lying(fight, "Gun_Autopistol", walled);
  for (const Cell offset : gen_adj::kAdjacentCells) {
    Thing& wall = make_thing(fight.world, &fight.def("Wall"), &fight.def("Steel"));
    fight.sim.spawn(wall, walled + offset);
  }
  Thing& held = carry(fight, colonist, "Gun_AssaultRifle");
  fight.sim.start();
  REQUIRE(combat::try_start_fire_in(fight.world, burning.position, 0.5f, nullptr));

  CHECK(equip_refusal(fight.world, colonist, coded) == WeaponOrderRefusal::BiocodedForOther);
  // The raider can equip its own.
  CHECK(equip_refusal(fight.world, raider, coded) == WeaponOrderRefusal::None);
  CHECK(equip_refusal(fight.world, colonist, burning) == WeaponOrderRefusal::Burning);
  CHECK(equip_refusal(fight.world, colonist, enclosed) == WeaponOrderRefusal::NoPath);
  CHECK(equip_refusal(fight.world, colonist, held) == WeaponOrderRefusal::InvalidTarget);
  CHECK(order_equip(fight.world, fight.sim.ai(), colonist, coded) == WeaponOrderRefusal::BiocodedForOther);
  CHECK(Fight::job_name(colonist) != "Equip");

  // A pacifist equips no weapon.
  const BackstoryDef* pacifist = violence_disabling_backstory(*fight.pack);
  REQUIRE(pacifist != nullptr);
  Pawn& doctor = fight.make_human(fight.colony);
  doctor.adulthood = pacifist;
  fight.sim.spawn(doctor, Cell(12, 12));
  CHECK(equip_refusal(fight.world, doctor, burning) == WeaponOrderRefusal::IncapableOfViolence);

  // A downed pawn takes no order.
  REQUIRE(health::try_anesthetize(fight.world, colonist));
  CHECK(equip_refusal(fight.world, colonist, enclosed) == WeaponOrderRefusal::CasterUnable);
}

TEST_CASE("weapon orders: the vanilla switch drops the carried weapon at the colonist's feet and equips it at once") {
  Fight fight;
  Pawn& colonist = fight.spawn_human(fight.colony, {10, 10}, "Gun_Autopistol");
  Thing& pistol = *primary(colonist);
  Thing& rifle = carry(fight, colonist, "Gun_AssaultRifle");
  Thing& medicine = carry(fight, colonist, "MedicineIndustrial", 1);
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), colonist, true);

  CHECK(switch_weapon_refusal(fight.world, colonist, medicine) == WeaponOrderRefusal::NotEquippable);
  CHECK(switch_weapon_refusal(fight.world, colonist, pistol) == WeaponOrderRefusal::InvalidTarget);
  REQUIRE(switch_weapon_refusal(fight.world, colonist, rifle) == WeaponOrderRefusal::None);
  REQUIRE(order_switch_weapon(fight.world, fight.sim.ai(), colonist, rifle) == WeaponOrderRefusal::None);
  // ITab_Pawn_Gear.InterfaceDrop put the rifle on the colonist's own cell,
  // so the Equip job the order starts arrives at once (StartPath at the
  // destination) and its last toil equips it: the switch is done inside the
  // order, as in the game's frame.
  REQUIRE(primary(colonist) == &rifle);
  CHECK(!rifle.spawned);
  CHECK(!rifle.forbidden);
  CHECK(rifle.verb_caster == &colonist);
  CHECK(Fight::job_name(colonist) != "Equip");
  // The held pistol went to the ground where the colonist stands
  // (MakeRoomFor), unforbidden.
  REQUIRE(pistol.spawned);
  CHECK(pistol.position == colonist.position);
  CHECK(!pistol.forbidden);
  CHECK(std::ranges::find(colonist.inventory, &pistol) == colonist.inventory.end());
  CHECK(std::ranges::find(colonist.inventory, &medicine) != colonist.inventory.end());
}

TEST_CASE("weapon orders: the Combat Extended switch puts the gun away and draws the carried one at once") {
  Fight fight(game_test::ce_pack(), {40, 21}, 7);
  Pawn& colonist = fight.spawn_human(fight.colony, {10, 10}, "Gun_AssaultRifle");
  Thing& rifle = *primary(colonist);
  ce::reset_ammo_count(fight.world, rifle);
  ce::update_inventory(fight.world, colonist);
  Thing& pistol = carry(fight, colonist, "Gun_Autopistol");
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), colonist, true);

  REQUIRE(switch_weapon_refusal(fight.world, colonist, pistol) == WeaponOrderRefusal::None);
  REQUIRE(order_switch_weapon(fight.world, fight.sim.ai(), colonist, pistol) == WeaponOrderRefusal::None);
  // CompInventory.TrySwitchToWeapon: the rifle fits, so it goes into the
  // inventory; the pistol is the primary in the same tick.
  CHECK(primary(colonist) == &pistol);
  CHECK(std::ranges::find(colonist.inventory, &rifle) != colonist.inventory.end());
  CHECK(!rifle.spawned);
  CHECK(pistol.verb_caster == &colonist);
  // And back.
  REQUIRE(order_switch_weapon(fight.world, fight.sim.ai(), colonist, rifle) == WeaponOrderRefusal::None);
  CHECK(primary(colonist) == &rifle);
}

TEST_CASE("weapon orders: Combat Extended's pick-up takes a weapon into the inventory; the vanilla game offers none at home") {
  {
    Fight fight(game_test::ce_pack(), {40, 21}, 7);
    Pawn& colonist = fight.spawn_human(fight.colony, {10, 10}, "Gun_AssaultRifle");
    ce::reset_ammo_count(fight.world, *primary(colonist));
    ce::update_inventory(fight.world, colonist);
    Thing& pistol = lying(fight, "Gun_Autopistol", {13, 10});
    set_forbidden(pistol, true);
    fight.sim.start();
    set_drafted(fight.world, fight.sim.ai(), colonist, true);

    REQUIRE(pick_up_refusal(fight.world, colonist, pistol) == WeaponOrderRefusal::None);
    REQUIRE(order_pick_up(fight.world, fight.sim.ai(), colonist, pistol) == WeaponOrderRefusal::None);
    CHECK(!pistol.forbidden);
    CHECK(Fight::job_name(colonist) == "TakeInventory");
    for (int i = 0; i < 300 && pistol.spawned; ++i) fight.sim.tick();
    CHECK(std::ranges::find(colonist.inventory, &pistol) != colonist.inventory.end());
    CHECK(primary(colonist)->def->def_name == "Gun_AssaultRifle");

    // A pawn whose CompInventory has no room picks nothing up.
    Thing& another = lying(fight, "Gun_LMG", {13, 12});
    for (int i = 0; i < 20 && ce::can_fit_in_inventory(fight.world, colonist, another) > 0; ++i) {
      carry(fight, colonist, "Gun_LMG");
    }
    CHECK(pick_up_refusal(fight.world, colonist, another) == WeaponOrderRefusal::InventoryFull);
  }
  {
    Fight fight;
    Pawn& colonist = fight.spawn_human(fight.colony, {10, 10}, "Gun_Autopistol");
    Thing& rifle = lying(fight, "Gun_AssaultRifle", {13, 10});
    fight.sim.start();
    // PawnUtility.CanPickUp on the home map: weapons have no ordered take
    // group.
    CHECK(pick_up_refusal(fight.world, colonist, rifle) == WeaponOrderRefusal::NotOffered);
    CHECK(order_pick_up(fight.world, fight.sim.ai(), colonist, rifle) == WeaponOrderRefusal::NotOffered);
  }
}

namespace {

// The launcher's verb instance of the pawn.
const VerbInstance* launcher_verb(const Pawn& pawn, const Thing& launcher) {
  for (const VerbInstance& verb : pawn.combat.verbs) {
    if (verb.ref.owner == launcher.id && verb.ref.source == VerbSource::Equipment) return &verb;
  }
  return nullptr;
}

// A gunner of the colony holding a triple rocket launcher fires at a far cell
// and goes down after its first rocket, the burst cut short.
void down_mid_burst(Fight& fight) {
  Pawn& gunner = fight.spawn_human(fight.colony, {5, 10}, "Gun_TripleRocket");
  Thing& launcher = *primary(gunner);
  fight.sim.start();
  const std::optional<VerbRef> verb = combat::try_get_attack_verb(fight.world, gunner, nullptr, true);
  REQUIRE(verb.has_value());
  REQUIRE(combat::start_attack(fight.world, gunner, *verb, LocalTarget(Cell(35, 10))));
  for (int i = 0; i < 600; ++i) {
    fight.sim.tick();
    const VerbInstance* state = launcher_verb(gunner, launcher);
    if (state != nullptr && state->state == VerbState::Bursting && state->burst_shots_left < 3) break;
  }
  const VerbInstance* state = launcher_verb(gunner, launcher);
  REQUIRE(state != nullptr);
  REQUIRE(state->state == VerbState::Bursting);
  REQUIRE(state->burst_shots_left < 3);
  REQUIRE(health::try_anesthetize(fight.world, gunner));

  // Verb_ShootOneUse.Notify_EquipmentLost (Combat Extended's
  // Verb_ShootCEOneUse) calls SelfConsume for the cut burst, which destroys
  // the launcher in the middle of its drop's GenSpawn.Spawn; Thing.SpawnSetup
  // then spawns it whole (the game's "Spawning destroyed thing" correction).
  CHECK(!launcher.destroyed);
  CHECK(launcher.spawned);
  CHECK(launcher.forbidden);
  CHECK(gunner.equipment.empty());
}

}  // namespace

TEST_CASE("gear drops: a one-use launcher whose burst a downing cuts short drops whole") {
  Fight fight({60, 21}, 7);
  down_mid_burst(fight);
}

TEST_CASE("ce gear drops: a one-use launcher whose burst a downing cuts short drops whole") {
  Fight fight(game_test::ce_pack(), {60, 21}, 7);
  down_mid_burst(fight);
}

TEST_CASE("ce gear drops: the weapon an opportunistic attack put away, dropped at a downing, is equipped again") {
  Fight fight(game_test::ce_pack(), {40, 21}, 7);
  Pawn& raider = fight.raider({10, 10}, "Gun_AssaultRifle");
  Thing& rifle = *primary(raider);
  ce::reset_ammo_count(fight.world, rifle);
  ce::update_inventory(fight.world, raider);
  Thing& grenades = carry(fight, raider, "Weapon_GrenadeFrag", 2);
  Pawn& target = fight.defender({16, 10}, "Gun_Autopistol");
  fight.sim.start();
  // SuppressionUtility.TryRequestHelp's job: CE's JobDriver_AttackOpportunistic
  // puts the rifle away and equips one grenade at its start.
  ai_on_ce_start_opportunistic_attack_job(fight.world, fight.sim.ai(), raider, grenades, LocalTarget(&target));
  REQUIRE(primary(raider) != nullptr);
  REQUIRE(primary(raider)->def->def_name == "Weapon_GrenadeFrag");
  REQUIRE(std::ranges::find(raider.inventory, &rifle) != raider.inventory.end());

  // The downing drops the grenade and the inventory (the rifle among it);
  // then ClearMind's StopAll runs the job's switch-back finish action, whose
  // TryAddOrTransfer takes the rifle on the ground into the equipment again.
  // The game leaves it spawned there too, a state no holder of the sim holds:
  // the sim takes it off the map, so the raider's death drops it once.
  REQUIRE(health::try_anesthetize(fight.world, raider));
  CHECK(primary(raider) == &rifle);
  CHECK(!rifle.spawned);
  health::kill(fight.world, raider, nullptr);
  CHECK(rifle.spawned);
  CHECK(rifle.forbidden);
}
