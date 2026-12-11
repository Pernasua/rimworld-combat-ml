// Pawn stats through StatWorker on the vanilla pack, for a 30-year-old human
// colonist (HumanlikeAdult, which has no statFactors or statOffsets) on a
// 13x13 map in daylight. Pack values used:
//   Human statBases MoveSpeed 4.6.
//   MoveSpeed: capacityFactors Moving weight 1; parts StatPart_Glow (pawnOnly,
//     humanlikeOnly, factorFromGlowCurve (0, 0.8) (0.3, 1)), RevenantSpeed and
//     TerrainMoveSpeed, which change nothing here.
//   MeleeHitChance: noSkillOffset 4, SkillNeed_BaseBonus Melee (base 0, 1 per
//     level), capacityOffsets Manipulation and Sight (scale 12, max 1.5),
//     postProcessCurve (-20, 0.05) (-10, 0.10) (0, 0.50) (10, 0.80)
//     (20, 0.90) (40, 0.96) (60, 0.98), StatPart_Age 1 at age 30.
//   MeleeDodgeChance: SkillNeed_BaseBonus Melee (base 0, 1 per level),
//     capacityOffsets Moving (scale 18) and Sight (scale 8, max 1.4),
//     postProcessCurve (5, 0) (20, 0.30) (60, 0.50).
//   ShootingAccuracyPawn: SkillNeed_BaseBonus Shooting (base 0, 1 per level),
//     capacityOffsets Sight (scale 12, max 2) and Manipulation (scale 8,
//     max 1), postProcessCurve ... (0, 0.89) (2, 0.93) (4, 0.94) (6, 0.95)
//     (8, 0.96) ..., postProcessStatFactors ShootingAccuracyChildFactor (1 at
//     age 30).
// PawnCapacityOffset.GetOffset is (min(level, max) - 1) * scale, so healthy
// capacities add nothing; PawnCapacityFactor with weight 1 multiplies by the
// level.

#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/health/health.hpp"
#include "stats_fixture.hpp"

