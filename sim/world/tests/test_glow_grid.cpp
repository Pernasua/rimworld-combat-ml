// GlowGrid (Verse.GlowGrid and Verse.Glow) on vanilla defs.
//
// Each light floods from its own cell, which starts at distance 1; a cardinal
// step adds 1 and a diagonal one 1.41 (ComputeGlowGridsJob, in hundredths). A
// cell d away gets the colour times f = Lerp(1 - d / r, 1 / d^2, 0.4)
// (SetGlowFromDist), each channel truncated, and keeps whole cells of d in
// alpha. A cell sums the lights in list order and scales the sum down to 255 in
// integer arithmetic (AddColors, ProjectToColor32Fast). GroundGlowAt gives 1 on
// an overlit cell, else the brightest channel / 255 * 3.6 capped at 0.5, and an
// unroofed cell at least the sky glow. A glower lights when it spawns
// (CompGlower.PostSpawnSetup; test_glower.cpp covers when it is lit).

#include <stdexcept>
#include <string_view>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::GlowScene;
using rwsim::world_test::kBlack;

namespace {

const CompProperties_Glower& glower_props(std::string_view def) {
  const CompProperties_Glower* props = world_test::thing_def(def)->comp_properties<CompProperties_Glower>();
  REQUIRE(props != nullptr);
  return *props;
}

// The ground glow of a cell whose brightest channel is below the 0.5 cap.
float glow_of_channel(int brightest) { return static_cast<float>(brightest) / 255.0f * 3.6f; }

}  // namespace

TEST_CASE("A standing lamp lights the cells around it by the game's falloff") {
  const CompProperties_Glower& props = glower_props("StandingLamp");
  REQUIRE(props.glow_radius == 12.0f);
  REQUIRE(props.glow_color == ColorInt(214, 148, 94, 0));
  REQUIRE(props.overlight_radius == 0.0f);

  GlowScene scene;
  scene.spawn_new("StandingLamp", {10, 10});
  scene.map->map_update();

  // East of the lamp, dx cells away, d = dx + 1 and f = 0.6 (1 - d / 12) + 0.4 / d^2.
  // The sum's alpha stays 0: only overlight sets it.
  // dx 0: f = 0.55 + 0.4 = 0.95: 214, 148, 94 times f truncate to 203, 140, 89.
  CHECK_EQ(scene.at({10, 10}), (Color32{203, 140, 89, 0}));
  // dx 1: f = 0.5 + 0.1 = 0.6 (float 0.59999996): 128.4, 88.8, 56.4.
  CHECK_EQ(scene.at({11, 10}), (Color32{128, 88, 56, 0}));
  // dx 2: f = 0.45 + 0.0444 = 0.4944: 105.8, 73.2, 46.5.
  CHECK_EQ(scene.at({12, 10}), (Color32{105, 73, 46, 0}));
  // dx 8: f = 0.15 + 0.4 / 81 = 0.1549: 33.2, 22.9, 14.6.
  CHECK_EQ(scene.at({18, 10}), (Color32{33, 22, 14, 0}));
  // dx 9: f = 0.1 + 0.004 = 0.104: 22.3, 15.4, 9.8.
  CHECK_EQ(scene.at({19, 10}), (Color32{22, 15, 9, 0}));
  // dx 10: f = 0.05 + 0.4 / 121 = 0.0533: 11.4, 7.9, 5.01.
  CHECK_EQ(scene.at({20, 10}), (Color32{11, 7, 5, 0}));
  // dx 11: f = 0.4 / 144 = 0.0028 leaves every channel 0; dx 12 is past the
  // radius (1300 > 1200) and never reached.
  CHECK_EQ(scene.at({21, 10}), kBlack);
  CHECK_EQ(scene.at({22, 10}), kBlack);
  // The diagonal neighbour is 1 + 1.41 = 2.41 away: f = 0.6 (1 - 2.41 / 12) +
  // 0.4 / 5.8081 = 0.5484: 117.4, 81.2, 51.5. West and south mirror east.
  CHECK_EQ(scene.at({11, 11}), (Color32{117, 81, 51, 0}));
  CHECK_EQ(scene.at({9, 9}), (Color32{117, 81, 51, 0}));
  CHECK_EQ(scene.at({2, 10}), (Color32{33, 22, 14, 0}));
  CHECK_EQ(scene.at({10, 1}), (Color32{22, 15, 9, 0}));

  // Up to dx 7 the brightest channel is at least 44: 44 / 255 * 3.6 = 0.62 is
  // capped at 0.5. Beyond it the channel sets the glow.
  const GlowGrid& glow = scene.glow();
  CHECK_EQ(glow.ground_glow_at({10, 10}), 0.5f);
  CHECK_EQ(glow.ground_glow_at({17, 10}), 0.5f);
  CHECK_EQ(glow.ground_glow_at({18, 10}), glow_of_channel(33));
  CHECK_EQ(glow.ground_glow_at({19, 10}), glow_of_channel(22));
  CHECK_EQ(glow.ground_glow_at({20, 10}), glow_of_channel(11));
  CHECK_EQ(glow.ground_glow_at({21, 10}), 0.0f);
  CHECK_NEAR(glow.ground_glow_at({18, 10}), 0.46588236f, 1e-7f);
}

