// Combat Extended's armor (ArmorUtilityCE.GetAfterArmorDamage under the
// transpiled DamageWorker_AddInjury.ApplyDamageToPart) on the CE pack set: a
// bullet built as BulletCE.Impact builds it meets the worn layers from the
// outermost in, then the body. The expected numbers follow CE's float
// arithmetic step by step; the draws (each armor wear's rounding and the
// DamageInfo constructor's angle) are replayed on the victim's damage stream.

#include <string>
#include <string_view>
#include <vector>

#include "../../world/tests/ce_pack_fixture.hpp"
#include "combat_fixture.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

// A combat scene on the CE pack set at tick 10.
struct CeScene : Scene {
  CeScene() : Scene(world_test::combat_extended_pack(), IntVec2{30, 20}, 7) { world.set_tick(10); }
};

// The DamageInfo BulletCE.Impact applies (ProjectileCE.DamageInfo): the
// projectile's damage and sharp penetration (its damage def is sharp), a
// launcher, the projectile's def as the weapon, the height of the collision
// and, here, the torso as the part. The amounts are the pack's, checked.
DamageInfo bullet(const Scene& scene, Pawn& shooter, std::string_view projectile, float amount, float penetration,
                  const BodyPartRecord& part) {
  const ThingDef& def = scene.def(projectile);
  REQUIRE(def.projectile.has_value());
  REQUIRE(def.projectile->ce != nullptr);
  REQUIRE(static_cast<float>(def.projectile->damage_amount_base) == amount);
  REQUIRE(def.projectile->ce->armor_penetration_sharp == penetration);
  DamageInfo dinfo;
  dinfo.def = def.projectile->damage_def;
  dinfo.amount = amount;
  dinfo.armor_penetration = penetration;
  dinfo.angle = 90.0f;
  dinfo.instigator = &shooter;
  dinfo.weapon = &def;
  dinfo.height = BodyPartHeight::Middle;
  dinfo.hit_part = part.index;
  return dinfo;
}

// The victim's damage stream of the tick for its sub-th Thing.TakeDamage.
Rand damage_stream(const Scene& scene, const Thing& victim, std::uint16_t sub) {
  return Rand(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(scene.world.tick()),
                                               static_cast<std::uint32_t>(victim.id),
                                               combat::rng::kDamageApplication, sub});
}

// ArmorUtilityCE.TryDamageArmor's draws for a wear amount: the rounding draw,
// then, for a whole amount left, the DamageInfo constructor's angle. Returns
// the hit points the armor loses.
int armor_wear(Rand& stream, float wear) {
  int whole = static_cast<int>(wear);
  if (stream.value() < wear - static_cast<float>(whole)) ++whole;
  if (whole != 0) static_cast<void>(stream.range_inclusive(0, 359));
  return whole;
}

struct Injury {
  std::string def;
  std::string part;
  float severity = 0.0f;
};

std::vector<Injury> injuries(const Pawn& pawn) {
  std::vector<Injury> result;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    const BodyPartRecord* part = health::part_of(pawn, hediff);
    result.push_back({hediff.def->def_name, part != nullptr ? part->def->def_name : "", hediff.severity});
  }
  return result;
}

}  // namespace

