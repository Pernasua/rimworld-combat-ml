// PawnGenerator.GenerateRandomAge and PawnGenerationRequest.ValidateAndFix on
// the vanilla pack.

#include <cmath>
#include <cstdint>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/pawn_age.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/test/test.hpp"
#include "scenario_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

TEST_CASE("pirate ages follow the human age curve inside the kind's generation ages") {
  Scene scene;
  const PawnGenerationRequest request = scene.request("Pirate", scene.pirates);
  const RaceProperties& human = *request.kind->race->race;
  // The human ageGenerationCurve is a density over years; Pirate allows
  // 0..65 (maxGenerationAge 65) and the Adult stage, which starts above 13
  // years (HumanlikeTeenager, minAge 13, has the default developmental stage
  // Adult). The curve restricted to (13, 65] has mean 35.441 and standard
  // deviation 13.558 (integrating x f(x) over its linear pieces), so the mean
  // of 2000 ages has standard error 0.303; 12.24% of that mass lies below 18.
  // backstoryCryptosleepCommonality 0.05 puts 0.05 * (1 - 0.7 / 100) = 4.97%
  // of pawns in cryptosleep for at least a year (Range(0, 100) gives 0 once
  // in 100 in the 70% branch).
  double sum = 0.0;
  int teens = 0;
  int slept = 0;
  constexpr int kPawns = 2000;
  for (int i = 0; i < kPawns; ++i) {
    Rand rand = scene.pawn_rand(i);
    const GeneratedAge age = generate_random_age(rand, request, 0);
    const float years = static_cast<float>(age.biological_ticks) / ticks::kPerYear;
    REQUIRE(years > 13.0f);
    REQUIRE(years <= 65.0f);
    REQUIRE(developmental_stage_for_age(human, years) == DevelopmentalStage::Adult);
    REQUIRE(age.chronological_ticks >= age.biological_ticks);
    sum += years;
    if (years < 18.0f) ++teens;
    if (age.chronological_ticks - age.biological_ticks >= ticks::kPerYear) ++slept;
  }
  CHECK_NEAR(sum / kPawns, 35.441, 4 * 0.303);
  CHECK_NEAR(static_cast<double>(teens) / kPawns, 0.1224, 4 * std::sqrt(0.1224 * 0.8776 / kPawns));
  CHECK_NEAR(static_cast<double>(slept) / kPawns, 0.0497, 4 * std::sqrt(0.0497 * 0.9503 / kPawns));
}

TEST_CASE("an age no draw can satisfy keeps the 301st draw") {
  Scene scene;
  PawnGenerationRequest request = scene.request("Pirate", scene.pirates);
  // Pirate's maxGenerationAge is 65, so a range of 70..80 rejects every draw;
  // the loop stops after the 301st and keeps it.
  request.biological_age_range = FloatRange{70.0f, 80.0f};
  Rand rand = scene.pawn_rand(1);
  Rand replay = scene.pawn_rand(1);
  const GeneratedAge age = generate_random_age(rand, request, 0);
  float years = 0.0f;
  for (int i = 0; i < 301; ++i) years = replay.by_curve(request.kind->race->race->age_generation_curve);
  CHECK_EQ(age.biological_ticks, static_cast<std::int64_t>(years * 3600000.0f));
}

TEST_CASE("fixed and newborn ages draw only the age reversal demand") {
  Scene scene;
  PawnGenerationRequest request = scene.request("Pirate", scene.pirates);
  request.fixed_biological_age = 30.5f;
  request.fixed_chronological_age = 20.0f;
  Rand rand = scene.pawn_rand(2);
  Rand replay = scene.pawn_rand(2);
  const GeneratedAge age = generate_random_age(rand, request, 0);
  // (long)(30.5f * 3600000f), and the chronological age is raised to it.
  CHECK_EQ(age.biological_ticks, 109800000);
  CHECK_EQ(age.chronological_ticks, 109800000);
  replay.range_inclusive(20, 40);
  CHECK_EQ(rand.draws(), replay.draws());

  PawnGenerationRequest newborn = scene.request("Pirate", scene.pirates);
  newborn.allowed_developmental_stages = DevelopmentalStage::Newborn;
  newborn.allow_downed = true;
  Rand newborn_rand = scene.pawn_rand(3);
  const GeneratedAge zero = generate_random_age(newborn_rand, newborn, 0);
  CHECK_EQ(zero.biological_ticks, 0);
  CHECK_EQ(zero.chronological_ticks, 0);
}

TEST_CASE("a baby is drawn uniformly below the first stage that is not a baby") {
  Scene scene;
  PawnGenerationRequest request = scene.request("Pirate", scene.pirates);
  request.allowed_developmental_stages = DevelopmentalStage::Baby;
  request.allow_downed = true;
  const RaceProperties& human = *request.kind->race->race;
  // HumanlikeChild (minAge 3) is the first stage that is not Baby.
  CHECK_EQ(max_baby_age(human), 3.0f);
  Rand rand = scene.pawn_rand(4);
  Rand replay = scene.pawn_rand(4);
  const GeneratedAge age = generate_random_age(rand, request, 0);
  CHECK_EQ(age.biological_ticks, static_cast<std::int64_t>(replay.range(0.0f, 3.0f) * 3600000.0f));
}

TEST_CASE("life stages switch only above their minimum age") {
  Scene scene;
  const RaceProperties& human = *scene.kind("Pirate").race->race;
  CHECK(developmental_stage_for_age(human, 3.0f) == DevelopmentalStage::Baby);
  CHECK(developmental_stage_for_age(human, 3.01f) == DevelopmentalStage::Child);
  CHECK(developmental_stage_for_age(human, 13.0f) == DevelopmentalStage::Child);
  CHECK(developmental_stage_for_age(human, 13.01f) == DevelopmentalStage::Adult);
}

TEST_CASE("requests the game would rewrite are rejected") {
  Scene scene;
  validate_request(scene.request("Pirate", scene.pirates));

  PawnGenerationRequest all = scene.request("Pirate", scene.pirates);
  all.context = PawnGenerationContext::All;
  CHECK_THROWS_AS(validate_request(all), std::invalid_argument);

  // HumanlikeBaby is alwaysDowned; Newborn counts as Baby there.
  PawnGenerationRequest baby = scene.request("Pirate", scene.pirates);
  baby.allowed_developmental_stages = DevelopmentalStage::Newborn;
  CHECK_THROWS_AS(validate_request(baby), std::invalid_argument);
  baby.allow_downed = true;
  validate_request(baby);
  baby.allowed_developmental_stages = DevelopmentalStage::Newborn | DevelopmentalStage::Adult;
  CHECK_THROWS_AS(validate_request(baby), std::invalid_argument);

  PawnGenerationRequest fixed = scene.request("Pirate", scene.pirates);
  fixed.fixed_biological_age = 30.0f;
  fixed.biological_age_range = FloatRange{20.0f, 40.0f};
  CHECK_THROWS_AS(validate_request(fixed), std::invalid_argument);

  PawnGenerationRequest ranges = scene.request("Pirate", scene.pirates);
  ranges.biological_age_range = FloatRange{20.0f, 40.0f};
  ranges.exclude_biological_age_range = FloatRange{25.0f, 30.0f};
  CHECK_THROWS_AS(validate_request(ranges), std::invalid_argument);
}
