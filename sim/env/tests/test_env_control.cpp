// External control through the Env (SIM-BUILD-PLAYBOOK Override 2; the env
// brief's Control and Control table): Idle waits without attacking while a
// vanilla drafted pawn and a pawn without an intent fire from their wait;
// Idle ends an aim but not a cooldown; a player order wins over the intent,
// which resumes after it; the control table's rows.

#include <string>

#include "env_run_fixture.hpp"
#include "rwsim/ai/ai.hpp"
#include "rwsim/data/job_defs.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// A drafted colonist with a pistol on the west edge against a pirate with a
// steel knife assaulting from the east.
constexpr std::string_view kKnifeDuel = R"({
  "format": "rwsim-scenario-1",
  "name": "knife_duel",
  "map": {"generator": "open", "size": 40},
  "teams": [
    {"faction": "PlayerColony", "side": "west", "squads": [
      {"pawns": [{"kind": "Colonist", "weapon": "Gun_Autopistol"}], "lord": "none", "drafted": true}]},
    {"faction": "Pirate", "side": "east", "squads": [
      {"pawns": [{"kind": "Pirate", "weapon": "MeleeWeapon_Knife", "weapon_stuff": "Steel"}], "lord": "assault_colony"}]}
  ]
})";

Action kind_action(ActionKind kind) { return {kind, -1}; }

struct KnifeRun {
  bool adjacent = false;
  int colonist_attack_tick = -99999;
  float colonist_damage_dealt = 0.0f;
};