TEST_CASE("The sky lights unroofed cells, and a roof shuts it out at once") {
  GlowScene scene;
  scene.map->conditions.sky_glow = 0.4f;
  const RoofDef* roof = &scene.pack->get<RoofDef>("RoofConstructed");
  scene.map->roof_grid().set_roof({5, 5}, roof);
  scene.spawn_new("StandingLamp", {20, 10});
  scene.map->map_update();
  const GlowGrid& glow = scene.glow();

  // No light reaches (5, 5) or (6, 6): the sky glow, or 0 under the roof.
  CHECK_EQ(glow.ground_glow_at({6, 6}), 0.4f);
  CHECK_EQ(glow.ground_glow_at({5, 5}), 0.0f);
  CHECK_EQ(glow.ground_glow_at({6, 6}, false, true), 0.0f);
  // Ten cells west of the lamp the light gives 11 / 255 * 3.6 = 0.155, under
  // the sky's 0.4 outdoors; seven cells away it gives the cap, 0.5.
  CHECK_EQ(glow.ground_glow_at({10, 10}), 0.4f);
  CHECK_EQ(glow.ground_glow_at({13, 10}), 0.5f);

  // GroundGlowAt reads the roof grid when asked, so a roof counts before the
  // next map update.
  scene.map->roof_grid().set_roof({10, 10}, roof);
  CHECK_EQ(glow.ground_glow_at({10, 10}), glow_of_channel(11));
  scene.map->roof_grid().set_roof({5, 5}, nullptr);
  CHECK_EQ(glow.ground_glow_at({5, 5}), 0.4f);

  // A full sky glow is the answer outdoors whatever the lights give.
  scene.map->conditions.sky_glow = 1.0f;
  CHECK_EQ(glow.ground_glow_at({6, 6}), 1.0f);
  CHECK_EQ(glow.ground_glow_at({13, 10}), 1.0f);
  CHECK_EQ(glow.ground_glow_at({10, 10}), glow_of_channel(11));
}

TEST_CASE("Two overlapping lights add per channel and scale down past 255") {
  GlowScene scene;
  scene.spawn_new("StandingLamp", {10, 10});
  scene.spawn_new("StandingLamp", {14, 10});
  scene.map->map_update();

  // (12, 10) is 3 cells from both: 105, 73, 46 twice.
  CHECK_EQ(scene.at({12, 10}), (Color32{210, 146, 92, 0}));
  // (12, 13) is 1 + 1.41 + 1.41 + 1 = 4.82 from both: f = 0.6 (1 - 4.82 / 12) +
  // 0.4 / 23.23 = 0.3762: 80, 55, 35 twice.
  CHECK_EQ(scene.at({12, 13}), (Color32{160, 110, 70, 0}));
  // (10, 10) gets 203, 140, 89 from its lamp and, 5 cells from the other, f =
  // 0.6 (1 - 5 / 12) + 0.4 / 25 = 0.366: 78, 54, 34. The sum 281, 194, 123 is
  // scaled by 255 / 281 in integers: 255, 176 (176.04), 111 (111.6).
  CHECK_EQ(scene.at({10, 10}), (Color32{255, 176, 111, 0}));
  CHECK_EQ(scene.glow().ground_glow_at({10, 10}), 0.5f);
}

