// Outcome and reward events through the Env (DESIGN.md "Reward";
// SIM-BUILD-PLAYBOOK Override 4): the team outcome at the end tick for every
// participant, fallen ones included; truncation without an outcome; the
// skirmish and raid timeouts; the colony damage that makes a raid leave;
// damage shares and the downed rule; VIP losses; the attackers' damage to
// colony structures with their tags.

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

#include "env_run_fixture.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/world/damage_info.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

const RewardEvent* find_reward(const RunLog& log, ThingId pawn, RewardComponent component) {
  for (const RewardEvent& e : log.rewards) {
    if (e.pawn == pawn && e.component == component) return &e;
  }
  return nullptr;
}

// Every participant gets one Outcome event at the end tick, +1 for a win and
// -1 for a loss.
void check_outcome_events(const Env& env, const RunLog& log) {
  REQUIRE(log.outcome.state == EpisodeState::Terminated);
  for (std::size_t t = 0; t < env.episode().teams.size(); ++t) {
    const float expected = log.outcome.teams[t] == TeamResult::Win ? 1.0f : -1.0f;
    REQUIRE(log.outcome.teams[t] != TeamResult::Undecided);
    for (const Participant& p : env.episode().teams[t].participants) {
      int count = 0;
      for (const RewardEvent& e : log.rewards) {
        if (e.pawn != p.pawn || e.component != RewardComponent::Outcome) continue;
        ++count;
        CHECK_EQ(e.tick, log.outcome.end_tick);
        CHECK_EQ(e.value, expected);
      }
      CHECK_EQ(count, 1);
    }
  }
}

DamageInfo bullet(const Env& env, float amount, Thing* instigator) {
  DamageInfo dinfo;
  dinfo.def = &env.simulation().world().pack().get<DamageDef>("Bullet");
  dinfo.amount = amount;
  dinfo.ignore_armor = true;
  dinfo.instigator = instigator;
  return dinfo;
}

// Deliver damage between decisions, then read the events without advancing the clock.
struct DamageFight {
  Env env{world_test::vanilla_pack(), config_for(colonist_squads(), {"policy", "policy"})};
  SlotBuffers buffers{env};
  std::size_t decisions = env.reset(1, buffers.view()).decisions.size();
  World& world = env.simulation().world();
  Pawn& victim = pawn_of(env, team_pawns(env, 0)[0]);
  Pawn& ally = pawn_of(env, team_pawns(env, 0)[1]);
  Pawn& first = pawn_of(env, team_pawns(env, 1)[0]);
  Pawn& second = pawn_of(env, team_pawns(env, 1)[1]);

  float hit(Pawn& attacker, float amount) {
    DamageInfo damage = bullet(env, amount, &attacker);
    damage.hit_part = 0;  // Human torso, the root of the body.
    return combat::take_damage(world, victim, damage).total_damage_dealt;
  }

  RunLog result() {
    RunLog log;
    log.rewards = env.step(std::vector<Action>(decisions), buffers.view(), 0).rewards;
    return log;
  }
};

}  // namespace

TEST_CASE("rewards: a pawn that died early gets its team's win at the end tick, the losers -1") {
  // colonist_squads, seed 4: the vanilla pirates win at tick 3742 after one
  // of them died at tick 2368.
  Env env(world_test::vanilla_pack(), config_for(colonist_squads(), {"bot:rush", "vanilla"}));
  const RunLog log = run_episode(env, 4);
  check_outcome_events(env, log);
  REQUIRE(log.outcome.teams[1] == TeamResult::Win);
  ThingId dead = kNoThing;
  int death_tick = -1;
  for (const RewardEvent& e : log.rewards) {
    if (e.component == RewardComponent::TeammateDied && e.pawn == e.subject && env.episode().team_of(e.pawn) == 1) {
      dead = e.pawn;
      death_tick = e.tick;
    }
  }
  REQUIRE(dead != kNoThing);
  CHECK(death_tick < log.outcome.end_tick);
  CHECK(pawn_of(env, dead).dead());
  const RewardEvent* outcome = find_reward(log, dead, RewardComponent::Outcome);
  REQUIRE(outcome != nullptr);
  CHECK_EQ(outcome->value, 1.0f);
  CHECK_EQ(outcome->tick, log.outcome.end_tick);
  // Its teammates heard of the death at the death tick, the dead pawn too.
  for (const ThingId mate : team_pawns(env, 1)) {
    bool told = false;
    for (const RewardEvent& e : log.rewards) {
      told = told || (e.pawn == mate && e.component == RewardComponent::TeammateDied && e.subject == dead &&
                      e.tick == death_tick && e.value == 1.0f);
    }
    CHECK(told);
  }
}

