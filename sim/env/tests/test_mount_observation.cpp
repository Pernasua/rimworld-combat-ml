#include <algorithm>

#include "ce_env_fixture.hpp"
#include "env_fixture.hpp"
#include "rwsim/ai/mannable_jobs.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/io.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/thing_utility.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

Action turret_action(const Env& env, const SlotBuffers& buffers, int slot, std::string_view flag,
                     const Building* emplacement = nullptr) {
  const auto& s = env.schema();
  const auto mask = buffers.mask(env, slot);
  for (int row = 0; row < kMaxAbilities; ++row) {
    if (mask[static_cast<std::size_t>(s.ability_mask_offset + row)] == 0 ||
        slot_feature(env, buffers, slot, "ability", row, flag) == 0.0f) continue;
    for (int target = 0; target < kAbilityTargets; ++target) {
      if (mask[static_cast<std::size_t>(s.ability_target1_mask_offset + row * kAbilityTargets + target)] == 0) continue;
      const Action use{ActionKind::UseAbility, row, target};
      if (emplacement == nullptr || env.resolve(slot, use).target.cell_of() == emplacement->position) return use;
    }
  }
  return {ActionKind::Continue};
}

}  // namespace

TEST_CASE("mount observations append the declared fields to both space schema families") {
  for (const ObservationSchema* schema : {&ObservationSchema::v4_mount(), &ObservationSchema::v4_ce_mount()}) {
    const auto& base = *schema->base;
    CHECK_EQ(ObservationSchema::named(schema->name), schema);
    const std::string path = "sim/env/tests/data/schema_" + schema->name + ".json";
    CHECK_EQ(schema_json(*schema).dump() + "\n", io::read_file(test::source_path(path)));
    CHECK_EQ(schema->token_mask_size, base.token_mask_size);
    CHECK_EQ(schema->action_mask_size, base.action_mask_size);
    for (const auto& family : base.families) {
      const auto& extended = schema->family(family.name);
      REQUIRE(extended.fields.size() >= family.fields.size());
      for (std::size_t i = 0; i < family.fields.size(); ++i) {
        CHECK_EQ(extended.fields[i].name, family.fields[i].name);
        CHECK_EQ(extended.fields[i].offset, family.fields[i].offset);
        CHECK_EQ(extended.fields[i].width, family.fields[i].width);
      }
    }
  }
}

TEST_CASE("mount policy holds through mortar loading, sets a forced target and dismounts") {
  for (const ActionKind departure : {ActionKind::Move, ActionKind::Attack, ActionKind::Continue}) {
    auto spec = library_spec("raid_mortar_battery");
    spec.teams[0].squads.erase(spec.teams[0].squads.begin());
    spec.teams[0].squads[0].pawns.resize(1);
    spec.teams[1].squads[0].pawns.resize(1);
    auto config = config_for(spec, {"policy", "policy"});
    config.observation_schema = "v4_mount";
    Env env(world_test::vanilla_pack(), config);
    SlotBuffers buffers(env);
    const StepResult* step = &env.reset(21, buffers.view());
    Pawn& crew = pawn_of(env, team_pawns(env, 0)[0]);
    Pawn& enemy = pawn_of(env, team_pawns(env, 1)[0]);
    World& world = env.simulation().world();
    const auto initial = std::ranges::find(step->decisions, crew.id, &DecisionRequest::pawn);
    REQUIRE(initial != step->decisions.end());
    const Action mount = turret_action(env, buffers, initial->slot, "is_man_turret");
    REQUIRE(mount.kind == ActionKind::UseAbility);
    auto& turret = *mannable_at(crew, env.resolve(initial->slot, mount).target.cell_of());
    // A single shell tests both the automatic supply job and exhaustion.
    bool kept_shell = false;
    for (const auto& thing : world.things()) {
      if (thing->def->def_name != "Shell_HighExplosive" || !thing->spawned) continue;
      if (!kept_shell) kept_shell = true;
      else destroy(world, *thing);
    }
    bool mounted = false;
    bool targeted = false;
    bool departed = false;
    for (int round = 0; round < 3000 && step->outcome.state == EpisodeState::Running; ++round) {
      std::vector<Action> actions;
      for (const auto& decision : step->decisions) {
        Action action{ActionKind::Idle};
        if (decision.pawn == crew.id) {
          if (round == 0) {
            action = mount;
          } else if (!targeted && manning_pawn(world, turret) == &crew) {
            mounted = true;
            CHECK_EQ(slot_feature(env, buffers, decision.slot, "self", 0, "is_manning_turret"), 1.0f);
            const Action designate = turret_action(env, buffers, decision.slot, "is_target_turret");
            if (designate.kind == ActionKind::UseAbility) {
              action = designate;
              targeted = true;
            }
          } else if (targeted && turret.turret->forced_target.is_valid()) {
            if (departure == ActionKind::Move) action = {ActionKind::Move, 0};
            if (departure == ActionKind::Attack) {
              // The colonist's revolver has a legal personal shot well
              // inside the mortar's minimum range.
              if (enemy.position.x > 45) set_position(enemy, crew.position + Cell(0, -5));
              const auto mask = buffers.mask(env, decision.slot);
              const int attack = first_legal(mask, env.schema().attack_mask_offset, env.schema().verb_slots);
              if (attack >= 0) action = {ActionKind::Attack, attack};
            }
            departed = action.kind == departure;
          }
        }
        actions.push_back(action);
      }
      step = &env.step(actions, buffers.view(), 1);
      if (departed || (targeted && crew.ai.intent.kind == IntentKind::Idle)) break;
      CHECK(crew.ai.intent.kind == IntentKind::ManTurret);
    }
    CHECK(mounted);
    CHECK(targeted);
    if (departure == ActionKind::Continue) {
      CHECK(turret.turret->last_shot_tick >= 0);
      CHECK(crew.ai.intent.kind == IntentKind::Idle);
    } else {
      CHECK(departed);
      CHECK(crew.ai.intent.kind != IntentKind::ManTurret);
    }
    CHECK(!turret.turret->forced_target.is_valid());
  }
}

