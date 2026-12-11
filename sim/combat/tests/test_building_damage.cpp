// Thing.TakeDamage on buildings: DamageWorker.Apply's hit point loss, the kill
// at 0 hit points and the map updates of the despawn.

#include "combat_fixture.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/path_grid.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

struct BuildingListener : combat_test::CombatListener {
  int lord_building_damaged_count = 0;
  void lord_building_damaged(World&, Building&, const DamageInfo&) override { ++lord_building_damaged_count; }
};

DamageInfo bullet(const Scene& scene, float amount, Thing* instigator = nullptr) {
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>("Bullet");
  dinfo.amount = amount;
  dinfo.instigator = instigator;
  return dinfo;
}

}  // namespace

TEST_CASE("bullets wear sandbags down by the damage and destroy them at 0, clearing their cover") {
  Scene scene;
  BuildingListener listener;
  scene.world.listener = &listener;
  Building& sandbags = scene.spawn_building("Sandbags", {8, 8}, "Cloth");
  sandbags.faction = scene.colony->id;
  CHECK(scene.map->cover_grid()[Cell(8, 8)] == &sandbags);
  const float path_cost_with_sandbags = static_cast<float>(scene.map->pathing().normal().path_grid.cost(Cell(8, 8)));
  const int start = sandbags.hit_points;

  // Bullet's buildingDamageFactor and buildingDamageFactorPassable are 1 and
  // Sandbags are PassThroughOnly, so 11 damage takes RoundRandom(11) = 11
  // hit points. The colony's DamageWatcher counts it.
  const health::DamageResult first = combat::take_damage(scene.world, sandbags, bullet(scene, 11.0f));
  CHECK_EQ(first.total_damage_dealt, 11.0f);
  CHECK_EQ(sandbags.hit_points, start - 11);
  CHECK_EQ(scene.world.damage_taken_ever(), 11.0f);
  // A player building does not notify lords (Building.PreApplyDamage).
  CHECK_EQ(listener.lord_building_damaged_count, 0);

  // The last hit deals what is left and kills the building (Thing.Kill,
  // Destroy(KillFinalize)): it leaves the cover grid, the thing grid and the
  // path grid's cost at its cell.
  sandbags.hit_points = 5;
  const health::DamageResult last = combat::take_damage(scene.world, sandbags, bullet(scene, 11.0f));
  CHECK_EQ(last.total_damage_dealt, 5.0f);
  CHECK_EQ(sandbags.hit_points, 0);
  CHECK(sandbags.destroyed);
  CHECK(scene.map->cover_grid()[Cell(8, 8)] == nullptr);
  CHECK(scene.map->thing_grid().things_at(Cell(8, 8)).empty());
  CHECK(static_cast<float>(scene.map->pathing().normal().path_grid.cost(Cell(8, 8))) <
        path_cost_with_sandbags);
  CHECK(std::ranges::find(listener.events, "despawned " + std::to_string(sandbags.id)) != listener.events.end());
  // A destroyed thing takes no more damage.
  CHECK_EQ(combat::take_damage(scene.world, sandbags, bullet(scene, 11.0f)).total_damage_dealt, 0.0f);
}

TEST_CASE("a destroyed wall opens its cell to sight and paths; a destroyed door leaves the edifice grid") {
  Scene scene;
  BuildingListener listener;
  scene.world.listener = &listener;
  Building& wall = scene.spawn_building("Wall", {10, 8}, "Steel");
  wall.faction = scene.pirates->id;
  Building& door = scene.spawn_building("Door", {10, 12}, "Steel");
  CHECK(!gen_sight::line_of_sight({8, 8}, {12, 8}, *scene.map));
  CHECK(!scene.map->pathing().normal().path_grid.walkable(Cell(10, 8)));

  // A hostile faction's building tells that faction's lords
  // (Lord.Notify_BuildingDamaged through the listener).
  wall.hit_points = 11;
  combat::take_damage(scene.world, wall, bullet(scene, 11.0f));
  CHECK(wall.destroyed);
  CHECK_EQ(listener.lord_building_damaged_count, 1);
  CHECK(scene.map->edifice_grid()[Cell(10, 8)] == nullptr);
  CHECK(gen_sight::line_of_sight({8, 8}, {12, 8}, *scene.map));
  CHECK(scene.map->pathing().normal().path_grid.walkable(Cell(10, 8)));

  CHECK(scene.map->edifice_grid()[Cell(10, 12)] == &door);
  door.hit_points = 3;
  combat::take_damage(scene.world, door, bullet(scene, 11.0f));
  CHECK(door.destroyed);
  CHECK(scene.map->edifice_grid()[Cell(10, 12)] == nullptr);
  CHECK(gen_grid::get_door(Cell(10, 12), *scene.map) == nullptr);
}

