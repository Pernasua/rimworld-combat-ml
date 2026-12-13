// The Simulation and the gas grid: GasGrid.Tick in Map.MapPostTick, the state
// hash once a fight has had gas, the gas effects of Pawn.TickInterval
// (GasUtility.PawnGasEffectsTickInterval) and the projectile shields' ticks
// through the tick list.

#include <stdexcept>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gas_grid.hpp"

using namespace rwsim;
using game_test::Fight;

TEST_CASE("Simulation::tick runs GasGrid.Tick in Map.MapPostTick: each cell of a 16 by 16 map once in 64 ticks") {
  Fight fight({16, 16});
  fight.sim.start();
  GasGrid& gas = fight.map->gas_grid();
  for (int z = 0; z < 16; ++z) {
    for (int x = 0; x < 16; ++x) gas.add_gas({x, z}, GasType::BlindSmoke, 50);
  }
  // ceil(256 / 64) = 4 cells a tick lose RoundToInt(4 * 1) = 4 each outdoors.
  fight.sim.tick();
  int visited = 0;
  for (const Cell c : fight.map->cells_in_random_order()) visited += gas.density_at(c, GasType::BlindSmoke) == 46;
  CHECK_EQ(visited, 4);
  fight.sim.run(63);
  for (const Cell c : fight.map->cells_in_random_order()) CHECK_EQ(gas.density_at(c, GasType::BlindSmoke), 46);
}

TEST_CASE("the state hash reads the gas grid once the fight has had gas, and leaves a fight without gas alone") {
  Fight plain({16, 16});
  Fight smoky({16, 16});
  plain.sim.start();
  smoky.sim.start();
  CHECK_EQ(plain.sim.state_hash(), smoky.sim.state_hash());
  smoky.map->gas_grid().add_gas({3, 3}, GasType::BlindSmoke, 10);
  CHECK(plain.sim.state_hash() != smoky.sim.state_hash());
  // Gas gone again by the 600-tick recheck: the grid is empty but its cursors moved on.
  Fight cleared({16, 16});
  cleared.sim.start();
  cleared.map->gas_grid().add_gas({3, 3}, GasType::BlindSmoke, 1);
  cleared.sim.run(700);
  plain.sim.run(700);
  CHECK(!cleared.map->gas_grid().calculate_gas_effects());
  CHECK(plain.sim.state_hash() != cleared.sim.state_hash());
}

TEST_CASE("a pawn standing in tox gas gains ToxGasExposure and ToxicBuildup at its 50-tick gas check") {
  Fight fight({20, 20});
  Pawn& pawn = fight.spawn_human(fight.colony, {10, 10});
  fight.sim.start();
  // 81 cells' worth floods the cells around, so the pawn is in tox gas wherever it wanders by then.
  fight.map->gas_grid().add_gas({10, 10}, GasType::ToxGas, 81 * 255);
  // GasUtility.PawnGasEffectsTickInterval runs on Thing.IsHashIntervalTick(50, delta).
  int check = fight.world.tick() + 1;
  while (!gen::is_hash_interval_tick(check, static_cast<int>(pawn.id), 50, 1)) ++check;
  fight.sim.run(check - fight.world.tick() - 1);
  CHECK(!health::has_hediff(pawn, fight.pack->get<HediffDef>("ToxGasExposure")));
  fight.sim.tick();
  CHECK(health::has_hediff(pawn, fight.pack->get<HediffDef>("ToxGasExposure")));
  CHECK(health::has_hediff(pawn, fight.pack->get<HediffDef>("ToxicBuildup")));
}

TEST_CASE("a pawn in blind smoke takes no gas effect, and a low-shield ticks and burns out through the tick list") {
  Fight fight({20, 20});
  fight.spawn_human(fight.colony, {10, 10});
  Thing& projector = make_thing(fight.world, &fight.def("BroadshieldProjector"));
  fight.sim.spawn(projector, {5, 5});
  fight.sim.start();
  fight.map->gas_grid().add_gas({10, 10}, GasType::BlindSmoke, 255);
  fight.sim.run(1799);
  CHECK(combat::interceptor_active(fight.world, projector));
  fight.sim.tick();
  CHECK(projector.destroyed);
}

TEST_CASE("a mechanoid in tox gas is never harmed by it, and a gas mask spares a humanlike the exposure hediff") {
  Fight fight({20, 20});
  // Mech_Lancer: ToxicResistance and ToxicEnvironmentResistance 1, so DoPawnToxicDamage adds nothing, and
  // a mechanoid is no humanlike (GasUtility.IsAffectedByExposure): the gas check does nothing. A delta of
  // 50 meets Thing.IsHashIntervalTick(50, delta) on any tick.
  const PawnKindDef& kind = fight.pack->get<PawnKindDef>("Mech_Lancer");
  Pawn& lancer = *as_pawn(make_thing(fight.world, kind.race));
  lancer.kind_def = &kind;
  lancer.faction = fight.pirates->id;
  lancer.age_biological_ticks = static_cast<std::int64_t>(30.0 * ticks::kPerYear);
  fight.sim.spawn(lancer, {10, 10});
  Pawn& human = fight.spawn_human(fight.colony, {12, 10});
  fight.map->gas_grid().add_gas({10, 10}, GasType::ToxGas, 255);
  fight.map->gas_grid().add_gas({12, 10}, GasType::ToxGas, 255);
  health::pawn_gas_effects_tick_interval(fight.world, lancer, 50);
  CHECK(!health::is_affected_by_gas_exposure(lancer));
  CHECK(lancer.health.hediffs.empty());
  health::pawn_gas_effects_tick_interval(fight.world, human, 50);
  CHECK(health::has_hediff(human, fight.pack->get<HediffDef>("ToxGasExposure")));
  CHECK(health::has_hediff(human, fight.pack->get<HediffDef>("ToxicBuildup")));
  // Blind smoke alone does nothing to the human.
  Pawn& smoked = fight.spawn_human(fight.colony, {15, 10});
  fight.map->gas_grid().add_gas({15, 10}, GasType::BlindSmoke, 255);
  health::pawn_gas_effects_tick_interval(fight.world, smoked, 50);
  CHECK(smoked.health.hediffs.empty());

  Pawn& masked = fight.make_human(fight.colony);
  CHECK(health::is_affected_by_gas_exposure(masked));
  fight.wear(masked, "Apparel_GasMask");
  CHECK(!health::is_affected_by_gas_exposure(masked));
}
