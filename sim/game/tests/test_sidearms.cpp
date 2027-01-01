// Simple Sidearms' automatic combat switches through the game's jobs,
// stances and inventory. Explicit loadouts keep these tests independent
// of pawn generation and of any controller.

#include <algorithm>

#include "game_fixture.hpp"
#include "rwsim/ai/equip.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/equipment.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

Thing& give(Fight& fight, Pawn& pawn, std::string_view name, std::string_view stuff = {}) {
  Thing& weapon = make_thing(fight.world, &fight.def(name), stuff.empty() ? nullptr : &fight.def(stuff));
  combat::add_to_inventory(fight.world, pawn, weapon);
  return weapon;
}

bool carries(const Pawn& pawn, const Thing& weapon) {
  return std::ranges::find(pawn.inventory, &weapon) != pawn.inventory.end();
}

void attack_melee(Fight& fight, Pawn& pawn, Pawn& target) {
  auto& ai = fight.sim.ai();
  Job job = make_job(ai, fight.job("AttackMelee"), LocalTarget(&target));
  REQUIRE(try_take_ordered_job(fight.world, ai, pawn, std::move(job), JobTag::Misc));
}

}  // namespace

TEST_CASE("Simple Sidearms: melee orders choose a carried melee weapon under either ruleset") {
  for (const bool ce : {false, true}) {
    Fight fight(ce ? game_test::ce_pack() : world_test::vanilla_pack(), {40, 21}, 7);
    fight.world.simple_sidearms = true;
    Pawn& pawn = fight.spawn_human(fight.colony, Cell(4, 5), "Gun_Autopistol");
    Thing& gun = *primary(pawn);
    Thing& sword = give(fight, pawn, "MeleeWeapon_LongSword", "Plasteel");
    Thing& knife = give(fight, pawn, "MeleeWeapon_Knife", "WoodLog");
    Pawn& enemy = fight.spawn_human(fight.pirates, Cell(9, 5));
    fight.sim.start();
    set_drafted(fight.world, fight.sim.ai(), pawn, true);
    attack_melee(fight, pawn, enemy);
    CHECK(primary(pawn) == &sword);
    CHECK(carries(pawn, gun));
    CHECK(carries(pawn, knife));
    CHECK(!carries(pawn, sword));
    CHECK_EQ(Fight::job_name(pawn), std::string("AttackMelee"));
  }
}

TEST_CASE("Simple Sidearms: CE reevaluates melee tools after the first reservation") {
  Fight fight(game_test::ce_pack(), {40, 21}, 7);
  fight.world.simple_sidearms = true;
  Pawn& pawn = fight.spawn_human(fight.colony, Cell(4, 5), "Gun_Autopistol");
  Thing& sword = give(fight, pawn, "MeleeWeapon_LongSword", "Plasteel");
  Thing& knife = give(fight, pawn, "MeleeWeapon_Knife", "WoodLog");
  Pawn& enemy = fight.spawn_human(fight.pirates, Cell(9, 5));
  fight.sim.start();
  auto& ai = fight.sim.ai();
  set_drafted(fight.world, ai, pawn, true);
  Job job = make_job(ai, fight.job("AttackMelee"), LocalTarget(&enemy));

  // The pistol has neither Handle nor Point. The first pass ties on zero
  // weights and takes the last item. With the knife in hand CE now counts
  // those groups on both blades when StartJob repeats the reservation.
  REQUIRE(try_make_pre_toil_reservations(fight.world, ai, pawn, job, false));
  CHECK(primary(pawn) == &knife);
  REQUIRE(try_make_pre_toil_reservations(fight.world, ai, pawn, job, false));
  CHECK(primary(pawn) == &sword);
}

