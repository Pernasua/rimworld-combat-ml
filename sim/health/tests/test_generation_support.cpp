// The health pieces the pawn generator calls: Hediff.TendPriority,
// TendUtility.DoTend with no doctor and no medicine, HediffGiver.TryApply with
// its output list and Pawn_HealthTracker.Reset, on the vanilla pack.

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "health_fixture.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::health_test;

namespace {

const HediffGiver& organic_giver(const Scene& scene, std::string_view hediff) {
  for (const Poly<HediffGiver>& giver : scene.pack->get<HediffGiverSetDef>("OrganicStandard").hediff_givers) {
    if (giver->hediff != nullptr && giver->hediff->def_name == hediff) return *giver;
  }
  throw std::invalid_argument("OrganicStandard has no giver of " + std::string(hediff));
}

const HediffRecord& hediff_of(const Pawn& pawn, int load_id) { return *health::find_hediff(pawn, load_id); }

}  // namespace

TEST_CASE("tend priority is the bleeding, the life threat or the tended severity loss") {
  Scene scene;
  Pawn& pawn = scene.raider();
  // Hediff_Injury.BleedRate: severity 5 times Cut's bleedRate 0.06 times the
  // torso's default bleedRate 1 (and the human's bleedRateFactor 1), and
  // TendPriority takes 1.5 times that.
  const int cut = scene.injure(pawn, "Cut", "Torso", 5.0f);
  CHECK_EQ(health::tend_priority(pawn, hediff_of(pawn, cut)), 5.0f * 0.06f * 1.0f * 1.0f * 1.5f);
  // Asthma's TendDuration has severityPerDayTended -0.8, which gives 0.025;
  // it neither bleeds nor has a life-threatening stage.
  std::vector<int> asthma;
  CHECK(health::try_apply_giver(scene.world, pawn, organic_giver(scene, "Asthma"), &asthma));
  REQUIRE(asthma.size() == 2);
  CHECK_EQ(health::tend_priority(pawn, hediff_of(pawn, asthma[0])), 0.025f);
  // BloodLoss at 0.65 is in its "extreme" stage (minSeverity 0.6), which is
  // life threatening: priority 1.
  HediffRecord blood_loss = health::make_hediff(scene.world, pawn, scene.hediff("BloodLoss"));
  health::hediff_severity_set(scene.world, pawn, blood_loss, 0.65f);
  CHECK_EQ(health::tend_priority(pawn, blood_loss), 1.0f);
}

TEST_CASE("do_tend tends the most urgent hediff, and every hediff of a tend-all-at-once def") {
  Scene scene;
  Pawn& pawn = scene.raider();
  // Priorities: the torso cut 5 * 0.06 * 1.5 = 0.45, the leg cut 2 * 0.06 *
  // 1.5 = 0.18, Asthma 0.025 on each lung (tendAllAtOnce).
  const int leg_cut = scene.injure(pawn, "Cut", "left leg", 2.0f);
  const int torso_cut = scene.injure(pawn, "Cut", "Torso", 5.0f);
  std::vector<int> asthma;
  REQUIRE(health::try_apply_giver(scene.world, pawn, organic_giver(scene, "Asthma"), &asthma));
  REQUIRE(asthma.size() == 2);
  const auto tended = [&](int load_id) { return health::is_tended(hediff_of(pawn, load_id)); };

  health::do_tend(scene.world, pawn);
  CHECK(tended(torso_cut));
  CHECK(!tended(leg_cut));
  CHECK(!tended(asthma[0]) && !tended(asthma[1]));
  // CalculateBaseTendQuality without doctor or medicine is 0.75 * 0.3, and
  // CompTended adds Range(-0.25, 0.25) and clamps to the 0.7 cap.
  const float quality = hediff_of(pawn, torso_cut).tend_quality;
  CHECK(quality >= 0.0f && quality <= 0.75f * 0.3f + 0.25f);

  health::do_tend(scene.world, pawn);
  CHECK(tended(leg_cut));
  CHECK(!tended(asthma[0]) && !tended(asthma[1]));
  CHECK(health::has_hediffs_needing_tend(pawn));

  health::do_tend(scene.world, pawn);
  CHECK(tended(asthma[0]) && tended(asthma[1]));
  // A permanent-tend injury takes one tend; Asthma's 168 hours of tending
  // exceed its 3 hours of overlap, so nothing is tendable now.
  CHECK(!health::has_hediffs_needing_tend(pawn));
  const std::size_t count = pawn.health.hediffs.size();
  health::do_tend(scene.world, pawn);
  CHECK_EQ(pawn.health.hediffs.size(), count);
}

