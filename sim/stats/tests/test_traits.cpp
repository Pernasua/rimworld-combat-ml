// Trait.OffsetOfStat and Trait.MultiplierOfStat on the vanilla pack. Pack
// values used: Nerves degree 2 statOffsets MentalBreakThreshold -0.18, degree
// -2 +0.15; Tough statFactors IncomingDamageFactor 0.5.

#include "rwsim/stats/traits.hpp"
#include "stats_fixture.hpp"

namespace rwsim::stats_test {
namespace {

TEST_CASE("A trait's stat offset and factor come from its degree and vanish while suppressed") {
  Scene scene;
  const StatDef& threshold = scene.pack->get<StatDef>("MentalBreakThreshold");
  const StatDef& incoming = scene.pack->get<StatDef>("IncomingDamageFactor");
  const TraitDef& nerves = scene.pack->get<TraitDef>("Nerves");
  const TraitDef& tough = scene.pack->get<TraitDef>("Tough");
  CHECK_EQ(stats::trait_offset_of_stat(TraitRecord{&nerves, 2}, threshold), -0.18f);
  CHECK_EQ(stats::trait_offset_of_stat(TraitRecord{&nerves, -2}, threshold), 0.15f);
  CHECK_EQ(stats::trait_offset_of_stat(TraitRecord{&nerves, 2}, incoming), 0.0f);
  CHECK_EQ(stats::trait_multiplier_of_stat(TraitRecord{&tough, 0}, incoming), 0.5f);
  CHECK_EQ(stats::trait_multiplier_of_stat(TraitRecord{&tough, 0}, threshold), 1.0f);
  CHECK_EQ(stats::trait_offset_of_stat(TraitRecord{&nerves, 2, true}, threshold), 0.0f);
  CHECK_EQ(stats::trait_multiplier_of_stat(TraitRecord{&tough, 0, true}, incoming), 1.0f);
}

}  // namespace
}  // namespace rwsim::stats_test
