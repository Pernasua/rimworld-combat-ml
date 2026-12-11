// The world's side of the projectile shields: CompProjectileInterceptor's
// state as ThingMaker leaves it (PostPostMake), the map's
// ProjectileInterceptor group, and CompDestroyAfterDelay's countdown.

#include "rwsim/core/rng.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/destroy_after_delay.hpp"
#include "rwsim/world/rng_purposes.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using world_test::Scene;

TEST_CASE("CompProjectileInterceptor.PostPostMake: hit points full, a charge cycle drawn within its interval") {
  Scene s;
  s.world.set_tick(40);
  // BroadshieldProjector: no hit points (-1), no charge cycle.
  Thing& projector = s.make("BroadshieldProjector");
  REQUIRE(projector.interceptor.has_value());
  CHECK_EQ(projector.interceptor->current_hit_points, -1);
  CHECK_EQ(projector.interceptor->started_charging_tick, -1);
  CHECK_EQ(projector.interceptor->last_intercept_ticks, -999999);
  CHECK_EQ(projector.interceptor->activated_tick, -999999);
  CHECK(!projector.interceptor->shut_down);
  // Mech_Legionary: 200 hit points, startWithMaxHitPoints.
  Pawn& legionary = s.make_pawn("Mech_Legionary", s.pirates);
  REQUIRE(legionary.interceptor.has_value());
  CHECK_EQ(legionary.interceptor->current_hit_points, 200);
  // ShieldGeneratorBullets: chargeIntervalTicks 600000, so startedChargingTick
  // = TicksGame + Rand.Range(0, 600000) on the new thing's stream.
  Thing& generator = s.make("ShieldGeneratorBullets");
  Rand rand = s.world.rand(rng_purpose::kWorldInterceptorChargeStart, generator.id);
  CHECK_EQ(generator.interceptor->started_charging_tick, 40 + rand.range(0, 600000));
  CHECK(!s.make("Wall", "Steel").interceptor.has_value());
}

TEST_CASE("the map lists the things that carry a projectile interceptor in spawn order") {
  Scene s;
  Thing& projector = s.spawn_new("BroadshieldProjector", {4, 4});
  s.spawn_new("Wall", {6, 6}, s.colony, "Steel");
  Thing& skipshield = s.spawn_new("BulletShieldPsychic", {10, 10});
  const std::vector<Thing*>& shields = s.map->lister_things().things_in_group(ThingRequestGroup::ProjectileInterceptor);
  CHECK_EQ(world_test::ids(shields), world_test::ids({&projector, &skipshield}));
  despawn(s.world, projector);
  CHECK_EQ(world_test::ids(s.map->lister_things().things_in_group(ThingRequestGroup::ProjectileInterceptor)),
           world_test::ids({&skipshield}));
}

TEST_CASE("CompDestroyAfterDelay destroys the thing delayTicks after its spawn, with the comp's destroy mode") {
  Scene s;
  s.world.set_tick(100);
  // BroadshieldProjector: 1800 ticks, KillFinalize.
  Thing& projector = s.spawn_new("BroadshieldProjector", {4, 4});
  REQUIRE(projector.destroy_after_delay_spawn_tick.has_value());
  CHECK_EQ(*projector.destroy_after_delay_spawn_tick, 100);
  s.world.set_tick(1899);
  CHECK_EQ(destroy_after_delay_ticks_left(s.world, projector), 1);
  destroy_after_delay_comp_tick(s.world, projector);
  CHECK(projector.spawned);
  s.world.set_tick(1900);
  CHECK_EQ(destroy_after_delay_ticks_left(s.world, projector), 0);
  destroy_after_delay_comp_tick(s.world, projector);
  CHECK(projector.destroyed);
  CHECK(!projector.spawned);
  // BulletShieldPsychic: 900 ticks, Vanish.
  Thing& skipshield = s.spawn_new("BulletShieldPsychic", {10, 10});
  s.world.set_tick(1900 + 900);
  destroy_after_delay_comp_tick(s.world, skipshield);
  CHECK(skipshield.destroyed);
  CHECK_THROWS_AS(destroy_after_delay_ticks_left(s.world, s.make("Wall", "Steel")), std::logic_error);
}
