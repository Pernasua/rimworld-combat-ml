// Combat Extended's flare gun on the CE pack set (combat/ce_shooting.hpp,
// combat/ce_projectile.hpp, combat/disruptor_flare.hpp): Verb_ShootFlareCE's
// report (the mortar's miss radius times 0.4, indirect fire without a line of
// sight), the overhead flight of ProjectileCE_Flare at CompCharges' speed,
// the burning Flare it leaves and its light, where the flight ends on a roof
// (a thick roof stops it, a thin one falls in), and the disruptor flare a
// bioferrite round leaves (CompDisruptorFlare's stun, flash and fading
// light). The numbers come from CE 1.6.7.4.0's C#, the game's and the CE
// pack.

#include <algorithm>
#include <string_view>
#include <vector>

#include "ce_fixture.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/combat/ce_trajectory.hpp"
#include "rwsim/combat/disruptor_flare.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/glower.hpp"
#include "rwsim/world/roof_grid.hpp"

using namespace rwsim;
using combat_test::CeScene;

namespace {

// The CE scene at night (sky glow 0), counting the Crush hits each thing takes.
struct FlareScene : CeScene {
  struct Listener : combat_test::CombatListener {
    std::vector<ThingId> crushed;
    void damage_applied(World&, Thing& victim, const DamageInfo& dinfo, float) override {
      if (dinfo.def->def_name == "Crush") crushed.push_back(victim.id);
    }
  } counting;

  FlareScene() {
    world.listener = &counting;
    map->conditions.sky_glow = 0.0f;
    map->map_update();
  }

  std::vector<Thing*> flares() {
    std::vector<Thing*> result;
    for (const auto& thing : world.things()) {
      if (thing->def->def_name == "Flare") result.push_back(thing.get());
    }
    return result;
  }

  // A Bullet_Flare spawned on the cell and launched level eastward from a
  // standing human's shot height at its charge's 60 cells a second, its
  // intended target left invalid, so its descent never starts (the target's
  // centre, the map's corner, is never nearer than half its distance from
  // the origin) and the flight runs to its end.
  Thing& launch_level(Cell origin, Thing* launcher) {
    Thing& flare = make_thing(world, &def("Bullet_Flare"));
    spawn(world, flare, origin);
    combat::ce::CeLaunchParams params;
    params.launcher = launcher;
    params.origin = Vector2(static_cast<float>(origin.x) + 0.5f, static_cast<float>(origin.z) + 0.5f);
    params.shot_angle = 0.0f;
    params.shot_rotation = -90.0f;
    params.shot_height = 0.85f;
    params.shot_speed = 60.0f;
    Rand rand(1, RngStreamKey{});
    combat::ce::launch(world, flare, params, rand);
    return flare;
  }
};

}  // namespace

TEST_CASE("ce flare: the flare gun's report is the mortar's, its miss radius times 0.4, indirect without sight") {
  FlareScene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 10});
  scene.arm(pawn, "CE_FlareGun");
  const VerbRef verb = scene.weapon_verb(pawn);
  const Cell target(25, 10);
  // GetMissRadiusForDist: CompCharges' bracket for 20 cells is its only
  // charge, 60 cells a second, reaching MaxProjectileRange(0.85, 60, 45
  // degrees, GravityPerWidth 9.8 * 5 / 5) = 368 cells; circularError 3 times
  // 1 - 20 / 368, times the flare's 0.4.
  const float reach =
      combat::ce::max_projectile_range(0.85f, 60.0f, mathf::kDeg2Rad * 45.0f, 9.8f);
  CHECK_NEAR(reach, 368.2f, 0.1f);
  combat::ce::ShiftVecReport report =
      combat::ce::shift_vec_report_for(scene.world, pawn, verb, LocalTarget(target), target);
  CHECK_EQ(report.shot_dist, 20.0f);
  CHECK_NEAR(report.circular_miss_radius, 3.0f * (1.0f - 20.0f / reach) * 0.4f, 1e-5f);
  // With the line of sight clear the night still darkens the shot.
  CHECK_EQ(report.indirect_fire_shift, 0.0f);
  CHECK(report.lighting_shift > 0.0f);
  // A wall between makes it indirect fire: indirectFirePenalty 0.5 times the
  // distance, no lighting or weather shift.
  scene.spawn_building("Wall", {15, 10}, "WoodLog");
  report = combat::ce::shift_vec_report_for(scene.world, pawn, verb, LocalTarget(target), target);
  CHECK_EQ(report.indirect_fire_shift, 10.0f);
  CHECK_EQ(report.lighting_shift, 0.0f);
  CHECK_EQ(report.weather_shift, 0.0f);
}

