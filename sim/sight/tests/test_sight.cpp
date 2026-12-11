#include <algorithm>

#include "../../world/tests/world_fixture.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;

namespace {

struct AccuracyStats : StatSource {
  float stat_value(const Thing&, const StatDef& stat, bool) const override {
    if (stat.def_name == "ShootingAccuracyPawn") return 0.5f;
    if (stat.def_name == "ShootingAccuracyFactor_Touch") return 0.8f;
    return stat.default_base_value;
  }

  float stat_value_abstract(const ThingDef&, const StatDef& stat, const ThingDef*) const override {
    return stat.default_base_value;
  }
};

}  // namespace

TEST_CASE("GenSight line checks block full edifices before the endpoint") {
  world_test::Scene scene;
  Pawn& shooter = scene.spawn_pawn("Colonist", scene.colony, {2, 5});
  Pawn& target = scene.spawn_pawn("Pirate", scene.pirates, {8, 5});
  scene.spawn_building("Wall", {5, 5}, nullptr, "Steel");

  CHECK(!gen_sight::line_of_sight(shooter.position, target.position, *scene.map));
  CHECK(!gen_sight::line_of_sight_to_thing(shooter.position, target, *scene.map));
  CHECK(gen_sight::line_of_sight({2, 5}, {5, 5}, *scene.map));
  CHECK(!gen_sight::line_of_sight({2, 5}, {6, 5}, *scene.map));

  // The AttackTargetsCache is global map knowledge; a wall affects sight and
  // shot legality, not the current hostile pawn position available to AI.
  const std::vector<Thing*> candidates = scene.map->attack_targets_cache().get_potential_targets_for(shooter);
  CHECK(std::ranges::find(candidates, &target) != candidates.end());
  VerbProperties verb;
  CHECK(!find_shoot_line_from_to(scene.world, shooter, shooter.position, LocalTarget(&target), verb, 10.0f, 0.0f));
}

TEST_CASE("shoot lines try the pawn cell, then native leaning sources") {
  world_test::Scene scene;
  Pawn& shooter = scene.spawn_pawn("Colonist", scene.colony, {5, 5});
  Pawn& target = scene.spawn_pawn("Pirate", scene.pirates, {9, 5});
  scene.spawn_building("Wall", {4, 5}, nullptr, "Steel");
  scene.spawn_building("Wall", {6, 5}, nullptr, "Steel");

  // ShootLeanUtility emits the south source before north for this eastward
  // shot, and Verb.TryFindShootLineFromTo takes the first source with LOS.
  const std::vector<Cell> leaning = shoot_lean::sources_from_to(shooter.position, target.position, *scene.map);
  CHECK(std::ranges::find(leaning, Cell{5, 6}) != leaning.end());
  CHECK(!gen_sight::line_of_sight(shooter.position, target.position, *scene.map));

  VerbProperties verb;
  const auto line = find_shoot_line_from_to(scene.world, shooter, shooter.position, LocalTarget(&target), verb, 10.0f,
                                            0.0f);
  REQUIRE(line.has_value());
  CHECK_EQ(line->source.x, 5);
  CHECK_EQ(line->source.z, 4);
  CHECK(std::ranges::find(leaning, line->source) != leaning.end());
  CHECK_EQ(line->dest, target.position);
}

TEST_CASE("shot report keeps its selected line and combines cover with posture") {
  world_test::Scene scene;
  Pawn& shooter = scene.spawn_pawn("Colonist", scene.colony, {2, 6});
  Pawn& target = scene.spawn_pawn("Pirate", scene.pirates, {8, 6});
  target.ai.posture = PawnPosture::LayingOnGroundNormal;
  scene.spawn_building("Sandbags", {7, 6}, nullptr, "Cloth");

  VerbProperties verb;
  verb.can_go_wild = false;
  const ShotReport report = hit_report_for(scene.world, shooter, LocalTarget(&target), verb, nullptr, 12.0f, 0.0f);

  CHECK_EQ(report.shoot_line, (ShootLine{shooter.position, target.position}));
  REQUIRE(report.covers.size() == 1);
  CHECK_EQ(report.covers.front().thing, (scene.map->cover_grid()[Cell{7, 6}]));
  CHECK_NEAR(report.covers.front().block_chance, 0.55f, 0.00001f);
  CHECK_NEAR(report.covers_overall_block_chance, 0.55f, 0.00001f);
  CHECK_NEAR(report.pass_cover_chance, 0.45f, 0.00001f);
  CHECK_NEAR(report.factor_from_posture, 0.5f, 0.00001f);
  // BodySize comes from the spawned pawn state; at six cells the downed
  // posture halves aim, then the 0.55 cover gives a 0.45 pass chance.
  CHECK_NEAR(report.factor_from_target_size, mathf::clamp(body_size(target), 0.5f, 2.0f), 0.00001f);
  CHECK_NEAR(report.total_estimated_hit_chance, report.factor_from_target_size * 0.5f * 0.45f, 0.0001f);

  Rand rand(1, {0, static_cast<std::uint32_t>(shooter.id), rng_purpose::kSight, 0});
  CHECK_EQ(report.random_cover_to_miss_into(rand), report.covers.front().thing);
  CHECK_EQ(rand.draws(), 0u);
}

