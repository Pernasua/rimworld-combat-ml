#include <array>

#include "game_fixture.hpp"

#include "rwsim/combat/turret.hpp"
#include "rwsim/world/gen_adj.hpp"

using namespace rwsim;
using namespace rwsim::game_test;

namespace {

Building& put(Fight& fight, std::string_view name, Cell cell, std::string_view stuff = {}) {
  Building& building = *as_building(make_thing(fight.world, &fight.def(name),
                                                stuff.empty() ? nullptr : &fight.def(stuff)));
  building.faction = fight.colony->id;
  fight.sim.spawn(building, cell);
  return building;
}

}  // namespace

TEST_CASE("a raider's damage to an exposed power conduit blacks out a turret until reconnection") {
  Fight fight;
  Building& generator = put(fight, "ChemfuelPoweredGenerator", {5, 10});
  generator.fuel = 30.0f;
  Building* cut = nullptr;
  for (int x = 7; x <= 17; ++x) {
    Building& conduit = put(fight, "PowerConduit", {x, 10});
    if (x == 11) cut = &conduit;
  }
  Building& turret = put(fight, "Turret_MiniTurret", {20, 10}, "Steel");
  Building& isolated = put(fight, "Turret_MiniTurret", {35, 10}, "Steel");
  fight.sim.start();
  REQUIRE(turret.power->connection != nullptr);
  // Initial registration connects at the first in-range conductor reached
  // from the source, not the closest wire to the consumer.
  CHECK_EQ(turret.power->connection->position, Cell(14, 10));
  // CompPowerTrader starts off. One off trader retries at TicksGame % 200 = 0.
  fight.sim.run(199);
  CHECK(!turret.power_on.value_or(false));
  fight.sim.tick();
  CHECK(turret.power_on.value_or(false));
  CHECK(!isolated.power_on.value_or(false));

  // The isolated 1.7 raid cut at 1536 and shed its load at 1540.
  // Exercise the same 4-tick interval at the equivalent modulo-20 ticks.
  fight.sim.run(16);
  Pawn& raider = fight.spawn_human(fight.pirates, {12, 11}, "Gun_BoltActionRifle");
  DamageInfo shell;
  shell.def = &fight.pack->get<DamageDef>("Bullet");
  shell.amount = 100.0f;
  shell.instigator = &raider;
  REQUIRE(cut != nullptr);
  combat::take_damage(fight.world, *cut, shell);
  REQUIRE(cut->destroyed);
  // MapUpdate splits the net after this tick. A still-connected load with
  // no remaining supply is shed on PowerNet's next 20-tick interval.
  fight.sim.run(3);
  CHECK(turret.power_on.value_or(false));
  fight.sim.tick();
  CHECK(!turret.power_on.value_or(false));
  CHECK(!combat::turret_active(fight.world, turret));

  put(fight, "PowerConduit", {11, 10});
  fight.sim.run(180);
  CHECK(turret.power_on.value_or(false));
  CHECK(combat::turret_active(fight.world, turret));
}

TEST_CASE("power network charges a battery then draws it down after the generator is destroyed") {
  Fight fight;
  Building& generator = put(fight, "ChemfuelPoweredGenerator", {5, 10});
  generator.fuel = 30.0f;
  for (int x = 7; x < 10; ++x) put(fight, "PowerConduit", {x, 10});
  Building& battery = put(fight, "Battery", {10, 10});
  battery.power->stored_energy = 10.0f;
  Building& turret = put(fight, "Turret_MiniTurret", {16, 10}, "Steel");
  fight.sim.start();
  REQUIRE(fight.map->power_grid().net_for(turret) == fight.map->power_grid().net_for(generator));

  fight.sim.run(200);
  REQUIRE(turret.power_on.value_or(false));
  const float charged = battery.power->stored_energy;
  // 1000 W production at 50% efficiency, minus 5 W self-discharge.
  CHECK_NEAR(charged, 10.0f + (1000.0f * 0.5f - 5.0f) * 200.0f / 60000.0f, 0.01f);

  fight.sim.destroy(generator);
  fight.sim.run(60);
  REQUIRE(turret.power_on.value_or(false));
  // While the 80 W turret stays on, the battery also loses 5 W on its own.
  CHECK_NEAR(battery.power->stored_energy, charged - (80.0f + 5.0f) * 60.0f / 60000.0f, 0.001f);
  fight.sim.destroy(battery);
  CHECK(!turret.power_on.value_or(false));
  fight.sim.run(400);
  CHECK(!turret.power_on.value_or(false));
}

