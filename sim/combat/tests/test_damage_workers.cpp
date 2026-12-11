// DamageWorker_AddInjury and its subclasses on a pawn, the game's ruleset:
// DamageWorker_Cut's cleave, DamageWorker_Scratch's second part,
// DamageWorker_Blunt's inner hit and stun, DamageWorker_Stab's forced inner
// part and chain, the base worker's outer parts, FinalizeAndAddInjury's
// permanence roll, DamageWorker_Nerve's stun and ApplySmallPawnDamagePropagation.
// Every expected part and amount is derived here from the decompile and the
// Defs; the seeded cases pin the victim's damage stream draw by draw.
//
// Defs read (Core): Cut cutExtraTargetsCurve (0,0) (0.6,1) (0.9,2) (1,3) and
// cutCleaveBonus 1.4; Scratch scratchSplitPercentage 0.67; Blunt
// bluntInnerHitChance 0.4, bluntInnerHitDamageFractionToConvert 0.1~0.2,
// bluntInnerHitDamageFractionToAdd 0.2~0.35, bluntStunDuration 2 and the head
// curve (0.04, 0.20) (0.5, 1), the body curve (0.4, 0) (0.9, 0.15); Stab
// stabChanceOfForcedInternal 0.6; Poke the Stab worker on BluntBase's hediffs.
// The Human torso's children in order: Ribcage, Sternum, Pelvis, Spine,
// Stomach, Heart, left and right lung, left and right kidney, Liver, Neck,
// left and right shoulder, Waist (conceptual, coverage 0), left and right leg.
// Part health: Torso 40, Arm and Shoulder 30, Hand 20, Humerus 25, Lung 15.

#include <stdexcept>
#include <string>
#include <string_view>

#include "combat_fixture.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

const BodyPartRecord& part_named(const Pawn& pawn, std::string_view label) {
  for (const BodyPartRecord* record : health::body(pawn).all_parts) {
    if (record->custom_label == label || (record->custom_label.empty() && record->def->def_name == label)) {
      return *record;
    }
  }
  throw std::logic_error("no part " + std::string(label));
}

const BodyPartRecord& torso(const Pawn& pawn) { return *health::body(pawn).core_part; }

// A hit on the part, past the armor unless asked otherwise.
DamageInfo hit(const Scene& scene, std::string_view def, float amount, const BodyPartRecord& part,
               bool ignore_armor = true) {
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>(def);
  dinfo.amount = amount;
  dinfo.hit_part = part.index;
  dinfo.ignore_armor = ignore_armor;
  return dinfo;
}

// The victim's damage stream on the current tick as Thing.TakeDamage opens
// it: the pawn's first combat stream of the tick (sub 0).
Rand damage_stream(const Scene& scene, const Pawn& victim) {
  return Rand(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(scene.world.tick()),
                                               static_cast<std::uint32_t>(victim.id),
                                               combat::rng::kDamageApplication, 0});
}

// The pawn's injuries (Hediff_Injury): how many, and the one of a def on a part.
int injury_count(const Pawn& pawn) {
  int count = 0;
  for (const HediffRecord& hediff : pawn.health.hediffs) count += hediff.hediff_class == HediffClass::Injury ? 1 : 0;
  return count;
}
const HediffRecord* injury_on(const Pawn& pawn, std::string_view def, const BodyPartRecord& part) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.hediff_class == HediffClass::Injury && hediff.def->def_name == def && hediff.part_index == part.index) {
      return &hediff;
    }
  }
  return nullptr;
}
float severity_on(const Pawn& pawn, std::string_view def, const BodyPartRecord& part) {
  const HediffRecord* injury = injury_on(pawn, def, part);
  return injury == nullptr ? 0.0f : injury->severity;
}

// A 30-year-old human of the pirates spawned on a fresh scene at tick 0; at()
// moves the world to the tick of the hit once the setup is done.
struct Victim {
  Scene scene;
  Pawn& pawn;
  Victim() : pawn(scene.spawn_human(scene.pirates, {5, 5})) {}
  void at(int tick) { scene.world.set_tick(tick); }
  void lose(std::string_view part) {
    health::add_hediff(scene.world, pawn, scene.pack->get<HediffDef>("MissingBodyPart"), &part_named(pawn, part));
  }
};

// A stab with no part, on an outside part (DamageInfo.Depth).
DamageInfo stab_outside(const Scene& scene) {
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>("Stab");
  dinfo.amount = 10.0f;
  dinfo.depth = BodyPartDepth::Outside;
  dinfo.ignore_armor = true;
  return dinfo;
}

}  // namespace

