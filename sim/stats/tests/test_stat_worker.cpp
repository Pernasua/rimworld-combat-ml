// StatWorker.GetValue's applyPostProcess flag, StatDef.IsImmutable and
// StatWorker.IsDisabledFor on the vanilla pack. Pack values used:
//   MeleeHitChance: StatWorker, neverDisabled, default 0, min 0;
//     skillNeedOffsets SkillNeed_BaseBonus Melee (base 0, 1 per level);
//     capacityOffsets Manipulation and Sight (scale 12, max 1.5); StatPart_Age
//     (1 from 13 biological years); postProcessCurve (0, 0.5) (10, 0.8).
//   SharpDamageMultiplier: StatWorker, default 1, min 0.05, nothing else, so
//     immutable unless a trait, hediff, gene, gear or life stage names it.
//   LabyrinthMatter statBases SharpDamageMultiplier 0.
//   ShootingAccuracyPawn: skillNeedOffsets Shooting (required by default).
//   SkillDefs Melee and Shooting: disablingWorkTags Violent,
//     neverDisabledBasedOnWorkTypes. GeneDef ViolenceDisabled:
//     disabledWorkTags Violent.

#include "rwsim/stats/stat_request.hpp"
#include "stats_fixture.hpp"

namespace rwsim::stats_test {
namespace {

TEST_CASE("GetStatValue passes applyPostProcess on for immutable stats only") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  scene.set_skill(pawn, "Melee", 8);
  const StatDef& hit_chance = scene.stat("MeleeHitChance");
  // StatWorker.GetValue(Thing, bool, int) evaluates a mutable stat with
  // GetValue(StatRequest.For(thing)), whose applyPostProcess defaults to true:
  // the skill gives 8 (the capacity offsets are (1 - 1) * 12 = 0, the age
  // factor 1) and the curve maps it to 0.5 + 0.3 * 0.8 = 0.74.
  CHECK_NEAR(scene.stats.stat_value(pawn, hit_chance, false), 0.74f, 1e-6f);
  // StatWorker.GetValue(StatRequest, false) skips the curve and the clamp but
  // still runs the parts.
  CHECK_NEAR(scene.stats.value(stats::StatRequest::for_thing(pawn), hit_chance, false), 8.0f, 0.0f);

  // An immutable stat keeps the flag: LabyrinthMatter's 0 stays 0 without
  // post processing and clamps to the 0.05 minimum with it.
  const Thing& matter = scene.make("LabyrinthMatter");
  const StatDef& sharp = scene.stat("SharpDamageMultiplier");
  CHECK(scene.stats.immutable(sharp));
  CHECK_NEAR(scene.stats.stat_value(matter, sharp, false), 0.0f, 0.0f);
  CHECK_NEAR(scene.stats.stat_value(matter, sharp, true), 0.05f, 1e-7f);
  CHECK_NEAR(scene.abstract("LabyrinthMatter", "SharpDamageMultiplier"), 0.05f, 1e-7f);
}

TEST_CASE("StatDef.IsImmutable needs the plain worker and no source of change") {
  Scene scene;
  const auto immutable = [&](const char* name) { return scene.stats.immutable(scene.stat(name)); };
  // MaxHitPoints has only StatWorker, rounding and a minimum, and no trait,
  // hediff, gene, gear or life stage offsets or factors it.
  CHECK(immutable("MaxHitPoints"));
  // MarketValue has its own worker class; MoveSpeed has capacity factors and
  // parts; MeleeHitChance has skill and capacity offsets; PainShockThreshold
  // has none of those, but the Wimp trait offsets it.
  CHECK(!immutable("MarketValue"));
  CHECK(!immutable("MoveSpeed"));
  CHECK(!immutable("MeleeHitChance"));
  CHECK(!immutable("PainShockThreshold"));
}

TEST_CASE("An immutable stat's value is kept per thing while its def, stuff and quality stay") {
  Scene scene;
  // StatWorker.immutableStatCache. A wall's MaxHitPoints is its statBases 300
  // times the stuff's MaxHitPoints factor: 1 for Steel, 0.65 for WoodLog
  // (Items_Resource_Stuff.xml), so 300 and 195.
  const StatDef& hit_points = scene.stat("MaxHitPoints");
  REQUIRE(scene.stats.immutable(hit_points));
  Thing& wall = scene.make("Wall", "Steel");
  CHECK_EQ(scene.stats.stat_value(wall, hit_points, true), 300.0f);
  CHECK_EQ(scene.stats.stat_value(wall, hit_points, true), 300.0f);
  // Another stuff gives another value; the kept one is not used.
  wall.stuff = &scene.thing_def("WoodLog");
  CHECK_EQ(scene.stats.stat_value(wall, hit_points, true), 195.0f);
  wall.stuff = &scene.thing_def("Steel");
  CHECK_EQ(scene.stats.stat_value(wall, hit_points, true), 300.0f);
  // Each thing keeps its own.
  const Thing& wooden = scene.make("Wall", "WoodLog");
  CHECK_EQ(scene.stats.stat_value(wooden, hit_points, true), 195.0f);
  CHECK_EQ(scene.stats.stat_value(wall, hit_points, true), 300.0f);
  // MaxFlightTime, immutable, is 0 for a human: no statBases entry and a
  // defaultBaseValue of 0.
  const Pawn& pawn = scene.colonist();
  CHECK(scene.stats.immutable(scene.stat("MaxFlightTime")));
  CHECK_EQ(scene.stats.stat_value(pawn, scene.stat("MaxFlightTime"), true), 0.0f);
}

TEST_CASE("A totally disabled required skill disables the stat") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  Pawn& pacifist = scene.colonist();
  scene.add_gene(pacifist, "ViolenceDisabled");
  scene.set_skill(pacifist, "Melee", 10);
  const auto disabled = [&](const Pawn* who, const char* name) {
    return scene.stats.is_disabled_for(who, scene.stat(name));
  };
  // Violent work disabled makes Shooting totally disabled, and
  // ShootingAccuracyPawn requires it.
  CHECK(disabled(&pacifist, "ShootingAccuracyPawn"));
  CHECK(!disabled(&pawn, "ShootingAccuracyPawn"));
  CHECK(!disabled(nullptr, "ShootingAccuracyPawn"));
  // MoveSpeed needs no skill. MeleeHitChance is neverDisabled, and
  // StatWorker_MeleeDPS.IsDisabledFor adds only MeleeHitChance's answer.
  CHECK(!disabled(&pacifist, "MoveSpeed"));
  CHECK(!disabled(&pacifist, "MeleeHitChance"));
  CHECK(!disabled(&pacifist, "MeleeDPS"));
  // SkillRecord.GetLevel is 0 for a totally disabled skill, so the level 10
  // record gives curve(0) = 0.5.
  CHECK_NEAR(scene.value(pacifist, "MeleeHitChance"), 0.5f, 1e-6f);
}

}  // namespace
}  // namespace rwsim::stats_test
