// Live 1.7 reference fights: a sightstealer reveals within its seven-tick
// scan and a revenant holds for 660 ticks with four free colonists.
#include "game_fixture.hpp"
#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/combat/resurrection.hpp"
#include "rwsim/data/ability_defs.hpp"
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

TEST_CASE("anomaly: death refusal revives a cultist once after two corpse updates") {
  Fight fight;
  auto& world = fight.world;
  Pawn& cultist = fight.spawn_human(fight.pirates, {8, 10});
  const auto& refusal = fight.pack->get<HediffDef>("DeathRefusal");
  const auto& sickness = fight.pack->get<HediffDef>("DeathRefusalSickness");
  health::add_hediff(world, cultist, refusal);
  fight.sim.start();
  const auto start = world.tick();
  health::kill(world, cultist, nullptr);
  REQUIRE(cultist.dead());
  REQUIRE(cultist.holder && cultist.holder->kind == ThingKind::Corpse);
  const auto* corpse = cultist.holder;
  // A 60 to 120 tick warmup, rounded up to a rare tick, then the next
  // rare tick completes the 180 tick resurrection.
  fight.sim.run(309);
  CHECK(cultist.dead());
  for (int i = 0; i < 320 && cultist.dead(); ++i) fight.sim.tick();
  REQUIRE(cultist.spawned && !cultist.dead());
  CHECK(world.tick() - start < 620);
  CHECK(corpse->destroyed);
  CHECK(cultist.holder == nullptr);
  CHECK_EQ(cultist.combat.stunner.stun_ticks_left, 300);
  CHECK(health::has_hediff(cultist, sickness));
  CHECK(cultist.ai.lord != kNoLord);

  fight.sim.run(310);
  health::kill(world, cultist, nullptr);
  fight.sim.run(650);
  CHECK(cultist.dead());
}

TEST_CASE("anomaly: a creepjoiner spends one charge per death and sickness stacks") {
  Fight fight;
  Pawn& joiner = fight.spawn_human(fight.pirates, {8, 10});
  const auto& sickness = fight.pack->get<HediffDef>("DeathRefusalSickness");
  health::add_hediff(fight.world, joiner, fight.pack->get<HediffDef>("DeathRefusalCreepJoiner"));
  fight.sim.start();
  for (int uses = 4; uses > 0; --uses) {
    CHECK_EQ(combat::death_refusal_uses(joiner), uses);
    health::kill(fight.world, joiner, nullptr);
    fight.sim.run(620);
    REQUIRE(!joiner.dead());
    const auto* condition = health::first_hediff_of_def(joiner, sickness);
    REQUIRE(condition);
    CHECK_NEAR(condition->severity, 0.5f * (5 - uses), 1e-6f);
  }
  CHECK_EQ(combat::death_refusal_uses(joiner), 0);
  health::kill(fight.world, joiner, nullptr);
  CHECK(!combat::revival_pending(joiner));
}

TEST_CASE("anomaly: player colonists do not spend death refusal automatically") {
  Fight fight;
  Pawn& colonist = fight.spawn_human(fight.colony, {8, 10});
  health::add_hediff(fight.world, colonist, fight.pack->get<HediffDef>("DeathRefusal"));
  fight.sim.start();
  health::kill(fight.world, colonist, nullptr);
  fight.sim.run(650);
  CHECK(colonist.dead());
}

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

TEST_CASE("anomaly: nonInterruptingSelfCast casts GhoulFrenzy without interrupting an active move job") {
  Fight fight;
  Pawn& ghoul = fight.spawn_human(fight.colony, {6, 10});
  const AbilityDef& frenzy_def = fight.pack->get<AbilityDef>("GhoulFrenzy");
  combat::gain_ability(ghoul, frenzy_def);
  AbilityState* frenzy = combat::get_ability(ghoul, frenzy_def);
  REQUIRE(frenzy != nullptr);
  fight.sim.start();

  start_job(fight.world, fight.sim.ai(), ghoul, make_job(fight.sim.ai(), fight.job("Goto"), LocalTarget(Cell(25, 10))));
  REQUIRE(ghoul.ai.cur_job.has_value());
  const int move_job_id = ghoul.ai.cur_job->load_id;

  CHECK_EQ(queue_casting_job(fight.world, fight.sim.ai(), ghoul, frenzy->id, LocalTarget(&ghoul)),
           combat::CastRefusal::None);
  REQUIRE(ghoul.ai.cur_job.has_value());
  CHECK_EQ(ghoul.ai.cur_job->load_id, move_job_id);
  CHECK_EQ(ghoul.combat.stance.kind, StanceKind::Mobile);
  CHECK(combat::on_cooldown(*frenzy));
  CHECK(health::has_hediff(ghoul, fight.pack->get<HediffDef>("GhoulFrenzy")));
}

TEST_CASE("anomaly: Nociosphere Heatspikes fires all 12 bolts in one Verb_AbilityShoot burst") {
  struct BoltCounter : WorldListener {
    int bolts = 0;
    void thing_spawned(World&, Thing& thing) override {
      if (thing.def->def_name == "Bullet_Heatspike") ++bolts;
    }
  };

  Fight fight;
  Pawn& target = fight.spawn_human(fight.colony, {18, 10});
  Pawn& sphere = hidden_entity(fight, "Nociosphere", {8, 10});
  for (const AbilityDef* ability : sphere.kind_def->abilities) combat::gain_ability(sphere, *ability);
  const AbilityDef& spikes_def = fight.pack->get<AbilityDef>("Heatspikes");
  AbilityState* spikes = combat::get_ability(sphere, spikes_def);
  REQUIRE(spikes != nullptr);

  BoltCounter counter;
  fight.sim.set_tap(&counter);
  fight.sim.start();

  REQUIRE(combat::start_attack(fight.world, sphere, combat::ability_verb_ref(sphere, *spikes), LocalTarget(&target)));
  fight.sim.run(200);
  CHECK_EQ(counter.bolts, 12);
}

}  // namespace rwsim::game_test