TEST_CASE("a cut cleaves into parts taken in random order before its filter, inner organs included") {
  // DamageWorker_Cut.ApplySpecialEffectsToPart on the torso: the extra count
  // is RoundRandom(cutExtraTargetsCurve(Rand.Value)); the pool is the torso's
  // 17 children (no parent), the hit part left out (GenCollection.Except), in
  // GenCollection.InRandomOrder (Rand.Range(0, unchosen), the pick swapped to
  // the end of the unchosen span), of which Take keeps the first extra and
  // the Where after it drops the conceptual or uncovered ones. Each kept part
  // and the torso take 10 * (1 + 1.4) / (n + 1.4) of a 10 cut.
  {
    Victim victim;
    victim.at(5);
    Rand draws = damage_stream(victim.scene, victim.pawn);
    // curve(0.992889) = 2 + 0.92889 on the (0.9, 2) (1, 3) segment, and the
    // RoundRandom draw 0.157537 < 0.92889 makes 3 extra parts.
    CHECK_NEAR(draws.value(), 0.992889f, 1e-6f);
    CHECK_NEAR(draws.value(), 0.157537f, 1e-6f);
    // Range(0, 17) = 14 takes the Waist (the right leg moves to 14); Range(0,
    // 16) = 9 the right kidney (the left leg moves to 9); Range(0, 15) = 7 the
    // right lung. The Where drops the Waist after the Take: 2 cleaved parts.
    CHECK_EQ(draws.range(0, 17), 14);
    CHECK_EQ(draws.range(0, 16), 9);
    CHECK_EQ(draws.range(0, 15), 7);
    combat::take_damage(victim.scene.world, victim.pawn, hit(victim.scene, "Cut", 10.0f, torso(victim.pawn)));
    const Pawn& pawn = victim.pawn;
    // n = 3: 24 / 4.4 each; organs neither skin covered nor solid take the
    // Cut def's hediff, the skin covered torso its hediffSkin (Cut too).
    CHECK_EQ(injury_count(pawn), 3);
    CHECK_NEAR(severity_on(pawn, "Cut", part_named(pawn, "right kidney")), 5.454545f, 1e-5f);
    CHECK_NEAR(severity_on(pawn, "Cut", part_named(pawn, "right lung")), 5.454545f, 1e-5f);
    CHECK_NEAR(severity_on(pawn, "Cut", torso(pawn)), 5.454545f, 1e-5f);
  }
  {
    Victim victim;
    victim.at(18);
    Rand draws = damage_stream(victim.scene, victim.pawn);
    // curve(0.689194) = 1 + 0.089194 / 0.3 = 1.297313; 0.172097 < 0.297313
    // makes 2 extra parts.
    CHECK_NEAR(draws.value(), 0.689194f, 1e-6f);
    CHECK_NEAR(draws.value(), 0.172097f, 1e-6f);
    // Range(0, 17) = 7 takes the right lung and swaps the right leg (16) into
    // 7, where Range(0, 16) = 7 takes it.
    CHECK_EQ(draws.range(0, 17), 7);
    CHECK_EQ(draws.range(0, 16), 7);
    combat::take_damage(victim.scene.world, victim.pawn, hit(victim.scene, "Cut", 10.0f, torso(victim.pawn)));
    const Pawn& pawn = victim.pawn;
    CHECK_EQ(injury_count(pawn), 3);
    CHECK_NEAR(severity_on(pawn, "Cut", part_named(pawn, "right lung")), 5.454545f, 1e-5f);
    CHECK_NEAR(severity_on(pawn, "Cut", part_named(pawn, "right leg")), 5.454545f, 1e-5f);
    CHECK_NEAR(severity_on(pawn, "Cut", torso(pawn)), 5.454545f, 1e-5f);
  }
}