TEST_CASE("ce flare: a fired flare arcs over a wall, flares on its way down and lights the night for 2079 ticks") {
  FlareScene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 10});
  scene.arm(pawn, "CE_FlareGun");
  scene.spawn_building("Wall", {15, 10}, "WoodLog");
  const Cell target(25, 10);
  REQUIRE(combat::start_attack(scene.world, pawn, scene.weapon_verb(pawn), LocalTarget(target)));
  std::vector<Thing*> projectiles;
  for (int i = 0; i < 300 && projectiles.empty(); ++i) {
    scene.tick_world();
    projectiles = scene.ce_projectiles();
  }
  REQUIRE(projectiles.size() == 1u);
  Thing& projectile = *projectiles.front();
  const ProjectileCeState& state = *projectile.projectile_ce;
  // ShotSpeed is the charge's 60; the arc to a target 20 cells off at that
  // speed is the high one TryFindShotAngle takes for a projectile that flies
  // overhead (about 88 degrees), a flight of about 12 seconds.
  CHECK_NEAR(state.shot_speed, 60.0f, 1e-3f);
  CHECK(state.shot_angle > 1.5f);
  CHECK(state.ticks_to_impact > 600);
  // It flies through the wall's cell without stopping, and past the middle
  // of its way, at 30 cells or lower, it flares on a 0.2 chance a tick: the
  // Flare is left where it is, before the flight's end.
  std::vector<Thing*> flares;
  for (int i = 0; i < 900 && flares.empty(); ++i) {
    scene.tick_world();
    flares = scene.flares();
  }
  REQUIRE(flares.size() == 1u);
  Thing& flare = *flares.front();
  CHECK(projectile.destroyed);
  CHECK(state.descent_started);
  CHECK(state.ticks_to_impact > 0);
  CHECK(state.exact_position.y <= 30.0f);
  REQUIRE(flare.spawned);
  CHECK_EQ(flare.position, projectile.position);
  CHECK(flare.position.distance_to(target) < 10.0f);
  // Its CompGlower (radius 17) lights the dark ground around it.
  scene.map->map_update();
  const GlowGrid& glow = scene.map->glow_grid();
  CHECK(glow.ground_glow_at(flare.position) > 0.4f);
  CHECK_EQ(glow.ground_glow_at(Cell(flare.position.x >= 20 ? 0 : 39, flare.position.z)), 0.0f);
  // Flare.TickInterval burns it out at Progress 0.99: (ticks since its spawn)
  // / 2100 reaches 0.99 at 2079 ticks.
  const int spawned = flare.spawned_tick;
  scene.world.set_tick(spawned + 2078);
  combat::tick_thing_interval(scene.world, flare, 1);
  CHECK(flare.spawned);
  scene.world.set_tick(spawned + 2079);
  combat::tick_thing_interval(scene.world, flare, 1);
  CHECK(flare.destroyed);
  scene.map->map_update();
  CHECK_EQ(scene.map->glow_grid().ground_glow_at(flare.position), 0.0f);
}

TEST_CASE("ce flare: a flight that ends under a thick roof is stopped there, under a thin one the roof falls in") {
  FlareScene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  // A level shot from 0.85 at 60 cells a second falls after sqrt(1.7 / 9.8)
  // seconds, 25 cells on.
  Thing& first = scene.launch_level({5, 10}, &shooter);
  const Vector2 destination = first.projectile_ce->destination;
  const Cell landing(static_cast<int>(destination.x), static_cast<int>(destination.y));
  CHECK_EQ(landing, Cell(30, 10));
  scene.map->roof_grid().set_roof(landing, &scene.pack->get<RoofDef>("RoofRockThick"));
  for (int i = 0; i < 60 && !first.destroyed; ++i) scene.tick_world();
  CHECK(first.destroyed);
  CHECK(scene.flares().empty());
  CHECK(scene.map->roof_grid().roofed(landing));

  // Under a constructed roof with no full edifice the roof falls in
  // (RoofCollapserImmediate): the pawn below takes a Crush of 15 to 30 and
  // the cell is open after, where the flare then lands.
  scene.map->roof_grid().set_roof(landing, &scene.pack->get<RoofDef>("RoofConstructed"));
  Pawn& below = scene.spawn_human(scene.pirates, landing);
  Thing& second = scene.launch_level({5, 10}, &shooter);
  for (int i = 0; i < 60 && !second.destroyed; ++i) scene.tick_world();
  CHECK(second.destroyed);
  CHECK(!scene.map->roof_grid().roofed(landing));
  CHECK(std::ranges::count(scene.counting.crushed, below.id) == 1);
  REQUIRE(scene.flares().size() == 1u);
  CHECK_EQ(scene.flares().front()->position, landing);
}