TEST_CASE("rewards: a truncated rollout ends without an outcome") {
  EnvConfig config = config_for(library_spec("duel_pistols"), {"bot:rush", "bot:hold"});
  config.truncate_after_ticks = 200;
  Env env(world_test::vanilla_pack(), config);
  const RunLog log = run_episode(env, 1);
  CHECK(log.outcome.state == EpisodeState::Truncated);
  CHECK(log.outcome.reason == EndReason::Truncated);
  CHECK_EQ(log.outcome.end_tick, 200);
  for (const TeamResult result : log.outcome.teams) CHECK(result == TeamResult::Undecided);
  CHECK_EQ(reward_count(log, RewardComponent::Outcome), 0);
  CHECK_THROWS_AS(env.step({}, SlotBuffers(env).view()), std::logic_error);
  // The trainer bootstraps from the value of the end state: each standing
  // pawn's observation at the truncation tick.
  SlotBuffers end(env);
  for (int team = 0; team < 2; ++team) {
    const ThingId pawn = team_pawns(env, team)[0];
    if (!pawn_of(env, pawn).spawned) continue;
    env.observe(pawn, ObservationBuffers{end.features, end.token_mask, end.action_mask});
    for (const float v : end.features) CHECK(std::isfinite(v));
    const TokenFamily& context = env.schema().family("context");
    CHECK_EQ(end.token_mask[static_cast<std::size_t>(context.mask_offset)], std::uint8_t{1});
    CHECK_NEAR(slot_feature(env, end, 0, "context", 0, "elapsed_ticks"), std::log1p(200.0f / 60.0f), 1e-5f);
  }
}

TEST_CASE("outcome: a skirmish timeout is a loss for both teams") {
  scenario::ScenarioSpec spec = library_spec("duel_pistols");
  spec.options.timeout_ticks = 300;
  // Both hold their edges, 30 cells apart: nobody fights.
  Env env(world_test::vanilla_pack(), config_for(spec, {"policy", "policy"}));
  const RunLog log = run_episode(env, 1, [](Env&, const DecisionRequest&, SlotBuffers&) {
    return Action{ActionKind::Idle, -1};
  });
  CHECK(log.outcome.reason == EndReason::Timeout);
  CHECK_EQ(log.outcome.end_tick, 300);
  check_outcome_events(env, log);
  for (const TeamResult result : log.outcome.teams) CHECK(result == TeamResult::Loss);
}

TEST_CASE("outcome: a raid's timeout is a defender win") {
  scenario::ScenarioSpec spec = library_spec("raid_bunker_6v4");
  spec.options.timeout_ticks = 400;
  Env env(world_test::vanilla_pack(), config_for(spec, {"vanilla", "vanilla"}));
  const RunLog log = run_episode(env, 2);
  CHECK(log.outcome.reason == EndReason::Timeout);
  CHECK(env.episode().teams[0].role == TeamRole::Defender);
  CHECK(log.outcome.teams[0] == TeamResult::Win);
  CHECK(log.outcome.teams[1] == TeamResult::Loss);
  check_outcome_events(env, log);
}

TEST_CASE("outcome: inactivity_timeout_ticks ends a deadlocked skirmish without hanging") {
  scenario::ScenarioSpec spec = library_spec("duel_pistols");
  spec.options.timeout_ticks = 10800;
  EnvConfig cfg = config_for(spec, {"policy", "policy"});
  cfg.inactivity_timeout_ticks = 200;
  const EnvConfig roundtrip = EnvConfig::from_json(cfg.to_json(), *world_test::vanilla_pack());
  CHECK_EQ(roundtrip.inactivity_timeout_ticks, 200);
  Env env(world_test::vanilla_pack(), roundtrip);
  const RunLog log = run_episode(env, 1, [](Env&, const DecisionRequest&, SlotBuffers&) {
    return Action{ActionKind::Idle, -1};
  });
  CHECK(log.outcome.reason == EndReason::Timeout);
  CHECK_EQ(log.outcome.end_tick, 200);
  check_outcome_events(env, log);
  for (const TeamResult result : log.outcome.teams) CHECK(result == TeamResult::Loss);
}

