// Active mech bosses in a fight. Reference: CompMechCarrier.TrySpawnPawns,
// JobGiver_AIResurrectTarget, CompAbilityEffect_ResurrectMech.Apply.
#include <string>
#include <string_view>
#include <vector>

#include "ce_scenario_fixture.hpp"
#include "rwsim/ai/ai.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/mech_support.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/health/health.hpp"
#include "scenario_run_fixture.hpp"

namespace rwsim::scenario_test {
namespace {

scenario::BuiltScenario battle(std::string_view pawns, bool ce = false) {
  std::string text = R"({
    "format":"rwsim-scenario-1", "name":"mech_support", "map":{"generator":"open","size":40},
    "teams":[
      {"faction":"PlayerColony","side":"west","squads":[{"pawns":[{"kind":"Colonist"}],"drafted":true,"lord":"none"}]},
      {"faction":"Mechanoid","side":"east","squads":[{"lord":"assault_colony","pawns":[)";
  text += pawns;
  text += "]}]}]";
  if (ce) text += R"(,"ruleset":"combat_extended","mod_packs":["mods/combat_extended.json"])";
  text += "}";
  auto pack = ce ? ce_pack() : vanilla_pack();
  return scenario::make_simulation(pack, scenario::ScenarioSpec::from_json(Json::parse(text), *pack), 55, data_dir());
}

Pawn& first(World& world, std::string_view kind) {
  for (Pawn* p : world.pawns()) {
    if (p->spawned && p->kind_def->def_name == kind) return *p;
  }
  throw std::runtime_error("no spawned " + std::string(kind));
}

}  // namespace

TEST_CASE("mech support: a war queen releases three armed urchins who die with their carrier") {
  for (const bool ce : {false, true}) {
    auto fight = battle(R"({"kind":"Mech_Warqueen"})", ce);
    World& world = fight.sim->world();
    Pawn& queen = first(world, "Mech_Warqueen");
    CHECK_EQ(combat::carrier_reserve(queen), 24);
    CHECK_EQ(combat::ready_reinforcements(world, queen), 3);
    queen.ai.mind.enemy_target = &first(world, "Colonist");
    fight.sim->run(300);
    std::vector<Pawn*> children;
    for (Pawn* other : world.pawns()) {
      if (other->kind_def->def_name != "Mech_WarUrchin") continue;
      children.push_back(other);
      REQUIRE(other->spawned);
      CHECK_EQ(other->faction, queen.faction);
      CHECK_EQ(other->ai.lord, queen.ai.lord);
      REQUIRE(primary(*other) != nullptr);
      CHECK_EQ(primary(*other)->def->def_name, "Gun_Spiner");
    }
    REQUIRE(children.size() == 3);
    CHECK_EQ(combat::carrier_reserve(queen), 21);
    CHECK_EQ(combat::ready_reinforcements(world, queen), 0);
    health::kill(world, queen, nullptr);
    for (const Pawn* child : children) CHECK(child->dead());
  }
}

TEST_CASE("mech support: apocriton restores nearby mechs with their guns after its warmup") {
  for (const bool ce : {false, true}) {
    auto fight = battle(R"({"kind":"Mech_Apocriton"},{"kind":"Mech_Militor"},{"kind":"Mech_Lancer"})", ce);
    auto& sim = *fight.sim;
    World& world = sim.world();
    Pawn& boss = first(world, "Mech_Apocriton");
    Pawn& light = first(world, "Mech_Militor");
    Pawn& medium = first(world, "Mech_Lancer");
    REQUIRE(light.position.in_hor_dist_of(medium.position, 5));
    const auto* part = health::not_missing_parts(light).front();
    auto injury = health::make_hediff(world, light, world.pack().get<HediffDef>("Cut"), part);
    injury.severity = 6.0f;
    health::add_hediff(world, light, injury, part);
    health::kill(world, light, nullptr);
    health::kill(world, medium, nullptr);
    const auto* spell = combat::get_ability(boss, world.pack().get<AbilityDef>("ResurrectionMech"));
    REQUIRE(spell != nullptr);
    CHECK_EQ(spell->resurrection_charges, 30);
    for (int i = 0; i < 600 && !combat::casting(boss, *spell); ++i) sim.tick();
    REQUIRE(combat::casting(boss, *spell));
    sim.run(220);
    CHECK(light.dead());
    CHECK(medium.dead());
    for (int i = 0; i < 100 && light.dead(); ++i) sim.tick();
    REQUIRE(!light.dead() && !medium.dead());
    for (const auto* pawn : {&light, &medium}) {
      CHECK(pawn->spawned);
      CHECK(!pawn->downed());
      CHECK(primary(*pawn) != nullptr);
      CHECK_EQ(pawn->combat.stagger_ticks_left, 60);
      CHECK(pawn->ai.lord != kNoLord);
    }
    CHECK_EQ(spell->resurrection_charges, 26);
    CHECK(combat::on_cooldown(*spell));
    REQUIRE(light.health.hediffs.size() == 1);
    CHECK_NEAR(light.health.hediffs.front().severity, 3.0f, 0.001f);
  }
}

TEST_CASE("mech support: resurrection needs a recent friendly corpse and enough charges") {
  auto fight = battle(R"({"kind":"Mech_Apocriton"},{"kind":"Mech_Lancer"})");
  World& world = fight.sim->world();
  Pawn& boss = first(world, "Mech_Apocriton");
  Pawn& lancer = first(world, "Mech_Lancer");
  auto* spell = combat::get_ability(boss, world.pack().get<AbilityDef>("ResurrectionMech"));
  REQUIRE(spell != nullptr);
  CHECK(!combat::can_apply_on(world, boss, *spell, &lancer));
  health::kill(world, lancer, nullptr);
  REQUIRE(lancer.holder);
  const auto can_raise = [&] { return combat::can_apply_on(world, boss, *spell, lancer.holder); };
  CHECK(can_raise());
  lancer.faction = first(world, "Colonist").faction;
  CHECK(!can_raise());
  lancer.faction = boss.faction;
  spell->resurrection_charges = 2;
  CHECK(!can_raise());
  spell->resurrection_charges = 3;
  world.set_tick(world.tick() + 3600);
  CHECK(can_raise());
  world.set_tick(world.tick() + 1);
  CHECK(!can_raise());
}

}  // namespace rwsim::scenario_test