TEST_CASE("A cell sums its lights in list order, so relighting one can change the sum") {
  GlowScene scene;
  Thing& first = scene.spawn_new("StandingLamp", {10, 10});
  scene.spawn_new("StandingLamp", {11, 10});
  scene.spawn_new("StandingLamp", {12, 10});
  scene.map->map_update();

  // At (10, 10) the lamps give 203, 140, 89 (own cell), 128, 88, 56 (one cell)
  // and 105, 73, 46 (two cells). In list order: 331, 228, 145 scales by
  // 255 / 331 to 255, 175 (175.7), 111 (111.7); adding 105, 73, 46 gives 360,
  // 248, 157, which scales by 255 / 360 to 255, 175 (175.7), 111 (111.2).
  CHECK_EQ(scene.at({10, 10}), (Color32{255, 175, 111, 0}));

  // Lit again, the first lamp joins the end of the list (RemoveAt keeps the
  // others in order): 233, 161, 102, then 436, 301, 191, which scales by
  // 255 / 436 to 255, 176 (176.05), 111 (111.7).
  scene.glow().deregister_glower(first);
  scene.glow().register_glower(first);
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), (Color32{255, 176, 111, 0}));
}

TEST_CASE("A wall blocks light, which reaches the cells behind it the long way round") {
  GlowScene scene;
  scene.spawn_new("StandingLamp", {10, 10});
  scene.map->map_update();
  REQUIRE(world_test::thing_def("Wall")->block_light);

  // Building.SpawnSetup adds the wall as a light blocker, which dirties the
  // lamp; the grid keeps the open field until the next update.
  Thing& east = scene.spawn_new("Wall", {11, 10}, nullptr, "Steel");
  CHECK_EQ(scene.at({12, 10}), (Color32{105, 73, 46, 0}));
  scene.map->map_update();

  // The flood never enters the wall's cell.
  CHECK_EQ(scene.at({11, 10}), kBlack);
  CHECK_EQ(scene.glow().ground_glow_at({11, 10}), 0.0f);
  // (12, 10) is reached past the wall's corner, 1 + 1.41 + 1.41 = 3.82 away:
  // f = 0.6 (1 - 3.82 / 12) + 0.4 / 14.59 = 0.4364: 93.4, 64.6, 41.02. In the
  // open it is 3 away: 105, 73, 46.
  CHECK_EQ(scene.at({12, 10}), (Color32{93, 64, 41, 0}));
  // (13, 10) is 4.82 away: f = 0.3762: 80.5, 55.7, 35.4.
  CHECK_EQ(scene.at({13, 10}), (Color32{80, 55, 35, 0}));
  // The diagonal neighbour beside the wall keeps its 2.41.
  CHECK_EQ(scene.at({11, 9}), (Color32{117, 81, 51, 0}));
  CHECK_EQ(scene.at({11, 11}), (Color32{117, 81, 51, 0}));

  // With walls east and north of the lamp the diagonal step between them is
  // not taken, so (11, 11) is reached 1 + 1.41 * 3 = 5.23 away (through (11, 9)
  // and (12, 10), or (9, 11) and (10, 12)): f = 0.6 (1 - 5.23 / 12) + 0.4 /
  // 27.35 = 0.3531: 75.6, 52.3, 33.2.
  Thing& north = scene.spawn_new("Wall", {10, 11}, nullptr, "Steel");
  scene.map->map_update();
  CHECK_EQ(scene.at({11, 11}), (Color32{75, 52, 33, 0}));

  // Building.DeSpawn removes the blockers and the lamp floods the open field again.
  despawn(scene.world, east);
  despawn(scene.world, north);
  CHECK_EQ(scene.at({11, 11}), (Color32{75, 52, 33, 0}));
  scene.map->map_update();
  CHECK_EQ(scene.at({11, 11}), (Color32{117, 81, 51, 0}));
  CHECK_EQ(scene.at({11, 10}), (Color32{128, 88, 56, 0}));
  CHECK_EQ(scene.at({12, 10}), (Color32{105, 73, 46, 0}));
}