TEST_CASE("Thing.TakeDamage scales by damageMultipliers before PreApplyDamage and ignores zero damage") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 5});
  CHECK(combat::take_damage(scene.world, pawn, bullet(scene, 0.0f)).hediffs.empty());
  CHECK(pawn.health.hediffs.empty());
  // A building def's multiplier for the damage type: RoundToInt(amount * multiplier).
  ThingDef plated = scene.def("Wall");
  plated.damage_multipliers.push_back({&scene.pack->get<DamageDef>("Bullet"), 0.5f});
  Thing& wall = make_thing(scene.world, &plated, &scene.def("Steel"));
  spawn(scene.world, wall, {12, 12});
  const int start = wall.hit_points;
  combat::take_damage(scene.world, wall, bullet(scene, 11.0f));
  // RoundToInt(11 * 0.5) = RoundToInt(5.5) = 6 (banker's rounding), then RoundRandom(6) = 6.
  CHECK_EQ(wall.hit_points, start - 6);
}

namespace {

struct DamageAppliedListener : combat_test::CombatListener {
  struct Seen {
    ThingId victim = kNoThing;
    float total = 0.0f;
    bool destroyed = false;
    Thing* instigator = nullptr;
  };
  std::vector<Seen> seen;
  void damage_applied(World&, Thing& victim, const DamageInfo& dinfo, float total) override {
    seen.push_back({victim.id, total, victim.destroyed, dinfo.instigator});
  }
};

}  // namespace

TEST_CASE("damage_applied reports every damage after the worker with DamageResult.totalDamageDealt") {
  Scene scene;
  DamageAppliedListener listener;
  scene.world.listener = &listener;
  Pawn& shooter = scene.spawn_human(scene.pirates, {3, 3});
  Building& sandbags = scene.spawn_building("Sandbags", {8, 8}, "Cloth");
  sandbags.faction = scene.colony->id;
  sandbags.hit_points = 5;
  // Thing.TakeDamage: the worker takes min(hit points, RoundRandom(11)) = 5
  // and kills the sandbags before the hook, which sees them destroyed.
  const health::DamageResult hit = combat::take_damage(scene.world, sandbags, bullet(scene, 11.0f, &shooter));
  REQUIRE(listener.seen.size() == 1);
  CHECK_EQ(listener.seen[0].victim, sandbags.id);
  CHECK_EQ(listener.seen[0].total, hit.total_damage_dealt);
  CHECK_EQ(listener.seen[0].total, 5.0f);
  CHECK(listener.seen[0].destroyed);
  CHECK(listener.seen[0].instigator == &shooter);

  // On a pawn: once per take_damage, with the injuries' total.
  Pawn& victim = scene.spawn_human(scene.colony, {10, 10});
  listener.seen.clear();
  DamageInfo dinfo = bullet(scene, 8.0f, &shooter);
  dinfo.ignore_armor = true;
  const health::DamageResult wound = combat::take_damage(scene.world, victim, dinfo);
  REQUIRE(!listener.seen.empty());
  CHECK_EQ(listener.seen.back().victim, victim.id);
  CHECK_EQ(listener.seen.back().total, wound.total_damage_dealt);
  CHECK(wound.total_damage_dealt > 0.0f);
}