TEST_CASE("Simple Sidearms: a drafted weapon selection lasts until undrafting") {
  Fight fight;
  fight.world.simple_sidearms = true;
  Pawn& pawn = fight.spawn_human(fight.colony, Cell(4, 5), "MeleeWeapon_Knife", "Steel");
  Thing& knife = *primary(pawn);
  Thing& gun = give(fight, pawn, "Gun_Autopistol");
  Pawn& enemy = fight.spawn_human(fight.pirates, Cell(10, 5));
  fight.sim.start();
  auto& ai = fight.sim.ai();
  set_drafted(fight.world, ai, pawn, true);
  REQUIRE(order_switch_weapon(fight.world, ai, pawn, gun) == WeaponOrderRefusal::None);
  attack_melee(fight, pawn, enemy);
  CHECK(primary(pawn) == &gun);
  set_drafted(fight.world, ai, pawn, false);
  set_drafted(fight.world, ai, pawn, true);
  attack_melee(fight, pawn, enemy);
  CHECK(primary(pawn) == &knife);
}

TEST_CASE("Simple Sidearms: early aim can switch guns once and still fire at the ordered target") {
  Fight fight;
  fight.world.simple_sidearms = true;
  Pawn& pawn = fight.spawn_human(fight.colony, Cell(5, 5), "Gun_SniperRifle");
  Thing& rifle = *primary(pawn);
  Thing& smg = give(fight, pawn, "Gun_HeavySMG");
  Pawn& enemy = fight.spawn_human(fight.pirates, Cell(14, 5));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  const VerbRef verb{rifle.id, VerbSource::Equipment, 0};
  const Command attack{CommandKind::Attack, LocalTarget(&enemy), verb, false};
  REQUIRE(apply_command(fight.world, fight.sim.ai(), pawn, attack));
  const int order = pawn.ai.cur_job->load_id;
  fight.sim.run(7);
  REQUIRE(primary(pawn) == &smg);
  REQUIRE(pawn.ai.cur_job);
  CHECK_EQ(pawn.ai.cur_job->load_id, order);
  CHECK(carries(pawn, rifle));
  CHECK(pawn.combat.stance.focus.thing == &enemy);
  CHECK(pawn.combat.stance.kind == StanceKind::Warmup);
  const int first_warmup = pawn.combat.stance.started_tick;
  for (int i = 0; i < 100 && pawn.combat.stance.kind == StanceKind::Warmup; ++i) {
    CHECK_EQ(pawn.combat.stance.started_tick, first_warmup);
    fight.sim.tick();
  }
  CHECK(primary(pawn) == &smg);
  CHECK(pawn.combat.stance.kind == StanceKind::Cooldown);
  CHECK(std::ranges::any_of(fight.world.things(), [](const auto& t) {
    return t->spawned && t->kind == ThingKind::Projectile;
  }));
}

TEST_CASE("Simple Sidearms: the defender responds to a melee swing without an order") {
  Fight fight;
  fight.world.simple_sidearms = true;
  Pawn& defender = fight.spawn_human(fight.colony, Cell(5, 5), "Gun_Revolver");
  Thing& gun = *primary(defender);
  Thing& knife = give(fight, defender, "MeleeWeapon_Knife", "Steel");
  Pawn& attacker = fight.spawn_human(fight.pirates, Cell(6, 5));
  fight.sim.start();
  combat::try_melee_attack(fight.world, attacker, defender);
  CHECK(primary(defender) == &knife);
  // MiscUtils.shouldDrop: Shooting 8 recovers every fumble.
  CHECK(carries(defender, gun));
}

TEST_CASE("Simple Sidearms: no automatic draw beyond the spare's range") {
  Fight fight;
  fight.world.simple_sidearms = true;
  Pawn& pawn = fight.spawn_human(fight.colony, Cell(3, 6), "Gun_SniperRifle");
  Thing& rifle = *primary(pawn);
  give(fight, pawn, "Gun_HeavySMG");
  Pawn& enemy = fight.spawn_human(fight.pirates, Cell(36, 6));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  const VerbRef verb{rifle.id, VerbSource::Equipment, 0};
  const Command attack{CommandKind::Attack, LocalTarget(&enemy), verb, false};
  REQUIRE(apply_command(fight.world, fight.sim.ai(), pawn, attack));
  fight.sim.run(30);
  CHECK(primary(pawn) == &rifle);
  CHECK(pawn.combat.stance.kind == StanceKind::Warmup);
}