TEST_CASE("shot accuracy raises shooter skill by distance and multiplies weapon aim") {
  world_test::Scene scene;
  Pawn& shooter = scene.spawn_pawn("Colonist", scene.colony, {2, 6});
  Pawn& target = scene.spawn_pawn("Pirate", scene.pirates, {4, 6});
  AccuracyStats stats;
  scene.world.stats = &stats;

  VerbProperties verb;
  verb.accuracy_touch = 0.5f;
  const ShotReport report = hit_report_for(scene.world, shooter, LocalTarget(&target), verb, nullptr, 10.0f, 0.0f);

  // ShotReport.HitFactorFromShooter: 0.5^2 times the Touch band's 0.8;
  // HitReportFor then multiplies the weapon's 0.5 accuracy and 0.5 body size.
  CHECK_NEAR(report.factor_from_shooter_and_distance, 0.2f, 0.00001f);
  CHECK_NEAR(report.factor_from_equipment, 0.5f, 0.00001f);
  CHECK_NEAR(report.factor_from_target_size, 0.5f, 0.00001f);
  CHECK_NEAR(report.aim_on_target_chance_standard, 0.1f, 0.00001f);
  CHECK_NEAR(report.aim_on_target_chance_ignoring_posture, 0.05f, 0.00001f);
  CHECK_NEAR(report.total_estimated_hit_chance, 0.05f, 0.00001f);
}

TEST_CASE("shot miss radii use the three native distance bands") {
  // VerbUtility.CalculateAdjustedForcedMiss changes bands at squared ranges
  // 9, 25 and 49, excluding each boundary from the preceding band.
  CHECK_EQ(adjusted_forced_miss_radius(3.0f, {2, 2}), 0.0f);
  CHECK_EQ(adjusted_forced_miss_radius(3.0f, {3, 0}), 1.5f);
  CHECK_EQ(adjusted_forced_miss_radius(3.0f, {4, 3}), 2.4f);
  CHECK_EQ(adjusted_forced_miss_radius(3.0f, {7, 0}), 3.0f);
}

TEST_CASE("wild misses stay forward and stop at an unseen filled cell") {
  world_test::Scene scene;
  Rand preview(11, {0, 4, rng_purpose::kSight, 0});
  const Cell destination = change_dest_to_miss_wild({4, 10}, {8, 10}, 0.02f, true, *scene.map, preview);
  const std::vector<Cell> points = gen_sight::points_on_line_of_sight({4, 10}, destination);
  const auto first_wall_cell = std::ranges::find_if(points, [](Cell cell) {
    return cell != Cell{4, 10} && !Cell{4, 10}.in_hor_dist_of(cell, 1.5f);
  });
  REQUIRE(first_wall_cell != points.end());
  const Cell wall_cell = *first_wall_cell;
  scene.spawn_building("Wall", wall_cell, nullptr, "Steel");
  Rand rand(11, {0, 4, rng_purpose::kSight, 0});
  const Cell miss = change_dest_to_miss_wild({4, 10}, {8, 10}, 0.02f, false, *scene.map, rand);

  const Cell forward = Cell{8, 10} - Cell{4, 10};
  const Cell actual = miss - Cell{4, 10};
  CHECK(forward.x * actual.x + forward.z * actual.z >= 0);
  CHECK(miss.distance_to({8, 10}) <= 10.0f);
  CHECK_EQ(miss, wall_cell);
}


TEST_CASE("CoverUtility.ThingCovered needs a full thing at or above the thing's altitude in every cell") {
  world_test::Scene scene;
  // A power conduit (altitude layer Conduits) under a wall (Building,
  // fillPercent 1) is covered; the wall does not cover itself.
  Building& wall = scene.spawn_building("Wall", {5, 5}, nullptr, "Steel");
  Thing& conduit = scene.spawn_new("PowerConduit", {5, 5});
  Thing& open_conduit = scene.spawn_new("PowerConduit", {6, 5});
  CHECK(thing_covered(conduit, *scene.map));
  CHECK(!thing_covered(open_conduit, *scene.map));
  CHECK(!thing_covered(wall, *scene.map));
}

