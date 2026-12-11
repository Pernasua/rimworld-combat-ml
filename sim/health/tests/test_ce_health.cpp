// Combat Extended's health rules on the CE pack set (vanilla.json with
// mods/combat_extended.json): HediffComp_Stabilize's bleed modifier through
// Harmony_HediffWithComps_BleedRate_Patch, the destructive prefix on
// Hediff_MissingPart.IsFreshNonSolidExtremity, and the transpiled
// death-on-downed roll of Pawn_HealthTracker.CheckForStateChange. Pack values
// used: MissingBodyPart bleedRate 0.08 (CE's patch), Gunshot and Cut bleedRate
// 0.06, Arm hitPoints 30 and bleedRate 1.5, Kidney hitPoints 15 and bleedRate
// 6.75, Torso bleedRate 1.5, Heart bleedRate 18.75; every injury and missing
// part has HediffComp_Stabilize, never stabilized in a fight (modifier 1).

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "../../world/tests/ce_pack_fixture.hpp"
#include "health_fixture.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/damage_info.hpp"

using namespace rwsim;
using namespace rwsim::health_test;

namespace {

const HediffRecord* missing_part_on(const Pawn& pawn, const BodyPartRecord& part) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (health::is_missing_part(hediff) && health::part_of(pawn, hediff) == &part) return &hediff;
  }
  return nullptr;
}

}  // namespace

TEST_CASE("ce health: a fresh missing part bleeds at half its rate, an inside one at 0.7, where vanilla's is dry") {
  Scene scene(world_test::combat_extended_pack(), 7);
  Pawn& pawn = scene.colonist();

  // A cut through the left arm (30 hit points) leaves a fresh missing arm:
  // 30 * 0.08 * 1.5 * 1 (Human's bleedRateFactor), halved for a missing part.
  scene.injure(pawn, "Cut", "left arm", 30.0f);
  const HediffRecord* arm = missing_part_on(pawn, Scene::part(pawn, "left arm"));
  REQUIRE(arm != nullptr);
  CHECK(arm->has_stabilize_comp);
  CHECK_EQ(health::bleed_rate(pawn, *arm), 30.0f * 0.08f * 1.5f * 1.0f * 0.5f);

  // A destroyed kidney is inside the torso. Vanilla's IsFreshNonSolidExtremity
  // turns an inside part away; CE's prefix does not, so it bleeds at
  // 15 * 0.08 * 6.75, by 0.5 + 0.2 for a missing part inside.
  scene.injure(pawn, "Gunshot", "left kidney", 15.0f);
  const HediffRecord* kidney = missing_part_on(pawn, Scene::part(pawn, "left kidney"));
  REQUIRE(kidney != nullptr);
  CHECK_EQ(health::bleed_rate(pawn, *kidney), 15.0f * 0.08f * 6.75f * 1.0f * (1.0f * 0.5f + 0.2f));

  // An injury keeps its rate: outside at 1, inside at min(1, 1 + 0.2).
  const int torso_cut = scene.injure(pawn, "Cut", "Torso", 5.0f);
  CHECK_EQ(health::bleed_rate(pawn, *health::find_hediff(pawn, torso_cut)), 5.0f * 0.06f * 1.0f * 1.5f);
  const int heart_shot = scene.injure(pawn, "Gunshot", "Heart", 5.0f);
  CHECK_EQ(health::bleed_rate(pawn, *health::find_hediff(pawn, heart_shot)), 5.0f * 0.06f * 1.0f * 18.75f);

  // The vanilla pack: the same kidney is dry.
  Scene vanilla;
  Pawn& other = vanilla.colonist();
  vanilla.injure(other, "Gunshot", "left kidney", 15.0f);
  const HediffRecord* dry = missing_part_on(other, Scene::part(other, "left kidney"));
  REQUIRE(dry != nullptr);
  CHECK_EQ(health::bleed_rate(other, *dry), 0.0f);
}

TEST_CASE("ce health: a raider downed by violence never dies of the death-on-downed roll") {
  // CE's transpiler replaces the roll with NoChance for every humanlike and
  // animal: no draw, no death. The vanilla test kills 0.8 of these raiders
  // on Medium.
  for (std::uint64_t seed = 1; seed <= 20; ++seed) {
    Scene scene(world_test::combat_extended_pack(), seed);
    scene.world.difficulty = &scene.pack->get<DifficultyDef>("Medium");
    Pawn& pawn = scene.raider();
    // 30 * 0.0125 + 20 * 0.0125 = 0.625 of pain without damage info, then a
    // gunshot of 15 (CE's painPerSeverity 0.0175) brings 0.8875, past the 0.8
    // threshold, from damage that is external violence.
    scene.injure(pawn, "Cut", "Torso", 30.0f);
    scene.injure(pawn, "Cut", "left arm", 20.0f);
    REQUIRE(!pawn.downed());
    const BodyPartRecord& arm = Scene::part(pawn, "right arm");
    HediffRecord wound = health::make_hediff(scene.world, pawn, scene.hediff("Gunshot"), &arm);
    health::hediff_severity_set(scene.world, pawn, wound, 15.0f);
    DamageInfo dinfo;
    dinfo.def = &scene.pack->get<DamageDef>("Bullet");
    dinfo.amount = 15.0f;
    health::add_hediff(scene.world, pawn, std::move(wound), &arm, &dinfo);
    CHECK(pawn.downed());
    CHECK(!pawn.dead());
    CHECK_EQ(scene.hooks.events, (std::vector<std::string>{"downed " + std::to_string(pawn.id)}));
  }
}