namespace rwsim::stats_test {
namespace {

TEST_CASE("MoveSpeed of a healthy colonist in daylight is the Human base") {
  Scene scene;
  const Pawn& pawn = scene.spawned_colonist();
  // Moving 1 and ground glow 1 (curve end 1): 4.6.
  CHECK_NEAR(scene.capacity_level(pawn, "Moving"), 1.0f, 0.0f);
  CHECK_NEAR(scene.value(pawn, "MoveSpeed"), 4.6f, 1e-6f);
}

TEST_CASE("StatPart_Glow slows a spawned colonist in the dark") {
  Scene scene;
  Pawn& spawned = scene.spawned_colonist();
  const Pawn& unspawned = scene.colonist();
  scene.map->conditions.sky_glow = 0.0f;
  scene.map->map_update();
  // Ground glow 0: curve (0, 0.8) gives 4.6 * 0.8 = 3.68.
  CHECK_NEAR(scene.value(spawned, "MoveSpeed"), 3.68f, 1e-6f);
  // StatPart_Glow.ActiveFor needs a spawned thing.
  CHECK_NEAR(scene.value(unspawned, "MoveSpeed"), 4.6f, 1e-6f);
}

TEST_CASE("MoveSpeed with a shot leg follows the Moving capacity") {
  Scene scene;
  Pawn& pawn = scene.spawned_colonist();
  scene.injure(pawn, "Gunshot", "left leg", 15.0f);
  // Left leg (Leg hitPoints 30, Outside by inheritance from the torso, so
  // DamageWorker_AddInjury.ShouldReduceDamageToPreservePart holds): health
  // 15 / 30 = 0.5, efficiency InverseLerp(0.1, 1, 0.5) = 0.4444444; its
  // femur, tibia, foot and toes are whole. Limb average (0.4444444 + 1) / 2 =
  // 0.7222222.
  // Pain 15 * 0.0125 = 0.1875 takes LerpDouble(0.1, 1, 0, 0.4, 0.1875) =
  // 0.0388889 off Consciousness: 0.9611111, rounded to 0.96.
  // Moving 0.7222222 * 0.96 = 0.6933333, rounded to 0.69.
  CHECK_NEAR(scene.capacity_level(pawn, "Consciousness"), 0.96f, 1e-6f);
  CHECK_NEAR(scene.capacity_level(pawn, "Moving"), 0.69f, 1e-6f);
  // Lerp(4.6, 4.6 * 0.69, 1) = 3.174.
  CHECK_NEAR(scene.value(pawn, "MoveSpeed"), 3.174f, 1e-6f);
}

TEST_CASE("Worn apparel adds its equippedStatOffsets to MoveSpeed") {
  Scene scene;
  Pawn& pawn = scene.spawned_colonist();
  Scene::wear(pawn, scene.make("Apparel_FlakVest"));
  // Apparel_FlakVest equippedStatOffsets MoveSpeed -0.12: 4.6 - 0.12.
  CHECK_NEAR(scene.value(pawn, "MoveSpeed"), 4.48f, 1e-6f);
}

TEST_CASE("Gene stat offsets, factors and conditional affecters apply to MoveSpeed") {
  Scene scene;
  Pawn& quick = scene.spawned_colonist(Cell(2, 2));
  scene.add_gene(quick, "MoveSpeed_Quick");
  // MoveSpeed_Quick statOffsets MoveSpeed 0.2.
  CHECK_NEAR(scene.value(quick, "MoveSpeed"), 4.8f, 1e-6f);

  // NakedSpeed: ConditionalStatAffecter_Unclothed MoveSpeed +0.1 and
  // ConditionalStatAffecter_Clothed MoveSpeed -0.2. The flak vest counts as
  // clothing (ApparelProperties.countsAsClothingForNudity defaults to true).
  Pawn& naked = scene.spawned_colonist(Cell(4, 4));
  scene.add_gene(naked, "NakedSpeed");
  CHECK_NEAR(scene.value(naked, "MoveSpeed"), 4.7f, 1e-6f);
  Scene::wear(naked, scene.make("Apparel_FlakVest"));
  CHECK_NEAR(scene.value(naked, "MoveSpeed"), 4.28f, 1e-5f);

  // UVSensitivity_Intense: ConditionalStatAffecter_InSunlight MoveSpeed x0.8
  // on an unroofed cell while the sky glow is above 0.1
  // (SanguophageUtility.InSunlight).
  Pawn& sensitive = scene.spawned_colonist(Cell(8, 8));
  scene.add_gene(sensitive, "UVSensitivity_Intense");
  CHECK_NEAR(scene.value(sensitive, "MoveSpeed"), 3.68f, 1e-6f);
  scene.map->roof_grid().set_roof(Cell(8, 8), &scene.pack->get<RoofDef>("RoofConstructed"));
  scene.map->map_update();
  // Under the roof the ground glow is 0 too, so StatPart_Glow gives 0.8:
  // 4.6 * 0.8 again, now from the glow and not the sunlight.
  CHECK_NEAR(scene.value(sensitive, "MoveSpeed"), 3.68f, 1e-6f);
  // An unspawned pawn is never in sunlight.
  Pawn& unspawned = scene.colonist();
  scene.add_gene(unspawned, "UVSensitivity_Intense");
  CHECK_NEAR(scene.value(unspawned, "MoveSpeed"), 4.6f, 1e-6f);
}

TEST_CASE("Trait degree offsets and factors apply") {
  Scene scene;
  Pawn& jogger = scene.spawned_colonist(Cell(2, 2));
  scene.add_trait(jogger, "SpeedOffset", 2);
  // SpeedOffset degree 2 statOffsets MoveSpeed 0.4.
  CHECK_NEAR(scene.value(jogger, "MoveSpeed"), 5.0f, 1e-6f);

  Pawn& tough = scene.colonist();
  // IncomingDamageFactor defaultBaseValue 1. Tough statFactors x0.5, and the
  // Robust gene statFactors x0.75 on top: 0.375.
  scene.add_trait(tough, "Tough");
  CHECK_NEAR(scene.value(tough, "IncomingDamageFactor"), 0.5f, 0.0f);
  scene.add_gene(tough, "Robust");
  CHECK_NEAR(scene.value(tough, "IncomingDamageFactor"), 0.375f, 0.0f);

  // A suppressed trait does nothing (Trait.Suppressed).
  Pawn& suppressed = scene.colonist();
  suppressed.traits.push_back(TraitRecord{&scene.pack->get<TraitDef>("Tough"), 0, true});
  CHECK_NEAR(scene.value(suppressed, "IncomingDamageFactor"), 1.0f, 0.0f);
}

TEST_CASE("MeleeHitChance runs the melee skill through its postProcessCurve") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  // Skill 0: curve(0) = 0.5. Skill 8: 0.5 + 0.3 * 8 / 10 = 0.74.
  // Skill 20: curve(20) = 0.9.
  CHECK_NEAR(scene.value(pawn, "MeleeHitChance"), 0.5f, 1e-6f);
  scene.set_skill(pawn, "Melee", 8);
  CHECK_NEAR(scene.value(pawn, "MeleeHitChance"), 0.74f, 1e-6f);
  scene.set_skill(pawn, "Melee", 20);
  CHECK_NEAR(scene.value(pawn, "MeleeHitChance"), 0.9f, 1e-6f);
  // Brawler statOffsets MeleeHitChance 4 before the curve: skill 8 reads 12,
  // 0.8 + 0.1 * 2 / 10 = 0.82.
  scene.set_skill(pawn, "Melee", 8);
  scene.add_trait(pawn, "Brawler");
  CHECK_NEAR(scene.value(pawn, "MeleeHitChance"), 0.82f, 1e-6f);
}

TEST_CASE("MeleeDodgeChance runs the melee skill through its postProcessCurve") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  // Skill 0 is below the first point (5, 0): 0. Skill 8: 0.3 * 3 / 15 = 0.06.
  // Skill 20: 0.3.
  CHECK_NEAR(scene.value(pawn, "MeleeDodgeChance"), 0.0f, 0.0f);
  scene.set_skill(pawn, "Melee", 8);
  CHECK_NEAR(scene.value(pawn, "MeleeDodgeChance"), 0.06f, 1e-6f);
  scene.set_skill(pawn, "Melee", 20);
  CHECK_NEAR(scene.value(pawn, "MeleeDodgeChance"), 0.3f, 1e-6f);
  // Nimble statOffsets MeleeDodgeChance 15: skill 8 reads 23,
  // 0.3 + 0.2 * 3 / 40 = 0.315.
  scene.set_skill(pawn, "Melee", 8);
  scene.add_trait(pawn, "Nimble");
  CHECK_NEAR(scene.value(pawn, "MeleeDodgeChance"), 0.315f, 1e-6f);
}