TEST_CASE("A sun lamp overlights the cells nearer than its overlight radius") {
  const CompProperties_Glower& props = glower_props("SunLamp");
  REQUIRE(props.glow_radius == 14.0f);
  REQUIRE(props.overlight_radius == 7.0f);
  REQUIRE(props.glow_color == ColorInt(370, 370, 370, 0));

  GlowScene scene;
  scene.spawn_new("SunLamp", {10, 10});
  scene.map->map_update();
  const GlowGrid& glow = scene.glow();

  // Its own cell: f = 0.6 (1 - 1 / 14) + 0.4 = 0.957: 354 per channel scales to
  // 255; 1 whole cell is nearer than 7, so the sum is overlit (alpha 1).
  CHECK_EQ(scene.at({10, 10}), (Color32{255, 255, 255, 1}));
  CHECK_EQ(glow.ground_glow_at({10, 10}), 1.0f);
  // 6 cells east: f = 0.6 (1 - 6 / 14) + 0.4 / 36 = 0.354: 130.97, overlit.
  CHECK_EQ(scene.at({15, 10}), (Color32{130, 130, 130, 1}));
  CHECK_EQ(glow.ground_glow_at({15, 10}), 1.0f);
  // 7 cells is not nearer than 7: f = 0.3 + 0.4 / 49 = 0.308: 114.02, and the
  // glow is the 0.5 cap.
  CHECK_EQ(scene.at({16, 10}), (Color32{114, 114, 114, 0}));
  CHECK_EQ(glow.ground_glow_at({16, 10}), 0.5f);
  // The overlight test reads whole cells: (14, 14) is 1 + 1.41 * 4 = 6.64 away,
  // so 6 (f = 0.3245: 120.07); (15, 13) is 1 + 1.41 * 3 + 2 = 7.23, so 7 (f =
  // 0.2978: 110.18).
  CHECK_EQ(scene.at({14, 14}), (Color32{120, 120, 120, 1}));
  CHECK_EQ(scene.at({15, 13}), (Color32{110, 110, 110, 0}));
  CHECK(glow.psych_glow_at({14, 14}) == PsychGlow::Overlit);
  CHECK(glow.psych_glow_at({15, 13}) == PsychGlow::Lit);
}

TEST_CASE("Cave plant light is in the full grid only") {
  const ThingDef& glowstool = *world_test::thing_def("Glowstool");
  REQUIRE(glowstool.plant.has_value());
  REQUIRE(glowstool.plant->cave_plant);
  const CompProperties_Glower& props = glower_props("Glowstool");
  REQUIRE(props.glow_radius == 5.9f);
  REQUIRE(props.glow_color == ColorInt(10, 50, 64, 0));

  GlowScene scene;
  scene.spawn_new("StandingLamp", {10, 10});
  scene.spawn_new("Glowstool", {13, 10});
  scene.spawn_new("Glowstool", {10, 25});
  scene.map->map_update();
  const GlowGrid& glow = scene.glow();

  // A glowstool's own cell: f = 0.6 (1 - 1 / 5.9) + 0.4 = 0.898: 8.98, 44.9, 57.5.
  // Out of the lamp's reach that is all the full grid holds, and the glow is
  // 57 / 255 * 3.6 capped at 0.5; without cave plants the cell is dark.
  CHECK_EQ(scene.at({10, 25}), (Color32{8, 44, 57, 0}));
  CHECK_EQ(scene.at({10, 25}, true), kBlack);
  CHECK_EQ(glow.ground_glow_at({10, 25}), 0.5f);
  CHECK_EQ(glow.ground_glow_at({10, 25}, true), 0.0f);
  // 3 cells away, d = 4: f = 0.6 (1 - 4 / 5.9) + 0.4 / 16 = 0.218: 2.2, 10.9, 13.97.
  CHECK_EQ(scene.at({13, 25}), (Color32{2, 10, 13, 0}));
  CHECK_EQ(glow.ground_glow_at({13, 25}), glow_of_channel(13));
  CHECK_EQ(glow.ground_glow_at({13, 25}, true), 0.0f);
  // 5 cells away is past its reach (600 > RoundToInt(5.9 * 100) = 590).
  CHECK_EQ(scene.at({15, 25}), kBlack);

  // Beside the lamp both grids keep the lamp's light: 4 cells from it, f =
  // 0.6 (1 - 4 / 12) + 0.4 / 16 = 0.425: 90, 62, 39, plus the glowstool's own cell.
  CHECK_EQ(scene.at({13, 10}), (Color32{98, 106, 96, 0}));
  CHECK_EQ(scene.at({13, 10}, true), (Color32{90, 62, 39, 0}));
}

