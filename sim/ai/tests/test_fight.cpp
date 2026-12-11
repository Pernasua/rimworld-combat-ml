// Vanilla against vanilla: raiders on the AssaultColony duty against
// defenders on the Defend duty of LordJob_DefendPoint, each running the game's
// Humanlike and HumanlikeConstant trees, fight to a result; a melee raider
// closes on a shooter; and the same seed gives the same fight.

#include <array>
#include <memory>
#include <sstream>
#include <string>

#include "ai_fixture.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

struct Battle {
  Scene scene;
  Faction* outlanders = nullptr;
  std::vector<Pawn*> raiders;
  std::vector<Pawn*> defenders;

  explicit Battle(std::uint64_t seed = 7) : scene(IntVec2{40, 21}, seed) {
    scene.use_vanilla_trees();
    outlanders = &scene.world.make_faction(&scene.pack->get<FactionDef>("OutlanderCivil"), "Outlanders");
    set_relation(*outlanders, *scene.pirates, -100, FactionRelationKind::Hostile);
    set_relation(*outlanders, *scene.colony, 0, FactionRelationKind::Neutral);
  }

  Pawn& raider(Cell cell, std::string_view weapon, std::string_view stuff = {}) {
    Pawn& pawn = scene.spawn_human(scene.pirates, cell);
    scene.equip(pawn, weapon, stuff);
    raiders.push_back(&pawn);
    return pawn;
  }
  Pawn& defender(Cell cell, std::string_view weapon) {
    Pawn& pawn = scene.spawn_human(outlanders, cell);
    scene.equip(pawn, weapon);
    defenders.push_back(&pawn);
    return pawn;
  }
  void make_lords(Cell defend_point) {
    make_lord(scene.world, scene.ctx, *scene.pirates,
              std::make_unique<LordJob_AssaultColony>(scene.pirates, false, true, false, false, false), raiders);
    make_lord(scene.world, scene.ctx, *outlanders, std::make_unique<LordJob_DefendPoint>(defend_point), defenders);
  }

  static bool out_of_fight(const Pawn* pawn) { return pawn->dead() || pawn->downed() || !pawn->spawned; }
  bool decided() const {
    return std::ranges::all_of(raiders, out_of_fight) || std::ranges::all_of(defenders, out_of_fight);
  }

  // The state a fight leaves each tick: every pawn's cell, job and health.
  std::string digest() const {
    std::ostringstream out;
    for (const auto& thing : scene.world.things()) {
      const Pawn* pawn = as_pawn(*thing);
      if (pawn == nullptr) continue;
      out << pawn->id << ':' << pawn->position.x << ',' << pawn->position.z << ':' << Scene::job_name(*pawn) << ':'
          << pawn->health.hediffs.size() << ':' << static_cast<int>(pawn->health.state) << ';';
    }
    return out.str();
  }
};

}  // namespace

TEST_CASE("an assault raider and a defender with rifles fight to a result") {
  Battle battle;
  Pawn& raider = battle.raider(Cell(3, 10), "Gun_AssaultRifle");
  Pawn& defender = battle.defender(Cell(36, 10), "Gun_AssaultRifle");
  battle.make_lords(Cell(36, 10));
  bool raider_shot = false;
  bool defender_shot = false;
  for (int i = 0; i < 6000 && !battle.decided(); ++i) {
    battle.scene.tick();
    if (raider.spawned && raider.ai.mind.last_attack_target_tick > 0) raider_shot = true;
    if (defender.spawned && defender.ai.mind.last_attack_target_tick > 0) defender_shot = true;
  }
  // Both take aim at each other through their duties (AIFightEnemies and
  // AIDefendPoint), and one of them ends the fight down or dead.
  CHECK(battle.decided());
  CHECK(raider_shot);
  CHECK(defender_shot);
}

TEST_CASE("a knife raider closes on a shooter and strikes in melee") {
  Battle battle;
  Pawn& raider = battle.raider(Cell(10, 10), "MeleeWeapon_Knife", "Steel");
  Pawn& defender = battle.defender(Cell(22, 10), "Gun_AssaultRifle");
  battle.make_lords(Cell(22, 10));
  battle.scene.tick();
  // JobGiver_AIFightEnemies with a melee verb: AttackMelee on the target,
  // expiring after 360 to 480 ticks, rethought on expiry with enemies near.
  REQUIRE(raider.ai.cur_job.has_value());
  CHECK_EQ(Scene::job_name(raider), std::string("AttackMelee"));
  CHECK_EQ(raider.ai.cur_job->target_a.thing, static_cast<Thing*>(&defender));
  CHECK(raider.ai.cur_job->expiry_interval >= 360 && raider.ai.cur_job->expiry_interval <= 480);
  CHECK(raider.ai.cur_job->expire_requires_enemies_nearby);
  bool struck = false;
  for (int i = 0; i < 1500 && !struck && !battle.decided(); ++i) {
    battle.scene.tick();
    // Verb_MeleeAttack.TryCastShot makes the attacker the target's melee threat.
    struck = defender.ai.mind.melee_threat == &raider;
  }
  CHECK(struck);
}

TEST_CASE("the same seed gives the same vanilla fight tick for tick") {
  const auto run = [](std::uint64_t seed) {
    Battle battle(seed);
    battle.raider(Cell(3, 8), "Gun_AssaultRifle");
    battle.raider(Cell(3, 12), "MeleeWeapon_Knife", "Steel");
    battle.defender(Cell(36, 10), "Gun_AssaultRifle");
    battle.defender(Cell(35, 12), "Gun_AssaultRifle");
    battle.make_lords(Cell(35, 10));
    std::vector<std::string> states;
    for (int i = 0; i < 1500 && !battle.decided(); ++i) {
      battle.scene.tick();
      states.push_back(battle.digest());
    }
    return states;
  };
  const std::vector<std::string> first = run(11);
  const std::vector<std::string> second = run(11);
  CHECK(first == second);
  CHECK(first != run(12));
}
