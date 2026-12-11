// Verse.GenExplosion, Verse.Explosion and DamageWorker's explosion members:
// the cells an explosion hits, the order and ticks it affects them on, the
// damage it deals to pawns, items and buildings, and the things it touches once.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/terrain_grid.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

combat::ExplosionParams blast(const Scene& scene, const char* damage, Cell center, float radius, int amount = -1) {
  combat::ExplosionParams params;
  params.center = center;
  params.radius = radius;
  params.dam_type = &scene.pack->get<DamageDef>(damage);
  params.dam_amount = amount;
  return params;
}

std::size_t count_of(const std::vector<Cell>& cells, Cell c) {
  return static_cast<std::size_t>(std::ranges::count(cells, c));
}

// The radial pattern's first count cells around a centre, in pattern order.
std::vector<Cell> radial(Cell center, int count) {
  std::vector<Cell> cells;
  for (int i = 0; i < count; ++i) cells.push_back(center + gen_radial::radial_pattern()[static_cast<std::size_t>(i)]);
  return cells;
}

// A spawned 30-year-old mechanoid of the kind's race.
Pawn& spawn_mech(Scene& scene, const char* kind_name, Cell cell) {
  const PawnKindDef& kind = scene.pack->get<PawnKindDef>(kind_name);
  Pawn& pawn = *as_pawn(make_thing(scene.world, kind.race));
  pawn.kind_def = &kind;
  pawn.faction = scene.pirates->id;
  pawn.age_biological_ticks = static_cast<std::int64_t>(30.0 * ticks::kPerYear);
  spawn(scene.world, pawn, cell);
  return pawn;
}

}  // namespace

TEST_CASE("ExplosionCellsToHit on open ground is the radial pattern within the radius") {
  Scene scene;
  // GenRadial.NumCellsInRadius(1.9): the centre, the four cells at 1 and the
  // four at sqrt 2 (the next ring, at 2, lies outside); the centre sees all.
  const std::vector<Cell> frag = combat::explosion_cells_to_hit(scene.world, {10, 10}, 1.9f);
  CHECK(frag == radial({10, 10}, 9));
  // 2.9 adds the rings at 2, sqrt 5 and sqrt 8: 1 + 4 + 4 + 4 + 8 + 4 = 25.
  const std::vector<Cell> wide = combat::explosion_cells_to_hit(scene.world, {10, 10}, 2.9f);
  CHECK(wide == radial({10, 10}, 25));
  // Cells off the map are left out: at the corner only the in-bounds quarter
  // of the 1.9 pattern stays (the centre, two cardinals, one diagonal).
  CHECK_EQ(combat::explosion_cells_to_hit(scene.world, {0, 0}, 1.9f).size(), 4u);
}

TEST_CASE("ExplosionCellsToHit adds a wall hidden from the centre once, through the open cell next to it") {
  Scene scene;
  // Walls at (9,10), west of the centre (10,10), and (8,11). GenSight.LineOfSight
  // walks the cells between in x or z steps and, going west, steps z first on
  // a tie. The lines to (8,10), (8,11) and (8,9) first step x into (9,10), so
  // those cells are hidden; every other cell of the 25 within 2.9 is seen,
  // the wall at (9,10) too (a line's end is never checked): 22 open cells.
  // Of the open cells, (9,11) comes first in radial order (at sqrt 2) and is
  // walkable; its west neighbour (8,11) is within 2.9 (sqrt 5), not standable,
  // an edifice and not yet listed, so it joins the adjacent walls, once:
  // (8,12) meets it again later and skips it.
  scene.spawn_building("Wall", {9, 10}, "Steel");
  scene.spawn_building("Wall", {8, 11}, "Steel");
  const std::vector<Cell> cells = combat::explosion_cells_to_hit(scene.world, {10, 10}, 2.9f);
  CHECK_EQ(cells.size(), 23u);
  CHECK_EQ(count_of(cells, {9, 10}), 1u);
  CHECK_EQ(count_of(cells, {8, 11}), 1u);
  CHECK(cells.back() == Cell(8, 11));
  CHECK_EQ(count_of(cells, {8, 10}), 0u);
  CHECK_EQ(count_of(cells, {8, 9}), 0u);
  std::vector<Cell> open = radial({10, 10}, 25);
  std::erase_if(open, [](Cell c) { return c == Cell(8, 10) || c == Cell(8, 11) || c == Cell(8, 9); });
  CHECK(std::vector<Cell>(cells.begin(), cells.end() - 1) == open);
}

