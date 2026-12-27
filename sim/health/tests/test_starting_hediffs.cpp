// HealthUtility.AddStartingHediffs for a pawn kind that has them, on the
// vanilla pack. CultEscapee (race CreepJoiner, with the Human body) lists
// Tentacle at chance 0.5; Tentacle is a Hediff_AddedPart with
// defaultInstallPart Shoulder.

#include <cstddef>
#include <cstdint>
#include <string>

#include "health_fixture.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::health_test;

TEST_CASE("a cult escapee gets its tentacle on a random shoulder half the time") {
  int with = 0;
  int without = 0;
  int left = 0;
  for (std::uint64_t seed = 1; seed <= 30; ++seed) {
    Scene scene(seed);
    Pawn& pawn = scene.make_pawn("CultEscapee", nullptr);
    // The draws of the starting hediffs stream: Rand.Chance(0.5) for the
    // entry; HediffMaker.MakeHediff's PostMake draws Rand.Value for
    // chanceToCauseNoPain; AddHediff with no part takes
    // AllParts.Where(def == Shoulder).RandomElement(), Rand.Range(0, 2) over
    // the left and the right shoulder.
    const HealthState& health = pawn.health;
    const auto sub = static_cast<std::uint16_t>(health.rng_tick == scene.world.tick() ? health.rng_sequence : 0);
    Rand probe = scene.world.rand(health::rng::kStartingHediffs, pawn.id, sub);
    const bool gets = probe.value() < 0.5f;
    probe.value();
    const std::string side = probe.range(0, 2) == 0 ? "left" : "right";

    health::add_starting_hediffs(scene.world, pawn, kind_def_of(pawn).starting_hediffs);
    CHECK(!pawn.health.generating);
    if (!gets) {
      CHECK(pawn.health.hediffs.empty());
      ++without;
      continue;
    }
    ++with;
    if (side == "left") ++left;
    // Hediff_AddedPart.PostAdd puts a MissingBodyPart (IsFresh, lastInjury
    // SurgicalCut) on each child of the shoulder; Hediff_MissingPart.PostAdd
    // clears IsFresh while the pawn is being generated and gives the arm's
    // children their own, depth first.
    const std::string s = side + " ";
    CHECK_EQ(hediff_parts(pawn), "Tentacle@" + s + "shoulder, MissingBodyPart@" + s + "clavicle, MissingBodyPart@" + s +
                                     "arm, MissingBodyPart@" + s + "humerus, MissingBodyPart@" + s +
                                     "radius, MissingBodyPart@" + s + "hand, MissingBodyPart@" + s +
                                     "pinky, MissingBodyPart@" + s + "ring finger, MissingBodyPart@" + s +
                                     "middle finger, MissingBodyPart@" + s + "index finger, MissingBodyPart@" + s +
                                     "thumb");
    for (std::size_t i = 1; i < pawn.health.hediffs.size(); ++i) {
      const HediffRecord& missing = pawn.health.hediffs[i];
      CHECK(!missing.is_fresh);
      REQUIRE(missing.last_injury != nullptr);
      CHECK_EQ(missing.last_injury->def_name, std::string("SurgicalCut"));
    }
    CHECK_EQ(health::bleed_rate_total(pawn), 0.0f);
    CHECK_EQ(health::pain_total(pawn), 0.0f);
  }
  CHECK(with > 0);
  CHECK(without > 0);
  CHECK(left > 0);
  CHECK(left < with);
}
