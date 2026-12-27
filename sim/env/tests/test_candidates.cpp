// Candidate cells (DESIGN.md "Candidate cells"; SIM-BUILD-PLAYBOOK Override
// 3.4): each of the twelve generators proposes at least one cell on a map
// built for it, with the features that make it what it is; every row is a
// standable cell the pawn reaches, row 0 its current cell; generation is
// deterministic.

#include <algorithm>
#include <vector>

#include "ce_env_fixture.hpp"
#include "env_fixture.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/env/rng_purposes.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/path_finder.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

std::vector<const Candidate*> rows_of(const std::vector<Candidate>& candidates, Generator generator) {
  std::vector<const Candidate*> out;
  for (const Candidate& candidate : candidates) {
    if ((candidate.generators & generator_bit(generator)) != 0) out.push_back(&candidate);
  }
  return out;
}

// Row 0 is the pawn's cell; every row a distinct standable cell the flood
// reached, with its travel ticks.
void check_rows(const Scene& scene, const Pawn& pawn) {
  const std::vector<Candidate>& candidates = scene.builder.candidates();
  REQUIRE(!candidates.empty());
  CHECK(candidates.size() <= static_cast<std::size_t>(kMaxCandidates));
  CHECK_EQ(candidates.front().cell, pawn.position);
  CHECK_EQ(candidates.front().generator, Generator::Current);
  CHECK_EQ(candidates.front().travel_ticks, 0);
  for (std::size_t i = 0; i < candidates.size(); ++i) {
    const Candidate& candidate = candidates[i];
    CHECK(gen_grid::standable(candidate.cell, *scene.map));
    CHECK(scene.builder.context().travel_ticks(candidate.cell) >= 0);
    CHECK_EQ(candidate.travel_ticks, scene.builder.context().travel_ticks(candidate.cell));
    CHECK((candidate.generators & generator_bit(candidate.generator)) != 0);
    for (std::size_t j = 0; j < i; ++j) CHECK(candidates[j].cell != candidate.cell);
    CHECK(scene.row_valid("candidate", static_cast<int>(i)));
  }
  CHECK_EQ(scene.valid_rows("candidate"), static_cast<int>(candidates.size()));
}

}  // namespace

TEST_CASE("candidates: cover, firing line, kite, retreat, objective and random on an open map with cover") {
  Scene scene({40, 30});
  Pawn& me = scene.spawn_human(scene.colony, {10, 15});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& enemy = scene.spawn_human(scene.pirates, {30, 15});
  scene.equip(enemy, "Gun_Autopistol");
  scene.spawn_building("Sandbags", {13, 15}, "Cloth");
  scene.spawn_building("Sandbags", {13, 16}, "Cloth");
  scene.spawn_building("Sandbags", {13, 14}, "Cloth");
  EpisodeView episode = skirmish({&me}, {&enemy});
  episode.teams[0].objectives = {Cell(35, 25)};
  scene.observe(episode, me);
  check_rows(scene, me);
  const std::vector<Candidate>& candidates = scene.builder.candidates();
  const Candidate& here = candidates.front();

  // Cover: a cell behind the sandbags, which stop part of the enemy's shots.
  const auto cover = rows_of(candidates, Generator::Cover);
  REQUIRE(!cover.empty());
  CHECK(cover.front()->cover > here.cover);
  CHECK_EQ(cover.front()->cell.x, 12);
  CHECK(cover.front()->enemy_los >= 1);

  // Firing line: the enemy in the rifle's 30.9 range and in sight.
  const auto firing = rows_of(candidates, Generator::FiringLine);
  REQUIRE(!firing.empty());
  CHECK(firing.front()->my_hit_chance > 0.0f);
  CHECK(firing.front()->nearest_enemy_distance <= 30.9f);

  // Kite: inside the rifle's 30.9 and outside the autopistol's 25.9.
  const auto kite = rows_of(candidates, Generator::Kite);
  REQUIRE(!kite.empty());
  CHECK(kite.front()->range_advantage);
  CHECK(kite.front()->nearest_enemy_distance > 25.9f);
  CHECK(kite.front()->nearest_enemy_distance <= 30.9f);
  CHECK(kite.front()->my_hit_chance > 0.0f);
  CHECK_EQ(kite.front()->their_hit_chance, 0.0f);

  // Retreat: farther from the enemy than the pawn stands.
  const auto retreat = rows_of(candidates, Generator::Retreat);
  REQUIRE(!retreat.empty());
  CHECK(retreat.front()->nearest_enemy_distance > here.nearest_enemy_distance);

  // Objective: nearer the team's objective.
  const auto objective = rows_of(candidates, Generator::Objective);
  REQUIRE(objective.size() >= 2u);
  CHECK(objective.front()->objective_distance < here.objective_distance);
  CHECK(objective[1]->objective_distance < here.objective_distance);

  // Random: drawn from the env's own stream.
  CHECK(!rows_of(candidates, Generator::Random).empty());
}