TEST_CASE("a cleaved missing part counts toward the cut's share without a wound, and bones crack") {
  // The left arm's pool: its children (left humerus, left radius, left hand),
  // its parent (left shoulder) and the shoulder's children but the arm (left
  // clavicle), so 0 humerus, 1 radius, 2 hand, 3 shoulder, 4 clavicle. The
  // hand is missing: the game's pool keeps it, and so does the Where.
  {
    Victim victim;
    victim.lose("left hand");
    victim.at(10);
    Rand draws = damage_stream(victim.scene, victim.pawn);
    // curve(0.557636) = 0.929393; 0.299687 < 0.929393 makes 1 extra part,
    // and Range(0, 5) = 2 takes the missing hand.
    CHECK_NEAR(draws.value(), 0.557636f, 1e-6f);
    CHECK_NEAR(draws.value(), 0.299687f, 1e-6f);
    CHECK_EQ(draws.range(0, 5), 2);
    const Pawn& pawn = victim.pawn;
    combat::take_damage(victim.scene.world, victim.pawn, hit(victim.scene, "Cut", 10.0f, part_named(pawn, "left arm")));
    // n = 2: 24 / 3.4 = 7.0588 on the arm; FinalizeAndAddInjury adds nothing
    // on the missing hand.
    CHECK_EQ(injury_count(pawn), 1);
    CHECK_NEAR(severity_on(pawn, "Cut", part_named(pawn, "left arm")), 7.058824f, 1e-5f);
  }
  {
    Victim victim;
    victim.lose("left hand");
    victim.at(5);
    Rand draws = damage_stream(victim.scene, victim.pawn);
    // 3 extra parts (as at tick 5 above); Range(0, 5) = 0 takes the humerus
    // (the clavicle moves to 0), Range(0, 4) = 1 the radius (the shoulder
    // moves to 1), Range(0, 3) = 1 the shoulder.
    CHECK_NEAR(draws.value(), 0.992889f, 1e-6f);
    CHECK_NEAR(draws.value(), 0.157537f, 1e-6f);
    CHECK_EQ(draws.range(0, 5), 0);
    CHECK_EQ(draws.range(0, 4), 1);
    CHECK_EQ(draws.range(0, 3), 1);
    const Pawn& pawn = victim.pawn;
    combat::take_damage(victim.scene.world, victim.pawn, hit(victim.scene, "Cut", 10.0f, part_named(pawn, "left arm")));
    // n = 4: 24 / 5.4 = 4.4444 each; the solid bones take the hediffSolid
    // (Crack).
    CHECK_EQ(injury_count(pawn), 4);
    CHECK_NEAR(severity_on(pawn, "Crack", part_named(pawn, "left humerus")), 4.444444f, 1e-5f);
    CHECK_NEAR(severity_on(pawn, "Crack", part_named(pawn, "left radius")), 4.444444f, 1e-5f);
    CHECK_NEAR(severity_on(pawn, "Cut", part_named(pawn, "left shoulder")), 4.444444f, 1e-5f);
    CHECK_NEAR(severity_on(pawn, "Cut", part_named(pawn, "left arm")), 4.444444f, 1e-5f);
  }
}

TEST_CASE("a cut on an inside part shares it along its chain with no outer copies") {
  // DamageWorker_Cut on an inside part: the chain left humerus, left arm;
  // the humerus takes 10 / 1.5 * 0.5, the arm 10 / 1.5, and the worker never
  // calls CheckDuplicateDamageToOuterParts. Nothing is drawn.
  Victim victim;
  victim.at(1);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn,
                      hit(victim.scene, "Cut", 10.0f, part_named(pawn, "left humerus")));
  CHECK_EQ(injury_count(pawn), 2);
  CHECK_NEAR(severity_on(pawn, "Crack", part_named(pawn, "left humerus")), 3.333333f, 1e-5f);
  CHECK_NEAR(severity_on(pawn, "Cut", part_named(pawn, "left arm")), 6.666667f, 1e-5f);
}

TEST_CASE("a scratch's second part is any standing outside neighbour, one draw, each at the split") {
  // DamageWorker_Scratch on the left arm: the neighbours outside, not
  // conceptual and standing are the left hand (a child) and the left
  // shoulder (the parent); the clavicle is inside. RandomElementWithFallback
  // draws Range(0, 2); each part takes 10 * 0.67, under its health, so
  // ReduceDamageToPreserveOutsideParts draws nothing.
  Victim victim;
  victim.at(4);
  Rand draws = damage_stream(victim.scene, victim.pawn);
  CHECK_EQ(draws.range(0, 2), 1);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn,
                      hit(victim.scene, "Scratch", 10.0f, part_named(pawn, "left arm")));
  CHECK_EQ(injury_count(pawn), 2);
  CHECK_NEAR(severity_on(pawn, "Scratch", part_named(pawn, "left arm")), 6.7f, 1e-5f);
  CHECK_NEAR(severity_on(pawn, "Scratch", part_named(pawn, "left shoulder")), 6.7f, 1e-5f);
}