TEST_CASE("Deep lava glows as terrain, from TerrainGrid.SetTerrain") {
  const TerrainDef* lava = &world_test::vanilla_pack()->get<TerrainDef>("LavaDeep");
  REQUIRE(lava->glow_radius == 3.0f);
  REQUIRE(lava->glow_color == ColorInt(214, 94, 4, 0));

  GlowScene scene;
  scene.map->map_update();
  scene.map->terrain_grid().set_terrain({10, 10}, lava);
  CHECK_EQ(scene.at({10, 10}), kBlack);
  scene.map->map_update();

  // Own cell: f = 0.6 (1 - 1 / 3) + 0.4 = 0.8 (float 0.79999995): 171.2, 75.2, 3.2.
  CHECK_EQ(scene.at({10, 10}), (Color32{171, 75, 3, 0}));
  // 1 cell: f = 0.2 + 0.1 = 0.3: 64.2, 28.2, 1.2.
  CHECK_EQ(scene.at({11, 10}), (Color32{64, 28, 1, 0}));
  // 2 cells, d = 3: f = 0.4 / 9 = 0.0444: 9.5, 4.2, 0.18.
  CHECK_EQ(scene.at({12, 10}), (Color32{9, 4, 0, 0}));
  CHECK_EQ(scene.glow().ground_glow_at({12, 10}), glow_of_channel(9));
  // Diagonal, d = 2.41: f = 0.6 (1 - 2.41 / 3) + 0.4 / 5.8081 = 0.1869: 39.99, 17.6, 0.75.
  CHECK_EQ(scene.at({11, 11}), (Color32{39, 17, 0, 0}));
  // 3 cells is past the radius (400 > 300).
  CHECK_EQ(scene.at({13, 10}), kBlack);

  // Other terrain at the cell takes the light away (GlowGrid.DeregisterTerrain).
  scene.map->terrain_grid().set_terrain({10, 10}, &world_test::vanilla_pack()->get<TerrainDef>("Soil"));
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), kBlack);
  CHECK_EQ(scene.at({11, 11}), kBlack);
}

TEST_CASE("Terrain open to vacuum shows no light") {
  const TerrainDef* space = &world_test::vanilla_pack()->get<TerrainDef>("Space");
  REQUIRE(space->exposes_to_vacuum);
  GlowScene scene;
  scene.spawn_new("StandingLamp", {10, 10});
  scene.map->terrain_grid().set_terrain({11, 10}, space);
  scene.map->map_update();

  // GetAccumulatedGlowAt is black there; the light passes on to the next cell.
  CHECK_EQ(scene.at({11, 10}), kBlack);
  CHECK_EQ(scene.glow().ground_glow_at({11, 10}), 0.0f);
  CHECK_EQ(scene.at({12, 10}), (Color32{105, 73, 46, 0}));
  scene.map->conditions.sky_glow = 0.4f;
  CHECK_EQ(scene.glow().ground_glow_at({11, 10}), 0.4f);
}

