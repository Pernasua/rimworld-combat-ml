#include "rwsim/combat/combat.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/test/test.hpp"
#include "../../world/tests/world_fixture.hpp"

using namespace rwsim;

namespace {

struct StrongSharpArmorStats : world_test::FakeStats {
  float stat_value(const Thing& thing, const StatDef& stat, bool post_process) const override {
    if (stat.def_name == "ArmorRating_Sharp") return 2.0f;
    return FakeStats::stat_value(thing, stat, post_process);
  }
};

}  // namespace

TEST_CASE("Thing.TakeDamage applies a bullet injury through health and armor") {
  world_test::Scene scene;
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  pawn.age_biological_ticks = 25 * ticks::kPerYear;
  const BodyPartRecord& torso = *health::body(pawn).core_part;
  const float starting_health = health::get_part_health(pawn, &torso);
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>("Bullet");
  dinfo.amount = 10.0f;
  dinfo.hit_part = torso.index;
  dinfo.ignore_armor = true;
  dinfo.allow_damage_propagation = false;

  const health::DamageResult result = combat::take_damage(scene.world, pawn, dinfo);

  CHECK(result.wounded);
  CHECK_NEAR(result.total_damage_dealt, 10.0f, 1e-6f);
  CHECK_NEAR(health::get_part_health(pawn, &torso), starting_health - 10.0f, 1e-6f);
  CHECK_EQ(result.last_hit_part(), &torso);
}

TEST_CASE("a fully rated flak vest deflects a sharp hit before natural armor") {
  world_test::Scene scene;
  StrongSharpArmorStats stats;
  scene.world.stats = &stats;
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  Thing& vest = scene.make("Apparel_FlakVest");
  pawn.apparel.push_back(&vest);
  const BodyPartRecord& torso = *health::body(pawn).core_part;
  const float starting_health = health::get_part_health(pawn, &torso);
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>("Bullet");
  dinfo.amount = 10.0f;
  dinfo.hit_part = torso.index;
  dinfo.allow_damage_propagation = false;

  const health::DamageResult result = combat::take_damage(scene.world, pawn, dinfo);

  CHECK(result.deflected);
  CHECK(result.diminished);
  CHECK_NEAR(result.total_damage_dealt, 0.0f, 1e-6f);
  CHECK_NEAR(health::get_part_health(pawn, &torso), starting_health, 1e-6f);
}

TEST_CASE("shield belts absorb ranged damage, recharge, and break on EMP without absorbing it") {
  world_test::Scene scene;
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  Thing& belt = scene.make("Apparel_ShieldBelt");
  pawn.apparel.push_back(&belt);

  for (int i = 0; i < 60; ++i) combat::gear_tick(scene.world, pawn);
  REQUIRE(pawn.combat.shield.has_value());
  CHECK_NEAR(pawn.combat.shield->energy, 0.13f, 1e-5f);

  DamageInfo bullet;
  bullet.def = &scene.pack->get<DamageDef>("Bullet");
  bullet.amount = 3.0f;
  CHECK(combat::pre_absorb_damage(scene.world, pawn, bullet));
  CHECK_NEAR(pawn.combat.shield->energy, 0.031f, 1e-5f);

  DamageInfo emp;
  emp.def = &scene.pack->get<DamageDef>("EMP");
  emp.amount = 50.0f;
  CHECK(!combat::pre_absorb_damage(scene.world, pawn, emp));
  CHECK_NEAR(pawn.combat.shield->energy, 0.0f, 1e-6f);
  CHECK_EQ(pawn.combat.shield->ticks_to_reset, 3200);
}

TEST_CASE("stun damage and stagger state use the pawn's duration stats") {
  world_test::Scene scene;
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  DamageInfo stun;
  stun.def = &scene.pack->get<DamageDef>("Stun");
  stun.amount = 4.0f;
  combat::stun_damage_applied(scene.world, pawn, stun);
  CHECK_EQ(pawn.combat.stunner.stun_ticks_left, 120);

  CHECK(combat::stagger_for(scene.world, pawn, 95));
  CHECK_EQ(pawn.combat.stagger_ticks_left, 95);
  CHECK_NEAR(pawn.combat.stagger_move_speed_factor, 0.0f, 1e-6f);
}