TEST_CASE("a scratch on an inside part shares it evenly along its chain") {
  // The chain left humerus, left arm: 9 / 2 each, the solid humerus cracked.
  Victim victim;
  victim.at(1);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn,
                      hit(victim.scene, "Scratch", 9.0f, part_named(pawn, "left humerus")));
  CHECK_EQ(injury_count(pawn), 2);
  CHECK_NEAR(severity_on(pawn, "Crack", part_named(pawn, "left humerus")), 4.5f, 1e-5f);
  CHECK_NEAR(severity_on(pawn, "Scratch", part_named(pawn, "left arm")), 4.5f, 1e-5f);
}

TEST_CASE("a scratch the armor turned blunt still splits by the scratch's own share") {
  // A flak vest (ArmorRating_Sharp 1) over the torso; the stream: the vest's
  // RoundRandom(10 * 0.25) and its DamageInfo angle, the vest's roll 0.985236
  // (at or above 1 * 0.5 and below 1: halved, RoundRandom(5) with its draw,
  // and the hit turns Blunt), the natural armor's roll (rating 0), then the
  // scratch's second part among the torso's standing outside children that
  // are not conceptual: Neck, left shoulder, right shoulder, left leg, right
  // leg; Range(0, 5) = 2 takes the right shoulder. The worker is still
  // Scratch's: 5 * 0.67 each, as Bruise, Blunt's hediffSkin.
  Victim victim;
  Thing& vest = victim.scene.wear(victim.pawn, "Apparel_FlakVest");
  victim.at(1);
  CHECK_NEAR(victim.scene.stat(vest, "ArmorRating_Sharp"), 1.0f, 1e-6f);
  Rand draws = damage_stream(victim.scene, victim.pawn);
  CHECK_NEAR(draws.value(), 0.404438f, 1e-6f);  // the vest's RoundRandom(2.5)
  CHECK_EQ(draws.range_inclusive(0, 359), 149);  // the vest's DamageInfo angle
  CHECK_NEAR(draws.value(), 0.985236f, 1e-6f);  // the vest's roll: halved
  CHECK_NEAR(draws.value(), 0.396199f, 1e-6f);  // RoundRandom(5)
  CHECK_NEAR(draws.value(), 0.415437f, 1e-6f);  // the natural armor's roll
  CHECK_EQ(draws.range(0, 5), 2);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn, hit(victim.scene, "Scratch", 10.0f, torso(pawn), false));
  CHECK_EQ(injury_count(pawn), 2);
  CHECK_NEAR(severity_on(pawn, "Bruise", torso(pawn)), 3.35f, 1e-5f);
  CHECK_NEAR(severity_on(pawn, "Bruise", part_named(pawn, "right shoulder")), 3.35f, 1e-5f);
}

TEST_CASE("a blunt inner hit picks its bone over the lazy query with a draw per later bone") {
  // DamageWorker_Blunt on the torso: Rand.Chance(0.4) with 0.067713 hits
  // inside, converting 0.1 + 0.770054 * 0.1 = 0.1770054 of the 10: the torso
  // takes 8.229946 as Bruise. The bones are the torso's standing solid inside
  // children in AllParts order, Ribcage 0.036, Sternum 0.015, Pelvis 0.025,
  // Spine 0.025 of coverage; TryRandomElementByWeight's enumerable path keeps
  // the Ribcage, then draws Range(0, total + weight) for each later bone:
  // 0.128638 * 0.051 < 0.036 and 0.118730 * 0.076 < 0.051 keep it, and
  // 0.819219 * 0.101 = 0.0827 >= 0.076 takes the Spine. The add share
  // 0.2 + 0.641573 * 0.15 = 0.2962360 makes the crack 1.770054 + 2.962360.
  // The torso is the core part: the body curve at 10 / 40 is 0, no draw.
  Victim victim;
  victim.at(2);
  Rand draws = damage_stream(victim.scene, victim.pawn);
  const float expected[] = {0.067713f, 0.770054f, 0.128638f, 0.118730f, 0.819219f, 0.641573f};
  for (const float value : expected) CHECK_NEAR(draws.value(), value, 1e-6f);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn, hit(victim.scene, "Blunt", 10.0f, torso(pawn)));
  CHECK_EQ(injury_count(pawn), 2);
  CHECK_NEAR(severity_on(pawn, "Bruise", torso(pawn)), 8.229946f, 1e-5f);
  CHECK_NEAR(severity_on(pawn, "Crack", part_named(pawn, "Spine")), 4.732413f, 1e-5f);
  CHECK_EQ(pawn.combat.stunner.stun_ticks_left, 0);
}