TEST_CASE("outcome: inactivity_timeout_ticks gives defenders the win on a deadlocked raid") {
  scenario::ScenarioSpec spec = library_spec("raid_bunker_6v4");
  spec.options.timeout_ticks = 24000;
  EnvConfig cfg = config_for(spec, {"policy", "policy"});
  cfg.inactivity_timeout_ticks = 200;
  Env env(world_test::vanilla_pack(), cfg);
  const RunLog log = run_episode(env, 2, [](Env&, const DecisionRequest&, SlotBuffers&) {
    return Action{ActionKind::Idle, -1};
  });
  CHECK(log.outcome.reason == EndReason::Timeout);
  CHECK(log.outcome.end_tick >= 200);
  CHECK(log.outcome.end_tick < 1000);
  CHECK(env.episode().teams[0].role == TeamRole::Defender);
  CHECK(log.outcome.teams[0] == TeamResult::Win);
  CHECK(log.outcome.teams[1] == TeamResult::Loss);
  check_outcome_events(env, log);
}

TEST_CASE("outcome: colony damage that makes the raid lord leave is a raider win") {
  Env env(world_test::vanilla_pack(), config_for(library_spec("raid_killbox_8v5"), {"vanilla", "vanilla"}));
  SlotBuffers buffers(env);
  env.reset(1, buffers.view());
  const StepResult* result = &env.step({}, buffers.view(), 5);
  REQUIRE(result->outcome.state == EpisodeState::Running);
  // The raid's progress toward its colony damage goal is shown to both sides.
  CHECK_EQ(env.episode().teams[1].colony_damage_progress, 0.0f);
  // DamageWatcher.Notify_DamageTaken past Trigger_FractionColonyDamageTaken's
  // threshold (at most initialColonyHealthTotal * 0.35, at least 900): the
  // lord leaves on its next tick.
  World& world = env.simulation().world();
  world.notify_damage_taken(pawn_of(env, team_pawns(env, 0)[0]), 1.0e6f);
  result = &env.step({}, buffers.view(), 3);
  REQUIRE(result->outcome.state == EpisodeState::Terminated);
  CHECK(result->outcome.reason == EndReason::ColonyDamage);
  CHECK(result->outcome.teams[0] == TeamResult::Loss);
  CHECK(result->outcome.teams[1] == TeamResult::Win);
  const Lord* lord = find_lord(env.simulation().ai(), env.instance().teams[1].squads[0].lords.front());
  REQUIRE(lord != nullptr);
  CHECK_EQ(lord->last_transition.trigger, std::string("Trigger_FractionColonyDamageTaken"));
}

