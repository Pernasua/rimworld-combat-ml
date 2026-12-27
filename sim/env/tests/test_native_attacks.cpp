#include "env_fixture.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/data/ability_defs.hpp"

namespace rwsim::env_test {
namespace {

Pawn& spawn_kind(Scene& scene, std::string_view name, Cell cell) {
  const auto& kind = scene.pack->get<PawnKindDef>(name);
  Pawn& pawn = *as_pawn(make_thing(scene.world, kind.race));
  pawn.kind_def = &kind;
  pawn.faction = scene.pirates->id;
  pawn.age_biological_ticks = 2LL * ticks::kPerYear;
  for (const AbilityDef* ability : kind.abilities) combat::gain_ability(pawn, *ability);
  spawn(scene.world, pawn, cell);
  return pawn;
}

}  // namespace

TEST_CASE("native attacks: the centurion's mounted gun is visible but never an ordered weapon") {
  Scene scene;
  Pawn& observer = scene.spawn_human(scene.colony, {5, 10});
  Pawn& centurion = spawn_kind(scene, "Mech_Centurion", {12, 10});
  const auto fight = skirmish({&observer}, {&centurion});
  scene.observe(fight, observer);
  REQUIRE(scene.row_valid("enemy", 0));
  // CompTurretGun.AttackVerb is Gun_ChargeBlasterTurret. The normal primary slot stays empty.
  CHECK_EQ(scene.feature("enemy", 0, "weapon_ranged"), 1.0f);
  CHECK_NEAR(scene.feature("enemy", 0, "weapon_range"), 44.9f / 40.0f, 1e-6f);
  CHECK(scene.feature("enemy", 0, "their_hit_chance") > 0.0f);
  CHECK(scene.feature("enemy", 0, "their_dps") > 0.0f);
  CHECK(primary(centurion) == nullptr);
}

TEST_CASE("native attacks: entity projectiles use their ability's range and cooldown") {
  for (std::string_view name : {"Gorehulk", "Trispike", "Toughspike", "Fingerspike"}) {
    Scene scene;
    Pawn& observer = scene.spawn_human(scene.colony, {5, 10});
    Pawn& enemy = spawn_kind(scene, name, {8, 10});
    const auto fight = skirmish({&observer}, {&enemy});
    scene.observe(fight, observer);
    REQUIRE(scene.row_valid("enemy", 0));
    // Verb_AbilityShoot uses its own projectile, then starts the ability cooldown.
    const float range = name == "Gorehulk" ? 17.9f : name == "Fingerspike" ? 3.9f : 5.9f;
    CHECK_EQ(scene.feature("enemy", 0, "weapon_ranged"), 1.0f);
    CHECK_NEAR(scene.feature("enemy", 0, "weapon_range"), range / 40.0f, 1e-6f);
    CHECK(scene.feature("enemy", 0, "their_hit_chance") > 0.0f);
    CHECK_EQ(scene.feature("enemy", 0, "ready_abilities_count"), 0.25f);
    auto* ability = combat::get_ability(enemy, *enemy.kind_def->abilities.front());
    REQUIRE(ability != nullptr);
    combat::start_cooldown(scene.world, *ability, 120);
    scene.observe(fight, observer);
    CHECK_EQ(scene.feature("enemy", 0, "ready_abilities_count"), 0.0f);
    CHECK_EQ(scene.feature("enemy", 0, "weapon_ranged"), 1.0f);
  }
}

TEST_CASE("native attacks: a devourer's leap is a ready ability alongside its melee attack") {
  Scene scene;
  Pawn& observer = scene.spawn_human(scene.colony, {5, 10});
  Pawn& enemy = spawn_kind(scene, "Devourer", {12, 10});
  scene.observe(skirmish({&observer}, {&enemy}), observer);
  REQUIRE(scene.row_valid("enemy", 0));
  CHECK_EQ(scene.feature("enemy", 0, "weapon_ranged"), 0.0f);
  CHECK(scene.feature("enemy", 0, "melee_dps") > 0.0f);
  CHECK_EQ(scene.feature("enemy", 0, "ready_abilities_count"), 0.25f);
}

TEST_CASE("native attacks: Gorehulk releases the actual spine projectile after warmup") {
  Scene scene;
  Pawn& target = scene.spawn_human(scene.colony, {10, 10});
  Pawn& caster = spawn_kind(scene, "Gorehulk", {5, 10});
  auto* shot = combat::get_ability(caster, *caster.kind_def->abilities.front());
  REQUIRE(shot != nullptr);
  const auto verb = combat::ability_verb_ref(caster, *shot);
  REQUIRE(combat::start_attack(scene.world, caster, verb, LocalTarget(&target)));
  // SpineLaunch_Gorehulk warms up for half a second. Verb_AbilityShoot.TryCastShot
  // spends its 130 tick cooldown only on successful launch.
  for (int i = 0; i < 29; ++i) scene.tick_world();
  CHECK(!combat::on_cooldown(*shot));
  scene.tick_world();
  CHECK_EQ(shot->verb.last_shot_tick, scene.world.tick());
  CHECK_EQ(combat::cooldown_ticks_remaining(scene.world, *shot), 130);
  CHECK(!combat::can_cast(scene.world, caster, *shot));
  for (int i = 0; i < 130; ++i) {
    scene.tick_world();
    combat::abilities_tick(scene.world, caster);
  }
  CHECK(combat::can_cast(scene.world, caster, *shot));
}

}  // namespace rwsim::env_test