TEST_CASE("ce armor: Cataphract armor deflects a .45 ACP FMJ round, and a 6x24mm Charged AP round gets through") {
  CeScene scene;
  Pawn& shooter = scene.spawn_human(scene.pirates, {3, 5});

  // 28 mm RHA (Apparel_ArmorCataphract, Normal quality, full hit points)
  // against 3.5: deflected, nothing passes. The wear is
  // 12 * min(1, 3.5^2 / 28^2) * 0.5 = 0.09375, so the armor loses 1 hit point
  // on a draw below 0.09375. The deflected bullet turns blunt at the round's
  // 10.86 MPa with cbrt(10.86 * 10000) / 10 = 4.771 damage, which the
  // armor's 60 MPa stops whole (and, at 10.86 / 60 < 0.5, without wear).
  Pawn& first = scene.spawn_human(scene.colony, {10, 5});
  Thing& first_armor = scene.wear(first, "Apparel_ArmorCataphract");
  REQUIRE(first_armor.hit_points == 600);
  const BodyPartRecord& first_torso = *health::body(first).core_part;
  const health::DamageResult deflected =
      combat::take_damage(scene.world, first, bullet(scene, shooter, "Bullet_45ACP_FMJ", 12.0f, 3.5f, first_torso));
  CHECK(deflected.deflected);
  CHECK(deflected.deflected_by_metal_armor);
  CHECK_EQ(deflected.total_damage_dealt, 0.0f);
  CHECK(first.health.hediffs.empty());
  Rand first_stream = damage_stream(scene, first, 0);
  CHECK_EQ(first_armor.hit_points, 600 - armor_wear(first_stream, 0.09375f));
  // Comp_BurnDamageCalc keeps the deflected sharp hit for the next heat hit.
  CHECK(first.combat.ce.deflected_sharp);

  // 30 against 28: not deflected, and the damage keeps (30 - 28) / 30 of
  // 10, 0.6666667. The hard armor wears
  // ((10 - 0.6666667) * min(1, 30^2 / 28^2) + 0.6666667 * 28 / 30) * 0.5
  // = 4.9777775: 5 hit points on a draw below 0.9777775, else 4. The flesh
  // (BodyPartSharpArmor 20 * 0.011) takes 0.22 of the 2 mm left. The
  // stopped share comes back as a blunt hit at 25.6 MPa times
  // ((30 - 1.78) * (10 - 0.6666667) / 10) / 30 = 22.47566, 6.080009 damage,
  // which the armor's 60 MPa stops; so does it stop the round's
  // Bomb_Secondary 2 (a blunt hit at 2 * 0.8 MPa).
  Pawn& second = scene.spawn_human(scene.colony, {10, 8});
  Thing& second_armor = scene.wear(second, "Apparel_ArmorCataphract");
  const BodyPartRecord& second_torso = *health::body(second).core_part;
  const health::DamageResult through = combat::take_damage(
      scene.world, second, bullet(scene, shooter, "Bullet_6x24mmCharged_AP", 10.0f, 30.0f, second_torso));
  CHECK(through.wounded);
  CHECK(!through.deflected);
  CHECK_NEAR(through.total_damage_dealt, 0.6666667f, 1e-6f);
  const std::vector<Injury> wounds = injuries(second);
  REQUIRE(wounds.size() == 1u);
  CHECK_EQ(wounds[0].def, "Gunshot");
  CHECK_EQ(wounds[0].part, "Torso");
  CHECK_NEAR(wounds[0].severity, 0.6666667f, 1e-6f);
  Rand second_stream = damage_stream(scene, second, 0);
  CHECK_EQ(second_armor.hit_points, 600 - armor_wear(second_stream, 4.9777775f));
}

TEST_CASE("ce armor: a 5.56x45mm AP round partially penetrates a flak jacket over a flak vest") {
  CeScene scene;
  Pawn& shooter = scene.spawn_human(scene.pirates, {3, 5});
  Pawn& target = scene.spawn_human(scene.colony, {10, 5});
  // WornApparel is in draw order: the vest (Middle) under the jacket (Shell).
  Thing& vest = scene.wear(target, "Apparel_FlakVest", "Steel");
  Thing& jacket = scene.wear(target, "Apparel_FlakJacket", "Cloth");
  REQUIRE(vest.hit_points == 125);
  REQUIRE(jacket.hit_points == 200);
  const BodyPartRecord& torso = *health::body(target).core_part;
  const health::DamageResult result = combat::take_damage(
      scene.world, target, bullet(scene, shooter, "Bullet_556x45mmNATO_AP", 9.0f, 12.0f, torso));
  CHECK(result.wounded);

  // The jacket, 2 + 0.01 * 4 = 2.04 mm RHA of cloth (soft armor): 9.96 mm
  // left, 9 * 9.96 / 12 = 7.47 damage; it wears max(9 * 0.2, 9 - 7.47) = 1.8.
  // The vest, 1 * 8 = 8 mm RHA of steel: 1.96 mm left, 7.47 * 1.96 / 9.96
  // = 1.47 damage; it wears ((7.47 - 1.47) * 1 + 1.47 * 8 / 9.96) * 0.5
  // = 3.5903614. The flesh takes 0.22: 1.74 mm left, and the torso's
  // gunshot is 1.47.
  // The stopped share comes back as a blunt hit (a second TakeDamage) before
  // the gunshot: 34.18 MPa times ((12 - 1.74) * (9 - 1.47) / 9) / 12, 24.450666
  // MPa and cbrt(244506.66) / 10 = 6.253123 damage. The jacket's
  // 1.5 + 0.015 * 4 = 1.56 MPa leaves 22.890667 and 5.854161 (soft armor
  // takes no blunt wear); the vest's 12 MPa leaves 10.890667 and 2.7852278,
  // wearing ((5.854161 - 2.7852278) + 2.7852278 * 12 / 22.890667) * 0.5
  // = 2.2645183. DamageWorker_Blunt then keeps 1 minus the converted share
  // (an inner hit's) of the 2.7852278 for the bruise.
  Rand outer = damage_stream(scene, target, 0);
  const int jacket_wear = armor_wear(outer, 1.8f);
  const int vest_wear = armor_wear(outer, 3.5903614f);
  Rand blunt = damage_stream(scene, target, 1);
  const int vest_blunt_wear = armor_wear(blunt, 2.2645183f);
  const bool inner = blunt.chance(0.4f);
  const float converted = inner ? blunt.range(0.1f, 0.2f) : 0.0f;
  CHECK_EQ(jacket.hit_points, 200 - jacket_wear);
  CHECK_EQ(vest.hit_points, 125 - vest_wear - vest_blunt_wear);

  const std::vector<Injury> wounds = injuries(target);
  REQUIRE(wounds.size() >= 2u);
  CHECK_EQ(wounds.front().def, "Bruise");
  CHECK_EQ(wounds.front().part, "Torso");
  CHECK_NEAR(wounds.front().severity, 2.7852278f * (1.0f - converted), 1e-5f);
  // An inner hit cracks a bone under the torso.
  CHECK_EQ(wounds.size(), inner ? 3u : 2u);
  if (inner) CHECK_EQ(wounds[1].def, "Crack");
  CHECK_EQ(wounds.back().def, "Gunshot");
  CHECK_EQ(wounds.back().part, "Torso");
  CHECK_NEAR(wounds.back().severity, 1.47f, 1e-6f);
}

