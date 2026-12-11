// Natural healing and blood loss in Pawn_HealthTracker.HealthTickInterval on an
// adult human of the vanilla pack, run once per tick with a delta of 1. The
// pawn's hash makes IsHashIntervalTick(600) true once in any 600 consecutive
// ticks and IsHashIntervalTick(60) once in any 60. Pack values used: Bruise
// (no bleeding, TendDuration); MissingBodyPart bleedRate 0.12; Arm hitPoints
// 30 and bleedRate 1; InjuryHealingFactor defaultBaseValue 1; HealthScale 1.

#include <limits>

#include "health_fixture.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::health_test;

TEST_CASE("natural healing takes 8 * 0.01 from an injury every 600 ticks while standing") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  const int bruise = scene.injure(pawn, "Bruise", "Torso", 5.0f);
  // HealthTickInterval: 8 for a standing pawn, no stage with a
  // naturalHealingFactor, then Heal(8 * HealthScale * 0.01 * InjuryHealingFactor)
  // on a random naturally healing injury, the only one here.
  const float heal = 8.0f * 1.0f * 0.01f * 1.0f;
  scene.run_intervals(pawn, 599);
  const float before = health::find_hediff(pawn, bruise)->severity;
  CHECK(before == 5.0f || before == 5.0f - heal);
  scene.run_intervals(pawn, 600);
  CHECK_EQ(health::find_hediff(pawn, bruise)->severity, 5.0f - heal);
  scene.run_intervals(pawn, 1200);
  CHECK_EQ(health::find_hediff(pawn, bruise)->severity, 5.0f - heal - heal);
}

TEST_CASE("a pawn that is not standing heals 12 * 0.01") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  const int bruise = scene.injure(pawn, "Bruise", "Torso", 5.0f);
  // Anesthetic (Consciousness setMax 0.01) keeps the pawn downed and lying for
  // the whole run: severityPerDay -0.8 takes 0.008 in 600 ticks, and the stage
  // ends at 0.8. Its stages set no naturalHealingFactor.
  REQUIRE(health::try_anesthetize(scene.world, pawn));
  scene.run_intervals(pawn, 600);
  REQUIRE(pawn.downed());
  CHECK(health::posture(pawn) != PawnPosture::Standing);
  CHECK_EQ(health::find_hediff(pawn, bruise)->severity, 5.0f - (8.0f + 4.0f) * 1.0f * 0.01f * 1.0f);
}

TEST_CASE("a tended injury also heals from the tending in the same interval") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  const int bruise = scene.injure(pawn, "Bruise", "Torso", 5.0f);
  // HediffComp_TendDuration.CompTended: tendQuality = Clamp(quality +
  // Rand.Range(-0.25, 0.25), 0, maxQuality).
  health::tended(scene.world, pawn, bruise, 1.0f, 1.0f);
  const float quality = health::find_hediff(pawn, bruise)->tend_quality;
  CHECK(quality >= 0.75f && quality <= 1.0f);
  scene.run_intervals(pawn, 600);
  // After the natural heal, a random injury that CanHealFromTending gets
  // Heal(8 * LerpDouble(0, 1, 0.5, 1.5, Clamp01(tendQuality)) * HealthScale *
  // 0.01 * InjuryHealingFactor); LerpDouble is outFrom + (outTo - outFrom) *
  // ((x - inFrom) / (inTo - inFrom)).
  const float natural = 8.0f * 1.0f * 0.01f * 1.0f;
  const float factor = 0.5f + (1.5f - 0.5f) * ((quality - 0.0f) / (1.0f - 0.0f));
  CHECK_EQ(health::find_hediff(pawn, bruise)->severity, 5.0f - natural - 8.0f * factor * 1.0f * 0.01f * 1.0f);
}

TEST_CASE("blood loss grows by the bleed rate * 0.001 every 60 ticks and sets the time left") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  scene.injure(pawn, "Cut", "left arm", 30.0f);
  // The destroyed arm's fresh missing part bleeds 30 * 0.12 per day and
  // nothing else bleeds or heals.
  const float bleed = 30.0f * 0.12f;
  REQUIRE(health::bleed_rate_total(pawn) == bleed);
  const int arm = pawn.health.hediffs.front().load_id;
  // HealthUtility.TicksUntilDeathDueToBloodLoss: (1 - BloodLoss severity) /
  // BleedRateTotal * 60000, truncated; no BloodLoss counts as 0.
  CHECK_EQ(health::ticks_until_death_due_to_blood_loss(pawn), static_cast<int>(1.0f / bleed * 60000.0f));
  // HediffGiver_Bleeding.OnIntervalPassed: AdjustSeverity(BloodLoss,
  // BleedRateTotal * 0.001) at a BleedRateTotal of 0.1 or more. The first call
  // makes the hediff with that severity; 600 ticks hold 10 such intervals.
  scene.run_intervals(pawn, 600);
  float severity = bleed * 0.001f;
  for (int i = 1; i < 10; ++i) severity = severity + bleed * 0.001f;
  const HediffRecord* blood_loss = health::first_hediff_of_def(pawn, scene.hediff("BloodLoss"));
  REQUIRE(blood_loss != nullptr);
  CHECK_EQ(blood_loss->severity, severity);
  CHECK_EQ(health::ticks_until_death_due_to_blood_loss(pawn), static_cast<int>((1.0f - severity) / bleed * 60000.0f));
  CHECK(!pawn.downed());
  // Hediff_MissingPart.Tended clears IsFresh, which stops the bleeding: the
  // time left is int.MaxValue below a bleed rate of 0.0001, and the next
  // interval takes 0.00033333333 off the blood loss.
  health::tended(scene.world, pawn, arm, 1.0f, 1.0f);
  CHECK(!health::find_hediff(pawn, arm)->is_fresh);
  CHECK_EQ(health::bleed_rate_total(pawn), 0.0f);
  CHECK_EQ(health::ticks_until_death_due_to_blood_loss(pawn), std::numeric_limits<int>::max());
  scene.run_intervals(pawn, 660);
  CHECK_EQ(health::first_hediff_of_def(pawn, scene.hediff("BloodLoss"))->severity, severity - 0.00033333333f);
}