TEST_CASE("ShootingAccuracyPawn takes Sight and Manipulation offsets") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  scene.set_skill(pawn, "Shooting", 8);
  // Healthy at skill 8: curve(8) = 0.96.
  CHECK_NEAR(scene.value(pawn, "ShootingAccuracyPawn"), 0.96f, 1e-6f);

  // Cataract (stage partEfficiencyOffset -0.5) on both eyes: each eye 0.5,
  // Sight 0.5 * 0.75 + 0.5 * 0.25 = 0.5 (SightSource, best part weight
  // 0.75). Joywire (partEfficiencyOffset -0.2) on the brain: Consciousness
  // 0.8, so Manipulation 1 * 0.8 = 0.8.
  scene.add_hediff(pawn, "Cataract", "left eye");
  scene.add_hediff(pawn, "Cataract", "right eye");
  scene.add_hediff(pawn, "Joywire", "Brain");
  CHECK_NEAR(scene.capacity_level(pawn, "Sight"), 0.5f, 1e-6f);
  CHECK_NEAR(scene.capacity_level(pawn, "Manipulation"), 0.8f, 1e-6f);
  // 8 + (0.5 - 1) * 12 + (0.8 - 1) * 8 = 0.4; curve 0.89 + 0.04 * 0.4 / 2 =
  // 0.898; ShootingAccuracyChildFactor 1.
  CHECK_NEAR(scene.value(pawn, "ShootingAccuracyPawn"), 0.898f, 1e-6f);
}

TEST_CASE("Health reads PainShockThreshold through the stat source") {
  Scene scene;
  Pawn& steady = scene.colonist();
  Pawn& wimp = scene.colonist();
  scene.add_trait(wimp, "Wimp");
  // PainShockThreshold defaultBaseValue 0.8; Wimp statOffsets -0.5: 0.3.
  CHECK_NEAR(scene.value(steady, "PainShockThreshold"), 0.8f, 1e-6f);
  CHECK_NEAR(scene.value(wimp, "PainShockThreshold"), 0.3f, 1e-6f);
  // Gunshot 28 on the left leg: pain 28 * 0.0125 = 0.35, above 0.3 and
  // below 0.8.
  scene.injure(steady, "Gunshot", "left leg", 28.0f);
  scene.injure(wimp, "Gunshot", "left leg", 28.0f);
  CHECK(!health::in_pain_shock(scene.world, steady));
  CHECK(health::in_pain_shock(scene.world, wimp));
}

TEST_CASE("Health reads a capacity factor's effect multiplier stat through the stat source") {
  Scene scene;
  Pawn& plain = scene.colonist();
  Pawn& sensitive = scene.colonist();
  Pawn& dull = scene.colonist();
  scene.add_trait(sensitive, "PsychicSensitivity", 1);
  scene.add_trait(dull, "PsychicSensitivity", -1);
  // PsychicSensitivity defaultBaseValue 1; the trait's degree 1 statOffsets
  // +0.4 and degree -1 -0.5. Healthy eyes give a SightSource efficiency of 1,
  // above StatPart_SightPsychicSensitivityOffset.startsAt 0.5, so that part
  // adds nothing.
  CHECK_NEAR(scene.value(plain, "PsychicSensitivity"), 1.0f, 1e-6f);
  CHECK_NEAR(scene.value(sensitive, "PsychicSensitivity"), 1.4f, 1e-6f);
  CHECK_NEAR(scene.value(dull, "PsychicSensitivity"), 0.5f, 1e-6f);
  for (Pawn* pawn : {&plain, &sensitive, &dull}) scene.add_hediff(*pawn, "PsychicBlindness");
  // PsychicBlindness: capMods Sight postFactor 0.5, capacityFactorEffectMultiplier
  // PsychicSensitivity. PawnCapacityUtility.CalculateCapacityLevel scales the
  // factor with StatWorker.ScaleFactor, 1 - (1 - 0.5) * sensitivity, on a
  // Sight worker level of 1: 0.5, 1 - 0.5 * 1.4 = 0.3 and 1 - 0.5 * 0.5 = 0.75.
  CHECK_NEAR(scene.capacity_level(plain, "Sight"), 0.5f, 1e-6f);
  CHECK_NEAR(scene.capacity_level(sensitive, "Sight"), 0.3f, 1e-6f);
  CHECK_NEAR(scene.capacity_level(dull, "Sight"), 0.75f, 1e-6f);
}

}  // namespace
}  // namespace rwsim::stats_test