TEST_CASE("ce armor: a deflected 5.56x45mm FMJ round turns into a blunt hit on the same armor") {
  CeScene scene;
  Pawn& shooter = scene.spawn_human(scene.pirates, {3, 5});
  Pawn& target = scene.spawn_human(scene.colony, {10, 5});
  Thing& vest = scene.wear(target, "Apparel_FlakVest", "Steel");
  Thing& jacket = scene.wear(target, "Apparel_FlakJacket", "Cloth");
  const BodyPartRecord& torso = *health::body(target).core_part;
  const health::DamageResult result = combat::take_damage(
      scene.world, target, bullet(scene, shooter, "Bullet_556x45mmNATO_FMJ", 14.0f, 6.0f, torso));

  // The jacket leaves 3.96 mm and 14 * 3.96 / 6 = 9.24 damage, wearing
  // max(14 * 0.2, 14 - 9.24) = 4.76. The vest's 8 mm deflects the rest,
  // wearing 9.24 * min(1, 3.96^2 / 8^2) * 0.5 = 1.1320156, and the hit turns
  // blunt at 34.18 * 3.96 / 6 = 22.5588 MPa with cbrt(225588) / 10 = 6.087497
  // damage. The vest meets it again with its 12 MPa: 10.5588 MPa and
  // 6.087497 * 10.5588 / 22.5588 = 2.8492947 damage pass, wearing
  // ((6.087497 - 2.8492947) + 2.8492947 * 12 / 22.5588) * 0.5 = 2.3769324;
  // the flesh's 0.72 MPa takes no damage. The bullet's worker adds the blunt
  // damage type's injury, a bruise.
  CHECK(result.wounded);
  CHECK(!result.deflected);
  const std::vector<Injury> wounds = injuries(target);
  REQUIRE(wounds.size() == 1u);
  CHECK_EQ(wounds[0].def, "Bruise");
  CHECK_EQ(wounds[0].part, "Torso");
  CHECK_NEAR(wounds[0].severity, 2.8492947f, 1e-6f);
  CHECK(target.combat.ce.deflected_sharp);
  Rand outer = damage_stream(scene, target, 0);
  const int jacket_wear = armor_wear(outer, 4.7599993f);
  const int vest_sharp_wear = armor_wear(outer, 1.1320156f);
  const int vest_blunt_wear = armor_wear(outer, 2.3769324f);
  CHECK_EQ(jacket.hit_points, 200 - jacket_wear);
  CHECK_EQ(vest.hit_points, 125 - vest_sharp_wear - vest_blunt_wear);
}

