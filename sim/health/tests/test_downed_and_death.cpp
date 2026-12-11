// Downing and death on adult humans of the vanilla pack: pain shock, the
// death-on-downed chance with the difficulty factor, the lethal damage
// threshold and the core part, against Pawn_HealthTracker.CheckForStateChange,
// ShouldBeDowned, ShouldBeDead and HealthTuning. Pack values used: Cut and
// Gunshot painPerSeverity 0.0125; PainShockThreshold defaultBaseValue 0.8;
// Torso hitPoints 40, Arm 30, Leg 30, Shoulder 30; Bullet externalViolence;
// Peaceful enemyDeathOnDownedChanceFactor 0.5 and Medium 1, both with
// unwaveringPrisoners (the default).

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "health_fixture.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/damage_info.hpp"

using namespace rwsim;
using namespace rwsim::health_test;

TEST_CASE("pain shock downs the pawn once the pain reaches the threshold") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  scene.injure(pawn, "Cut", "Torso", 30.0f);
  scene.injure(pawn, "Cut", "left arm", 20.0f);
  // 30 * 0.0125 + 20 * 0.0125 = 0.625 is below PainShockThreshold 0.8.
  CHECK_EQ(health::pain_total(pawn), 0.625f);
  CHECK(!health::in_pain_shock(scene.world, pawn));
  CHECK(!pawn.downed());
  scene.injure(pawn, "Cut", "right arm", 15.0f);
  // + 15 * 0.0125 = 0.8125: InPainShock, so ShouldBeDowned. There is no damage
  // info, so CheckForStateChange makes no death-on-downed roll.
  CHECK_EQ(health::pain_total(pawn), 0.8125f);
  CHECK(health::in_pain_shock(scene.world, pawn));
  CHECK(pawn.downed());
  CHECK(!pawn.dead());
  CHECK(health::posture(pawn) != PawnPosture::Standing);
  // Consciousness stays above 0.3: 1 - LerpDouble(0.1, 1, 0, 0.4, 0.8125) = 0.6833.
  CHECK(health::can_be_awake(scene.world, pawn));
  CHECK_EQ(scene.hooks.events, (std::vector<std::string>{"downed " + std::to_string(pawn.id)}));
}

namespace {

// A raider with 0.625 pain from damage without damage info, then a bullet
// wound of 15 on the right arm that brings the pain to 0.8125. Returns whether
// the death-on-downed draw, which is the first draw of the AddHediff stream,
// is below chance.
bool shoot_into_pain_shock(Scene& scene, Pawn& pawn, float chance) {
  scene.injure(pawn, "Cut", "Torso", 30.0f);
  scene.injure(pawn, "Cut", "left arm", 20.0f);
  REQUIRE(!pawn.downed());
  const BodyPartRecord& arm = Scene::part(pawn, "right arm");
  HediffRecord wound = health::make_hediff(scene.world, pawn, scene.hediff("Gunshot"), &arm);
  health::hediff_severity_set(scene.world, pawn, wound, 15.0f);
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>("Bullet");
  dinfo.amount = 15.0f;
  // The stream add_hediff opens next: the tick's sequence number goes on.
  const HealthState& health = pawn.health;
  const auto sub = static_cast<std::uint16_t>(health.rng_tick == scene.world.tick() ? health.rng_sequence : 0);
  Rand probe = scene.world.rand(health::rng::kAddHediff, pawn.id, sub);
  const bool below = probe.value() < chance;
  health::add_hediff(scene.world, pawn, std::move(wound), &arm, &dinfo);
  return below;
}

}  // namespace

TEST_CASE("the death-on-downed chance kills a raider at the curve value times the difficulty factor") {
  // HealthTuning.DeathOnDownedChance_NonColonyHumanlikeFromPopulationIntentCurve
  // gives 0.8 at population intent 0; Peaceful scales it to 0.4 and Medium
  // keeps 0.8. CheckForStateChange rolls Rand.Chance on it when ShouldBeDowned
  // follows damage that is ExternalViolenceFor the pawn, and kills on success.
  // The same seed draws the same number on both difficulties.
  int killed = 0;
  int downed = 0;
  int only_medium_kills = 0;
  for (std::uint64_t seed = 1; seed <= 40; ++seed) {
    Scene peaceful(seed);
    Scene medium(seed);
    peaceful.world.difficulty = &peaceful.pack->get<DifficultyDef>("Peaceful");
    medium.world.difficulty = &medium.pack->get<DifficultyDef>("Medium");
    Pawn& a = peaceful.raider();
    Pawn& b = medium.raider();
    const bool dies_on_peaceful = shoot_into_pain_shock(peaceful, a, 0.4f);
    const bool dies_on_medium = shoot_into_pain_shock(medium, b, 0.8f);
    CHECK_EQ(a.dead(), dies_on_peaceful);
    CHECK_EQ(a.downed(), !dies_on_peaceful);
    CHECK_EQ(b.dead(), dies_on_medium);
    CHECK_EQ(b.downed(), !dies_on_medium);
    const std::string id = std::to_string(a.id);
    CHECK_EQ(peaceful.hooks.events, (std::vector<std::string>{(dies_on_peaceful ? "died " : "downed ") + id}));
    if (dies_on_peaceful) {
      ++killed;
    } else {
      ++downed;
    }
    if (dies_on_medium && !dies_on_peaceful) ++only_medium_kills;
  }
  CHECK(killed > 0);
  CHECK(downed > 0);
  CHECK(only_medium_kills > 0);
}