TEST_CASE("wild miss distance evaluates the surface columns at the draw, then lerps between them") {
  // ShootTuning.MissDistanceFromAimOnChanceCurves through SimpleSurface.Evaluate:
  // aim 0.03 lies halfway between the 0.02 column (1 to 10) and the 0.04 column
  // (1 to 8); at y = 0.5 they give 5.5 and 4.5, so the distance is 5. Two
  // draws past the first are the unit vector's Gaussians, so a fixed stream
  // with a flyOverhead shot lands exactly 5 cells from the target's centre,
  // truncated to a cell.
  world_test::Scene scene({40, 40});
  Rand rand(5, {0, 1, rng_purpose::kSight, 0});
  Rand preview(5, {0, 1, rng_purpose::kSight, 0});
  const float y = preview.value();
  const float x_draw = preview.gaussian();
  const float z_draw = preview.gaussian();
  const float low = mathf::lerp(1.0f, 10.0f, y);
  const float high = mathf::lerp(1.0f, 8.0f, y);
  const float distance = mathf::lerp(low, high, (0.03f - 0.02f) / (0.04f - 0.02f));
  const float magnitude = mathf::sqrt(x_draw * x_draw + z_draw * z_draw);
  const Cell expected =
      (Cell{20, 20}.to_vector3_shifted() + Vector3{x_draw / magnitude * distance, 0.0f, z_draw / magnitude * distance})
          .to_cell();
  const Cell miss = change_dest_to_miss_wild({20, 5}, {20, 20}, 0.03f, true, *scene.map, rand);
  REQUIRE((expected - Cell{20, 5}).z >= 0);
  CHECK_EQ(miss, expected);
}

TEST_CASE("shot report from and at other cells matches the report once the pawns stand there") {
  world_test::Scene scene;
  Pawn& shooter = scene.spawn_pawn("Colonist", scene.colony, {2, 6});
  Pawn& target = scene.spawn_pawn("Pirate", scene.pirates, {8, 6});
  scene.spawn_building("Sandbags", {9, 3}, nullptr, "Cloth");
  VerbProperties verb;
  verb.can_go_wild = false;

  // At the cells the two stand on it is the plain report.
  const ShotReport here = hit_report_for(scene.world, shooter, LocalTarget(&target), verb, nullptr, 12.0f, 0.0f);
  const ShotReport same = hit_report_for(scene.world, shooter, shooter.position, LocalTarget(&target), target.position,
                                         verb, nullptr, 12.0f, 0.0f);
  CHECK_EQ(same.shoot_line, here.shoot_line);
  CHECK_EQ(same.total_estimated_hit_chance, here.total_estimated_hit_chance);

  // From (3, 7) at the target standing behind the sandbags at (10, 3).
  const ShotReport moved = hit_report_for(scene.world, shooter, Cell(3, 7), LocalTarget(&target), Cell(10, 3), verb,
                                          nullptr, 12.0f, 0.0f);
  destroy(scene.world, shooter);
  destroy(scene.world, target);
  Pawn& shooter_there = scene.spawn_pawn("Colonist", scene.colony, {3, 7});
  Pawn& target_there = scene.spawn_pawn("Pirate", scene.pirates, {10, 3});
  const ShotReport actual = hit_report_for(scene.world, shooter_there, LocalTarget(&target_there), verb, nullptr, 12.0f,
                                           0.0f);
  CHECK(actual.covers_overall_block_chance > 0.0f);
  CHECK_EQ(moved.distance, actual.distance);
  CHECK_EQ(moved.covers_overall_block_chance, actual.covers_overall_block_chance);
  CHECK_EQ(moved.shoot_line, actual.shoot_line);
  CHECK_EQ(moved.total_estimated_hit_chance, actual.total_estimated_hit_chance);
}