TEST_CASE("an explosion affects its cells on 1.5 ticks per cell of distance, nearest first, then ends") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& near = scene.spawn_human(scene.colony, {20, 15});
  Explosion& explosion = combat::do_explosion(scene.world, blast(scene, "Bomb", {10, 10}, 2.9f));
  // GenExplosion.DoExplosion: a negative amount takes Bomb's defaultDamage 50
  // and defaultArmorPenetration 0.1.
  CHECK_EQ(explosion.explosion.dam_amount, 50);
  CHECK_NEAR(explosion.explosion.armor_penetration, 0.1f, 1e-7f);
  CHECK_EQ(explosion.explosion.start_tick, 100);
  // Explosion.StartExplosion's Notify_Explosion reaches the pawns its walk
  // of 25 regions lists: here, on the 30 x 20 open map, all six regions.
  CHECK(scene.listener.explosion_notified_pawns == std::vector<ThingId>{near.id});

  // GetCellAffectTick = 100 + (int)(distance * 1.5): 100 at the centre, 101
  // at 1, 102 at sqrt 2 (2.12), 103 at 2 and sqrt 5 (3.35), 104 at sqrt 8
  // (4.24). The list is sorted latest first, so Tick takes the earliest
  // from the back.
  const std::vector<Cell>& cells = explosion.explosion.cells_to_affect;
  REQUIRE(cells.size() == 25u);
  CHECK(cells.back() == Cell(10, 10));
  for (std::size_t i = 1; i < cells.size(); ++i) {
    CHECK(combat::cell_affect_tick(explosion, cells[i - 1]) >= combat::cell_affect_tick(explosion, cells[i]));
  }
  CHECK_EQ(combat::cell_affect_tick(explosion, {11, 11}), 102);
  CHECK_EQ(combat::cell_affect_tick(explosion, {12, 11}), 103);
  CHECK_EQ(combat::cell_affect_tick(explosion, {12, 12}), 104);

  // The explosion joins the tick list on the next tick, 101: the centre and
  // the four cells at 1 go then, the diagonals at 102, the twelve cells of
  // the next two rings at 103 and the last four at 104, when it is destroyed.
  // Each cell reaches the listener as it is affected, in that order.
  const std::vector<Cell> order(cells.rbegin(), cells.rend());
  const std::size_t remaining[] = {20, 16, 4, 0};
  for (std::size_t step = 0; step < 4; ++step) {
    scene.tick_world();
    CHECK_EQ(cells.size(), remaining[step]);
    CHECK_EQ(explosion.destroyed, step == 3);
    CHECK_EQ(scene.listener.explosion_cells.size(), 25u - remaining[step]);
  }
  REQUIRE(scene.listener.explosion_cells.size() == 25u);
  for (std::size_t i = 0; i < order.size(); ++i) {
    CHECK_EQ(scene.listener.explosion_cells[i].first, explosion.id);
    CHECK(scene.listener.explosion_cells[i].second == order[i]);
  }
}

