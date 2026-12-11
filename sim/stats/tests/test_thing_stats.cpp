// Thing and def stats through StatWorker and StatWorker_MarketValue on the
// vanilla pack. StatWorker.FinalizeValue runs the parts (sorted by priority,
// so StatPart_Stuff at 100 comes before StatPart_Quality), the post-process
// curve and factors, roundToFiveOver (Mathf.Round(val / 5) * 5, half to
// even), roundValue (Mathf.RoundToInt, half to even) and the min/max clamp.
// StatPart_Quality adds min(val * factor - val, maxGain).
// Pack values used:
//   ArmorRating_Sharp: default 0, min 0, max 2, StatPart_Stuff
//     (StuffPower_Armor_Sharp times StuffEffectMultiplierArmor) and
//     StatPart_Quality (Normal 1, Excellent 1.30).
//   AccuracyMedium: default 1, min 0.01, max 1, StatPart_Quality (Awful 0.8,
//     Normal 1, Good 1.1, Masterwork 1.35).
//   MaxHitPoints: default 100, min 1, roundValue, roundToFiveOver 200.
//   MarketValue: StatWorker_MarketValue, min 0, roundToFiveOver 200,
//     StatPart_Quality (Normal 1, Good 1.25 maxGain 500, Legendary 5 maxGain
//     3000).
//   Steel: MarketValue 1.9, StuffPower_Armor_Sharp 0.9, SharpDamageMultiplier
//     1, stuff MaxHitPoints factor 1. Plasteel: MarketValue 9,
//     StuffPower_Armor_Sharp 1.14, stuff factors MaxHitPoints 2.8 and
//     WorkToMake 2.2. Silver: stuff MaxHitPoints factor 0.7. WoodLog:
//     SharpDamageMultiplier 0.40, stuff MaxHitPoints factor 0.65. None is
//     smallVolume, so VolumePerUnit is 1. ComponentIndustrial MarketValue 32,
//     ComponentSpacer 200, Cloth 1.5.

#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/stats/stat_request.hpp"
#include "stats_fixture.hpp"