TEST_CASE("a blunt hit's lone bone takes no draw, and a head hit rolls the head curve's stun") {
  // On the head the inner hit converts as on the torso (the same first two
  // draws at tick 2): the head takes 8.229946. Its one solid inside child is
  // the Skull, which the enumerable path returns without a draw, so the add
  // share takes the third draw: 0.2 + 0.128638 * 0.15 = 0.2192957, a crack of
  // 1.770054 + 2.192957. The head shares the brain's branch: the head curve at
  // 10 / 40 gives 0.2 + 0.21 / 0.46 * 0.8 = 0.565217, and the fourth draw
  // 0.118730 stuns: Stun of SecondsToTicks(2) / 30 = 4, 4 * 30 ticks.
  Victim victim;
  victim.at(2);
  Rand draws = damage_stream(victim.scene, victim.pawn);
  const float expected[] = {0.067713f, 0.770054f, 0.128638f, 0.118730f};
  for (const float value : expected) CHECK_NEAR(draws.value(), value, 1e-6f);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn, hit(victim.scene, "Blunt", 10.0f, part_named(pawn, "Head")));
  CHECK_EQ(injury_count(pawn), 2);
  CHECK_NEAR(severity_on(pawn, "Bruise", part_named(pawn, "Head")), 8.229946f, 1e-5f);
  CHECK_NEAR(severity_on(pawn, "Crack", part_named(pawn, "Skull")), 3.963012f, 1e-5f);
  CHECK_EQ(pawn.combat.stunner.stun_ticks_left, 120);
}

TEST_CASE("a blunt hit on an inside part wounds that part alone") {
  // No inner hit at tick 1 (0.404438 >= 0.4): the humerus takes all 10; it
  // stands, is solid and not the core part or in the brain's branch, and the
  // worker never calls CheckDuplicateDamageToOuterParts.
  Victim victim;
  victim.at(1);
  Rand draws = damage_stream(victim.scene, victim.pawn);
  CHECK_NEAR(draws.value(), 0.404438f, 1e-6f);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn,
                      hit(victim.scene, "Blunt", 10.0f, part_named(pawn, "left humerus")));
  CHECK_EQ(injury_count(pawn), 1);
  CHECK_NEAR(severity_on(pawn, "Crack", part_named(pawn, "left humerus")), 10.0f, 1e-5f);
}

TEST_CASE("a stab on an outside part is forced inside on stabChanceOfForcedInternal") {
  // DamageWorker_Stab.ChooseHitPart: health's part stream picks the right
  // leg at both ticks; the victim's damage stream then rolls Chance(0.6).
  {
    // 0.404438 < 0.6: one of the leg's inside children, the right femur
    // (health's pick), and the chain femur, leg takes 0.4 and 0.75 of 10.
    Victim victim;
    victim.at(1);
    Rand draws = damage_stream(victim.scene, victim.pawn);
    CHECK_NEAR(draws.value(), 0.404438f, 1e-6f);
    combat::take_damage(victim.scene.world, victim.pawn, stab_outside(victim.scene));
    const Pawn& pawn = victim.pawn;
    CHECK_EQ(injury_count(pawn), 2);
    CHECK_NEAR(severity_on(pawn, "Crack", part_named(pawn, "right femur")), 4.0f, 1e-5f);
    CHECK_NEAR(severity_on(pawn, "Stab", part_named(pawn, "right leg")), 7.5f, 1e-5f);
  }
  {
    // 0.895939 >= 0.6: the leg alone takes the whole 10.
    Victim victim;
    victim.at(4);
    Rand draws = damage_stream(victim.scene, victim.pawn);
    CHECK_NEAR(draws.value(), 0.895939f, 1e-6f);
    combat::take_damage(victim.scene.world, victim.pawn, stab_outside(victim.scene));
    const Pawn& pawn = victim.pawn;
    CHECK_EQ(injury_count(pawn), 1);
    CHECK_NEAR(severity_on(pawn, "Stab", part_named(pawn, "right leg")), 10.0f, 1e-5f);
  }
}