TEST_CASE("candidates: peek cells see no enemy and step into a firing line, also behind an owned door") {
  Scene scene({30, 20});
  // A granite wall along x = 10 with a colony door at z = 10; the colonist
  // waits south-west of the door, the pirate east of the wall.
  Building* door = nullptr;
  for (int z = 0; z < 20; ++z) {
    if (z == 10) {
      door = &scene.spawn_building("Door", {10, z}, "Steel");
      door->faction = scene.colony->id;
    } else {
      scene.spawn_building("Wall", {10, z}, "BlocksGranite");
    }
  }
  Pawn& me = scene.spawn_human(scene.colony, {6, 6});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& enemy = scene.spawn_human(scene.pirates, {20, 10});
  scene.equip(enemy, "Gun_AssaultRifle");
  const EpisodeView episode = skirmish({&me}, {&enemy});
  scene.observe(episode, me);
  check_rows(scene, me);

  const auto peek = rows_of(scene.builder.candidates(), Generator::Peek);
  REQUIRE(!peek.empty());
  bool behind_door = false;
  for (const Candidate* candidate : peek) {
    CHECK_EQ(candidate->enemy_los, 0);
    CHECK_EQ(candidate->my_hit_chance, 0.0f);
    behind_door |= candidate->adjacent_to_friendly_door;
  }
  // The only way to see the pirate is through the colony's own door: the cell
  // west of it, which the closed door hides.
  CHECK(behind_door);
  CHECK(std::ranges::any_of(peek, [](const Candidate* c) { return c->cell == Cell(9, 10); }));
  // The pirate cannot open the colony's door: the same cell is beside a
  // hostile door for it.
  scene.observe(episode, enemy);
  CHECK(std::ranges::none_of(scene.builder.candidates(), [](const Candidate& c) { return c.adjacent_to_friendly_door; }));
}

TEST_CASE("candidates: support cells sit within 5 cells behind a melee teammate, out of its intercept range") {
  Scene scene({40, 20});
  Pawn& me = scene.spawn_human(scene.colony, {12, 10});
  scene.equip(me, "Gun_AssaultRifle");
  // An unarmed teammate in melee with the pirate.
  Pawn& brawler = scene.spawn_human(scene.colony, {19, 10});
  Pawn& enemy = scene.spawn_human(scene.pirates, {20, 10});
  scene.equip(enemy, "Gun_Autopistol");
  const EpisodeView episode = skirmish({&me, &brawler}, {&enemy});
  scene.observe(episode, me);
  check_rows(scene, me);
  const auto support = rows_of(scene.builder.candidates(), Generator::Support);
  REQUIRE(!support.empty());
  for (const Candidate* candidate : support) {
    CHECK(candidate->friendly_fire_free);
    // VerbUtility.InterceptChanceFactorFromDistance from the cell's centre to
    // the brawler's cell is 0 within 5 cells.
    CHECK_EQ(combat::intercept_chance_factor_from_distance(candidate->cell.to_vector3_shifted(), brawler.position), 0.0f);
    CHECK(candidate->cell.distance_to_squared(enemy.position) > brawler.position.distance_to_squared(enemy.position));
    CHECK(shoot_lean::cell_can_see_cell(enemy.position, candidate->cell, *scene.map));
  }
}

TEST_CASE("candidates: CE reports a teammate in a close shot while vanilla allows firing over them") {
  for (bool ce : {false, true}) {
    for (bool in_line : {false, true}) {
      Scene scene({30, 20}, 7, ce ? ce_pack() : world_test::vanilla_pack());
      Pawn& shooter = scene.spawn_human(scene.colony, {12, 10});
      scene.equip(shooter, "Gun_Revolver");
      Pawn& ally = scene.spawn_human(scene.colony, {11, in_line ? 10 : 11});
      Pawn& enemy = scene.spawn_human(scene.pirates, {10, 10});
      const auto& schema = ce ? ObservationSchema::v3_ce() : ObservationSchema::v2();
      Buffers output(schema);
      scene.builder.build(scene.world, skirmish({&shooter, &ally}, {&enemy}), shooter, output.view(), nullptr, &schema);
      const auto& enemies = schema.family("enemy");
      const auto warning = enemies.feature_offset + enemies.field("ally_in_line_of_fire").offset;
      const bool at_risk = ce && in_line;
      CHECK_EQ(output.features[static_cast<std::size_t>(warning)], at_risk ? 1.0f : 0.0f);
      REQUIRE(!scene.builder.candidates().empty());
      const auto& current = scene.builder.candidates().front();
      CHECK_EQ(current.friendly_fire_free, !at_risk);
      if (ce) {
        const auto support = rows_of(scene.builder.candidates(), Generator::Support);
        REQUIRE(!support.empty());
        for (const Candidate* candidate : support) {
          const auto line = gen_sight::points_on_line_of_sight(candidate->cell, enemy.position);
          CHECK(std::ranges::find(line, ally.position) == line.end());
        }
      }
    }
  }
}