// Runs the knife duel, answering the colonist's decisions with the action,
// until the pirate has stood next to the colonist for 120 ticks or the fight
// ends.
KnifeRun run_knife_duel(const std::string& colonist_control, ActionKind answer) {
  Env env(world_test::vanilla_pack(), config_for(spec_from(kKnifeDuel), {colonist_control, "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult* result = &env.reset(7, buffers.view());
  const ThingId colonist_id = team_pawns(env, 0)[0];
  const ThingId pirate_id = team_pawns(env, 1)[0];
  KnifeRun run;
  RunLog log;
  int adjacent_ticks = 0;
  while (result->outcome.state == EpisodeState::Running && adjacent_ticks < 120 && result->tick < 4000) {
    absorb(log, *result);
    std::vector<Action> actions(result->decisions.size(), kind_action(answer));
    result = &env.step(actions, buffers.view(), 1);
    const Pawn& colonist = pawn_of(env, colonist_id);
    const Pawn& pirate = pawn_of(env, pirate_id);
    if (pirate.spawned && colonist.spawned && pirate.position.adjacent_to_8way(colonist.position)) {
      run.adjacent = true;
      ++adjacent_ticks;
    }
  }
  absorb(log, *result);
  run.colonist_attack_tick = pawn_of(env, colonist_id).ai.mind.last_attack_target_tick;
  run.colonist_damage_dealt = reward_sum(log, colonist_id, RewardComponent::DamageDealt);
  return run;
}

}  // namespace

TEST_CASE("control: an Idle policy pawn never attacks the enemy next to it; a vanilla drafted pawn does") {
  const KnifeRun idle = run_knife_duel("policy", ActionKind::Idle);
  CHECK(idle.adjacent);
  // JobDriver_Wait.CheckForAutoAttack does nothing for an Idle intent: no
  // melee blow, no shot, so no verb ever went off (lastAttackTargetTick keeps
  // its initializer) and no damage.
  CHECK_EQ(idle.colonist_attack_tick, -99999);
  CHECK_EQ(idle.colonist_damage_dealt, 0.0f);

  const KnifeRun vanilla = run_knife_duel("vanilla", ActionKind::Continue);
  CHECK(vanilla.adjacent);
  CHECK(vanilla.colonist_attack_tick > 0);
  CHECK(vanilla.colonist_damage_dealt > 0.0f);

  // Continue without an intent holds the cell in Wait_Combat, which fires at
  // targets of opportunity as a waiting vanilla pawn does.
  const KnifeRun held = run_knife_duel("policy", ActionKind::Continue);
  CHECK(held.adjacent);
  CHECK(held.colonist_attack_tick > 0);
}

TEST_CASE("control: Idle ends an aim at once but never a cooldown, and the idle pawn starts no new aim") {
  // Gun_SniperRifle: warmup 3.5 s (210 ticks times the aiming delay factor),
  // cooldown 1.5 s, so the 30 tick floor lands inside both.
  scenario::ScenarioSpec spec = colonist_duel();
  spec.teams[0].squads[0].pawns[0].weapon = "Gun_SniperRifle";
  spec.teams[1].squads[0].lord = scenario::SquadLord::DefendPoint;
  Env env(world_test::vanilla_pack(), config_for(spec, {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult* result = &env.reset(5, buffers.view());
  const ThingId me = team_pawns(env, 0)[0];
  bool warmup_checked = false;
  bool cooldown_checked = false;
  while (result->outcome.state == EpisodeState::Running && !(warmup_checked && cooldown_checked) &&
         result->tick < 3000) {
    if (result->decisions.empty()) {
      result = &env.step({}, buffers.view());
      continue;
    }
    Pawn& pawn = pawn_of(env, me);
    const StanceKind stance = pawn.combat.stance.kind;
    const std::span<const std::uint8_t> mask = buffers.mask(env, 0);
    const bool busy = pawn.ai.intent.kind == IntentKind::Attack;
    if (busy && stance == StanceKind::Warmup && !warmup_checked) {
      result = &env.step(std::vector<Action>{kind_action(ActionKind::Idle)}, buffers.view(), 0);
      // CancelBusyStanceSoft from the intent job's cleanup ends the warmup.
      CHECK(pawn.combat.stance.kind == StanceKind::Mobile);
      CHECK(pawn.ai.intent.kind == IntentKind::Idle);
      CHECK(pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def->def_name == "Wait_Combat");
      warmup_checked = true;
      continue;
    }
    if (busy && stance == StanceKind::Cooldown && !cooldown_checked) {
      const int left = pawn.combat.stance.ticks_left;
      result = &env.step(std::vector<Action>{kind_action(ActionKind::Idle)}, buffers.view(), 0);
      CHECK(pawn.combat.stance.kind == StanceKind::Cooldown);
      CHECK_EQ(pawn.combat.stance.ticks_left, left);
      // The cooldown runs out and the idle pawn aims at nothing until it
      // decides again.
      while (result->decisions.empty() && result->outcome.state == EpisodeState::Running) {
        result = &env.step({}, buffers.view(), 1);
        CHECK(pawn.combat.stance.kind != StanceKind::Warmup);
      }
      cooldown_checked = true;
      continue;
    }
    // Attack the enemy whenever the mask allows, else wait.
    const ObservationSchema& schema = env.schema();
    const int option = first_legal(mask, schema.attack_mask_offset, kMaxAttackOptions);
    const Action action = option >= 0 ? Action{ActionKind::Attack, option} : kind_action(ActionKind::Continue);
    result = &env.step(std::vector<Action>{action}, buffers.view());
  }
  CHECK(warmup_checked);
  CHECK(cooldown_checked);
}

TEST_CASE("control: a player order wins over the intent and the intent resumes after it") {
  Env env(world_test::vanilla_pack(), config_for(colonist_duel(), {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult* result = &env.reset(2, buffers.view());
  REQUIRE(result->decisions.size() == std::size_t{1});
  result = &env.step(std::vector<Action>{kind_action(ActionKind::Idle)}, buffers.view(), 0);
  Pawn& pawn = pawn_of(env, team_pawns(env, 0)[0]);
  REQUIRE(pawn.ai.intent.kind == IntentKind::Idle);
  game::Simulation& sim = env.simulation();
  const Cell start = pawn.position;
  const Cell order = start + Cell(0, 4);
  REQUIRE(order_goto(sim.world(), sim.ai(), pawn, order));
  REQUIRE(pawn.ai.cur_job.has_value());
  CHECK(pawn.ai.cur_job->player_forced);
  CHECK(!env.control().externally_controlled(sim.world(), pawn));
  // The order runs to its end while the pawn does not decide.
  for (int i = 0; i < 400 && pawn.ai.cur_job.has_value() && pawn.ai.cur_job->player_forced; ++i) {
    std::vector<Action> actions(result->decisions.size(), kind_action(ActionKind::Continue));
    for (const DecisionRequest& d : result->decisions) CHECK(d.pawn != pawn.id);
    result = &env.step(actions, buffers.view(), 1);
  }
  CHECK(pawn.position != start);
  // Back under the insert: the Idle intent's wait.
  CHECK(env.control().externally_controlled(sim.world(), pawn));
  CHECK(pawn.ai.intent.kind == IntentKind::Idle);
  REQUIRE(pawn.ai.cur_job.has_value());
  CHECK(pawn.ai.cur_job->job_giver == &env.controller().intent_giver());
  CHECK_EQ(pawn.ai.cur_job->def->def_name, std::string("Wait_Combat"));
}

TEST_CASE("control table: duty rows, the leash and the lordless pawns") {
  Env env(world_test::vanilla_pack(), config_for(colonist_duel(), {"policy", "policy"}));
  SlotBuffers buffers(env);
  env.reset(1, buffers.view());
  World& world = env.simulation().world();
  Pawn& colonist = pawn_of(env, team_pawns(env, 0)[0]);
  Pawn& pirate = pawn_of(env, team_pawns(env, 1)[0]);
  const ControlEntry& colonist_entry = *env.control().find(colonist.id);
  const ControlEntry& pirate_entry = *env.control().find(pirate.id);
  // A drafted colonist without a lord: controlled, no leash at radius 0.
  DutyControl control = duty_control(world, colonist, colonist_entry);
  CHECK(control.controlled);
  CHECK(!control.allowed_area.has_value());
  ControlEntry leashed = colonist_entry;
  leashed.leash_radius = 6.0f;
  control = duty_control(world, colonist, leashed);
  REQUIRE(control.allowed_area.has_value());
  CHECK(control.allowed_area->center == colonist_entry.leash_anchor);
  CHECK_EQ(control.allowed_area->radius, 6.0f);

  // The pirate's AssaultColony duty: controlled anywhere.
  REQUIRE(pirate.ai.mind.duty.has_value());
  CHECK_EQ(pirate.ai.mind.duty->def->def_name, std::string("AssaultColony"));
  control = duty_control(world, pirate, pirate_entry);
  CHECK(control.controlled);
  CHECK(!control.allowed_area.has_value());
  // The other rows, by duty (the lord's toils assign them in a fight).
  Duty saved = *pirate.ai.mind.duty;
  const auto with_duty = [&](std::string_view name, float radius) {
    Duty duty = saved;
    duty.def = &world.pack().get<DutyDef>(name);
    duty.focus = LocalTarget(Cell(20, 20));
    duty.radius = radius;
    pirate.ai.mind.duty = duty;
    return duty_control(world, pirate, pirate_entry);
  };
  control = with_duty("Defend", 28.0f);
  CHECK(control.controlled);
  REQUIRE(control.allowed_area.has_value());
  CHECK(control.allowed_area->center == Cell(20, 20));
  CHECK_EQ(control.allowed_area->radius, 28.0f);
  CHECK(with_duty("HuntEnemiesIndividual", -1.0f).controlled);
  for (const std::string_view left : {"ExitMapBest", "ExitMapRandom", "ExitMapBestAndDefendSelf", "Idle"}) {
    CHECK(!with_duty(left, -1.0f).controlled);
  }
  pirate.ai.mind.duty = saved;
  // A vanilla entry is never controlled.
  ControlEntry vanilla = pirate_entry;
  vanilla.controller = ControllerKind::Vanilla;
  CHECK(!duty_control(world, pirate, vanilla).controlled);
}

TEST_CASE("control table: a staging raider moves only inside its Defend circle") {
  // LordToil_Stage gives Defend at the staging cell with radius 28.
  scenario::ScenarioSpec spec = library_spec("duel_pistols");
  scenario::SquadSpec& squad = spec.teams[1].squads[0];
  squad.lord = scenario::SquadLord::StageThenAttack;
  squad.stage_cell = Cell(36, 20);
  Env env(world_test::vanilla_pack(), config_for(spec, {"vanilla", "policy"}));
  SlotBuffers buffers(env);
  const StepResult& result = env.reset(1, buffers.view());
  REQUIRE(result.decisions.size() == std::size_t{1});
  const Participant& raider = env.episode().teams[1].participants[0];
  REQUIRE(raider.allowed_area.has_value());
  CHECK(raider.allowed_area->center == Cell(36, 20));
  CHECK_EQ(raider.allowed_area->radius, 28.0f);
  CHECK_EQ(slot_feature(env, buffers, 0, "context", 0, "has_allowed_area"), 1.0f);
}