TEST_CASE("damage falloff lerps the amount toward a fifth at the radius and rounds it at random") {
  Scene scene;
  scene.world.set_tick(100);
  Thing& wood = scene.make("WoodLog");
  wood.stack_count = 75;
  spawn(scene.world, wood, {12, 10});
  const int start = wood.hit_points;
  REQUIRE(start > 23);
  combat::ExplosionParams params = blast(scene, "Bomb", {10, 10}, 2.9f);
  params.damage_falloff = true;
  Explosion& explosion = combat::do_explosion(scene.world, params);
  // At distance 2 of 2.9: Lerp(50, 10, 2 / 2.9) = 22.41, RoundRandom to 22 or
  // 23 by the first draw of the explosion's stream on tick 103, the wood the
  // only thing it reaches. An item takes the whole amount (no building factor).
  const float lerp = mathf::lerp(50.0f, 10.0f, 2.0f / 2.9f);
  CHECK_NEAR(lerp, 22.413794f, 1e-5f);
  Rand preview(scene.world.seed(), RngStreamKey{103, static_cast<std::uint32_t>(explosion.id),
                                                combat::rng::kExplosion, 0});
  const int expected = std::max(preview.round_random(lerp), 1);
  CHECK(expected == 22 || expected == 23);
  // GetArmorPenetrationAt follows the same lerp from 0.1.
  CHECK_NEAR(combat::armor_penetration_at(explosion, {12, 10}), mathf::lerp(0.1f, 0.02f, 2.0f / 2.9f), 1e-7f);
  scene.tick_world(3);
  CHECK_EQ(wood.hit_points, start - expected);
  // Without falloff every cell takes the full amount.
  Rand unused(scene.world.seed(), RngStreamKey{});
  explosion.explosion.damage_falloff = false;
  CHECK_EQ(combat::damage_amount_at(explosion, {12, 10}, unused), 50);
}

TEST_CASE("a bomb hits an impassable wall four times and passable sandbags twice") {
  Scene scene;
  scene.world.set_tick(100);
  Building& wall = scene.spawn_building("Wall", {11, 10}, "Steel");
  Building& sandbags = scene.spawn_building("Sandbags", {9, 10}, "Steel");
  const int wall_start = wall.hit_points;
  const int sandbags_start = sandbags.hit_points;
  REQUIRE(wall_start > 160);
  REQUIRE(sandbags_start > 40);
  combat::do_explosion(scene.world, blast(scene, "Bomb", {10, 10}, 1.9f, 20));
  scene.tick_world();
  // Thing.TakeDamage first applies the Wall def's damageMultipliers (Bomb 2):
  // RoundToInt(20 * 2) = 40; then DamageWorker.Apply on a building: 40 *
  // buildingDamageFactor 1 * Bomb's buildingDamageFactorImpassable 4 = 160.
  // The sandbags (PassThroughOnly, no multiplier) take 20 * 1 *
  // buildingDamageFactorPassable 2 = 40. A full-strength frag (50) takes a
  // steel wall's 300 at once: 50 * 2 * 4 = 400.
  CHECK_EQ(wall.hit_points, wall_start - 160);
  CHECK_EQ(sandbags.hit_points, sandbags_start - 40);
}

TEST_CASE("a bomb damages exposed conduit and leaves attack-immune hidden conduit intact") {
  Scene scene;
  Building& exposed = scene.spawn_building("PowerConduit", {10, 10});
  Building& hidden = scene.spawn_building("HiddenConduit", {11, 10});
  const int exposed_hp = exposed.hit_points;
  const int hidden_hp = hidden.hit_points;
  combat::do_explosion(scene.world, blast(scene, "Bomb", {10, 10}, 1.9f, 10));
  scene.tick_world(4);
  CHECK(exposed.hit_points < exposed_hp || exposed.destroyed);
  // Stock HiddenConduit uses Building.PreApplyDamage's attack-immunity flag.
  CHECK_EQ(hidden.hit_points, hidden_hp);
  CHECK(!hidden.destroyed);
}
TEST_CASE("a pawn the blast reaches twice, in two cells, is damaged once") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& pawn = scene.spawn_human(scene.colony, {11, 10});
  Explosion& explosion = combat::do_explosion(scene.world, blast(scene, "Bomb", {10, 10}, 2.9f, 5));
  // Tick 101 affects (11,10): the pawn is wounded and staggers 95 ticks
  // (DamageWorker.ExplosionDamageThing, StaggerDurationFactor 1).
  scene.tick_world();
  const std::size_t hediffs = pawn.health.hediffs.size();
  CHECK(hediffs > 0u);
  CHECK_EQ(pawn.combat.stagger_ticks_left, 95);
  // It steps to (12,10), affected on tick 103: Explosion.damagedThings keeps
  // it from a second hit.
  set_position(pawn, {12, 10});
  scene.tick_world(2);
  CHECK_EQ(pawn.health.hediffs.size(), hediffs);
  CHECK_EQ(std::ranges::count(explosion.explosion.damaged_things, static_cast<Thing*>(&pawn)), 1);
}

