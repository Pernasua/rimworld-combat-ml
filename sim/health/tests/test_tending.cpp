// RimWorld.TendUtility's tending with medicine (CalculateBaseTendQuality,
// GetOptimalHediffsToTendWithSingleTreatment, DoTend) and
// Medicine.GetMedicineCountToFullyHeal on the vanilla pack, and Combat
// Extended's HediffComp_Stabilize.Stabilize with CE_Utility.CanBeStabilized
// on the CE pack set. Pack values: Cut injuryProps.bleedRate 0.06 with
// HediffCompProperties_TendDuration (baseTendDurationHours -1: a tend holds
// until the wound heals); Bruise bleeds nothing; BodyPartDef.bleedRate 1 by
// default (Torso and Leg 1.5, Kidney 6.75 under CE); a human's
// bleedRateFactor 1; MedicineHerbal MedicalPotency 0.6 and MedicalQualityMax
// 0.7, MedicineIndustrial 1.0 and 1.0, MedicineUltratech 1.6 and 1.3. The
// fixture's StatSource answers a stat's base on the def, so a human's
// MedicalTendQuality is the StatDef's defaultBaseValue 1.

#include <cstdint>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "../../world/tests/ce_pack_fixture.hpp"
#include "health_fixture.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::health_test;

namespace {

const ThingDef& def(const Scene& scene, std::string_view name) { return scene.pack->get<ThingDef>(name); }

const HediffRecord& hediff_of(const Pawn& pawn, int load_id) { return *health::find_hediff(pawn, load_id); }

// The stream do_tend opens next for the pawn (kTended): its sub is the
// pawn's health stream count on this tick.
Rand next_tended_stream(Scene& scene, const Pawn& pawn) {
  const std::uint16_t sub = pawn.health.rng_tick == scene.world.tick() ? pawn.health.rng_sequence : 0;
  return scene.world.rand(health::rng::kTended, pawn.id, sub);
}

// The base answers, with the medics' MedicalTendQuality set.
struct TendStats : StatSource {
  float tend_quality = 1.0f;
  float stat_value(const Thing& thing, const StatDef& stat, bool) const override {
    return stat.def_name == "MedicalTendQuality" ? tend_quality : thing.def->stat_base(stat);
  }
  float stat_value_abstract(const ThingDef& def, const StatDef& stat, const ThingDef*) const override {
    return def.stat_base(stat);
  }
};

}  // namespace

TEST_CASE("tending: the base quality is the doctor's times the medicine's potency, 0.7 of it for oneself, capped") {
  Scene scene;
  Pawn& doctor = scene.colonist();
  Pawn& patient = scene.colonist();
  const ThingDef& herbal = def(scene, "MedicineHerbal");
  const ThingDef& industrial = def(scene, "MedicineIndustrial");
  const ThingDef& ultratech = def(scene, "MedicineUltratech");
  const auto quality = [&](const Pawn* by, const ThingDef* medicine) {
    return health::calculate_base_tend_quality(scene.world, by, &patient, medicine);
  };
  // Without medicine: potency 0.3, capped at 0.7; no doctor tends at 0.75.
  CHECK_EQ(quality(&doctor, nullptr), 1.0f * 0.3f);
  CHECK_EQ(quality(nullptr, nullptr), 0.75f * 0.3f);
  CHECK_EQ(health::calculate_base_tend_quality(scene.world, &patient, &patient, nullptr), 1.0f * 0.3f * 0.7f);
  // Herbal 0.6 under its 0.7 cap; industrial 1.0 at its cap; glitterworld 1.6
  // capped at 1.3, and 1.6 x 0.7 = 1.12 for oneself.
  CHECK_EQ(quality(&doctor, &herbal), 1.0f * 0.6f);
  CHECK_EQ(health::calculate_base_tend_quality(scene.world, &patient, &patient, &herbal), 1.0f * 0.6f * 0.7f);
  CHECK_EQ(quality(&doctor, &industrial), 1.0f);
  CHECK_EQ(quality(&doctor, &ultratech), 1.3f);
  CHECK_EQ(health::calculate_base_tend_quality(scene.world, &patient, &patient, &ultratech), 1.0f * 1.6f * 0.7f);
}

TEST_CASE("tending: one treatment with medicine covers injuries up to 20 severity, without it the first only") {
  Scene scene;
  Pawn& patient = scene.colonist();
  // Tend priority: the bleed rate x 1.5, severity x 0.06 x the part's 1:
  // 1.08, 0.54 and 0.45 for the cuts; 0 for the bruise, which bleeds nothing.
  const int torso = scene.injure(patient, "Cut", "Torso", 12.0f);
  const int bruise = scene.injure(patient, "Bruise", "left arm", 3.0f);
  const int left_leg = scene.injure(patient, "Cut", "left leg", 6.0f);
  const int right_leg = scene.injure(patient, "Cut", "right leg", 5.0f);
  // With medicine, from the most urgent: 12, then 6 (18), then 5 would make
  // 23 and the bruise 21.
  CHECK(health::optimal_hediffs_to_tend(patient, true) == (std::vector<int>{torso, left_leg}));
  CHECK(health::optimal_hediffs_to_tend(patient, false) == (std::vector<int>{torso}));
  // Two treatments: the 12 and the 6, then the 5 and the bruise (8).
  CHECK_EQ(health::medicine_count_to_fully_heal(patient), 2);
  Pawn& healthy = scene.colonist();
  CHECK_EQ(health::medicine_count_to_fully_heal(healthy), 0);
  CHECK(health::optimal_hediffs_to_tend(healthy, true).empty());
  static_cast<void>(right_leg);
  static_cast<void>(bruise);
}