TEST_CASE("a power switch splits and rejoins two otherwise isolated sections of the grid") {
  Fight fight;
  Building& generator = put(fight, "WoodFiredGenerator", {5, 10});
  generator.fuel = 30.0f;
  put(fight, "PowerConduit", {7, 10});
  Building& relay = put(fight, "PowerSwitch", {8, 10});
  Building& downstream = put(fight, "HiddenConduit", {9, 10});
  Building& turret = put(fight, "Turret_MiniTurret", {15, 10}, "Steel");
  fight.sim.start();
  fight.sim.run(200);
  REQUIRE(turret.power_on.value_or(false));
  REQUIRE(fight.map->power_grid().net_for(downstream) == fight.map->power_grid().net_for(turret));

  set_power_switch(relay, false);
  fight.sim.run(20);
  CHECK(!turret.power_on.value_or(false));
  CHECK(fight.map->power_grid().net_for(downstream) != fight.map->power_grid().net_for(generator));
  CHECK(is_untargetable_power_infrastructure(*downstream.def));

  set_power_switch(relay, true);
  fight.sim.run(180);
  CHECK(turret.power_on.value_or(false));
  CHECK(fight.map->power_grid().net_for(downstream) == fight.map->power_grid().net_for(generator));
}

TEST_CASE("only flame damage to a charged battery can light its timed explosion") {
  bool ignited = false;
  for (std::uint64_t seed = 0; seed < 100 && !ignited; ++seed) {
    Fight fight({30, 15}, seed);
    Building& battery = put(fight, "Battery", {10, 8});
    battery.power->stored_energy = 600.0f;
    fight.sim.start();
    DamageInfo hit;
    hit.def = &fight.pack->get<DamageDef>("Bullet");
    hit.amount = 1.0f;
    combat::take_damage(fight.world, battery, hit);
    CHECK_EQ(battery.power->battery_wick_ticks, 0);
    hit.def = &fight.pack->get<DamageDef>("Flame");
    combat::take_damage(fight.world, battery, hit);
    const int wick = battery.power->battery_wick_ticks;
    if (wick == 0) continue;
    ignited = true;
    CHECK(wick >= 70);
    CHECK(wick <= 149);
    fight.sim.run(wick - 1);
    CHECK(battery.power->stored_energy > 599.0f);
    fight.sim.tick();
    CHECK_NEAR(battery.power->stored_energy, 200.0f, 0.02f);
    CHECK(std::ranges::any_of(fight.world.things(), [](const auto& thing) {
      return thing->kind == ThingKind::Explosion && thing->spawned;
    }));
  }
  CHECK(ignited);
}

TEST_CASE("custom power component names can produce, transmit and draw power") {
  Fight fight;
  ThingDef source = fight.def("WoodFiredGenerator");
  source.def_name = "CustomPowerSource";
  ThingDef cable = fight.def("PowerConduit");
  cable.def_name = "CustomPowerCable";
  ThingDef lamp = fight.def("StandingLamp");
  lamp.def_name = "CustomPowerLoad";
  for (ThingDef* def : {&source, &cable, &lamp}) {
    for (auto& comp : def->comps) {
      if (const auto* original = dynamic_cast<const CompProperties_Power*>(comp.get()); original != nullptr) {
        auto properties = std::make_shared<CompProperties_Power>(*original);
        properties->comp_class = def->def_name + "Component";
        comp = std::move(properties);
      }
    }
  }

  Building& generator = *as_building(make_thing(fight.world, &source));
  generator.fuel = 30.0f;
  fight.sim.spawn(generator, {5, 10});
  for (int x = 7; x <= 13; ++x) {
    fight.sim.spawn(make_thing(fight.world, &cable), {x, 10});
  }
  Building& load = *as_building(make_thing(fight.world, &lamp));
  fight.sim.spawn(load, {19, 10});

  fight.sim.start();
  const PowerNet* net = fight.map->power_grid().net_for(load);
  REQUIRE(net != nullptr);
  CHECK(net == fight.map->power_grid().net_for(generator));
  REQUIRE(net->consumers().size() == 1u);
  CHECK(net->consumers().front() == &load);
  fight.sim.run(200);
  CHECK(load.power_on.value_or(false));
}

