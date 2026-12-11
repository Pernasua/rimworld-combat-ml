// CompRefuelable.ConsumeFuel on vanilla defs: what a shot takes from the tank,
// when a mortar barrel does not wear down, and what running out of fuel
// (CompRefuelable.Notify_RanOutOfFuel) does to the building's power and light.
//
// Verb.TryCastNextBurstShot consumes consumeFuelPerShot after each shot: 1 for
// Gun_MiniTurret and for Artillery_Mortar.

#include <memory>
#include <optional>
#include <stdexcept>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/glower.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/refuelable.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::GlowScene;
using rwsim::world_test::Scene;
using rwsim::world_test::thing_def;

TEST_CASE("Mini-turret shots wear its barrel down to empty, and the turret keeps its power") {
  Scene scene;
  Building& turret = scene.spawn_building("Turret_MiniTurret", {5, 5}, scene.colony, "Steel");
  // Buildings_Security_Turrets.xml: fuelCapacity 60 at initialFuelPercent 1, minimumFueledThreshold 1.
  REQUIRE(turret.fuel == std::optional<float>(60.0f));
  REQUIRE(turret.power_on == std::optional<bool>(true));
  // A consumer (basePowerConsumption 80) never last outputted power (CompPowerTrader.SetUpPowerVars).
  CHECK(!power_last_outputted(turret));

  // Only a mortar barrel reads the difficulty, so the null world.difficulty is never read.
  for (int shot = 0; shot < 59; ++shot) consume_fuel(scene.world, turret, 1.0f);
  CHECK(turret.fuel == std::optional<float>(1.0f));
  CHECK(has_fuel(turret));
  consume_fuel(scene.world, turret, 1.0f);
  CHECK(turret.fuel == std::optional<float>(0.0f));
  CHECK(!has_fuel(turret));
  CHECK(turret.power_on == std::optional<bool>(true));
  CHECK(turret.spawned);
  // An empty tank stays at 0.
  consume_fuel(scene.world, turret, 1.0f);
  CHECK(turret.fuel == std::optional<float>(0.0f));
}

TEST_CASE("A mortar barrel wears down only without classic mortars, which only a mortar barrel reads") {
  Scene scene;
  Building& mortar = scene.spawn_building("Turret_Mortar", {5, 5}, scene.colony, "Steel");
  // fuelCapacity 20 at initialFuelPercent 1, fuelIsMortarBarrel.
  REQUIRE(mortar.fuel == std::optional<float>(20.0f));
  CHECK_THROWS_AS(consume_fuel(scene.world, mortar, 1.0f), std::logic_error);
  CHECK(mortar.fuel == std::optional<float>(20.0f));

  // No vanilla DifficultyDef sets classicMortars; a player's custom difficulty can.
  DifficultyDef classic;
  classic.def_name = "TestClassicMortars";
  classic.classic_mortars = true;
  scene.world.difficulty = &classic;
  consume_fuel(scene.world, mortar, 1.0f);
  CHECK(mortar.fuel == std::optional<float>(20.0f));

  scene.world.difficulty = &scene.pack->get<DifficultyDef>("Medium");
  consume_fuel(scene.world, mortar, 1.0f);
  CHECK(mortar.fuel == std::optional<float>(19.0f));
  for (int shot = 0; shot < 19; ++shot) consume_fuel(scene.world, mortar, 1.0f);
  CHECK(mortar.fuel == std::optional<float>(0.0f));
  CHECK(!has_fuel(mortar));
}

