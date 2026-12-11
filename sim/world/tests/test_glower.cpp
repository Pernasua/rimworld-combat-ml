// CompGlower (Verse.CompGlower) on vanilla defs: whether a glower is lit
// (ShouldBeLitNow from its power, CompPowerTrader.PowerOn, and its fuel,
// CompRefuelable.HasFuel), and when its light reaches the grid.
//
// A light's own cell is at distance 1, so it gets the colour times
// Lerp(1 - 1 / r, 1, 0.4) (SetGlowFromDist), each channel truncated: the
// standing lamp (radius 12, colour 214, 148, 94) 0.95, giving 203, 140, 89; the
// torch lamp (radius 10, colour 184, 136, 83) 0.94, giving 172, 127, 78; the
// brazier (radius 10, colour 252, 187, 113) 0.94, giving 236, 175, 106; fire
// (radius 4, colour 184, 136, 83) 0.85, giving 156, 115, 70. GroundGlowAt caps
// each at 0.5. Ten cells off, the standing lamp gives 11, 7, 5.

#include <optional>
#include <stdexcept>
#include <string_view>

#include "rwsim/test/test.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/glower.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/refuelable.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::GlowScene;
using rwsim::world_test::kBlack;

TEST_CASE("A powered lamp lights at spawn and goes out when its power turns off") {
  GlowScene scene;
  Building& lamp = scene.spawn_building("StandingLamp", {10, 10});
  // FlickUtility.WantsToBeOn holds, so a powered net leaves the lamp on.
  REQUIRE(lamp.power_on == std::optional<bool>(true));
  CHECK(glows(lamp));
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), (Color32{203, 140, 89, 0}));
  CHECK_EQ(scene.glow().ground_glow_at({10, 10}), 0.5f);

  // PowerTurnedOff reaches CompGlower.UpdateLit, which takes the light out at
  // once; ground glow sees it at the next map update.
  set_power_on(lamp, false);
  CHECK(lamp.power_on == std::optional<bool>(false));
  CHECK(!glows(lamp));
  CHECK_EQ(scene.glow().ground_glow_at({10, 10}), 0.5f);
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), kBlack);
  CHECK_EQ(scene.glow().ground_glow_at({10, 10}), 0.0f);

  // The PowerOn setter does nothing when the value is unchanged; PowerTurnedOn
  // lights the lamp again.
  set_power_on(lamp, false);
  CHECK(!glows(lamp));
  set_power_on(lamp, true);
  CHECK(glows(lamp));
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), (Color32{203, 140, 89, 0}));
}

TEST_CASE("A despawned glower goes out, and an unspawned one lights only when it spawns") {
  GlowScene scene;
  Building& lamp = scene.spawn_building("StandingLamp", {10, 10});
  scene.map->map_update();

  // CompGlower.PostDeSpawn on the map the lamp left.
  despawn(scene.world, lamp);
  CHECK(!glows(lamp));
  CHECK(!scene.glow().is_lit_glower(lamp));
  CHECK_EQ(scene.at({10, 10}), (Color32{203, 140, 89, 0}));
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), kBlack);

  // Off the map ShouldBeLitNow is false, so a power change only sets the flag.
  set_power_on(lamp, false);
  set_power_on(lamp, true);
  CHECK(!scene.glow().is_lit_glower(lamp));
  spawn(scene.world, lamp, {20, 10});
  CHECK(glows(lamp));
  scene.map->map_update();
  CHECK_EQ(scene.at({20, 10}), (Color32{203, 140, 89, 0}));
  CHECK_EQ(scene.at({10, 10}), (Color32{11, 7, 5, 0}));
}

TEST_CASE("A fuelled glower is lit while it has fuel, and the generator needs power too") {
  GlowScene scene;
  // CompRefuelable.Initialize fills fuelCapacity * initialFuelPercent: 20 * 1
  // for the torch lamp, 30 * 0 for the brazier.
  Building& torch = scene.spawn_building("TorchLamp", {10, 10});
  Building& brazier = scene.spawn_building("Brazier", {25, 25}, nullptr, "Steel");
  REQUIRE(torch.fuel == std::optional<float>(20.0f));
  REQUIRE(brazier.fuel == std::optional<float>(0.0f));
  CHECK(has_fuel(torch));
  CHECK(!has_fuel(brazier));
  CHECK(glows(torch));
  CHECK(!glows(brazier));
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), (Color32{172, 127, 78, 0}));
  CHECK_EQ(scene.at({25, 25}), kBlack);

  // The wood-fired generator's CompPowerPlant is a CompPowerTrader, and its
  // fuel starts at 75 * 0 (initialFuelPercent's default).
  Building& generator = scene.spawn_building("WoodFiredGenerator", {25, 5});
  REQUIRE(generator.power_on == std::optional<bool>(true));
  REQUIRE(generator.fuel == std::optional<float>(0.0f));
  CHECK(!glows(generator));

  const Building& lamp = *as_building(scene.make("StandingLamp"));
  CHECK_THROWS_AS(has_fuel(lamp), std::logic_error);
}

