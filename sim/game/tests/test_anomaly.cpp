// Live 1.7 reference fights: a sightstealer reveals within its seven-tick
// scan and a revenant holds for 660 ticks with four free colonists.
#include "game_fixture.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/invisibility.hpp"

namespace rwsim::game_test {
namespace {

Pawn& hidden_entity(Fight& fight, std::string_view name, Cell cell) {
  const auto& kind = fight.pack->get<PawnKindDef>(name);
  Pawn& pawn = *as_pawn(make_thing(fight.world, kind.race));
  pawn.kind_def = &kind;
  pawn.faction = fight.pirates->id;
  pawn.age_biological_ticks = 2LL * ticks::kPerYear;
  health::add_starting_hediffs(fight.world, pawn, kind.starting_hediffs);
  fight.sim.spawn(pawn, cell);
  return pawn;
}

}  // namespace

TEST_CASE("anomaly: a sightstealer reveals to a nearby awake pawn") {
  Fight fight;
  Pawn& observer = fight.spawn_human(fight.colony, {6, 10});
  observer.drafted = true;
  Pawn& attacker = hidden_entity(fight, "Sightstealer", {10, 10});
  fight.sim.start();
  REQUIRE(hidden_by_invisibility(fight.world, observer, attacker));
  fight.sim.run(8);
  CHECK(!hidden_by_invisibility(fight.world, observer, attacker));
}

TEST_CASE("anomaly: a revenant loses a despawned target and pursues a nearby colonist") {
  Fight fight;
  Pawn& target = fight.spawn_human(fight.colony, {10, 10});
  Pawn& nearby = fight.spawn_human(fight.colony, {14, 15});
  target.drafted = nearby.drafted = true;
  Pawn& revenant = hidden_entity(fight, "Revenant", {17, 10});
  fight.sim.start();
  revenant.ai.mind.enemy_target = &target;
  revenant.ai.mind.revenant_state = MindState::RevenantState::Attack;
  auto& ctx = fight.sim.ai();
  start_job(fight.world, ctx, revenant, make_job(ctx, fight.job("RevenantAttack"), LocalTarget(&target)));
  fight.sim.tick();
  despawn(fight.world, target);
  fight.sim.run(10);
  CHECK(!target.combat.stunner.stunned());
  CHECK_EQ(revenant.ai.mind.enemy_target, &nearby);
  CHECK_EQ(revenant.ai.mind.revenant_state, MindState::RevenantState::Attack);
}

TEST_CASE("anomaly: a revenant reveals, hypnotizes and releases its victim on death") {
  Fight fight;
  Pawn& target = fight.spawn_human(fight.colony, {9, 10});
  target.drafted = true;
  for (int z : {4, 8, 12}) fight.spawn_human(fight.colony, {37, z}).drafted = true;
  Pawn& revenant = hidden_entity(fight, "Revenant", {17, 10});
  fight.sim.start();
  REQUIRE(hidden_by_invisibility(fight.world, target, revenant));
  revenant.ai.mind.enemy_target = &target;
  revenant.ai.mind.revenant_state = MindState::RevenantState::Attack;
  auto& ctx = fight.sim.ai();
  start_job(fight.world, ctx, revenant, make_job(ctx, fight.job("RevenantAttack"), LocalTarget(&target)));
  for (int i = 0; i < 400 && !target.combat.stunner.stunned(); ++i) fight.sim.tick();
  REQUIRE(target.combat.stunner.stunned());
  CHECK(!hidden_by_invisibility(fight.world, target, revenant));
  CHECK(!target.downed());
  fight.sim.run(659);
  CHECK(!target.downed());
  fight.sim.tick();
  const auto& hypnosis = fight.pack->get<HediffDef>("RevenantHypnosis");
  REQUIRE(health::has_hediff(target, hypnosis));
  CHECK(target.downed());
  CHECK(!target.combat.stunner.stunned());
  health::kill(fight.world, revenant, nullptr);
  CHECK(!health::has_hediff(target, hypnosis));
  CHECK(!target.downed());
}

}  // namespace rwsim::game_test