TEST_CASE("A wood-fired generator that runs out of fuel turns its power off, and its light goes out") {
  GlowScene scene;
  Building& generator = scene.spawn_building("WoodFiredGenerator", {25, 5});
  // A generator (CompPowerPlant, basePowerConsumption -1000) last outputted power.
  CHECK(power_last_outputted(generator));
  // The tank starts empty (initialFuelPercent 0) and stays so without a signal, so the power stays on.
  consume_fuel(scene.world, generator, 1.0f);
  CHECK(generator.fuel == std::optional<float>(0.0f));
  CHECK(generator.power_on == std::optional<bool>(true));

  generator.fuel = 2.0f;
  scene.map->finalize_init();
  scene.map->map_update();
  REQUIRE(glows(generator));
  // The sky glow is 0, and GlowGrid.GroundGlowAt caps the generator's light (colour 217, 112, 33) at 0.5.
  REQUIRE(scene.glow().ground_glow_at({25, 5}) == 0.5f);
  consume_fuel(scene.world, generator, 1.0f);
  CHECK(generator.fuel == std::optional<float>(1.0f));
  CHECK(generator.power_on == std::optional<bool>(true));
  CHECK(glows(generator));

  // 1 - 1.5 is below 0, so the tank is set to 0. CompPowerPlant comes before CompGlower in the def, and either
  // signal leaves the light out.
  consume_fuel(scene.world, generator, 1.5f);
  CHECK(generator.fuel == std::optional<float>(0.0f));
  CHECK(generator.power_on == std::optional<bool>(false));
  CHECK(!glows(generator));
  // Ground glow sees the change at the next map update.
  CHECK_EQ(scene.glow().ground_glow_at({25, 5}), 0.5f);
  scene.map->map_update();
  CHECK_EQ(scene.glow().ground_glow_at({25, 5}), 0.0f);
}

TEST_CASE("A torch that runs out of fuel goes dark through its CompGlower") {
  GlowScene scene;
  // TorchBase: fuelCapacity 20 at initialFuelPercent 1, and no power comp to signal the light.
  Building& torch = scene.spawn_building("TorchLamp", {10, 10});
  scene.map->map_update();
  REQUIRE(glows(torch));
  consume_fuel(scene.world, torch, 19.5f);
  CHECK(torch.fuel == std::optional<float>(0.5f));
  CHECK(glows(torch));
  consume_fuel(scene.world, torch, 0.5f);
  CHECK(torch.fuel == std::optional<float>(0.0f));
  CHECK(!glows(torch));
  scene.map->map_update();
  CHECK_EQ(scene.glow().ground_glow_at({10, 10}), 0.0f);
}

TEST_CASE("A building that is destroyed on running out still gets the signal, and one without fuel throws") {
  // No vanilla def sets destroyOnNoFuel, so a fictional copy of the wood-fired generator does.
  ThingDef burnout = *thing_def("WoodFiredGenerator");
  burnout.def_name = "TestBurnoutGenerator";
  for (Poly<CompProperties>& comp : burnout.comps) {
    if (const auto* refuelable = comp->as<CompProperties_Refuelable>()) {
      auto props = std::make_shared<CompProperties_Refuelable>(*refuelable);
      props->destroy_on_no_fuel = true;
      comp = props;
    }
  }
  GlowScene scene;
  Building& generator = *as_building(make_thing(scene.world, &burnout));
  generator.fuel = 1.0f;
  spawn(scene.world, generator, {25, 5});
  scene.map->map_update();
  REQUIRE(glows(generator));

  consume_fuel(scene.world, generator, 1.0f);
  CHECK(generator.destroyed);
  CHECK(!generator.spawned);
  CHECK(generator.fuel == std::optional<float>(0.0f));
  // Building destruction (DestroyMode.Vanish) came first; CompPowerTrader still turned the power off.
  CHECK(generator.power_on == std::optional<bool>(false));
  scene.map->map_update();
  CHECK_EQ(scene.glow().ground_glow_at({25, 5}), 0.0f);

  Building& lamp = scene.spawn_building("StandingLamp", {10, 10});
  CHECK_THROWS_AS(consume_fuel(scene.world, lamp, 1.0f), std::logic_error);
  Building& torch = scene.spawn_building("TorchLamp", {5, 25});
  CHECK_THROWS_AS(power_last_outputted(torch), std::logic_error);
}