TEST_CASE("finalize_init relights each glower from the power and fuel the scenario set") {
  GlowScene scene;
  Building& lamp = scene.spawn_building("StandingLamp", {10, 10});
  Building& brazier = scene.spawn_building("Brazier", {25, 25}, nullptr, "Steel");
  Building& generator = scene.spawn_building("WoodFiredGenerator", {25, 5});
  Thing& glowstool = scene.spawn_new("Glowstool", {5, 25});
  // Scenario state, set without the signals of a change during a fight.
  lamp.power_on = false;
  brazier.fuel = 5.0f;
  generator.fuel = 75.0f;
  CHECK(glows(lamp));
  CHECK(!glows(brazier));
  CHECK(!glows(generator));
  // Plant.PostMapInit does not call its base, so CompGlower.PostMapInit leaves
  // a plant's light as it is.
  scene.glow().deregister_glower(glowstool);

  scene.map->finalize_init();
  CHECK(!glows(lamp));
  CHECK(glows(brazier));
  CHECK(glows(generator));
  CHECK(!glows(glowstool));
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), kBlack);
  CHECK_EQ(scene.at({25, 25}), (Color32{236, 175, 106, 0}));

  // With the power off, the generator's fuel does not light it.
  set_power_on(generator, false);
  CHECK(!glows(generator));
}

TEST_CASE("finalize_init throws for a moving pawn before it relights anything") {
  GlowScene scene;
  Building& lamp = scene.spawn_building("StandingLamp", {10, 10});
  lamp.power_on = false;
  Pawn& pawn = scene.spawn_pawn("Mercenary_Gunner", scene.pirates, {5, 5});
  // Pawn.PostMapInit resumes the path (Pawn_PathFollower.TryResumePathingAfterLoading).
  pawn.pather.moving = true;
  CHECK_THROWS_AS(scene.map->finalize_init(), std::logic_error);
  CHECK(glows(lamp));
  pawn.pather.moving = false;
  scene.map->finalize_init();
  CHECK(!glows(lamp));
}

TEST_CASE("Ritual lights stay dark, and power turns on only what wants to be on") {
  GlowScene scene;
  // CompRitualSignalSender.ShouldBeLitNow holds only for a ritual's target.
  Building& tree = scene.spawn_building("ChristmasTree", {5, 5});
  CHECK(!glows(tree));
  // CompLightball.WantsToBeOn holds only in a ritual, so FlickUtility.WantsToBeOn
  // is false, no net powers the light ball, and turning it on is the PowerOn
  // setter's warning.
  Building& ball = scene.spawn_building("LightBall", {15, 15});
  CHECK(ball.power_on == std::optional<bool>(false));
  CHECK(!glows(ball));
  CHECK_THROWS_AS(set_power_on(ball, true), std::logic_error);
  set_power_on(ball, false);
  CHECK(!glows(ball));
  // Fire.ShouldBeLitNow is true, so fire is lit while spawned.
  Thing& fire = scene.spawn_new("Fire", {25, 25});
  CHECK(glows(fire));
  scene.map->map_update();
  CHECK_EQ(scene.at({25, 25}), (Color32{156, 115, 70, 0}));

  Building& wall = scene.spawn_building("Wall", {25, 10}, nullptr, "Steel");
  CHECK_THROWS_AS(set_power_on(wall, true), std::logic_error);
  CHECK_THROWS_AS(glows(wall), std::logic_error);
}

TEST_CASE("Spawning a glower whose light needs an unmodelled system throws and changes nothing") {
  GlowScene scene;
  // CompSendSignalOnCountdown.ShouldBeLitNow reads the countdown;
  // Building_Crate.ShouldBeLitNow reads the crate's contents.
  for (std::string_view def : {"ActivatorCountdown", "AncientSecurityCrate"}) {
    Thing& thing = scene.make(def);
    CHECK_THROWS_AS(spawn(scene.world, thing, {10, 10}), std::logic_error);
    CHECK(!thing.spawned);
    CHECK(scene.map->thing_grid().things_list_at({10, 10}).empty());
    CHECK(!scene.glow().is_lit_glower(thing));
  }
}