TEST_CASE("a bomb puts out a fire in its cells; a flame blast does not") {
  Scene scene;
  scene.world.set_tick(100);
  scene.set_terrain(CellRect::single_cell({11, 10}), "StrawMatting");
  scene.set_terrain(CellRect::single_cell({21, 10}), "StrawMatting");
  REQUIRE(combat::try_start_fire_in(scene.world, {11, 10}, 0.5f, nullptr));
  REQUIRE(combat::try_start_fire_in(scene.world, {21, 10}, 0.5f, nullptr));
  const std::vector<Fire*> fires = scene.spawned<Fire>(ThingKind::Fire);
  REQUIRE(fires.size() == 2u);
  // DamageWorker.ExplosionDamageThing destroys a Fire hit by Bomb before any
  // damage; a Flame blast's damage does nothing to a fire (it has no hit
  // points), and the cell already burns, so no second fire starts.
  combat::do_explosion(scene.world, blast(scene, "Bomb", {10, 10}, 1.9f));
  combat::do_explosion(scene.world, blast(scene, "Flame", {20, 10}, 1.9f));
  scene.tick_world();
  CHECK(fires[0]->destroyed);
  CHECK(!fires[1]->destroyed);
  CHECK_EQ(fires[1]->fire.fire_size, 0.5f);
}

TEST_CASE("an EMP blast pops a shield belt, which resets 3200 ticks later, and stuns a mechanoid") {
  Scene scene;
  scene.world.set_tick(100);
  Pawn& human = scene.spawn_human(scene.colony, {12, 10});
  Thing& belt = scene.make("Apparel_ShieldBelt");
  human.apparel.push_back(&belt);
  belt.holder = &human;
  for (int i = 0; i < 60; ++i) combat::gear_tick(scene.world, human);
  REQUIRE(human.combat.shield.has_value());
  // EnergyShieldRechargeRate 0.13 per second, 60 ticks of 0.13 / 60.
  CHECK_NEAR(human.combat.shield->energy, 0.13f, 1e-5f);
  Pawn& mech = spawn_mech(scene, "Mech_Lancer", {10, 12});

  // EMP grenade: radius 3.5, EMP's defaultDamage 50; both pawns stand at
  // distance 2, affected on tick 103.
  combat::do_explosion(scene.world, blast(scene, "EMP", {10, 10}, 3.5f));
  scene.tick_world(3);
  // CompShield.PostPreApplyDamage: EMP empties the belt and breaks it
  // (ticksToReset = startingTicksToReset 3200) without absorbing the damage;
  // EMP does not stun flesh (StunHandler.CanBeStunnedByDamage).
  CHECK_EQ(human.combat.shield->energy, 0.0f);
  CHECK_EQ(human.combat.shield->ticks_to_reset, 3200);
  CHECK_EQ(human.combat.stunner.stun_ticks_left, 0);
  // StunHandler.Notify_DamageApplied: 50 * 30 ticks, times 1 - EMPResistance,
  // which a lancer leaves at the stat's default 0: 1500 ticks.
  CHECK_EQ(scene.stat(mech, "EMPResistance"), 0.0f);
  CHECK_EQ(mech.combat.stunner.stun_ticks_left, 1500);
  CHECK(mech.combat.stunner.stun_from_emp);

  // CompShield.CompTick while resetting counts ticksToReset down and resets
  // at 0 with energyOnReset 0.2.
  for (int i = 0; i < 3199; ++i) combat::gear_tick(scene.world, human);
  CHECK_EQ(human.combat.shield->ticks_to_reset, 1);
  CHECK_EQ(human.combat.shield->energy, 0.0f);
  combat::gear_tick(scene.world, human);
  CHECK_EQ(human.combat.shield->ticks_to_reset, -1);
  CHECK_NEAR(human.combat.shield->energy, 0.2f, 1e-7f);
}