TEST_CASE("PsychGlow is dark up to 0.3, lit up to 0.9 and overlit above") {
  CHECK(GlowGrid::psych_glow_at_glow(0.0f) == PsychGlow::Dark);
  CHECK(GlowGrid::psych_glow_at_glow(0.3f) == PsychGlow::Dark);
  CHECK(GlowGrid::psych_glow_at_glow(std::nextafter(0.3f, 1.0f)) == PsychGlow::Lit);
  CHECK(GlowGrid::psych_glow_at_glow(0.9f) == PsychGlow::Lit);
  CHECK(GlowGrid::psych_glow_at_glow(std::nextafter(0.9f, 1.0f)) == PsychGlow::Overlit);
  CHECK(GlowGrid::psych_glow_at_glow(1.0f) == PsychGlow::Overlit);

  // A standing lamp's cells: 22 / 255 * 3.6 = 0.311 nine cells away is lit,
  // 11 / 255 * 3.6 = 0.155 ten cells away is dark.
  GlowScene scene;
  scene.spawn_new("StandingLamp", {10, 10});
  scene.map->map_update();
  CHECK(scene.glow().psych_glow_at({10, 10}) == PsychGlow::Lit);
  CHECK(scene.glow().psych_glow_at({19, 10}) == PsychGlow::Lit);
  CHECK(scene.glow().psych_glow_at({20, 10}) == PsychGlow::Dark);
}

TEST_CASE("Glow changes show at the next map update, and the grid is black before the first") {
  GlowScene scene;
  Thing& lamp = scene.spawn_new("StandingLamp", {10, 10});
  // Before the first GlowGridUpdate_First the accumulated grids are empty; the
  // sky glow is read when asked.
  CHECK_EQ(scene.at({10, 10}), kBlack);
  CHECK_EQ(scene.glow().ground_glow_at({10, 10}), 0.0f);
  scene.map->conditions.sky_glow = 0.4f;
  CHECK_EQ(scene.glow().ground_glow_at({10, 10}), 0.4f);
  scene.map->conditions.sky_glow = 0.0f;

  // The first update combines every cell.
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), (Color32{203, 140, 89, 0}));
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), (Color32{203, 140, 89, 0}));

  // A light that goes out stays in the grid until the next update.
  scene.glow().deregister_glower(lamp);
  CHECK_EQ(scene.at({10, 10}), (Color32{203, 140, 89, 0}));
  CHECK_EQ(scene.glow().ground_glow_at({10, 10}), 0.5f);
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), kBlack);
  CHECK_EQ(scene.at({20, 10}), kBlack);
  CHECK_EQ(scene.glow().ground_glow_at({10, 10}), 0.0f);
}

TEST_CASE("A glower registers once, and only a glower or a light that fits the flood buffers") {
  GlowScene scene;
  Thing& lamp = scene.spawn_new("StandingLamp", {10, 10});
  scene.spawn_new("StandingLamp", {20, 10});
  scene.glow().register_glower(lamp);
  scene.map->map_update();
  // One light: the lamp's own cell, not twice it (the other lamp is 10 cells off,
  // giving 11, 7, 5).
  CHECK_EQ(scene.at({10, 10}), (Color32{214, 147, 94, 0}));

  // The second deregistration finds the lamp gone and leaves the other light.
  scene.glow().deregister_glower(lamp);
  scene.glow().deregister_glower(lamp);
  scene.map->map_update();
  CHECK_EQ(scene.at({10, 10}), (Color32{11, 7, 5, 0}));
  CHECK_EQ(scene.at({20, 10}), (Color32{203, 140, 89, 0}));

  Thing& wall = scene.spawn_new("Wall", {5, 5}, nullptr, "Steel");
  CHECK_THROWS_AS(scene.glow().register_glower(wall), std::logic_error);

  // A light of radius 40 fills the 81 x 81 buffers; 40.5 would need 82.
  ThingDef def;
  def.def_name = "TestFloodlight";
  auto props = std::make_shared<CompProperties_Glower>();
  props->glow_radius = 40.0f;
  def.comps.push_back(props);
  Thing floodlight;
  floodlight.def = &def;
  floodlight.id = 999;
  floodlight.position = Cell(16, 16);
  scene.glow().register_glower(floodlight);
  scene.glow().deregister_glower(floodlight);
  props->glow_radius = 40.5f;
  CHECK_THROWS_AS(scene.glow().register_glower(floodlight), std::logic_error);
}