TEST_CASE("Simple Sidearms: an unskilled defender drops the gun when surprised in melee") {
  Fight fight;
  fight.world.simple_sidearms = true;
  Pawn& defender = fight.make_human(fight.colony, 0, 0);
  Thing& gun = fight.equip(defender, "Gun_Revolver");
  fight.sim.spawn(defender, {5, 5});
  Thing& knife = give(fight, defender, "MeleeWeapon_Knife", "Steel");
  Pawn& attacker = fight.spawn_human(fight.pirates, {6, 5});
  fight.sim.start();
  combat::try_melee_attack(fight.world, attacker, defender);
  CHECK(primary(defender) == &knife);
  CHECK(!carries(defender, gun));
  CHECK(gun.spawned);
  CHECK(gun.position == defender.position);
}

TEST_CASE("Simple Sidearms: an idle drafted pawn reconsiders on the 100 tick interval") {
  Fight fight;
  fight.world.simple_sidearms = true;
  Pawn& pawn = fight.spawn_human(fight.colony, Cell(3, 6), "Gun_Autopistol");
  Thing& pistol = *primary(pawn);
  Thing& smg = give(fight, pawn, "Gun_HeavySMG");
  fight.sim.start();
  auto& ai = fight.sim.ai();
  set_drafted(fight.world, ai, pawn, true);
  set_fire_at_will(fight.world, pawn, false);
  REQUIRE(apply_command(fight.world, ai, pawn, Command{CommandKind::Idle, {}, {}, false}));
  fight.sim.run(99 - fight.world.tick() % 100);
  CHECK(primary(pawn) == &pistol);
  fight.sim.tick();
  CHECK(primary(pawn) == &smg);
  CHECK(carries(pawn, pistol));
  REQUIRE(order_switch_weapon(fight.world, ai, pawn, pistol) == WeaponOrderRefusal::None);
  fight.sim.run(101);
  CHECK(primary(pawn) == &pistol);
}

TEST_CASE("Simple Sidearms: a used launcher is replaced from the bag without duplicating it") {
  for (const bool spare : {false, true}) {
    Fight fight;
    fight.world.simple_sidearms = true;
    Pawn& pawn = fight.spawn_human(fight.colony, Cell(3, 10), "Gun_DoomsdayRocket");
    Thing& launcher = *primary(pawn);
    Thing& pistol = give(fight, pawn, "Gun_Autopistol");
    Thing* other = spare ? &give(fight, pawn, "Gun_DoomsdayRocket") : nullptr;
    fight.sim.start();
    set_drafted(fight.world, fight.sim.ai(), pawn, true);
    const auto verb = combat::try_get_attack_verb(fight.world, pawn, nullptr, true);
    REQUIRE(verb.has_value());
    REQUIRE(combat::start_attack(fight.world, pawn, *verb, LocalTarget(Cell(28, 10))));
    for (int i = 0; i < 350 && !launcher.destroyed; ++i) fight.sim.tick();
    REQUIRE(launcher.destroyed);
    CHECK(primary(pawn) == (spare ? other : &pistol));
    CHECK(!carries(pawn, launcher));
    CHECK(carries(pawn, pistol) == spare);
    CHECK_EQ(pawn.inventory.size(), static_cast<std::size_t>(spare));
  }
}