TEST_CASE("rewards: damage is a share of 75 times the health scale, dealt and taken alike, and nothing once downed") {
  // Two against two, everyone Idle: the fight goes on while one colonist
  // lies downed.
  Env env(world_test::vanilla_pack(), config_for(colonist_squads(), {"policy", "policy"}));
  SlotBuffers buffers(env);
  const StepResult* result = &env.reset(1, buffers.view());
  // The victim is a colonist: a raider downed by damage may die at once
  // (Pawn_HealthTracker.CheckForStateChange's death on downed chance for a
  // non-colony humanlike), a colonist is downed.
  Pawn& victim = pawn_of(env, team_pawns(env, 0)[0]);
  Pawn& attacker = pawn_of(env, team_pawns(env, 1)[0]);
  World& world = env.simulation().world();
  // One tick, every decision of it answered Idle; the rewards of the steps.
  std::vector<RewardEvent> rewards;
  const auto idle_step = [&] {
    rewards.clear();
    result = &env.step(std::vector<Action>(result->decisions.size(), Action{ActionKind::Idle, -1}), buffers.view(), 1);
    rewards.insert(rewards.end(), result->rewards.begin(), result->rewards.end());
    while (!result->decisions.empty()) {
      result = &env.step(std::vector<Action>(result->decisions.size(), Action{ActionKind::Idle, -1}), buffers.view(), 0);
      rewards.insert(rewards.end(), result->rewards.begin(), result->rewards.end());
    }
  };
  idle_step();
  // Every hit lands on a leg, which no rule makes vital.
  std::vector<int> legs;
  const std::vector<const BodyPartRecord*>& parts = health::body(victim).all_parts;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (parts[i]->def->def_name == "Leg") legs.push_back(static_cast<int>(i));
  }
  REQUIRE(legs.size() == 2);
  // A hit between steps reaches the next step's rewards.
  DamageInfo first = bullet(env, 9.0f, &attacker);
  first.hit_part = legs[0];
  const health::DamageResult hit = combat::take_damage(world, victim, first);
  REQUIRE(hit.total_damage_dealt > 0.0f);
  const float share = hit.total_damage_dealt / (75.0f * health_scale(victim));
  idle_step();
  std::map<RewardComponent, const RewardEvent*> got;
  for (const RewardEvent& e : rewards) got[e.component] = &e;
  REQUIRE(got.count(RewardComponent::DamageTaken) == 1);
  REQUIRE(got.count(RewardComponent::DamageDealt) == 1);
  CHECK_EQ(got[RewardComponent::DamageTaken]->pawn, victim.id);
  CHECK_NEAR(got[RewardComponent::DamageTaken]->value, share, 1e-7f);
  CHECK_EQ(got[RewardComponent::DamageDealt]->pawn, attacker.id);
  CHECK_EQ(got[RewardComponent::DamageDealt]->subject, victim.id);
  CHECK_NEAR(got[RewardComponent::DamageDealt]->value, share, 1e-7f);

  // Hit the legs until the colonist goes down: the downing hit counts
  // (EnemyDowned to the attacker), then nothing more.
  bool downed_reported = false;
  for (int i = 0; i < 80 && !victim.downed() && !victim.dead(); ++i) {
    DamageInfo leg_hit = bullet(env, 4.0f, &attacker);
    leg_hit.hit_part = legs[static_cast<std::size_t>(i % 2)];
    combat::take_damage(world, victim, leg_hit);
    idle_step();
    for (const RewardEvent& e : rewards) {
      downed_reported = downed_reported || (e.component == RewardComponent::EnemyDowned && e.pawn == attacker.id);
    }
  }
  REQUIRE(victim.downed());
  REQUIRE(result->outcome.state == EpisodeState::Running);
  CHECK(downed_reported);
  for (int i = 0; i < 3 && !victim.dead(); ++i) {
    DamageInfo leg_hit = bullet(env, 1.0f, &attacker);
    leg_hit.hit_part = legs[0];
    combat::take_damage(world, victim, leg_hit);
    idle_step();
    for (const RewardEvent& e : rewards) {
      if (e.subject != victim.id && e.pawn != victim.id) continue;
      CHECK(e.component != RewardComponent::DamageTaken);
      CHECK(e.component != RewardComponent::DamageDealt);
    }
  }
}

TEST_CASE("rewards: the lethal hit credits its own attacker for both damage and the kill") {
  DamageFight fight;
  fight.hit(fight.first, 1.0f);
  REQUIRE(!fight.victim.dead());
  const float damage = fight.hit(fight.second, 100.0f);
  REQUIRE(fight.victim.dead());

  const RunLog log = fight.result();
  CHECK_EQ(reward_count(log, RewardComponent::EnemyKilled), 1);
  const RewardEvent* kill = find_reward(log, fight.second.id, RewardComponent::EnemyKilled);
  REQUIRE(kill != nullptr);
  CHECK_EQ(kill->subject, fight.victim.id);
  const float share = damage / (75.0f * health_scale(fight.victim));
  CHECK_NEAR(reward_sum(log, fight.second.id, RewardComponent::DamageDealt), share, 1e-7f);
}

TEST_CASE("rewards: a delayed hit still counts when the attacker has already died") {
  DamageFight fight;
  health::kill(fight.world, fight.first, nullptr);
  fight.hit(fight.first, 100.0f);
  REQUIRE(fight.victim.dead());
  const RunLog log = fight.result();
  CHECK_EQ(reward_sum(log, fight.first.id, RewardComponent::EnemyKilled), 1.0f);
  CHECK(reward_sum(log, fight.first.id, RewardComponent::DamageDealt) > 0.0f);
}

TEST_CASE("rewards: a death without a new hit credits the last hostile attacker") {
  DamageFight fight;
  fight.hit(fight.first, 1.0f);
  REQUIRE(!fight.victim.dead());
  health::kill(fight.world, fight.victim, nullptr);
  CHECK_EQ(reward_sum(fight.result(), fight.first.id, RewardComponent::EnemyKilled), 1.0f);
}

TEST_CASE("rewards: a fatal friendly hit gives no kill credit to a previous enemy") {
  DamageFight fight;
  fight.hit(fight.first, 1.0f);
  REQUIRE(!fight.victim.dead());
  fight.hit(fight.ally, 100.0f);
  REQUIRE(fight.victim.dead());
  CHECK_EQ(reward_count(fight.result(), RewardComponent::EnemyKilled), 0);
}