TEST_CASE("a CE policy holds its manning intent during reload and can cancel the queued return") {
  auto spec = ce_library_spec("ce_raid_manned_battery");
  spec.teams[0].squads.erase(spec.teams[0].squads.begin());
  spec.teams[0].squads[0].pawns.resize(1);
  auto config = ce_config_for(spec, {"policy", "policy"});
  config.observation_schema = "v4_ce_mount";
  Env env(ce_pack(), config);
  SlotBuffers buffers(env);
  const StepResult* step = &env.reset(2, buffers.view());
  Pawn& crew = pawn_of(env, team_pawns(env, 0)[0]);
  World& world = env.simulation().world();
  Building& mortar = *mannable_at(crew, {14, 20});
  int reload_seen = -1;
  bool ordered = false;
  bool dismounted = false;
  for (int round = 0; round < 7000 && step->outcome.state == EpisodeState::Running; ++round) {
    std::vector<Action> actions;
    for (const auto& decision : step->decisions) {
      Action action{ActionKind::Idle};
      if (decision.pawn == crew.id) {
        if (round == 0) {
          action = turret_action(env, buffers, decision.slot, "is_man_turret", &mortar);
          REQUIRE(action.kind == ActionKind::UseAbility);
        } else if (slot_feature(env, buffers, decision.slot, "self", 0, "manning_turret_reloading") == 1.0f) {
          CHECK(crew.ai.intent.kind == IntentKind::ManTurret);
          if (reload_seen < 0) reload_seen = step->tick;
          if (step->tick - reload_seen > 60) {
            action = {ActionKind::Move, 0};
            dismounted = true;
          }
        } else if (!ordered && manning_pawn(world, mortar) == &crew) {
          const Action target = turret_action(env, buffers, decision.slot, "is_target_turret");
          if (target.kind == ActionKind::UseAbility) {
            ordered = true;
            action = target;
          }
        }
      }
      actions.push_back(action);
    }
    step = &env.step(actions, buffers.view(), 1);
    if (dismounted) break;
  }
  CHECK(ordered);
  CHECK(reload_seen >= 0);
  CHECK(dismounted);
  CHECK(crew.ai.intent.kind == IntentKind::Move);
  CHECK(!mortar.turret->forced_target.is_valid());
  CHECK(std::ranges::none_of(crew.ai.job_queue, [&](const QueuedJob& job) {
    return job.job.target_a.thing == &mortar;
  }));
}