TEST_CASE("Simple Sidearms: idle choice in CE is independent of the explicit order's ammo check") {
  for (const bool loaded : {false, true}) {
    Fight fight(game_test::ce_pack(), {40, 21}, 7);
    fight.world.simple_sidearms = true;
    Pawn& pawn = fight.spawn_human(fight.colony, {3, 6}, "Gun_Autopistol");
    Thing& pistol = *primary(pawn);
    Thing& rifle = give(fight, pawn, "Gun_AssaultRifle");
    combat::ce::reset_ammo_count(fight.world, pistol);
    combat::ce::reset_ammo_count(fight.world, rifle);
    if (!loaded) combat::ce::set_cur_mag_count(fight.world, rifle, 0);
    fight.sim.start();
    auto& ai = fight.sim.ai();
    set_drafted(fight.world, ai, pawn, true);
    set_fire_at_will(fight.world, pawn, false);
    REQUIRE(apply_command(fight.world, ai, pawn, Command{CommandKind::Idle, {}, {}, false}));
    const auto expected = loaded ? WeaponOrderRefusal::None : WeaponOrderRefusal::NoAmmunition;
    CHECK(switch_weapon_refusal(fight.world, pawn, rifle) == expected);
    // AutoUndraftTickInterval runs findBestRangedWeapon even on hold fire.
    // The live CE + Simple Sidearms pair drew the rifle with either magazine.
    fight.sim.run(100);
    CHECK(primary(pawn) == &rifle);
    CHECK(carries(pawn, pistol));
    CHECK((combat::ce::cur_mag_count(rifle) > 0) == loaded);
  }
}

TEST_CASE("Simple Sidearms: a spent triple launcher triggers both SelfConsume calls") {
  for (const bool two_spares : {false, true}) {
    Fight fight;
    fight.world.simple_sidearms = true;
    Pawn& pawn = fight.spawn_human(fight.colony, {3, 10}, "Gun_TripleRocket");
    Thing& launcher = *primary(pawn);
    Thing& pistol = give(fight, pawn, "Gun_Autopistol");
    Thing& first = give(fight, pawn, "Gun_TripleRocket");
    Thing* second = two_spares ? &give(fight, pawn, "Gun_TripleRocket") : nullptr;
    fight.sim.start();
    set_drafted(fight.world, fight.sim.ai(), pawn, true);
    const auto verb = combat::try_get_attack_verb(fight.world, pawn, nullptr, true);
    REQUIRE(verb.has_value());
    REQUIRE(combat::start_attack(fight.world, pawn, *verb, LocalTarget(Cell(28, 10))));
    for (int i = 0; i < 450 && !launcher.destroyed; ++i) fight.sim.tick();
    REQUIRE(launcher.destroyed);
    // Notify_EquipmentLost draws the first spare. The last shot's own
    // SelfConsume then finds the second spare or returns to the pistol.
    CHECK(primary(pawn) == (two_spares ? second : &pistol));
    CHECK(carries(pawn, first));
    CHECK(carries(pawn, pistol) == two_spares);
    CHECK(!carries(pawn, launcher));
  }
}

TEST_CASE("Simple Sidearms: CE puts away both dry guns while the drafted pawn waits") {
  Fight fight(game_test::ce_pack(), {40, 21}, 7);
  fight.world.simple_sidearms = true;
  Pawn& pawn = fight.spawn_human(fight.colony, {3, 6}, "Gun_Autopistol");
  Thing& pistol = *primary(pawn);
  Thing& rifle = give(fight, pawn, "Gun_AssaultRifle");
  fight.spawn_human(fight.pirates, {13, 6});
  fight.sim.start();
  auto& ai = fight.sim.ai();
  set_drafted(fight.world, ai, pawn, true);
  Job wait = make_job(ai, fight.job("Wait_Combat"), LocalTarget(pawn.position));
  REQUIRE(try_take_ordered_job(fight.world, ai, pawn, std::move(wait), JobTag::Misc));
  // No controller asks for a switch. Simple Sidearms draws the rifle
  // while idle and CE's DoOutOfAmmoAction puts it away again.
  bool redrew = false;
  for (int i = 0; i < 200; ++i) {
    fight.sim.tick();
    if (primary(pawn) == &rifle) redrew = true;
    if (redrew && !primary(pawn)) break;
  }
  CHECK(redrew);
  CHECK(primary(pawn) == nullptr);
  CHECK(carries(pawn, pistol));
  CHECK(carries(pawn, rifle));
  CHECK(switch_weapon_refusal(fight.world, pawn, rifle) == WeaponOrderRefusal::NoAmmunition);
}