TEST_CASE("candidates: crossfire cells widen the angle on the enemy a teammate attacks") {
  Scene scene({40, 30});
  Pawn& me = scene.spawn_human(scene.colony, {12, 12});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& mate = scene.spawn_human(scene.colony, {10, 15});
  scene.equip(mate, "Gun_AssaultRifle");
  Pawn& enemy = scene.spawn_human(scene.pirates, {22, 15});
  scene.equip(enemy, "Gun_AssaultRifle");
  mate.ai.intent = PawnIntent{IntentKind::Attack, LocalTarget(&enemy), {}};
  const EpisodeView episode = skirmish({&me, &mate}, {&enemy});
  scene.observe(episode, me);
  check_rows(scene, me);
  const auto crossfire = rows_of(scene.builder.candidates(), Generator::Crossfire);
  REQUIRE(!crossfire.empty());
  // The teammate fires from due west (270 degrees from the enemy); the best
  // reachable cell within 12 of the pawn opens at least a right angle.
  CHECK(crossfire.front()->crossfire_angle >= 60.0f);
  CHECK(crossfire.front()->my_hit_chance > 0.0f);
  CHECK(crossfire.front()->crossfire_angle >= scene.builder.candidates().front().crossfire_angle);
  // The enemy row counts the teammate aiming at it.
  CHECK_NEAR(scene.feature("enemy", 0, "teammates_targeting"), 0.25f, 1e-6f);
}

TEST_CASE("candidates: guard cells stand beside a VIP teammate") {
  Scene scene({40, 30});
  Pawn& me = scene.spawn_human(scene.colony, {10, 10});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& vip = scene.spawn_human(scene.colony, {15, 14});
  Pawn& enemy = scene.spawn_human(scene.pirates, {32, 14});
  scene.equip(enemy, "Gun_AssaultRifle");
  EpisodeView episode = skirmish({&me, &vip}, {&enemy});
  episode.teams[0].participants[1].vip_value = 2.0f;
  scene.observe(episode, me);
  check_rows(scene, me);
  const auto guard = rows_of(scene.builder.candidates(), Generator::Guard);
  REQUIRE(!guard.empty());
  for (const Candidate* candidate : guard) {
    CHECK(candidate->nearest_vip_distance >= 0.0f);
    CHECK(candidate->nearest_vip_distance <= 2.0f);
  }
  // Toward the threat: east of the VIP.
  CHECK(guard.front()->cell.x > vip.position.x);
  // The teammate row carries the VIP value.
  CHECK_NEAR(scene.feature("teammate", 0, "vip_value"), 2.0f, 1e-6f);
}

TEST_CASE("candidates: breach and anti-turret cells around a killbox") {
  Scene scene(arena_plan(scenario::ArenaGenerator::Killbox, 60, 3), 3);
  const Cell weak = scene.layout.features.breach_points.front();
  Pawn& raider = scene.spawn_human(scene.pirates, weak + Cell(0, 3));
  scene.equip(raider, "Gun_AssaultRifle");
  Pawn& colonist = scene.spawn_human(scene.colony, scene.layout.features.firing_line.front());
  scene.equip(colonist, "Gun_AssaultRifle");
  scene.finish();
  EpisodeView episode;
  episode.teams.push_back(team_of("raiders", TeamRole::Attacker, Seat::Raider, {&raider}));
  episode.teams.push_back(team_of("colony", TeamRole::Defender, Seat::Colonist, {&colonist}));
  episode.teams[0].objectives = {scene.layout.colony_center};
  scene.observe(episode, raider);
  check_rows(scene, raider);
  const auto breach = rows_of(scene.builder.candidates(), Generator::Breach);
  REQUIRE(!breach.empty());
  // Beside the wooden flank wall the raider's path to the colony meets first.
  CHECK(std::ranges::any_of(breach, [](const Candidate* c) { return c->adjacent_to_breach; }));

  // The colonist on the firing line stands in its own turrets' arcs.
  scene.observe(episode, colonist);
  CHECK(std::ranges::any_of(scene.builder.candidates(), [](const Candidate& c) { return c.in_friendly_turret_arc; }));
  CHECK(std::ranges::none_of(scene.builder.candidates(), [](const Candidate& c) { return c.in_hostile_turret_arc; }));
}