TEST_CASE("rewards: a fallen VIP costs its team its VIP value, and its killer sees the tag and the combat value") {
  scenario::ScenarioSpec spec = colonist_duel();
  spec.teams[0].squads[0].pawns[0].vip_value = 1.5f;
  Env env(world_test::vanilla_pack(), config_for(spec, {"vanilla", "vanilla"}));
  const RunLog log = run_episode(env, 3);
  const ThingId vip = team_pawns(env, 0)[0];
  const ThingId pirate = team_pawns(env, 1)[0];
  REQUIRE(log.outcome.teams[0] == TeamResult::Loss);
  const RewardEvent* lost = find_reward(log, vip, RewardComponent::VipDowned);
  if (lost == nullptr) lost = find_reward(log, vip, RewardComponent::VipDied);
  REQUIRE(lost != nullptr);
  CHECK_EQ(lost->value, 1.5f);
  CHECK_EQ(lost->subject, vip);
  CHECK((lost->tags & reward_tag::kVip) != 0);
  CHECK(find_reward(log, vip, RewardComponent::TeammateDowned) == nullptr);
  CHECK(find_reward(log, vip, RewardComponent::TeammateDied) == nullptr);
  const RewardEvent* scored = find_reward(log, pirate, RewardComponent::EnemyDowned);
  if (scored == nullptr) scored = find_reward(log, pirate, RewardComponent::EnemyKilled);
  REQUIRE(scored != nullptr);
  CHECK_EQ(scored->subject, vip);
  CHECK((scored->tags & reward_tag::kVip) != 0);
  // PawnKindDef Colonist's combatPower.
  CHECK_EQ(scored->subject_value, pawn_of(env, vip).kind_def->combat_power);
  CHECK(scored->bleed_rate >= 0.0f);
  CHECK(scored->permanent_harm >= 0.0f);
  check_outcome_events(env, log);
}

TEST_CASE("rewards: raiders ordered to shoot the killbox's turrets and doors damage colony structures, tagged") {
  Env env(world_test::vanilla_pack(), config_for(library_spec("raid_killbox_8v5"), {"vanilla", "policy"}));
  SlotBuffers buffers(env);
  const StepResult* result = &env.reset(1, buffers.view());
  const ObservationSchema& schema = env.schema();
  const TokenFamily& structures = schema.family("structure");
  const auto flag = [&](int slot, int row, std::string_view field) {
    return slot_feature(env, buffers, slot, "structure", row, field) != 0.0f;
  };
  std::vector<RewardEvent> damage;
  int orders = 0;
  const auto hit_target = [](const RewardEvent& e) { return (e.tags & (reward_tag::kTurret | reward_tag::kDoor)) != 0; };
  while (result->outcome.state == EpisodeState::Running && result->tick < 6000 &&
         std::ranges::none_of(damage, hit_target)) {
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) {
      const std::span<const std::uint8_t> mask = buffers.mask(env, d.slot);
      Action action{ActionKind::Continue, -1};
      // A shot at a turret or a door when one is legal, else toward the
      // colony (the candidate rows after the current cell).
      for (int row = 0; row < structures.max_rows && action.kind == ActionKind::Continue; ++row) {
        const int option = attack_option(kStructureSlotBase + row, kVerbSlotPrimary);
        if (mask[static_cast<std::size_t>(schema.attack_mask_offset + option)] == 0) continue;
        if (flag(d.slot, row, "turret") || flag(d.slot, row, "door")) action = Action{ActionKind::Attack, option};
      }
      if (action.kind == ActionKind::Attack) {
        ++orders;
      } else {
        const Pawn& pawn = pawn_of(env, d.pawn);
        const bool walking = pawn.ai.intent.kind == IntentKind::Move && pawn.position != pawn.ai.intent.target.cell_of();
        const int move = first_legal(mask, schema.move_mask_offset + 1, kMaxCandidates - 1);
        if (!walking && move >= 0) action = Action{ActionKind::Move, move + 1};
      }
      actions.push_back(action);
    }
    result = &env.step(actions, buffers.view());
    for (const RewardEvent& e : result->rewards) {
      if (e.component == RewardComponent::ColonyStructureDamaged ||
          e.component == RewardComponent::ColonyStructureDestroyed) {
        damage.push_back(e);
      }
    }
  }
  CHECK(orders > 0);
  REQUIRE(!damage.empty());
  const FactionId colony = env.instance().teams[0].faction;
  for (const RewardEvent& e : damage) {
    CHECK_EQ(env.episode().team_of(e.pawn), 1);
    const Thing& structure = *env.simulation().world().find(e.subject);
    CHECK_EQ(structure.faction, colony);
    CHECK(e.value > 0.0f);
    CHECK(e.value <= 1.0f);
    CHECK(e.subject_value > 0.0f);
    CHECK(e.tags != 0u);
  }
  CHECK(std::ranges::any_of(damage, hit_target));
}