TEST_CASE("tending: DoTend with industrial medicine tends one treatment's wounds at quality 1 +-0.25 and uses a dose") {
  Scene scene;
  Pawn& doctor = scene.colonist();
  Pawn& patient = scene.colonist();
  const int torso = scene.injure(patient, "Cut", "Torso", 12.0f);
  const int left_leg = scene.injure(patient, "Cut", "left leg", 6.0f);
  const int right_leg = scene.injure(patient, "Cut", "right leg", 5.0f);
  Thing& medicine = make_thing(scene.world, &def(scene, "MedicineIndustrial"));
  medicine.stack_count = 2;

  // Base quality 1 x 1 = 1 with the cap 1; each Tended draws
  // Rand.Range(-0.25, 0.25) on the patient's kTended stream, in order.
  Rand expected = next_tended_stream(scene, patient);
  const float first = mathf::clamp(1.0f + expected.range(-0.25f, 0.25f), 0.0f, 1.0f);
  const float second = mathf::clamp(1.0f + expected.range(-0.25f, 0.25f), 0.0f, 1.0f);
  health::do_tend(scene.world, &doctor, patient, &medicine);
  CHECK(health::is_tended(hediff_of(patient, torso)));
  CHECK(health::is_tended(hediff_of(patient, left_leg)));
  CHECK(!health::is_tended(hediff_of(patient, right_leg)));
  CHECK_EQ(hediff_of(patient, torso).tend_quality, first);
  CHECK_EQ(hediff_of(patient, left_leg).tend_quality, second);
  CHECK(first >= 0.75f && second >= 0.75f);
  // Hediff_Injury.BleedRate is 0 once tended: only the 5 bleeds.
  CHECK_EQ(health::bleed_rate_total(patient), 5.0f * 0.06f);
  CHECK_EQ(medicine.stack_count, 1);

  // The last dose is destroyed; the second treatment tends the 5 alone.
  health::do_tend(scene.world, &doctor, patient, &medicine);
  CHECK(health::is_tended(hediff_of(patient, right_leg)));
  CHECK(medicine.destroyed);
  CHECK_EQ(health::bleed_rate_total(patient), 0.0f);
  CHECK(!health::has_hediffs_needing_tend(patient));
  // Nothing left to tend: DoTend does nothing, and destroyed medicine counts as none.
  health::do_tend(scene.world, &doctor, patient, &medicine);
}

TEST_CASE("tending: tending oneself without medicine, the quality drawn around 0.21 within [0, 0.7]") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  const int cut = scene.injure(pawn, "Cut", "Torso", 4.0f);
  Rand expected = next_tended_stream(scene, pawn);
  health::do_tend(scene.world, &pawn, pawn, nullptr);
  CHECK_EQ(hediff_of(pawn, cut).tend_quality,
           mathf::clamp(1.0f * 0.3f * 0.7f + expected.range(-0.25f, 0.25f), 0.0f, 0.7f));
}

TEST_CASE("ce tending: stabilizing sets the bleed modifier to 1 - 2 x tend quality x potency, by depth and part") {
  Scene scene(world_test::combat_extended_pack(), 7);
  TendStats stats;
  stats.tend_quality = 0.35f;
  scene.world.stats = &stats;
  Pawn& medic = scene.colonist();
  Pawn& patient = scene.colonist();
  Thing& medicine = make_thing(scene.world, &def(scene, "MedicineIndustrial"));
  const int torso = scene.injure(patient, "Cut", "Torso", 5.0f);
  const int kidney = scene.injure(patient, "Gunshot", "left kidney", 2.0f);
  const int bruise = scene.injure(patient, "Bruise", "left arm", 3.0f);
  CHECK(health::can_be_stabilized(patient, hediff_of(patient, torso)));
  CHECK(health::can_be_stabilized(patient, hediff_of(patient, kidney)));
  CHECK(!health::can_be_stabilized(patient, hediff_of(patient, bruise)));
  const float total_before = health::bleed_rate_total(patient);

  // 1 - 2 x 0.35 x 1.0 (industrial's MedicalPotency): the torso cut (outside)
  // bleeds at that share of 5 x 0.06 x 1.5; the kidney (inside) at 0.2 more.
  const float modifier = 1.0f - 2.0f * 0.35f * 1.0f;
  health::stabilize(scene.world, medic, patient, torso, medicine);
  health::stabilize(scene.world, medic, patient, kidney, medicine);
  CHECK_EQ(hediff_of(patient, torso).bleed_modifier, modifier);
  CHECK(hediff_of(patient, torso).stabilized);
  CHECK_EQ(health::bleed_rate(patient, hediff_of(patient, torso)), 5.0f * 0.06f * 1.0f * 1.5f * modifier);
  CHECK_EQ(health::bleed_rate(patient, hediff_of(patient, kidney)),
           2.0f * 0.06f * 1.0f * 6.75f * mathf::clamp01(modifier + 0.2f));
  // A stabilized wound cannot be stabilized again; stabilizing it throws (the
  // game logs an error).
  CHECK(!health::can_be_stabilized(patient, hediff_of(patient, torso)));
  CHECK_THROWS_AS(health::stabilize(scene.world, medic, patient, torso, medicine), std::logic_error);
  // Stabilize notifies nobody: the cached bleed total keeps its old value
  // until the set changes, as in the game.
  CHECK_EQ(health::bleed_rate_total(patient), total_before);

  // A tended wound is not stabilized: Tended sets it apart.
  const int leg = scene.injure(patient, "Cut", "left leg", 4.0f);
  health::tended(scene.world, patient, leg, 0.5f, 1.0f);
  CHECK(!health::can_be_stabilized(patient, hediff_of(patient, leg)));
}