TEST_CASE("ce disruptor flare: it stuns and flashes the pawns beside it, lights 3.5 cells and fades over 900 ticks") {
  FlareScene scene;
  Pawn& near = scene.spawn_human(scene.pirates, {20, 10});
  Pawn& far = scene.spawn_human(scene.pirates, {22, 10});
  // CE_DisruptorFlareSmall: CompDisruptorFlare radius 1.5, CompDestroyAfterDelay
  // 2100 ticks, CompGlower radius 2.5. Its spawn setup (CE's spawn hook runs
  // it in a Simulation) raises the light's radius to 3.5 and stuns the pawn a
  // cell off (120 ticks times its PsychicSensitivity, 1) with DisruptorFlash;
  // the pawn three cells off is out of reach.
  Thing& flare = make_thing(scene.world, &scene.def("CE_DisruptorFlareSmall"));
  spawn(scene.world, flare, Cell(19, 10));
  combat::disruptor_flare_post_spawn_setup(scene.world, flare);
  const HediffDef& flash = scene.pack->get<HediffDef>("DisruptorFlash");
  CHECK(near.combat.stunner.stun_ticks_left == 120);
  REQUIRE(health::has_hediff(near, flash));
  CHECK(!far.combat.stunner.stunned());
  CHECK(!health::has_hediff(far, flash));
  // Hediff_DisruptorFlash's own stage: Consciousness times 0.9, Moving 0.8.
  const HediffRecord& hediff = *health::first_hediff_of_def(near, flash);
  REQUIRE(hediff.computed_stage != nullptr);
  REQUIRE(hediff.computed_stage->cap_mods.size() == 2u);
  CHECK_EQ(hediff.computed_stage->cap_mods[0].post_factor, 0.9f);
  CHECK_EQ(hediff.computed_stage->cap_mods[1].post_factor, 0.8f);
  CHECK_EQ(glow_radius(flare), 3.5f);
  scene.map->map_update();
  // The flood counts the light's own cell as distance 1: two cells off is 3,
  // lit at radius 3.5 and dark at the def's 2.5; three cells off is dark.
  CHECK(scene.map->glow_grid().ground_glow_at(Cell(21, 10)) > 0.0f);
  CHECK_EQ(scene.map->glow_grid().ground_glow_at(Cell(22, 10)), 0.0f);
  // A second flare finds the pawn flashed: no stun again, the flash merges.
  near.combat.stunner.stun_ticks_left = 5;
  Thing& second = make_thing(scene.world, &scene.def("CE_DisruptorFlareSmall"));
  spawn(scene.world, second, Cell(19, 11));
  combat::disruptor_flare_post_spawn_setup(scene.world, second);
  CHECK(near.combat.stunner.stun_ticks_left == 5);
  // From WarnTick (1200 ticks after its spawn) the light fades: halfway
  // through the last 900 ticks its radius is Lerp(3.5, 0.1, 0.5) = 1.8; at
  // 2100 CompDestroyAfterDelay burns it out.
  const int spawned = flare.spawned_tick;
  scene.world.set_tick(spawned + 1199);
  combat::comps_tick(scene.world, flare);
  CHECK_EQ(glow_radius(flare), 3.5f);
  scene.world.set_tick(spawned + 1650);
  combat::comps_tick(scene.world, flare);
  CHECK_NEAR(glow_radius(flare), 1.8f, 1e-5f);
  CHECK(glows(flare));
  scene.world.set_tick(spawned + 2100);
  combat::comps_tick(scene.world, flare);
  CHECK(flare.destroyed);
}