TEST_CASE("a colonist downed by violence makes no death-on-downed roll") {
  // CheckForStateChange skips the roll for a pawn of the player faction.
  for (std::uint64_t seed = 1; seed <= 10; ++seed) {
    Scene scene(seed);
    scene.world.difficulty = &scene.pack->get<DifficultyDef>("Medium");
    Pawn& pawn = scene.colonist();
    shoot_into_pain_shock(scene, pawn, 0.8f);
    CHECK(pawn.downed());
    CHECK(!pawn.dead());
  }
}

TEST_CASE("injuries summing to the lethal damage threshold kill") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  // LethalDamageThreshold: 150 * HealthScale.
  CHECK_EQ(health::lethal_damage_threshold(pawn), 150.0f);
  // 30 + 4 * 29 + 3.5 = 149.5, with no part destroyed (each limb keeps 1 of
  // 30 hit points) and the neck and head untouched, so no lethal capacity
  // fails. The pain downs the pawn long before.
  scene.injure(pawn, "Cut", "Torso", 30.0f);
  scene.injure(pawn, "Cut", "left leg", 29.0f);
  scene.injure(pawn, "Cut", "right leg", 29.0f);
  scene.injure(pawn, "Cut", "left arm", 29.0f);
  scene.injure(pawn, "Cut", "right arm", 29.0f);
  scene.injure(pawn, "Cut", "left shoulder", 3.5f);
  CHECK(pawn.downed());
  CHECK(!pawn.dead());
  CHECK(!health::should_be_dead(scene.world, pawn));
  // WouldDieAfterAddingHediff adds the hediff to the list, asks ShouldBeDead
  // and takes it out again: 149.5 + 0.5 reaches 150, 149.5 + 0.4 does not.
  const BodyPartRecord& shoulder = Scene::part(pawn, "right shoulder");
  HediffRecord graze = health::make_hediff(scene.world, pawn, scene.hediff("Cut"), &shoulder);
  health::hediff_severity_set(scene.world, pawn, graze, 0.4f);
  CHECK(!health::would_die_after_adding_hediff(scene.world, pawn, graze));
  health::hediff_severity_set(scene.world, pawn, graze, 0.5f);
  CHECK(health::would_die_after_adding_hediff(scene.world, pawn, graze));
  CHECK_EQ(pawn.health.hediffs.size(), std::size_t{6});
  CHECK(!pawn.dead());
  health::add_hediff(scene.world, pawn, std::move(graze), &shoulder);
  CHECK(pawn.dead());
  const std::string id = std::to_string(pawn.id);
  CHECK_EQ(scene.hooks.events, (std::vector<std::string>{"downed " + id, "died " + id}));
}

TEST_CASE("the core part at zero health kills below the lethal damage threshold") {
  // HediffSet.GetPartHealth rounds: RoundToInt(40 - 39.4) = 1 leaves the torso
  // an efficiency of 1 / 40; RoundToInt(40 - 39.6) = 0 leaves 0, and
  // ShouldBeDead's core part check (CalculatePartEfficiency <= 0.0001) kills.
  // A core part never becomes a missing part, so the organs inside keep
  // working, and 39.6 is far below 150.
  Scene scene;
  Pawn& survivor = scene.colonist();
  scene.injure(survivor, "Cut", "Torso", 39.4f);
  CHECK_EQ(health::get_part_health(survivor, &Scene::part(survivor, "Torso")), 1.0f);
  CHECK_EQ(health::part_efficiency(survivor, Scene::part(survivor, "Torso")), 1.0f / 40.0f);
  CHECK(!survivor.dead());
  Pawn& victim = scene.colonist();
  scene.injure(victim, "Cut", "Torso", 39.6f);
  CHECK(victim.dead());
  CHECK(!health::part_is_missing(victim, Scene::part(victim, "Torso")));
}