namespace rwsim::stats_test {
namespace {

// GetStatValueAbstract with a quality: StatRequest.For(def, stuff, quality).
float abstract_quality(const Scene& scene, std::string_view def, std::string_view stat, std::string_view stuff,
                       QualityCategory quality) {
  const ThingDef* stuff_def = stuff.empty() ? nullptr : &scene.thing_def(stuff);
  return scene.stats.value(stats::StatRequest::for_def(scene.thing_def(def), stuff_def, quality), scene.stat(stat));
}

TEST_CASE("ArmorRating_Sharp of a flak vest goes through StatPart_Quality") {
  Scene scene;
  // Apparel_FlakVest statBases ArmorRating_Sharp 1.00 and no stuff.
  CHECK_NEAR(scene.value(scene.make("Apparel_FlakVest"), "ArmorRating_Sharp"), 1.0f, 0.0f);
  // Excellent: 1 + (1 * 1.3 - 1) = 1.3.
  Thing& excellent = scene.make("Apparel_FlakVest", {}, QualityCategory::Excellent);
  CHECK_NEAR(scene.value(excellent, "ArmorRating_Sharp"), 1.3f, 1e-6f);
}

TEST_CASE("ArmorRating_Sharp of plate armor comes from its stuff") {
  Scene scene;
  // Apparel_PlateArmor has no ArmorRating_Sharp base (0) and
  // StuffEffectMultiplierArmor 0.9. Steel: 0 + 0.9 * 0.9 = 0.81; Normal
  // quality adds nothing.
  CHECK_NEAR(scene.value(scene.make("Apparel_PlateArmor", "Steel"), "ArmorRating_Sharp"), 0.81f, 1e-6f);
  CHECK_NEAR(scene.abstract("Apparel_PlateArmor", "ArmorRating_Sharp", "Steel"), 0.81f, 1e-6f);
  // Plasteel: 0.9 * 1.14 = 1.026.
  CHECK_NEAR(scene.abstract("Apparel_PlateArmor", "ArmorRating_Sharp", "Plasteel"), 1.026f, 1e-6f);
}

TEST_CASE("AccuracyMedium of a rifle scales with quality and clamps at 1") {
  Scene scene;
  // Gun_BoltActionRifle statBases AccuracyMedium 0.90.
  CHECK_NEAR(scene.value(scene.make("Gun_BoltActionRifle"), "AccuracyMedium"), 0.9f, 1e-6f);
  // Good: 0.9 * 1.1 = 0.99. Awful: 0.9 * 0.8 = 0.72.
  CHECK_NEAR(scene.value(scene.make("Gun_BoltActionRifle", {}, QualityCategory::Good), "AccuracyMedium"), 0.99f,
             1e-6f);
  CHECK_NEAR(scene.value(scene.make("Gun_BoltActionRifle", {}, QualityCategory::Awful), "AccuracyMedium"), 0.72f,
             1e-6f);
  // Masterwork: 0.9 * 1.35 = 1.215, clamped to maxValue 1.
  CHECK_NEAR(scene.value(scene.make("Gun_BoltActionRifle", {}, QualityCategory::Masterwork), "AccuracyMedium"),
             1.0f, 0.0f);
}

TEST_CASE("MaxHitPoints rounds half to even and to fives over 200") {
  Scene scene;
  // Apparel_PlateArmor statBases MaxHitPoints 290, made of a Woody or
  // Metallic stuff. WoodLog: 290 * 0.65 = 188.5, RoundToInt to 188.
  CHECK_NEAR(scene.abstract("Apparel_PlateArmor", "MaxHitPoints", "WoodLog"), 188.0f, 0.0f);
  // Silver: 290 * 0.7 = 203 > 200, Round(40.6) * 5 = 205.
  CHECK_NEAR(scene.abstract("Apparel_PlateArmor", "MaxHitPoints", "Silver"), 205.0f, 0.0f);
  // Plasteel: 290 * 2.8 = 812, Round(162.4) * 5 = 810.
  CHECK_NEAR(scene.abstract("Apparel_PlateArmor", "MaxHitPoints", "Plasteel"), 810.0f, 0.0f);
  // Thing.PostMake gives a made thing its MaxHitPoints through World::stats
  // (startingHpRange 1).
  CHECK_EQ(scene.make("Apparel_PlateArmor", "WoodLog").hit_points, 188);
  CHECK_EQ(scene.make("Apparel_PlateArmor", "Plasteel").hit_points, 810);
}

TEST_CASE("MarketValue of a def without a listed value is CalculatedBaseMarketValue") {
  Scene scene;
  // A listed MarketValue is the plain stat: Steel 1.9.
  CHECK_NEAR(scene.abstract("Steel", "MarketValue"), 1.9f, 1e-6f);
  // Gun_BoltActionRifle: costList Steel 60, ComponentIndustrial 3, WorkToMake
  // 12000: 60 * 1.9 + 3 * 32 + 12000 * 0.0036 = 253.2, rounded to 255.
  CHECK_NEAR(scene.abstract("Gun_BoltActionRifle", "MarketValue"), 255.0f, 0.0f);
  // Apparel_FlakVest: costList Cloth 30, Steel 60, ComponentIndustrial 1,
  // WorkToMake 9000: 45 + 114 + 32 + 32.4 = 223.4, rounded to 225.
  CHECK_NEAR(scene.abstract("Apparel_FlakVest", "MarketValue"), 225.0f, 0.0f);
  // BionicArm: costList Plasteel 15, ComponentSpacer 4, WorkToMake 26000:
  // 135 + 800 + 93.6 = 1028.6, rounded to 1030.
  CHECK_NEAR(scene.abstract("BionicArm", "MarketValue"), 1030.0f, 0.0f);
  // MeleeWeapon_LongSword: costStuffCount 100, WorkToMake 18000. Steel:
  // 100 / 1 * 1.9 + 18000 * 0.0036 = 254.8, rounded to 255. Plasteel scales
  // the work by 2.2 to 39600: 900 + 142.56 = 1042.56, rounded to 1045.
  CHECK_NEAR(scene.abstract("MeleeWeapon_LongSword", "MarketValue", "Steel"), 255.0f, 0.0f);
  CHECK_NEAR(scene.abstract("MeleeWeapon_LongSword", "MarketValue", "Plasteel"), 1045.0f, 0.0f);
}

TEST_CASE("MarketValue of a def with no costs comes from the recipe that makes it") {
  Scene scene;
  // Gun_BeamGraser lists no MarketValue, costList or costStuffCount, so
  // StatWorker_MarketValue.CalculableRecipe looks for its recipe: the first
  // RecipeDef whose one product it is, Make_BeamGraser, with fixed
  // ingredients Plasteel 30, Steel 30 and ComponentSpacer 4 and product count
  // 1. IngredientValueGetter_Volume gives the two stuffs VolumePerUnit 1 and
  // the component 1, so the counts stay. The recipe has no workAmount (-1), so
  // no work term, and the item's own WorkToMake 47000 is not read: 30 * 9 +
  // 30 * 1.9 + 4 * 200 = 1127, rounded to 1125.
  CHECK_NEAR(scene.abstract("Gun_BeamGraser", "MarketValue"), 1125.0f, 0.0f);
}

TEST_CASE("A calculated MarketValue takes no stuff factor") {
  Scene scene;
  // StatWorker_MarketValue.GetValueUnfinalized returns
  // CalculatedBaseMarketValue without the stuff factors of the base worker,
  // and BlocksGranite's stuffProps statFactors MarketValue 0.4 would otherwise
  // apply. MeleeWeapon_Club: costStuffCount 40, WorkToMake 1200. Granite:
  // WorkToMake factor 1.3 gives 1560 (WorkToBuild 1 * 6 is smaller), and 40 /
  // 1 * 0.9 + 1560 * 0.0036 = 41.616. WoodLog: 1200 * 0.7 = 840, 40 * 1.2 +
  // 3.024 = 51.024.
  CHECK_NEAR(scene.abstract("MeleeWeapon_Club", "MarketValue", "BlocksGranite"), 41.616f, 1e-4f);
  CHECK_NEAR(scene.abstract("MeleeWeapon_Club", "MarketValue", "WoodLog"), 51.024f, 1e-4f);
}

TEST_CASE("MarketValue quality gains are capped by maxGain") {
  Scene scene;
  // Good rifle: 253.2 + min(253.2 * 0.25, 500) = 316.5, Round(63.3) * 5 =
  // 315.
  CHECK_NEAR(abstract_quality(scene, "Gun_BoltActionRifle", "MarketValue", {}, QualityCategory::Good), 315.0f, 0.0f);
  // Legendary plasteel longsword: 1042.56 * 4 = 4170.24 exceeds maxGain 3000,
  // so 1042.56 + 3000 = 4042.56, Round(808.512) * 5 = 4045.
  CHECK_NEAR(abstract_quality(scene, "MeleeWeapon_LongSword", "MarketValue", "Plasteel", QualityCategory::Legendary),
             4045.0f, 0.0f);
}

TEST_CASE("MarketValue of a thing is not modelled") {
  Scene scene;
  CHECK_THROWS_AS(scene.value(scene.make("Gun_BoltActionRifle"), "MarketValue"), std::logic_error);
}

TEST_CASE("TrapMeleeDamage scales by the stuff's damage multiplier over 5") {
  Scene scene;
  // TrapSpike statBases TrapMeleeDamage 100, building.trapDamageCategory
  // Sharp (multStat SharpDamageMultiplier). Steel: 100 * 1 / 5 = 20. WoodLog:
  // 100 * 0.4 / 5 = 8.
  CHECK_NEAR(scene.abstract("TrapSpike", "TrapMeleeDamage", "Steel"), 20.0f, 1e-5f);
  CHECK_NEAR(scene.abstract("TrapSpike", "TrapMeleeDamage", "WoodLog"), 8.0f, 1e-5f);
}

// The logic_error message of a stat query, or "" when it does not throw.
std::string logic_error_of(const Scene& scene, const Thing& thing, std::string_view stat) {
  try {
    scene.value(thing, stat);
  } catch (const std::logic_error& error) {
    return error.what();
  }
  return {};
}

TEST_CASE("Unmodelled stat workers and parts throw") {
  Scene scene;
  const Pawn& pawn = scene.colonist();
  // MechBandwidth uses StatWorker_Mechanitor.
  CHECK(logic_error_of(scene, pawn, "MechBandwidth").find("StatWorker_Mechanitor") != std::string::npos);
  // ImmunityGainSpeed has StatPart_Food, StatPart_Rest and StatPart_BedStat.
  CHECK(logic_error_of(scene, pawn, "ImmunityGainSpeed").find("StatPart_") != std::string::npos);
}

}  // namespace
}  // namespace rwsim::stats_test
