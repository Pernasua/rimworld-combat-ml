// TickList and TickManager (Verse.TickList, Verse.TickManager) on vanilla defs.

#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/test/test.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/tick_list.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::ids;
using rwsim::world_test::Scene;

namespace {

// Makes Steel until the next thing the world makes has the given id.
void make_fillers_until(Scene& scene, ThingId next_id) {
  while (static_cast<ThingId>(scene.world.things().size()) < next_id) scene.make("Steel");
}

// The ids that one TickList.Tick hands to DoTick, in order.
std::string ticked(TickList& list, int ticks_game) {
  std::vector<Thing*> seen;
  list.tick(ticks_game, [&](Thing& thing) { seen.push_back(&thing); });
  return ids(seen);
}

}  // namespace

TEST_CASE("TickList puts a thing in bucket id % TickInterval and ticks one bucket per tick") {
  Scene scene;
  make_fillers_until(scene, 252);
  Thing& t1 = *scene.world.find(1);
  Thing& t250 = *scene.world.find(250);
  Thing& t251 = *scene.world.find(251);
  TickList rare(TickerType::Rare);
  CHECK_EQ(rare.tick_interval(), 250);
  rare.register_thing(t251);
  rare.register_thing(t1);
  rare.register_thing(t250);
  // Registration is queued: no bucket holds a thing before the next Tick.
  CHECK(rare.bucket(1).empty());
  // Tick at TicksGame 1 files 251 and 1 in bucket 251 % 250 = 1 % 250 = 1 in
  // registration order and 250 in bucket 0, then ticks bucket 1 % 250 = 1.
  CHECK_EQ(ticked(rare, 1), std::string("251 1"));
  CHECK_EQ(ids(rare.bucket(0)), std::string("250"));
  CHECK_EQ(ticked(rare, 2), std::string(""));
  CHECK_EQ(ticked(rare, 250), std::string("250"));
  CHECK_EQ(ticked(rare, 501), std::string("251 1"));
}

TEST_CASE("TickList applies registrations, then deregistrations, at the start of the next tick") {
  Scene scene;
  Thing& a = scene.make("Steel");
  Thing& b = scene.make("Steel");
  Thing& c = scene.make("Steel");
  TickList normal(TickerType::Normal);
  CHECK_EQ(normal.tick_interval(), 1);
  normal.register_thing(a);
  normal.register_thing(b);
  // A registration and a deregistration queued for the same tick cancel out:
  // the register queue runs first.
  normal.register_thing(c);
  normal.deregister_thing(c);
  CHECK_EQ(ticked(normal, 1), ids({&a, &b}));

  // While a ticks it deregisters b and registers c: b still ticks this time
  // and c waits, because both changes are queued until the next Tick.
  std::vector<Thing*> seen;
  normal.tick(2, [&](Thing& thing) {
    seen.push_back(&thing);
    if (&thing == &a) {
      normal.deregister_thing(b);
      normal.register_thing(c);
    }
  });
  CHECK_EQ(ids(seen), ids({&a, &b}));
  CHECK_EQ(ticked(normal, 3), ids({&a, &c}));
}

TEST_CASE("TickList deregistration removes one occurrence, and destroyed things stay but do not tick") {
  Scene scene;
  Thing& a = scene.make("Steel");
  Thing& b = scene.make("Steel");
  TickList normal(TickerType::Normal);
  // List<Thing>.Add allows a thing twice; List.Remove takes the first one out.
  normal.register_thing(a);
  normal.register_thing(b);
  normal.register_thing(a);
  CHECK_EQ(ticked(normal, 1), ids({&a, &b, &a}));
  normal.deregister_thing(a);
  CHECK_EQ(ticked(normal, 2), ids({&b, &a}));
  destroy(scene.world, b);
  CHECK_EQ(ticked(normal, 3), ids({&a}));
  CHECK_EQ(ids(normal.bucket(0)), ids({&b, &a}));
}

TEST_CASE("TickList has no list for TickerType.Never and needs thing ids") {
  CHECK_THROWS_AS(TickList(TickerType::Never), std::logic_error);
  Thing loose;
  TickList rare(TickerType::Rare);
  rare.register_thing(loose);
  CHECK_THROWS_AS(rare.tick(1, [](Thing&) {}), std::logic_error);
}

TEST_CASE("TickListFor sends holders to the normal list and the rest by ticker type") {
  Scene scene;
  TickManager& manager = scene.world.tick_manager();
  const TickList* normal = &manager.normal();
  CHECK(manager.tick_list_for(scene.make("Wall", "Steel")) == nullptr);
  CHECK(manager.tick_list_for(scene.make("Gun_Revolver")) == nullptr);
  CHECK(manager.tick_list_for(scene.make("Turret_MiniTurret", "Steel")) == normal);
  CHECK(manager.tick_list_for(scene.make("MealSimple")) == &manager.rare());
  CHECK(manager.tick_list_for(scene.make("Plant_Grass")) == &manager.long_list());
  // Grave is TickerType.Rare, but Building_Grave holds its corpse
  // (Building_Casket : IThingHolder), so it ticks every tick.
  CHECK(manager.tick_list_for(scene.make("Grave")) == normal);
  CHECK(manager.tick_list_for(scene.make_pawn("Colonist", scene.colony)) == normal);
}

TEST_CASE("TickManager ticks the normal list, then the rare list, then the long list") {
  Scene scene;
  TickManager& manager = scene.world.tick_manager();
  // Ids chosen so that TicksGame 2000 reaches each list's bucket:
  // 0 % 2000 = 0 (long), 250 % 250 = 0 (rare), and every normal thing.
  Thing& grass = scene.make("Plant_Grass");
  make_fillers_until(scene, 250);
  Thing& meal = scene.make("MealSimple");
  Thing& turret = scene.make("Turret_MiniTurret", "Steel");
  manager.register_all_tickability_for(grass);
  manager.register_all_tickability_for(meal);
  manager.register_all_tickability_for(turret);
  manager.register_all_tickability_for(scene.make("Steel"));
  std::vector<Thing*> seen;
  manager.tick(2000, [&](Thing& thing) { seen.push_back(&thing); });
  CHECK_EQ(ids(seen), ids({&turret, &meal, &grass}));
  seen.clear();
  // TicksGame 2250: 2250 % 250 = 0 reaches the meal again, 2250 % 2000 = 250
  // misses the grass.
  manager.tick(2250, [&](Thing& thing) { seen.push_back(&thing); });
  CHECK_EQ(ids(seen), ids({&turret, &meal}));
}

TEST_CASE("spawning registers tickability and despawning deregisters it, both from the next tick") {
  Scene scene;
  TickManager& manager = scene.world.tick_manager();
  Thing& turret = scene.spawn_new("Turret_MiniTurret", {3, 3}, scene.colony, "Steel");
  Thing& wall = scene.spawn_new("Wall", {5, 5}, nullptr, "Steel");
  std::vector<Thing*> seen;
  const auto record = [&](Thing& thing) { seen.push_back(&thing); };
  CHECK(manager.normal().bucket(0).empty());
  manager.tick(1, record);
  CHECK_EQ(ids(seen), ids({&turret}));
  CHECK(manager.tick_list_for(wall) == nullptr);
  despawn(scene.world, turret);
  seen.clear();
  manager.tick(2, record);
  CHECK(seen.empty());
  CHECK(manager.normal().bucket(0).empty());
}