TEST_CASE("a blast centred in a wall reaches only what the cell facing its flight sees") {
  Scene scene;
  scene.world.set_tick(100);
  for (int z = 5; z <= 15; ++z) scene.spawn_building("Wall", {10, z}, "Steel");
  // GenExplosion.CalculateNeededLOSToCells for a centre that cannot be seen
  // over: a flight heading east (Vector3Utility.AngleToFlat 0, below 90)
  // takes the west and north neighbours; only the west one (9,10) is open.
  combat::ExplosionParams params = blast(scene, "Bomb", {10, 10}, 1.9f);
  params.direction = 0.0f;
  Explosion& explosion = combat::do_explosion(scene.world, params);
  CHECK(explosion.explosion.need_los_to_cell1 == Cell(9, 10));
  CHECK(!explosion.explosion.need_los_to_cell2.has_value());
  // Of the nine cells, the centre sees the walls above and below it, the
  // east side and the west neighbour (the west diagonals sit behind the
  // walls on a z-first line); the west neighbour sees only itself and the
  // centre. No walkable open cell borders an unlisted wall. Sorted latest
  // first: (9,10) on tick 101, then the centre.
  const std::vector<Cell> expected{Cell(9, 10), Cell(10, 10)};
  CHECK(explosion.explosion.cells_to_affect == expected);
}

TEST_CASE("applyDamageToExplosionCellsNeighbors adds the walkable cells' neighbours as damage-only cells") {
  Scene scene;
  scene.world.set_tick(100);
  combat::ExplosionParams params = blast(scene, "Bomb", {10, 10}, 1.1f);
  params.apply_damage_to_explosion_cells_neighbors = true;
  Explosion& explosion = combat::do_explosion(scene.world, params);
  // Explosion.AddCellsNeighbors: the 5 cells of radius 1.1 and every new
  // GenAdj.AdjacentCells neighbour of each: the 5 by 5 square less its
  // corners, 21 cells, the 16 added ones marked for damage only (no spawns
  // or gas there).
  CHECK_EQ(explosion.explosion.cells_to_affect.size(), 21u);
  CHECK_EQ(explosion.explosion.added_cells_affected_only_by_damage.size(), 16u);
  for (const Cell c : CellRect::centered_on({10, 10}, 2)) {
    const bool corner = std::abs(c.x - 10) == 2 && std::abs(c.z - 10) == 2;
    CHECK_EQ(count_of(explosion.explosion.cells_to_affect, c), corner ? 0u : 1u);
  }
  CHECK_EQ(count_of(explosion.explosion.added_cells_affected_only_by_damage, {10, 10}), 0u);
  CHECK_EQ(count_of(explosion.explosion.added_cells_affected_only_by_damage, {11, 11}), 1u);
}

