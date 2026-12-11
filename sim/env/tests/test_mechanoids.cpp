#include <algorithm>
#include <set>

#include "ce_env_fixture.hpp"
#include "rwsim/ai/think_tree.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/health/health.hpp"

namespace rwsim::env_test {

TEST_CASE("Mixed combat mechanoids fight through the v4 and v4_ce environment") {
  constexpr std::string_view fight = R"({
    "format":"rwsim-scenario-1", "name":"mixed_mechs", "map":{"generator":"open","size":40},
    "teams":[
      {"faction":"Mechanoid","side":"west","squads":[
        {"lord":"assault_colony","pawns":[{"kind":"Mech_Militor"},{"kind":"Mech_Scyther"},
          {"kind":"Mech_Lancer"},{"kind":"Mech_Pikeman"},{"kind":"Mech_CentipedeGunner"}]}]},
      {"faction":"PlayerColony","side":"east","squads":[
        {"lord":"none","drafted":true,"pawns":[{"kind":"Colonist","weapon":"Gun_AssaultRifle"},
          {"kind":"Colonist","weapon":"Gun_AssaultRifle"}]}]}],
    "options":{"timeout_ticks":2500}
  })";
  for (const bool ce : {false, true}) {
    auto pack = ce ? ce_pack() : world_test::vanilla_pack();
    Json doc = Json::parse(fight);
    if (ce) {
      doc.set("ruleset", "combat_extended");
      doc.set("mod_packs", Json::parse(R"(["mods/combat_extended.json"])"));
    }
    const auto spec = scenario::ScenarioSpec::from_json(doc, *pack);
    for (const bool policy : {false, true}) {
      auto config = ce_config_for(spec, {policy ? "policy" : "vanilla", "vanilla"}, env::TierSettings::low());
      config.observation_schema = ce ? "v4_ce" : "v4";
      env::Env env(pack, config);
      SlotBuffers buffers(env);
      const env::StepResult& result = env.reset(1, buffers.view());
      CHECK_EQ(result.decisions.size(), policy ? 1U : 0U);
      int mechs = 0;
      for (const Pawn* pawn : env.simulation().world().pawns()) {
        if (!race_props(*pawn).is_mechanoid()) continue;
        ++mechs;
        CHECK(!pawn->ai.needs.mood.has_value());
        CHECK_EQ(health::pain_total(*pawn), 0.0f);
        CHECK_EQ(health::bleed_rate_total(*pawn), 0.0f);
        CHECK(!combat::ce::suppressable(*pawn));
        const auto* participant = env.episode().participant(pawn->id);
        REQUIRE(participant != nullptr);
        REQUIRE(participant->tactical_tier.has_value());
        CHECK(*participant->tactical_tier == env::TierSettings::unshackled());
        if (policy) {
          REQUIRE(pawn->ai.cur_job && pawn->ai.cur_job->job_giver != nullptr);
          CHECK_EQ(pawn->ai.cur_job->job_giver->class_name, "JobGiver_ExternalIntent");
        }
        if (const Thing* weapon = primary(*pawn); ce && weapon != nullptr && weapon->ammo_user) {
          CHECK(combat::ce::cur_mag_count(*weapon) > 0);
        }
        CHECK(pawn->kind_def->def_name == "Mech_Scyther" || primary(*pawn) != nullptr);
      }
      CHECK_EQ(mechs, 5);
      std::set<ThingId> decided;
      const env::StepResult* step = &result;
      while (step->outcome.state == env::EpisodeState::Running && step->tick < 250) {
        std::vector<env::Action> actions(step->decisions.size(), env::Action{env::ActionKind::Idle});
        for (const env::DecisionRequest& d : step->decisions) {
          decided.insert(d.pawn);
          CHECK(buffers.mask(env, d.slot)[static_cast<std::size_t>(env::ActionKind::Idle)] != 0);
        }
        step = &env.step(actions, buffers.view(), 50);
      }
      CHECK_EQ(decided.size(), policy ? 5U : 0U);
      CHECK(step->tick > 0);
    }
  }
}

TEST_CASE("Combat mechanoids keep generated weapons, an integrated shield, bubbles and the mounted turret") {
  constexpr std::string_view fight = R"({
    "format":"rwsim-scenario-1", "name":"combat_mechs", "map":{"generator":"open","size":40},
    "teams":[
      {"faction":"Mechanoid","side":"west","squads":[{"lord":"assault_colony","pawns":[
        {"kind":"Mech_Militor"},{"kind":"Mech_Scyther"},{"kind":"Mech_Lancer"},{"kind":"Mech_Pikeman"},
        {"kind":"Mech_CentipedeGunner"},{"kind":"Mech_CentipedeBlaster"},{"kind":"Mech_CentipedeBurner"},
        {"kind":"Mech_Scorcher"},{"kind":"Mech_Tesseron"},{"kind":"Mech_Tunneler"},{"kind":"Mech_Cyclops"},
        {"kind":"Mech_Centurion"},{"kind":"Mech_Legionary"}]}]},
      {"faction":"PlayerColony","side":"east","squads":[
        {"lord":"none","drafted":true,"pawns":[{"kind":"Colonist","weapon":"Gun_AssaultRifle"},
          {"kind":"Colonist","weapon":"Gun_AssaultRifle"}]}]}],
    "options":{"timeout_ticks":2500}
  })";
  for (const bool ce : {false, true}) {
    auto pack = ce ? ce_pack() : world_test::vanilla_pack();
    Json doc = Json::parse(fight);
    if (ce) {
      doc.set("ruleset", "combat_extended");
      doc.set("mod_packs", Json::parse(R"(["mods/combat_extended.json"])"));
    }
    const auto spec = scenario::ScenarioSpec::from_json(doc, *pack);
    auto config = ce_config_for(spec, {"vanilla", "vanilla"});
    config.observation_schema = ce ? "v4_ce" : "v4";
    env::Env env(pack, config);
    SlotBuffers buffers(env);
    env.reset(1, buffers.view());
    const Pawn* centurion = nullptr;
    const Pawn* tunneler = nullptr;
    int mechs = 0;
    for (const Pawn* pawn : env.simulation().world().pawns()) {
      if (!race_props(*pawn).is_mechanoid()) continue;
      ++mechs;
      env.observe(pawn->id, {buffers.features, buffers.token_mask, buffers.action_mask});
      CHECK(buffers.mask(env, 0)[static_cast<std::size_t>(env::ActionKind::Continue)] != 0);
      const std::string_view kind = pawn->kind_def->def_name;
      if (kind == "Mech_Centurion") centurion = pawn;
      if (kind == "Mech_Tunneler") tunneler = pawn;
      if (kind == "Mech_Centurion" || kind == "Mech_Legionary") CHECK(pawn->interceptor.has_value());
      if (!pawn->kind_def->weapon_tags.empty()) CHECK(primary(*pawn) != nullptr);
    }
    CHECK_EQ(mechs, 13);
    REQUIRE(centurion != nullptr);
    REQUIRE(centurion->combat.mounted_turret.has_value());
    REQUIRE(tunneler != nullptr);

    env.step({}, buffers.view(), 1000);
    CHECK(tunneler->combat.shield.has_value());
    CHECK(std::ranges::any_of(centurion->combat.verbs, [&](const VerbInstance& verb) {
      return verb.ref.owner == centurion->combat.mounted_turret->gun->id && verb.last_shot_tick >= 0;
    }));
  }
}

}  // namespace rwsim::env_test
