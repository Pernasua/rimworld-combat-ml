// Injuries, missing parts and the removal passes on an adult human of the
// vanilla pack, against numbers derived by hand from Hediff_Injury,
// Hediff_MissingPart, HediffSet and Pawn_HealthTracker. Pack values used:
// Cut painPerSeverity 0.0125 and bleedRate 0.06; Bruise painPerSeverity
// 0.0125 and no bleeding; MissingBodyPart painPerSeverity 0.0125 and bleedRate
// 0.12; Human bleedRateFactor 1; Torso hitPoints 40 and Arm hitPoints 30, both
// with bleedRate 1; HealthScale 1 for an adult.

#include <cstddef>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "health_fixture.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::health_test;

TEST_CASE("a 10 cut to the torso: pain 10 * 0.0125 and bleed rate 10 * 0.06") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  // The torso is given, as DamageWorker_AddInjury passes the part its seeded
  // GetRandomNotMissingPart call picked.
  scene.injure(pawn, "Cut", "Torso", 10.0f);
  // Hediff_Injury.PainOffset: Severity * painPerSeverity / HealthScale;
  // HediffSet.CalculatePain sums the offsets and clamps to [0, 1].
  CHECK_EQ(health::pain_total(pawn), 0.125f);
  // Hediff_Injury.BleedRate: Severity * bleedRate * bleedRateFactor * the
  // part's bleedRate; HediffSet.CalculateBleedRate divides the sum by
  // HealthScale. In float 10 * 0.06f is 0.59999996f, not 0.6f.
  CHECK_EQ(health::bleed_rate_total(pawn), 10.0f * 0.06f);
  CHECK_EQ(health::bleed_rate_total(pawn), 0.59999996f);
  // HediffSet.GetPartHealth: 40 - 10, rounded.
  CHECK_EQ(health::get_part_health(pawn, &Scene::part(pawn, "Torso")), 30.0f);
  CHECK(!pawn.downed());
}

TEST_CASE("the random part pick depends only on the seed, the tick and the pawn, and skips missing parts") {
  Scene first(11);
  Scene second(11);
  Pawn& a = first.colonist();
  Pawn& b = second.colonist();
  first.injure(a, "Cut", "left arm", 30.0f);
  second.injure(b, "Cut", "left arm", 30.0f);
  const DamageDef* cut = &first.pack->get<DamageDef>("Cut");
  const BodyPartRecord& left_arm = Scene::part(a, "left arm");
  int differs = 0;
  int previous = -1;
  for (int t = 1; t <= 200; ++t) {
    first.world.set_tick(t);
    second.world.set_tick(t);
    const BodyPartRecord* pa = health::get_random_not_missing_part(first.world, a, cut);
    const BodyPartRecord* pb = health::get_random_not_missing_part(second.world, b, cut);
    REQUIRE(pa != nullptr && pb != nullptr);
    CHECK_EQ(pa->index, pb->index);
    // HediffSet.GetNotMissingParts leaves out the arm and everything under it.
    CHECK(!health::part_is_missing(a, *pa));
    for (const BodyPartRecord* p = pa; p != nullptr; p = p->parent) CHECK(p != &left_arm);
    if (pa->index != previous) ++differs;
    previous = pa->index;
  }
  CHECK(differs > 1);
}

TEST_CASE("a destroyed arm: its children get missing parts that are not fresh, and only the arm bleeds") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  scene.injure(pawn, "Bruise", "left hand", 2.0f);
  scene.injure(pawn, "Cut", "left arm", 30.0f);
  // HediffSet.AddDirect: the cut leaves the arm at GetPartHealth 30 - 30 = 0
  // and the arm is not the core part, so a MissingBodyPart with IsFresh true
  // and lastInjury Cut goes on it. Hediff_MissingPart.PostAdd runs RestorePart,
  // which removes the cut and the bruise on the hand below it, then adds a
  // MissingBodyPart with IsFresh false to each child through AddDirect, whose
  // own PostAdd does the same for its children: depth first, in part order.
  CHECK_EQ(hediff_parts(pawn),
           std::string("MissingBodyPart@left arm, MissingBodyPart@left humerus, MissingBodyPart@left radius, "
                       "MissingBodyPart@left hand, MissingBodyPart@left pinky, MissingBodyPart@left ring finger, "
                       "MissingBodyPart@left middle finger, MissingBodyPart@left index finger, "
                       "MissingBodyPart@left thumb"));
  const HediffRecord& arm = pawn.health.hediffs[0];
  CHECK(arm.is_fresh);
  CHECK_EQ(arm.last_injury, &scene.hediff("Cut"));
  // Hediff_MissingPart.BleedRate: GetMaxHealth * bleedRate * the part's
  // bleedRate * bleedRateFactor = 30 * 0.12 * 1 * 1, and PainOffset:
  // GetMaxHealth * painPerSeverity / HealthScale = 30 * 0.0125.
  CHECK_EQ(health::bleed_rate(pawn, arm), 30.0f * 0.12f);
  CHECK_EQ(health::pain_offset(pawn, arm), 0.375f);
  // The children are not fresh and their parent is missing, so they neither
  // bleed nor hurt.
  for (std::size_t i = 1; i < pawn.health.hediffs.size(); ++i) {
    const HediffRecord& child = pawn.health.hediffs[i];
    CHECK(!child.is_fresh);
    CHECK_EQ(child.last_injury, &scene.hediff("Cut"));
    CHECK_EQ(health::bleed_rate(pawn, child), 0.0f);
    CHECK_EQ(health::pain_offset(pawn, child), 0.0f);
  }
  CHECK_EQ(health::bleed_rate_total(pawn), 30.0f * 0.12f);
  CHECK_EQ(health::pain_total(pawn), 0.375f);
  CHECK(health::part_is_missing(pawn, Scene::part(pawn, "left thumb")));
  CHECK_EQ(health::get_part_health(pawn, &Scene::part(pawn, "left hand")), 0.0f);
  CHECK(!health::part_is_missing(pawn, Scene::part(pawn, "left shoulder")));
  CHECK(!health::part_is_missing(pawn, Scene::part(pawn, "left clavicle")));
}