TEST_CASE("GenSight.LastPointOnLineOfSight returns the first refused cell, the end, or invalid") {
  world_test::Scene scene;
  scene.spawn_building("Wall", {5, 5}, nullptr, "Steel");
  const auto see_over = [&](Cell c) {
    return c.in_bounds(scene.map->size()) && gen_grid::can_be_seen_over_fast(c, *scene.map);
  };
  // The wall cell itself is the answer, not the cell before it.
  CHECK_EQ(gen_sight::last_point_on_line_of_sight({2, 5}, {9, 5}, see_over, true), Cell(5, 5));
  // The end is returned before the validator is asked about it.
  CHECK_EQ(gen_sight::last_point_on_line_of_sight({2, 5}, {5, 5}, see_over, true), Cell(5, 5));
  CHECK_EQ(gen_sight::last_point_on_line_of_sight({2, 6}, {9, 6}, see_over, true), Cell(9, 6));
  // With the start skipped and equal to the end nothing is left.
  CHECK(!gen_sight::last_point_on_line_of_sight({2, 6}, {2, 6}, see_over, true).is_valid());
  // Without skipping, a start the validator refuses is the answer.
  CHECK_EQ(gen_sight::last_point_on_line_of_sight({5, 5}, {9, 5}, see_over), Cell(5, 5));
}

TEST_CASE("blind smoke on any cell of the shot line multiplies the aim by 0.7 and never blocks the line") {
  world_test::Scene scene;
  Pawn& shooter = scene.spawn_pawn("Colonist", scene.colony, {2, 6});
  Pawn& target = scene.spawn_pawn("Pirate", scene.pirates, {4, 6});
  AccuracyStats stats;
  scene.world.stats = &stats;
  VerbProperties verb;
  verb.accuracy_touch = 0.5f;

  // As in the accuracy case above: 0.5^2 * 0.8 = 0.2 from the shooter, 0.5
  // from the weapon, so 0.1 without smoke.
  const ShotReport clear = hit_report_for(scene.world, shooter, LocalTarget(&target), verb, nullptr, 10.0f, 0.0f);
  CHECK_EQ(clear.factor_from_covering_gas, 1.0f);
  CHECK_NEAR(clear.aim_on_target_chance_standard, 0.1f, 0.00001f);

  // A puff of blind smoke on (3, 6), between them: the shot line (2, 6) to
  // (4, 6) crosses it, so ShotReport.HitReportFor multiplies the aim by
  // GasUtility.BlindingGasAccuracyPenalty, in the game's order (shooter,
  // equipment, weather, gas, execution): 0.07.
  scene.map->gas_grid().add_gas({3, 6}, GasType::BlindSmoke, 1);
  const ShotReport smoked = hit_report_for(scene.world, shooter, LocalTarget(&target), verb, nullptr, 10.0f, 0.0f);
  CHECK_EQ(smoked.factor_from_covering_gas, 0.7f);
  CHECK_EQ(smoked.aim_on_target_chance_standard,
           smoked.factor_from_shooter_and_distance * smoked.factor_from_equipment * 1.0f * 0.7f * 1.0f);
  CHECK_NEAR(smoked.aim_on_target_chance_standard, 0.07f, 0.00001f);
  CHECK_NEAR(smoked.aim_on_target_chance_ignoring_posture, 0.035f, 0.00001f);
  CHECK(smoked.shoot_line == clear.shoot_line);
  // Smoke never blocks sight or the shot line.
  CHECK(gen_sight::line_of_sight(shooter.position, target.position, *scene.map));
  CHECK(find_shoot_line_from_to(scene.world, shooter, shooter.position, LocalTarget(&target), verb, 10.0f, 0.0f));

  // The ends of the line count too: smoke on the target's cell alone.
  world_test::Scene end_scene;
  Pawn& end_shooter = end_scene.spawn_pawn("Colonist", end_scene.colony, {2, 6});
  Pawn& end_target = end_scene.spawn_pawn("Pirate", end_scene.pirates, {4, 6});
  end_scene.world.stats = &stats;
  end_scene.map->gas_grid().add_gas({4, 6}, GasType::BlindSmoke, 255);
  CHECK_EQ(hit_report_for(end_scene.world, end_shooter, LocalTarget(&end_target), verb, nullptr, 10.0f, 0.0f)
               .factor_from_covering_gas,
           0.7f);
  // Tox gas on the line is no blind smoke.
  world_test::Scene tox_scene;
  Pawn& tox_shooter = tox_scene.spawn_pawn("Colonist", tox_scene.colony, {2, 6});
  Pawn& tox_target = tox_scene.spawn_pawn("Pirate", tox_scene.pirates, {4, 6});
  tox_scene.world.stats = &stats;
  tox_scene.map->gas_grid().add_gas({3, 6}, GasType::ToxGas, 255);
  CHECK_EQ(hit_report_for(tox_scene.world, tox_shooter, LocalTarget(&tox_target), verb, nullptr, 10.0f, 0.0f)
               .factor_from_covering_gas,
           1.0f);
}