TEST_CASE("solar generation follows lighting and a roof over the panel") {
  Fight fight;
  Building& panel = put(fight, "SolarGenerator", {10, 10});
  Building& turret = put(fight, "Turret_MiniTurret", {16, 10}, "Steel");
  fight.map->conditions.sky_glow = 0.0f;
  fight.sim.start();
  fight.sim.run(200);
  CHECK(!turret.power_on.value_or(false));

  fight.map->conditions.sky_glow = 1.0f;
  fight.sim.run(200);
  REQUIRE(turret.power_on.value_or(false));
  for (const Cell cell : gen_adj::occupied_rect(panel)) {
    fight.map->roof_grid().set_roof(cell, &fight.pack->get<RoofDef>("RoofConstructed"));
  }
  fight.sim.run(20);
  CHECK(!turret.power_on.value_or(false));
}

TEST_CASE("first_connecting_transmitter honors allow_wire_connection on power switches") {
  Fight fight;
  Building& generator = put(fight, "ChemfuelPoweredGenerator", {5, 10});
  generator.fuel = 30.0f;
  Building& relay = put(fight, "PowerSwitch", {7, 10});
  Building& conduit = put(fight, "PowerConduit", {8, 10});
  Building& turret = put(fight, "Turret_MiniTurret", {13, 10}, "Steel");
  fight.sim.start();
  REQUIRE(turret.power->connection != nullptr);
  CHECK(turret.power->connection != &relay);
  CHECK(turret.power->connection == &conduit);
}

TEST_CASE("a gravcore powers an attached load while its root cell has substructure") {
  Fight fight;
  const Cell origin{5, 10};
  auto& grid = fight.map->terrain_grid();
  grid.set_foundation(origin, &fight.pack->get<TerrainDef>("Substructure"));
  grid.set_terrain(origin, &fight.pack->get<TerrainDef>("MetalTile"));
  Building& core = put(fight, "GravcorePowerCell", origin);
  Building& load = put(fight, "StandingLamp", {10, 10});
  fight.sim.start();
  REQUIRE(fight.map->power_grid().net_for(load) == fight.map->power_grid().net_for(core));
  fight.sim.run(200);
  CHECK(load.power_on.value_or(false));
  grid.remove_foundation(origin);
  fight.sim.run(60);
  CHECK(!load.power_on.value_or(false));
}

TEST_CASE("energize_connected brings validly connected loads online immediately and respects power limits") {
  Fight fight;
  Building& generator = put(fight, "ChemfuelPoweredGenerator", {5, 10});
  generator.fuel = 30.0f;
  for (int x = 7; x <= 14; ++x) put(fight, "PowerConduit", {x, 10});
  Building& turret = put(fight, "Turret_MiniTurret", {10, 11}, "Steel");
  Building& lamp = put(fight, "StandingLamp", {14, 11});
  Building& explicit_off = put(fight, "StandingLamp", {13, 11});
  Building& sun_lamp = put(fight, "SunLamp", {12, 12});  // 2900 W exceeds 1000 W generator
  Building& disconnected = put(fight, "StandingLamp", {30, 10});

  // Unpowered conduit segment (no generator or charged battery).
  put(fight, "PowerConduit", {25, 18});
  Building& unpowered = put(fight, "StandingLamp", {25, 17});

  // Behind an open power switch, well outside the 6-cell connector reach of the live side.
  Building& relay = put(fight, "PowerSwitch", {15, 10});
  set_power_switch(relay, false);
  for (int x = 16; x <= 23; ++x) put(fight, "PowerConduit", {x, 10});
  Building& switched_off = put(fight, "StandingLamp", {23, 11});

  const std::array<const Building*, 1> off_list{&explicit_off};
  fight.map->power_grid().energize_connected(off_list);
  fight.sim.start();

  CHECK(generator.power_on.value_or(false));
  CHECK(turret.power_on.value_or(false));
  CHECK(combat::turret_active(fight.world, turret));
  CHECK(lamp.power_on.value_or(false));
  CHECK(!explicit_off.power_on.value_or(false));
  CHECK(!sun_lamp.power_on.value_or(false));
  CHECK(!disconnected.power_on.value_or(false));
  CHECK(!unpowered.power_on.value_or(false));
  CHECK(!switched_off.power_on.value_or(false));
}
