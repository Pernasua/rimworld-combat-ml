#include "health_fixture.hpp"

#include <algorithm>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/drugs.hpp"

using namespace rwsim;
using namespace rwsim::health_test;

TEST_CASE("go juice consumes a dose and changes combat capacities with gene overdose immunity") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  pawn.genes.push_back({&scene.pack->get<GeneDef>("AddictionImmune_GoJuice"), true, false});
  Thing& drug = make_thing(scene.world, &scene.pack->get<ThingDef>("GoJuice"));
  drug.holder = &pawn;
  pawn.inventory.push_back(&drug);

  health::ingest_combat_drug(scene.world, pawn, drug);

  const HediffRecord* high = health::first_hediff_of_def(pawn, scene.pack->get<HediffDef>("GoJuiceHigh"));
  REQUIRE(high != nullptr);
  CHECK_NEAR(high->severity, 0.5f, 0.00001f);
  // GoJuice.xml: healthy Moving 1 + the high's capacity offset 0.50.
  CHECK_NEAR(health::capacity_level(scene.world, pawn, scene.pack->get<PawnCapacityDef>("Moving")), 1.5f, 0.00001f);
  CHECK(health::first_hediff_of_def(pawn, scene.pack->get<HediffDef>("DrugOverdose")) == nullptr);
  CHECK(health::first_hediff_of_def(pawn, scene.pack->get<HediffDef>("GoJuiceAddiction")) == nullptr);
  CHECK(drug.destroyed);
  CHECK(std::find(pawn.inventory.begin(), pawn.inventory.end(), &drug) == pawn.inventory.end());
}

TEST_CASE("yayo applies tolerance before its new tolerance gain and consumes one item from a stack") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  HediffRecord* tolerance = health::add_hediff(scene.world, pawn, scene.pack->get<HediffDef>("PsychiteTolerance"));
  REQUIRE(tolerance != nullptr);
  health::hediff_severity_set(scene.world, pawn, *tolerance, 0.5f);
  Thing& drug = make_thing(scene.world, &scene.pack->get<ThingDef>("Yayo"));
  drug.holder = &pawn;
  drug.stack_count = 2;
  pawn.inventory.push_back(&drug);

  health::ingest_combat_drug(scene.world, pawn, drug);

  const HediffRecord* high = health::first_hediff_of_def(pawn, scene.pack->get<HediffDef>("YayoHigh"));
  REQUIRE(high != nullptr);
  // DrugEffectFactor's (0,1)..(1,0.25) curve gives 0.625 at 0.5 tolerance.
  // Psychite_Yayo.xml gives 0.75 high, then 0.04 tolerance; body size is 1.
  CHECK_NEAR(high->severity, 0.46875f, 0.00001f);
  tolerance = health::first_hediff_of_def(pawn, scene.pack->get<HediffDef>("PsychiteTolerance"));
  REQUIRE(tolerance != nullptr);
  CHECK_NEAR(tolerance->severity, 0.525f, 0.00001f);
  CHECK_EQ(drug.stack_count, 1);
  CHECK(!drug.destroyed);
  CHECK(drug.holder == &pawn);
}
