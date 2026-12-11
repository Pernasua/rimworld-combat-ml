#include "game_fixture.hpp"

#include <array>

#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/world/thing_utility.hpp"

using namespace rwsim;
using namespace rwsim::game_test;

namespace {

Building& put_mortar(Fight& fight, const Faction& faction) {
  auto& mortar = *as_building(make_thing(fight.world, &fight.def("Turret_Mortar"), &fight.def("Steel")));
  mortar.faction = faction.id;
  fight.sim.spawn(mortar, {10, 21});
  return mortar;
}

Thing& place(Fight& fight, std::string_view name, Cell cell, int count = 1) {
  Thing& thing = make_thing(fight.world, &fight.def(name), name == "Wall" ? &fight.def("Steel") : nullptr);
  thing.stack_count = count;
  fight.sim.spawn(thing, cell);
  return thing;
}

void man(Fight& fight, Pawn& pawn, Building& mortar) {
  Job job = make_job(fight.sim.ai(), fight.job("ManTurret"), LocalTarget(&mortar));
  job.player_forced = true;
  start_job(fight.world, fight.sim.ai(), pawn, std::move(job));
}

int projectiles_of(const Fight& fight, const Pawn& crew, std::string_view name) {
  return static_cast<int>(std::ranges::count_if(fight.world.things(), [&](const auto& thing) {
    if (thing->def->def_name != name) return false;
    if (thing->projectile_ce) return thing->projectile_ce->launcher == &crew;
    const Projectile* projectile = as_projectile(*thing);
    return projectile != nullptr && projectile->projectile.launcher == &crew;
  }));
}

}  // namespace

TEST_CASE("a Vanilla mortar crew replaces the worn barrel, reloads and fires over a wall") {
  Fight fight({75, 43});
  Building& mortar = put_mortar(fight, *fight.colony);
  mortar.fuel = 0.0f;
  place(fight, "ReinforcedBarrel", {9, 18});
  Thing& shells = place(fight, "Shell_HighExplosive", {11, 18}, 2);
  for (int z = 0; z < fight.map->size().z; ++z) place(fight, "Wall", {23, z});
  Pawn& crew = fight.spawn_human(fight.colony, {9, 19});
  fight.sim.start();
  CHECK(!combat::order_mortar_attack(fight.world, mortar, LocalTarget(Cell{22, 21})));
  REQUIRE(combat::order_turret_attack(fight.world, mortar, LocalTarget(Cell{52, 21})));
  man(fight, crew, mortar);
  fight.sim.run(4600);
  CHECK_EQ(projectiles_of(fight, crew, "Bullet_Shell_HighExplosive"), 2);
  CHECK(shells.destroyed);
  CHECK_NEAR(*mortar.fuel, 18.0f, 0.01f);
}

TEST_CASE("a CE mortar crew reloads and fires two magazines of overhead shells") {
  Fight fight(ce_pack(), {75, 43}, 17);
  Building& mortar = put_mortar(fight, *fight.colony);
  place(fight, "Shell_HighExplosive", {11, 18}, 2);
  for (int z = 0; z < fight.map->size().z; ++z) place(fight, "Wall", {23, z});
  Pawn& crew = fight.spawn_human(fight.colony, {9, 19});
  fight.sim.start();
  CHECK(!combat::order_mortar_attack(fight.world, mortar, LocalTarget(Cell{22, 21})));
  REQUIRE(combat::order_turret_attack(fight.world, mortar, LocalTarget(Cell{52, 21})));
  man(fight, crew, mortar);
  fight.sim.run(5200);
  CHECK_EQ(projectiles_of(fight, crew, "Bullet_81mmMortarShell_HE"), 2);
  CHECK_EQ(combat::ce::cur_mag_count(*mortar.turret->gun), 0);
}

TEST_CASE("a ManTurrets squad crews a mortar and automatically targets a colony building") {
  Fight fight({75, 43});
  put_mortar(fight, *fight.pirates);
  place(fight, "Shell_HighExplosive", {11, 18});
  Thing& target = make_thing(fight.world, &fight.def("Wall"), &fight.def("Steel"));
  target.faction = fight.colony->id;
  fight.sim.spawn(target, {52, 21});
  Pawn& crew = fight.spawn_human(fight.pirates, {9, 19});
  const std::array<Pawn*, 1> defenders{&crew};
  make_lord(fight.world, fight.sim.ai(), *fight.pirates,
            std::make_unique<LordJob_ManTurrets>(), defenders);
  fight.sim.start();
  fight.sim.run(1500);
  CHECK_EQ(projectiles_of(fight, crew, "Bullet_Shell_HighExplosive"), 1);
}

TEST_CASE("CE manned emplacements fire and resume manning after an empty magazine") {
  for (const auto name : {"Turret_M240B", "Turret_KPV", "Turret_AGSThirty", "Turret_Flak"}) {
    Fight fight(ce_pack(), {75, 43}, 17);
    const ThingDef& def = fight.def(name);
    auto& turret = *as_building(make_thing(fight.world, &def, def.made_from_stuff() ? &fight.def("Steel") : nullptr));
    turret.faction = fight.colony->id;
    fight.sim.spawn(turret, {10, 21});
    REQUIRE(turret.turret.has_value());
    Thing& gun = *turret.turret->gun;
    const ThingDef* ammo = combat::ce::current_ammo(gun);
    REQUIRE(ammo != nullptr);
    Pawn& crew = fight.spawn_human(fight.colony, {9, 19});
    if (std::string_view(name) == "Turret_M240B") {
      Thing& rounds = make_thing(fight.world, ammo);
      rounds.stack_count = 3;
      rounds.holder = &crew;
      crew.inventory.push_back(&rounds);
    } else {
      place(fight, ammo->def_name, {9, 18}, 3);
    }
    combat::ce::set_cur_mag_count(fight.world, gun, 1);
    fight.sim.start();
    REQUIRE(combat::order_turret_attack(fight.world, turret, LocalTarget(Cell{52, 21})));
    man(fight, crew, turret);
    bool reloaded = false;
    bool resumed_firing = false;
    int first_shot = -1;
    for (int tick = 0; tick < 6500; ++tick) {
      fight.sim.tick();
      if (first_shot < 0) first_shot = turret.turret->last_shot_tick;
      if (cur_job_def(crew) == &fight.job("ReloadTurret")) reloaded = true;
      if (reloaded && turret.turret->last_shot_tick > first_shot && first_shot >= 0) {
        resumed_firing = true;
        break;
      }
    }
    CHECK(reloaded);
    CHECK(resumed_firing);
  }
}