TEST_CASE("candidates: the allowed area bounds every proposed cell") {
  Scene scene({40, 30});
  Pawn& me = scene.spawn_human(scene.colony, {10, 15});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& enemy = scene.spawn_human(scene.pirates, {30, 15});
  scene.equip(enemy, "Gun_AssaultRifle");
  EpisodeView episode = skirmish({&me}, {&enemy});
  episode.teams[0].participants[0].allowed_area = AllowedArea{Cell(10, 15), 3.0f};
  scene.observe(episode, me);
  check_rows(scene, me);
  REQUIRE(scene.builder.candidates().size() > 1u);
  for (const Candidate& candidate : scene.builder.candidates()) CHECK(candidate.cell.in_hor_dist_of(Cell(10, 15), 3.0f));
  // A melee attack on the enemy far outside the area is masked; the shot is not.
  CHECK_EQ(scene.builder.mask().attack[attack_option(0, kVerbSlotMelee)], 0);
  CHECK_EQ(scene.builder.mask().attack[attack_option(0, kVerbSlotPrimary)], 1);
}

TEST_CASE("candidates: travel ticks of a straight path equal the path finder's cost") {
  Scene scene({40, 30});
  Pawn& me = scene.spawn_human(scene.colony, {10, 15});
  Pawn& enemy = scene.spawn_human(scene.pirates, {30, 15});
  EpisodeView episode = skirmish({&me}, {&enemy});
  scene.observe(episode, me);
  const TraverseParms parms = TraverseParms::for_pawn(scene.world, me);
  for (const Candidate& candidate : scene.builder.candidates()) {
    if (candidate.cell == me.position) continue;
    const auto path = find_path_now(*scene.map, me.position, candidate.cell, PathEndMode::OnCell, parms);
    REQUIRE(path.has_value());
    // The open soil map: A-star's octile heuristic never overestimates, so its
    // path is a cheapest one.
    CHECK_EQ(candidate.travel_ticks, static_cast<int>(path->total_cost));
  }
}

TEST_CASE("candidates: generation is deterministic and the tier caps the rows") {
  const auto build = [](int max_candidates, std::vector<Candidate>& out, std::vector<float>& features) {
    Scene scene({40, 30}, 21);
    Pawn& me = scene.spawn_human(scene.colony, {10, 15});
    scene.equip(me, "Gun_AssaultRifle");
    Pawn& mate = scene.spawn_human(scene.colony, {12, 18});
    scene.equip(mate, "Gun_Autopistol");
    Pawn& enemy = scene.spawn_human(scene.pirates, {28, 14});
    scene.equip(enemy, "Gun_AssaultRifle");
    scene.spawn_building("Sandbags", {14, 15}, "Cloth");
    scene.world.set_tick(345);
    EpisodeView episode = skirmish({&me, &mate}, {&enemy});
    episode.teams[0].tier.max_candidates = max_candidates;
    scene.observe(episode, me);
    out = scene.builder.candidates();
    features = scene.buffers.features;
  };
  std::vector<Candidate> first;
  std::vector<Candidate> second;
  std::vector<float> first_features;
  std::vector<float> second_features;
  build(kMaxCandidates, first, first_features);
  build(kMaxCandidates, second, second_features);
  REQUIRE(first.size() == second.size());
  for (std::size_t i = 0; i < first.size(); ++i) {
    CHECK_EQ(first[i].cell, second[i].cell);
    CHECK_EQ(first[i].generators, second[i].generators);
    CHECK_EQ(first[i].my_hit_chance, second[i].my_hit_chance);
  }
  CHECK(first_features == second_features);
  CHECK(first.size() > 12u);

  // Attention: three rows keep the current cell and the two first-ranked
  // generators' best cells, the same cells as the full list's rows 1 and 2.
  std::vector<Candidate> few;
  std::vector<float> few_features;
  build(3, few, few_features);
  REQUIRE(few.size() == 3u);
  CHECK_EQ(few[1].cell, first[1].cell);
  CHECK_EQ(few[2].cell, first[2].cell);
}