TEST_CASE("rewards: a raider destroying a colony building and setting one alight, once per building") {
  Env env(world_test::vanilla_pack(), config_for(library_spec("raid_killbox_8v5"), {"vanilla", "vanilla"}));
  SlotBuffers buffers(env);
  env.reset(1, buffers.view());
  World& world = env.simulation().world();
  Pawn& raider = pawn_of(env, team_pawns(env, 1)[0]);
  const FactionId colony = env.instance().teams[0].faction;
  // The colony's sandbags (a cover building) and a building that can burn
  // where a fire can start.
  Building* sandbags = nullptr;
  Building* flammable = nullptr;
  for (const auto& thing : world.things()) {
    Building* building = thing->spawned ? as_building(*thing) : nullptr;
    if (building == nullptr || building->faction != colony) continue;
    if (sandbags == nullptr && building->def->def_name == "Sandbags") sandbags = building;
    if (flammable == nullptr && combat::flammable_now(world, *building) &&
        combat::chance_to_start_fire_in(world, building->position) > 0.0f && building != sandbags) {
      flammable = building;
    }
  }
  REQUIRE(sandbags != nullptr);
  REQUIRE(flammable != nullptr);

  std::vector<RewardEvent> events;
  const auto collect = [&] {
    const StepResult& result = env.step({}, buffers.view(), 1);
    events.insert(events.end(), result.rewards.begin(), result.rewards.end());
  };
  for (int i = 0; i < 100 && !sandbags->destroyed; ++i) {
    DamageInfo dinfo = bullet(env, 30.0f, &raider);
    combat::take_damage(world, *sandbags, dinfo);
  }
  REQUIRE(sandbags->destroyed);
  collect();
  float damaged = 0.0f;
  int destroyed = 0;
  for (const RewardEvent& e : events) {
    if (e.subject != sandbags->id) continue;
    CHECK_EQ(e.pawn, raider.id);
    CHECK((e.tags & reward_tag::kCover) != 0);
    if (e.component == RewardComponent::ColonyStructureDamaged) damaged += e.value;
    if (e.component == RewardComponent::ColonyStructureDestroyed) {
      ++destroyed;
      CHECK_EQ(e.value, 1.0f);
    }
  }
  // The shares add up to the whole of MaxHitPoints the sandbags had.
  CHECK_NEAR(damaged, 1.0f, 1e-4f);
  CHECK_EQ(destroyed, 1);

  // FireUtility.TryStartFireIn with the raider as instigator on the
  // building's cell: one event, and none for a second fire there.
  Thing& hidden = make_thing(world, &world.pack().get<ThingDef>("HiddenConduit"));
  hidden.faction = colony;
  env.simulation().spawn(hidden, flammable->position);
  events.clear();
  REQUIRE(combat::try_start_fire_in(world, flammable->position, 0.5f, &raider));
  collect();
  int ignited = 0;
  for (const RewardEvent& e : events) {
    if (e.component != RewardComponent::FireIgnitedOnColony) continue;
    ++ignited;
    CHECK_EQ(e.pawn, raider.id);
    CHECK_EQ(e.subject, flammable->id);
    CHECK((e.tags & reward_tag::kFlammable) != 0);
  }
  CHECK_EQ(ignited, 1);

  Thing& conduit = make_thing(world, &world.pack().get<ThingDef>("PowerConduit"));
  conduit.faction = colony;
  env.simulation().spawn(conduit, Cell(1, 1));
  events.clear();
  combat::take_damage(world, conduit, bullet(env, 30.0f, &raider));
  collect();
  REQUIRE(std::ranges::any_of(events, [&](const RewardEvent& event) {
    return event.subject == conduit.id && event.component == RewardComponent::ColonyStructureDamaged &&
           (event.tags & reward_tag::kPower) != 0 && event.subject_value > 0.0f;
  }));
}