TEST_CASE("Explosion.StartExplosion notifies the things listed in the 25 regions a walk from the centre reaches") {
  // A strip of 32 sections, each one region, one row of them: the walk from
  // section 0 processes sections 0 to 24 in order.
  Scene scene({12 * 32, 12});
  Pawn& near = scene.spawn_human(scene.colony, {5, 5});
  // On the section line x = 12: listed in the regions of x 0..11 (it can be
  // touched from there) and 12..23, so told twice.
  Pawn& border = scene.spawn_human(scene.colony, {12, 5});
  Pawn& last = scene.spawn_human(scene.pirates, {12 * 24 + 5, 5});
  Pawn& beyond = scene.spawn_human(scene.pirates, {12 * 25 + 5, 5});
  combat::do_explosion(scene.world, blast(scene, "Bomb", {5, 6}, 1.9f));
  // Each region's list from its last thing to its first: the first region
  // lists near, then border (added as the second region was made); the second
  // lists border; the 25th lists last; beyond's region is the 26th.
  CHECK(scene.listener.explosion_notified_pawns == (std::vector<ThingId>{border.id, near.id, border.id, last.id}));
  CHECK(std::ranges::find(scene.listener.explosion_notified_pawns, beyond.id) ==
        scene.listener.explosion_notified_pawns.end());
}

TEST_CASE("GenExplosion warns the pawns in the exploder's room that see it, and those in no room or a doorway") {
  // Two rooms of steel walls joined by an open door at (10, 10): the west
  // room x 6..9, the east room x 11..14, z 7..13. A frag grenade lies at
  // (7, 10); the warning reaches the cells within 4.5 of it.
  Scene scene({30, 20});
  for (int x = 5; x <= 15; ++x) {
    for (int z = 6; z <= 14; ++z) {
      if ((x == 5 || x == 15 || z == 6 || z == 14 || x == 10) && Cell(x, z) != Cell(10, 10)) {
        scene.spawn_building("Wall", {x, z}, "Steel");
      }
    }
  }
  Building& door = scene.spawn_building("Door", {10, 10}, "Steel");
  door.door->open = true;
  door.door->hold_open = true;
  Pawn& same_room = scene.spawn_human(scene.colony, {9, 12});
  Pawn& in_doorway = scene.spawn_human(scene.colony, {10, 10});
  Pawn& other_room = scene.spawn_human(scene.colony, {11, 10});
  Thing& grenade = scene.make("Proj_GrenadeFrag");
  spawn(scene.world, grenade, {7, 10});
  combat::notify_nearby_pawns_of_dangerous_explosive(scene.world, grenade, scene.pack->get<DamageDef>("Bomb"));
  // The pawn in the west room sees the grenade and shares its room; the pawn
  // in the doorway stands in a one-cell room; the pawn in the east room sees
  // the grenade through the open door but is in another room.
  const std::vector<std::pair<ThingId, ThingId>> warned{{same_room.id, grenade.id}, {in_doorway.id, grenade.id}};
  std::vector<std::pair<ThingId, ThingId>> got = scene.listener.exploder_warnings;
  std::ranges::sort(got);
  CHECK(got == warned);
  CHECK(std::ranges::find(got, std::pair<ThingId, ThingId>{other_room.id, grenade.id}) == got.end());
}

TEST_CASE("Bomb collapses bridges at their terrain threshold and kills buildings on them") {
  Scene scene;
  const Cell cell{6, 6};
  auto& terrain = scene.map->terrain_grid();
  terrain.set_terrain(cell, &scene.pack->get<TerrainDef>("WaterDeep"));
  const auto* bridge = &scene.pack->get<TerrainDef>("Bridge");
  terrain.set_foundation(cell, bridge);
  Building& stool = scene.spawn_building("Stool", cell, "Steel");
  Explosion& small = combat::do_explosion(scene.world, blast(scene, "Bomb", cell, 0.9f, 34));
  combat::explosion_tick(scene.world, small);
  CHECK(terrain.foundation_at(cell) == bridge);
  REQUIRE(!stool.destroyed);
  stool.hit_points = 1000;
  Explosion& large = combat::do_explosion(scene.world, blast(scene, "Bomb", cell, 0.9f, 35));
  combat::explosion_tick(scene.world, large);
  CHECK(stool.destroyed);
  CHECK(terrain.foundation_at(cell) == nullptr);
  CHECK_EQ(terrain.terrain_at(cell)->def_name, "WaterDeep");
}
