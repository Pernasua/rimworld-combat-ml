// Capacity levels of an adult human with a bionic left leg, a shot left lung
// and a grazed brain, by the PawnCapacityWorker formulas and
// PawnCapacityUtility on the vanilla pack. Pack values used: BionicLeg
// partEfficiency 1.25; Gunshot painPerSeverity 0.0125; Lung hitPoints 15
// (BreathingSource, Inside); Brain hitPoints 10 (ConsciousnessSource, Inside);
// Leg MovingLimbCore with Femur, Tibia and Foot as MovingLimbSegment and the
// toes as MovingLimbDigit; Arm ManipulationLimbCore.

#include <limits>

#include "health_fixture.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::health_test;

TEST_CASE("capacities with a bionic leg, a shot lung and a brain injury") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  health::add_hediff(scene.world, pawn, scene.hediff("BionicLeg"), &Scene::part(pawn, "left leg"));
  scene.injure(pawn, "Gunshot", "left lung", 10.0f);
  scene.injure(pawn, "Gunshot", "Brain", 2.0f);
  // HediffGiver_BrainInjury rolls TraumaSavant at 2 / 10 * 0.12; this seed
  // does not give it, so only the three hediffs above and the missing parts
  // under the leg shape the capacities.
  CHECK(!health::has_hediff(pawn, scene.hediff("TraumaSavant")));

  // Hediff_AddedPart.PostAdd replaces everything under the leg with missing
  // parts; CalculatePartEfficiency gives the leg the bionic's 1.25, and every
  // part under it counts 1 in CalculateImmediatePartEfficiencyAndRecord.
  CHECK_EQ(health::part_efficiency(pawn, Scene::part(pawn, "left leg")), 1.25f);
  CHECK(health::part_is_missing(pawn, Scene::part(pawn, "left femur")));
  // The lung: GetPartHealth RoundToInt(15 - 10) = 5 of 15; an Inside part
  // takes the plain ratio.
  CHECK_EQ(health::part_efficiency(pawn, Scene::part(pawn, "left lung")), 5.0f / 15.0f);
  CHECK_EQ(health::part_efficiency(pawn, Scene::part(pawn, "Brain")), 0.8f);
  // Pain: 10 * 0.0125 + 2 * 0.0125.
  CHECK_EQ(health::pain_total(pawn), 0.15f);

  // Breathing: the average of the lungs (1/3 + 1) / 2 = 0.6667, times the
  // pathway and the cage at 1, rounded to the hundredth by
  // CalculateCapacityLevel.
  CHECK_EQ(health::capacity_level(scene.world, pawn, scene.capacity("Breathing")), 0.67f);
  // Consciousness: the brain at 0.8, minus the pain term
  // Clamp(LerpDouble(0.1, 1, 0, 0.4, 0.15), 0, 0.4) = 0.0222 = 0.7778; blood
  // pumping 1 changes nothing; Lerp(n, n * 0.67, 0.2) with breathing = 0.7264;
  // blood filtration 1 changes nothing; rounded 0.73.
  CHECK_EQ(health::capacity_level(scene.world, pawn, scene.capacity("Consciousness")), 0.73f);
  // Moving: the limb efficiency averages the legs, 1.25 * 1 * 1 * 1 with the
  // toes Lerp(e, e * 1, 0.4) = 1.25 and 1 for the natural leg, so 1.125 with
  // both legs functional; pelvis and spine 1; Lerp(n, n * 0.67, 0.2) with
  // breathing = 1.05075; blood pumping 1; times consciousness 0.73 = 0.767;
  // rounded 0.77.
  CHECK_EQ(health::capacity_level(scene.world, pawn, scene.capacity("Moving")), 0.77f);
  // Manipulation: both arms whole, limb efficiency 1, times consciousness.
  CHECK_EQ(health::capacity_level(scene.world, pawn, scene.capacity("Manipulation")), 0.73f);
  CHECK(!pawn.downed());
}

TEST_CASE("a pawn that cannot be awake has zero moving and manipulation") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  // Anesthetic starts at severity 1, in its last stage: Consciousness setMax
  // 0.01. Moving and Manipulation have zeroIfCannotBeAwake.
  REQUIRE(health::try_anesthetize(scene.world, pawn));
  CHECK_EQ(health::capacity_level(scene.world, pawn, scene.capacity("Consciousness")), 0.01f);
  CHECK(!health::can_be_awake(scene.world, pawn));
  CHECK_EQ(health::capacity_level(scene.world, pawn, scene.capacity("Moving")), 0.0f);
  CHECK_EQ(health::capacity_level(scene.world, pawn, scene.capacity("Manipulation")), 0.0f);
  CHECK(pawn.downed());
}

TEST_CASE("natural parts average efficiency of a body part group and tag efficiency") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  const BodyPartGroupDef& left_hand = scene.pack->get<BodyPartGroupDef>("LeftHand");
  // Human: the LeftHand group is the five left fingers.
  CHECK_EQ(health::natural_parts_average_efficiency(pawn, left_hand), 1.0f);

  // A cut of 4 leaves the thumb (Finger, 8 hit points times HealthScale 1) at
  // 4 / 8 = 0.5; an outside part maps that through InverseLerp(0.1, 1, 0.5) =
  // 0.4 / 0.9. The average over the five fingers is (4 + 0.4 / 0.9) / 5.
  scene.injure(pawn, "Cut", "left thumb", 4.0f);
  CHECK_EQ(health::natural_parts_average_efficiency(pawn, left_hand), (4.0f + 0.4f / 0.9f) / 5.0f);

  // A bionic arm on the left shoulder makes the arm's descendants missing, so
  // no part of the group is left: 0.
  health::add_hediff(scene.world, pawn, scene.hediff("BionicArm"), &Scene::part(pawn, "left shoulder"));
  CHECK_EQ(health::natural_parts_average_efficiency(pawn, left_hand), 0.0f);

  // The two SightSource eyes come left first in AllParts. A cut of 5 leaves
  // the left eye (Eye, 10 hit points; an outside part, since the torso's depth
  // passes down) at InverseLerp(0.1, 1, 0.5) = 0.4 / 0.9, the right eye at 1.
  Pawn& other = scene.colonist();
  scene.injure(other, "Cut", "left eye", 5.0f);
  const float left = 0.4f / 0.9f;
  const float sum = left + 1.0f;
  CHECK_EQ(health::tag_efficiency(other, "SightSource"), sum / 2.0f);
  // With the sight worker's best part weight 0.75 the best eye weighs 0.75
  // and the mean of the others 0.25.
  CHECK_EQ(health::tag_efficiency(other, "SightSource", std::numeric_limits<float>::max(), nullptr, 0.75f),
           1.0f * 0.75f + (sum - 1.0f) / 1.0f * (1.0f - 0.75f));
  // The maximum caps the result.
  CHECK_EQ(health::tag_efficiency(other, "SightSource", 0.5f), 0.5f);
}