TEST_CASE("a stab's chain makes no outer copies, even for a type that harms every layer") {
  // Poke (the Stab worker on BluntBase, harmAllLayersUntilOutside) on the
  // heart: the chain heart, torso takes 0.4 and 0.75 of 10, as Crush on the
  // heart and Bruise on the skin covered torso; DamageWorker_Stab never calls
  // CheckDuplicateDamageToOuterParts.
  Victim victim;
  victim.at(1);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn, hit(victim.scene, "Poke", 10.0f, part_named(pawn, "Heart")));
  CHECK_EQ(injury_count(pawn), 2);
  CHECK_NEAR(severity_on(pawn, "Crush", part_named(pawn, "Heart")), 4.0f, 1e-5f);
  CHECK_NEAR(severity_on(pawn, "Bruise", torso(pawn)), 7.5f, 1e-5f);
}

TEST_CASE("the outer parts take the inside hit's whole total, not what the inside part could hold") {
  // DamageWorker_AddInjury.ApplySpecialEffectsToPart: a 25 Bullet on the left
  // lung (15 health) destroys it, and CheckDuplicateDamageToOuterParts gives
  // the torso the total, 25 (harmAllLayersUntilOutside).
  Victim victim;
  victim.at(1);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn,
                      hit(victim.scene, "Bullet", 25.0f, part_named(pawn, "left lung")));
  CHECK(health::part_is_missing(pawn, part_named(pawn, "left lung")));
  CHECK_NEAR(severity_on(pawn, "Gunshot", torso(pawn)), 25.0f, 1e-5f);
}

TEST_CASE("FinalizeAndAddInjury rolls HediffComp_GetsPermanent: a brain wound is permanent at once") {
  // PreFinalizeInjury on the brain: 0.02 * permanentInjuryChanceFactor
  // 9999999 is past 1, and the delicate brain makes the wound permanent
  // without a draw. Its outer copies on the skull and the head take 5 each.
  Victim victim;
  victim.at(1);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn, hit(victim.scene, "Bullet", 5.0f, part_named(pawn, "Brain")));
  const HediffRecord* wound = injury_on(pawn, "Gunshot", part_named(pawn, "Brain"));
  REQUIRE(wound != nullptr);
  CHECK(wound->is_permanent);
  CHECK_NEAR(severity_on(pawn, "Gunshot", part_named(pawn, "Skull")), 5.0f, 1e-5f);
  CHECK_NEAR(severity_on(pawn, "Gunshot", part_named(pawn, "Head")), 5.0f, 1e-5f);
}

TEST_CASE("a nerve hit that wounds a pawn stuns it after the base effects") {
  // DamageWorker_Nerve: the Cut of the base worker, then NerveStun of
  // NerveStunSecondsFromBodySizeCurve(1) * 2 * 1 (Normal) = 4, 4 * 30 ticks.
  Victim victim;
  victim.at(1);
  const Pawn& pawn = victim.pawn;
  combat::take_damage(victim.scene.world, victim.pawn, hit(victim.scene, "Nerve", 5.0f, torso(pawn)));
  CHECK_NEAR(severity_on(pawn, "Cut", torso(pawn)), 5.0f, 1e-5f);
  CHECK_EQ(pawn.combat.stunner.stun_ticks_left, 120);
}

TEST_CASE("a small pawn's hit spreads to the parent by the hit's amount, not by what it dealt") {
  // ApplySmallPawnDamagePropagation on an adult cat (health scale 0.42): a
  // 12 Bullet on the front left paw (CeilToInt(12 * 0.42) = 5 health) is past
  // it by 1.4 of its max, so ReduceDamageToPreserveOutsideParts' chance is 1
  // (no draw) and the paw goes, dealing 5. The hit's amount, 12, is 10 or
  // more: the front left leg (13 health) takes the hit again, all 12.
  Scene scene;
  Pawn& cat = *as_pawn(make_thing(scene.world, &scene.def("Cat")));
  cat.kind_def = &scene.pack->get<PawnKindDef>("Cat");
  cat.age_biological_ticks = static_cast<std::int64_t>(5.0 * ticks::kPerYear);
  spawn(scene.world, cat, {7, 7});
  scene.world.set_tick(1);
  REQUIRE(health_scale(cat) <= 0.5001f);
  combat::take_damage(scene.world, cat, hit(scene, "Bullet", 12.0f, part_named(cat, "front left paw")));
  CHECK(health::part_is_missing(cat, part_named(cat, "front left paw")));
  CHECK_NEAR(severity_on(cat, "Gunshot", part_named(cat, "front left leg")), 12.0f, 1e-5f);
}