TEST_CASE("ce armor: an incendiary round's burn follows its hit, halved after armor deflected the bullet") {
  CeScene scene;
  Pawn& shooter = scene.spawn_human(scene.pirates, {3, 5});

  // Unarmored: the gunshot takes the whole 12, then the projectile's
  // secondary Flame_Secondary 6 (an ambient heat hit at its default 0
  // penetration: no rating covers the torso) burns for floor(6 * 1).
  Pawn& bare = scene.spawn_human(scene.colony, {10, 5});
  const BodyPartRecord& bare_torso = *health::body(bare).core_part;
  combat::take_damage(scene.world, bare,
                      bullet(scene, shooter, "Bullet_762x51mmNATO_Incendiary", 12.0f, 14.0f, bare_torso));
  std::vector<Injury> wounds = injuries(bare);
  REQUIRE(wounds.size() == 2u);
  CHECK_EQ(wounds[0].def, "Gunshot");
  CHECK_EQ(wounds[0].severity, 12.0f);
  CHECK_EQ(wounds[1].def, "BurnSecondary");
  CHECK_EQ(wounds[1].part, "Torso");
  CHECK_EQ(wounds[1].severity, 6.0f);

  // In Cataphract armor the 14 mm deflect (wearing 12 * 14^2 / 28^2 * 0.5
  // = 1.5) and turn blunt at 66.72 MPa, cbrt(667200) / 10 = 8.738134
  // damage; the armor's 60 MPa lets 8.738134 * 6.72 / 66.72 = 0.8801 through
  // (wearing ((8.738134 - 0.8801) + 0.8801 * 60 / 66.72) * 0.5 = 4.3247457).
  // The burn then meets 1 - 0.6 (the armor's ArmorRating_Heat), halved by
  // the deflection Comp_BurnDamageCalc remembers: floor(6 * 0.2) = 1.
  Pawn& armored = scene.spawn_human(scene.colony, {10, 8});
  Thing& armor = scene.wear(armored, "Apparel_ArmorCataphract");
  const BodyPartRecord& torso = *health::body(armored).core_part;
  combat::take_damage(scene.world, armored,
                      bullet(scene, shooter, "Bullet_762x51mmNATO_Incendiary", 12.0f, 14.0f, torso));
  wounds = injuries(armored);
  REQUIRE(wounds.size() == 2u);
  CHECK_EQ(wounds[0].def, "Bruise");
  CHECK_NEAR(wounds[0].severity, 0.8801f, 1e-6f);
  CHECK_EQ(wounds[1].def, "BurnSecondary");
  CHECK_EQ(wounds[1].severity, 1.0f);
  // The burn's armor step clears the remembered deflection.
  CHECK(!armored.combat.ce.deflected_sharp);
  Rand outer = damage_stream(scene, armored, 0);
  const int sharp_wear = armor_wear(outer, 1.5f);
  const int blunt_wear = armor_wear(outer, 4.3247457f);
  CHECK_EQ(armor.hit_points, 600 - sharp_wear - blunt_wear);
}

TEST_CASE("ce armor: a steel ballistic shield stops a 5.56x45mm FMJ round on the torso it covers") {
  CeScene scene;
  Pawn& shooter = scene.spawn_human(scene.pirates, {3, 5});
  Pawn& target = scene.spawn_human(scene.colony, {10, 5});
  // CE_Apparel_BallisticShield (Apparel_Shield): StuffEffectMultiplierArmor 8
  // of steel, 8 mm RHA and 12 MPa; its ShieldDefExtension covers the torso.
  Thing& shield = scene.wear(target, "CE_Apparel_BallisticShield", "Steel");
  REQUIRE(shield.hit_points == 125);
  const BodyPartRecord& torso = *health::body(target).core_part;
  const health::DamageResult result = combat::take_damage(
      scene.world, target, bullet(scene, shooter, "Bullet_556x45mmNATO_FMJ", 14.0f, 6.0f, torso));
  // The pawn holds no verb in a busy stance, so the shield blocks: its 8 mm
  // deflect the 6, wearing 14 * 6^2 / 8^2 * 0.5 = 3.9375, and the hit turns
  // blunt at the round's 34.18 MPa times BulletImpactForceMultiplier 0.2,
  // 6.836, which the shield's 12 MPa stop whole: the shield absorbed it.
  CHECK(result.deflected);
  CHECK(result.deflected_by_metal_armor);
  CHECK(target.health.hediffs.empty());
  CHECK(target.combat.ce.deflected_sharp);
  Rand outer = damage_stream(scene, target, 0);
  CHECK_EQ(shield.hit_points, 125 - armor_wear(outer, 3.9375f));
}