TEST_CASE("Simple Sidearms: a moving shooter changes guns and finishes the same Run and Gun order") {
  const auto run = [](bool ce) {
    Fight fight(ce ? game_test::ce_pack() : world_test::vanilla_pack(), {44, 28}, 43);
    fight.world.simple_sidearms = true;
    fight.world.run_and_gun = true;
    Pawn& pawn = fight.spawn_human(fight.colony, {4, 5}, "Gun_SniperRifle");
    Thing& rifle = *primary(pawn);
    Thing& smg = give(fight, pawn, "Gun_HeavySMG");
    fight.spawn_human(fight.pirates, {9, 14});
    fight.sim.start();
    auto& ai = fight.sim.ai();
    set_drafted(fight.world, ai, pawn, true);
    const Cell goal(36, 5);
    const Command move{CommandKind::Move, LocalTarget(goal), {}, false};
    REQUIRE(apply_command(fight.world, ai, pawn, move));
    REQUIRE(pawn.ai.cur_job);
    const int order = pawn.ai.cur_job->load_id;
    // CE does not run Simple Sidearms' Verb_Shoot warmup hook. Draw the
    // spare by hand mid-move. Vanilla chooses it during the first warmup.
    int rounds = 0;
    if (ce) {
      combat::ce::reset_ammo_count(fight.world, rifle);
      combat::ce::reset_ammo_count(fight.world, smg);
      rounds = combat::ce::cur_mag_count(smg);
      for (int i = 0; i < 25 && !pawn.combat.stance.busy(); ++i) fight.sim.tick();
      REQUIRE(pawn.combat.stance.kind == StanceKind::Warmup);
      REQUIRE(primary(pawn) == &rifle);
      REQUIRE(order_switch_weapon(fight.world, ai, pawn, smg) == WeaponOrderRefusal::None);
    }
    bool fired = false;
    for (int i = 0; i < 200 && !fired; ++i) {
      fight.sim.tick();
      // Both shooting paths update the verb, even for a round that
      // reaches its target before the end of the tick.
      fired = std::ranges::any_of(pawn.combat.verbs, [&](const VerbInstance& verb) {
        return verb.ref.owner == smg.id && verb.last_shot_tick == fight.world.tick();
      });
    }
    REQUIRE(fired);
    CHECK(primary(pawn) == &smg);
    CHECK(carries(pawn, rifle));
    CHECK(pawn.pather.moving);
    REQUIRE(pawn.ai.cur_job);
    CHECK_EQ(pawn.ai.cur_job->load_id, order);
    if (ce) CHECK_EQ(combat::ce::cur_mag_count(smg), rounds - 1);
    set_fire_at_will(fight.world, pawn, false);
    for (int i = 0; i < 700 && pawn.position != goal; ++i) fight.sim.tick();
    CHECK(pawn.position == goal);
    return fight.sim.state_hash();
  };
  for (const bool ce : {false, true}) {
    const auto first = run(ce);
    CHECK_EQ(run(ce), first);
  }
}

TEST_CASE("Simple Sidearms: pickup counts both kinds of weapon and all carried mass") {
  Fight fight;
  fight.world.simple_sidearms = true;
  Pawn& pawn = fight.spawn_human(fight.colony, {4, 5}, "Gun_Revolver");
  const auto knife = [&] {
    return SidearmCapacity(fight.world, pawn).check(fight.def("MeleeWeapon_Knife"), &fight.def("Steel"));
  };
  give(fight, pawn, "Gun_Autopistol");
  CHECK(knife() == WeaponOrderRefusal::None);
  give(fight, pawn, "MeleeWeapon_Knife", "WoodLog");
  CHECK(knife() == WeaponOrderRefusal::SidearmSlotsFull);
  Thing& steel = give(fight, pawn, "Steel");
  steel.stack_count = 75;
  CHECK(knife() == WeaponOrderRefusal::InventoryFull);
}