TEST_CASE("healed-out injuries stay until the interval's removal pass, which takes adjacent ones together") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  const int a = scene.injure(pawn, "Bruise", "Torso", 3.0f);
  const int b = scene.injure(pawn, "Bruise", "left arm", 2.0f);
  const int c = scene.injure(pawn, "Bruise", "right arm", 4.0f);
  const int d = scene.injure(pawn, "Bruise", "left leg", 5.0f);
  health::heal(scene.world, pawn, b, 2.0f);
  health::heal(scene.world, pawn, c, 4.0f);
  // Hediff_Injury.Heal lowers Severity and notifies; it removes nothing.
  const auto ids = [](std::initializer_list<int> list) {
    std::string text;
    for (const int id : list) text += (text.empty() ? "" : " ") + std::to_string(id);
    return text;
  };
  CHECK_EQ(load_ids(pawn), ids({a, b, c, d}));
  CHECK_EQ(health::find_hediff(pawn, b)->severity, 0.0f);
  // Pawn_HealthTracker.HealthTickInterval ticks every hediff, then removes
  // each one whose ShouldRemove holds (Severity <= 0) from last to first, so
  // two neighbours both go and the rest keep their order.
  scene.world.set_tick(1);
  health::health_tick_interval(scene.world, pawn, 1);
  CHECK_EQ(load_ids(pawn), ids({a, d}));
}

TEST_CASE("a disappearing hediff is removed by the tick's pass and the pawn gets up") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  // PsychicShock: one stage with Consciousness setMax 0.1, so the pawn cannot
  // be awake and is downed; HediffComp_Disappears with disappearsAfterTicks
  // 7500~7500, which RandomInRange returns without drawing.
  HediffRecord shock = health::make_hediff(scene.world, pawn, scene.hediff("PsychicShock"));
  CHECK_EQ(shock.ticks_to_disappear, 7500);
  shock.ticks_to_disappear = 2;
  health::add_hediff(scene.world, pawn, std::move(shock));
  CHECK_EQ(health::capacity_level(scene.world, pawn, scene.capacity("Consciousness")), 0.1f);
  CHECK(pawn.downed());
  // HediffComp_Disappears.CompPostTick counts down; Pawn_HealthTracker.HealthTick
  // removes the hediff once ticksToDisappear reaches 0, and RemoveHediff's
  // Notify_HediffChanged runs CheckForStateChange, which undowns.
  scene.world.set_tick(1);
  health::health_tick(scene.world, pawn);
  CHECK(pawn.downed());
  scene.world.set_tick(2);
  health::health_tick(scene.world, pawn);
  CHECK(pawn.health.hediffs.empty());
  CHECK(!pawn.downed());
  const std::string id = std::to_string(pawn.id);
  CHECK_EQ(scene.hooks.events, (std::vector<std::string>{"downed " + id, "undowned " + id}));
}

TEST_CASE("Hediff_PorcupineQuill inflicts pain on flesh pawns and removes itself on mechanoids") {
  Scene scene;
  Pawn& human = scene.colonist();
  HediffRecord quill = health::make_hediff(scene.world, human, scene.hediff("PorcupineQuill"));
  health::add_hediff(scene.world, human, std::move(quill), &Scene::part(human, "Torso"));
  CHECK_EQ(human.health.hediffs.size(), 1u);
  CHECK_NEAR(health::pain_total(human), 0.05f, 1e-6f);

  Pawn& mech = scene.make_pawn("Mech_Lancer", scene.pirates);
  HediffRecord mech_quill = health::make_hediff(scene.world, mech, scene.hediff("PorcupineQuill"));
  health::add_hediff(scene.world, mech, std::move(mech_quill), &*mech.def->race->body->core_part);
  CHECK(mech.health.hediffs.empty());
}
