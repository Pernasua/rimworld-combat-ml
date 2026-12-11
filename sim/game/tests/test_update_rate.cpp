// The update rate (docs/ARCHITECTURE.md, "Update rate"): Thing.DoTick runs
// TickInterval(tickDelta) once the delta reaches
// clamp(UpdateRateTicks, MinTickIntervalRate, 15) or on
// GenTicks.IsTickInterval(HashOffset, that rate).

#include <map>
#include <utility>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using game_test::Fight;
using game_test::SimulationSettings;

namespace {

SimulationSettings at_rate(int rate) {
  SimulationSettings settings;
  settings.update_rate_ticks = rate;
  return settings;
}

// The TickInterval calls a spawned thing received, as (tick, delta): a tick
// after which its tickDelta is 0 ran TickInterval with the delta before plus
// one.
struct DeltaLog {
  std::map<ThingId, std::vector<std::pair<int, int>>> intervals;

  void tick(game::Simulation& sim, const std::vector<Thing*>& things) {
    std::vector<int> before;
    for (const Thing* thing : things) before.push_back(thing->tick_delta);
    sim.tick();
    for (std::size_t i = 0; i < things.size(); ++i) {
      if (things[i]->tick_delta == 0) intervals[things[i]->id].emplace_back(sim.world().tick(), before[i] + 1);
    }
  }
};

}  // namespace

TEST_CASE("TickInterval deltas follow the update rate of each kind of thing") {
  for (const int rate : {1, 15}) {
    Fight fight({16, 16}, 7, at_rate(rate));
    Pawn& pawn = fight.spawn_human(fight.colony, Cell(4, 4));
    Thing& door = make_thing(fight.world, &fight.def("Door"), &fight.def("Steel"));
    fight.sim.spawn(door, Cell(10, 10));
    fight.sim.start();
    DeltaLog log;
    for (int i = 0; i < 90; ++i) log.tick(fight.sim, {&pawn, &door});

    const auto& pawn_intervals = log.intervals[pawn.id];
    if (rate == 1) {
      // A humanlike in view at rate 1: TickInterval(1) every tick.
      CHECK_EQ(pawn_intervals.size(), std::size_t{90});
      for (const auto& [tick, delta] : pawn_intervals) CHECK_EQ(delta, 1);
    } else {
      // At rate 15 the first interval falls on the pawn's hash tick, with the
      // ticks since it began ticking; every later one 15 ticks on, delta 15.
      REQUIRE(pawn_intervals.size() >= 5);
      CHECK(pawn_intervals.front().first <= 15);
      CHECK_EQ(pawn_intervals.front().second, pawn_intervals.front().first);
      for (std::size_t i = 0; i < pawn_intervals.size(); ++i) {
        const auto [tick, delta] = pawn_intervals[i];
        CHECK(gen::is_hash_interval_tick(tick, pawn.id, 15));
        if (i > 0) CHECK_EQ(delta, 15);
      }
    }
    // Building.MinTickIntervalRate is 6: a door's rate is 6 at camera rate 1
    // and 15 at 15; each interval comes when the delta reaches the rate or
    // on the door's hash tick.
    const int door_rate = rate == 1 ? 6 : 15;
    const auto& door_intervals = log.intervals[door.id];
    REQUIRE(door_intervals.size() >= 5);
    for (const auto& [tick, delta] : door_intervals) {
      CHECK(delta <= door_rate);
      CHECK(delta == door_rate || gen::is_hash_interval_tick(tick, door.id, door_rate));
    }
  }
}

TEST_CASE("the same fight runs to an end at update rates 1 and 15, projectiles stepping by the rate") {
  for (const int rate : {1, 15}) {
    Fight fight({40, 21}, 5, at_rate(rate));
    fight.raider(Cell(3, 8), "Gun_AssaultRifle");
    fight.raider(Cell(3, 12), "MeleeWeapon_Knife", "Steel");
    fight.defender(Cell(36, 10), "Gun_AssaultRifle");
    fight.defender(Cell(35, 12), "Gun_AssaultRifle");
    fight.sim.start();
    fight.make_lords(Cell(35, 10));
    DeltaLog log;
    std::vector<Thing*> projectiles;
    int ticks = 0;
    for (; ticks < 8000 && !fight.decided(); ++ticks) {
      projectiles.clear();
      for (const auto& thing : fight.world.things()) {
        if (thing->kind == ThingKind::Projectile && thing->spawned) projectiles.push_back(thing.get());
      }
      log.tick(fight.sim, projectiles);
    }
    CHECK(fight.decided());
    // Projectile.UpdateRateTicks: 1 while the camera sees the map (any
    // rate below 15), else 15, so a bullet's flight advances one tick at a
    // time or in steps of up to 15.
    int intervals = 0;
    int longest = 0;
    for (const auto& [id, list] : log.intervals) {
      for (const auto& [tick, delta] : list) {
        ++intervals;
        longest = std::max(longest, delta);
        CHECK(delta <= (rate == 1 ? 1 : 15));
      }
    }
    CHECK(intervals > 0);
    if (rate == 15) CHECK(longest > 1);
  }
}