TEST_CASE("try_apply_giver reports the hediffs it adds") {
  Scene scene;
  Pawn& pawn = scene.raider();
  // The Cataract giver affects two parts of def Eye; each pick excludes the
  // parts that already have it, so the two eyes get one each.
  const HediffGiver& cataract = organic_giver(scene, "Cataract");
  std::vector<int> added;
  CHECK(health::try_apply_giver(scene.world, pawn, cataract, &added));
  REQUIRE(added.size() == 2);
  std::vector<std::string> parts;
  for (int load_id : added) parts.push_back(health::body(pawn).all_parts[hediff_of(pawn, load_id).part_index]->custom_label);
  std::ranges::sort(parts);
  CHECK(parts == (std::vector<std::string>{"left eye", "right eye"}));
  // Both eyes have it now, so a second try finds no part and adds nothing.
  added.clear();
  CHECK(!health::try_apply_giver(scene.world, pawn, cataract, &added));
  CHECK(added.empty());
  CHECK_EQ(pawn.health.hediffs.size(), 2);
}

TEST_CASE("reset leaves a mobile pawn without hediffs") {
  Scene scene;
  Pawn& pawn = scene.raider();
  scene.injure(pawn, "Crush", "left leg", 25.0f);
  scene.injure(pawn, "Crush", "right leg", 25.0f);
  REQUIRE(pawn.downed());
  const int next_load_id = pawn.health.next_hediff_load_id;
  health::reset(pawn);
  CHECK(!pawn.downed());
  CHECK(pawn.health.hediffs.empty());
  CHECK_EQ(health::capacity_level(scene.world, pawn, scene.capacity("Moving")), 1.0f);
  CHECK_EQ(health::summary_health_percent(pawn), 1.0f);
  // The game's load ids are global, so Reset does not restart them.
  CHECK_EQ(pawn.health.next_hediff_load_id, next_load_id);
}

TEST_CASE("hediff_def_modelled answers whether make_hediff can make the def") {
  Scene scene;
  const auto def = [&](std::string_view name) -> const HediffDef& { return scene.pack->get<HediffDef>(name); };
  // Injuries, psycasts' hediffs (HediffComp_Disappears, the vertigo pulse's
  // HediffComp_Disorientation, the invisibility's HediffComp_Invisibility),
  // the psylink.
  CHECK(health::hediff_def_modelled(def("Cut")));
  CHECK(health::hediff_def_modelled(def("PsychicBurden")));
  CHECK(health::hediff_def_modelled(def("PsychicVertigo")));
  CHECK(health::hediff_def_modelled(def("PsychicInvisibility")));
  CHECK(health::hediff_def_modelled(def("PsychicAmplifier")));
  // HediffComp_EntropyLink and Hediff_Pregnant are outside the model, and
  // make_hediff throws for them.
  CHECK(!health::hediff_def_modelled(def("EntropyLink")));
  CHECK(!health::hediff_def_modelled(def("PregnantHuman")));
  Pawn& pawn = scene.raider();
  CHECK_THROWS_AS(health::make_hediff(scene.world, pawn, def("EntropyLink"), nullptr), std::invalid_argument);
  CHECK_THROWS_AS(health::make_hediff(scene.world, pawn, def("PregnantHuman"), nullptr), std::invalid_argument);
}
