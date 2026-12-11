// Melee verb math (VerbProperties and Tool adjusted values) and the melee
// stat workers on the vanilla pack. Pack values used:
//   MeleeWeapon_LongSword tools: handle (Blunt, power 9, cooldown 2), point
//     (Stab, 23, 2.6), edge (Cut, 23, 2.6); no armorPenetration, so each
//     verb's is damage * 0.015 (VerbProperties.AdjustedArmorPenetration).
//   Human tools: left and right fist (Blunt, 8.2, 2, linked LeftHand and
//     RightHand), teeth (Bite, 8.2, 2, chanceFactor 0.07), head (Blunt, 5, 2,
//     chanceFactor 0.2, ensureLinkedBodyPartsGroupAlwaysUsable).
//   ManeuverDefs Smash (Blunt), Stab, Slash (Cut) and Bite, commonality 1.
//   Steel SharpDamageMultiplier and BluntDamageMultiplier 1; a Normal
//     weapon's MeleeWeapon_DamageMultiplier and MeleeWeapon_CooldownMultiplier
//     are 1; HumanlikeAdult meleeDamageFactor 1; MeleeDamageFactor default 1,
//     MeleeDamage_Strong statFactors x1.5.
// VerbProperties.AdjustedMeleeSelectionWeight is damage^2 * commonality *
// chanceFactor, times 0.3 for a native body verb.

#include <cmath>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "rwsim/data/verb_properties.hpp"
#include "rwsim/stats/melee_verb_source.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "stats_fixture.hpp"

namespace rwsim::stats_test {
namespace {

// Pawn_MeleeVerbs as a fixed list.
struct FixedMeleeVerbs final : stats::MeleeVerbSource {
  std::vector<stats::MeleeVerbEntry> entries;
  std::vector<stats::MeleeVerbEntry> available_melee_verbs(const Pawn& /*pawn*/) const override { return entries; }
};

// The def's tool verbs (VerbUtility.GetAllVerbProperties) as entries of the
// equipment, null for body verbs, with selection weight 0.
void add_tool_verbs(const Scene& scene, FixedMeleeVerbs& verbs, const ThingDef& def, const Thing* equipment) {
  for (const stats::VerbPropertiesWithSource& verb : stats::all_verb_properties(*scene.pack, def.verbs, def.tools)) {
    verbs.entries.push_back(stats::MeleeVerbEntry{verb.verb_props, verb.tool, equipment, std::nullopt, 0.0f});
  }
}
void set_weight(FixedMeleeVerbs& verbs, std::string_view tool_label, float weight) {
  for (stats::MeleeVerbEntry& entry : verbs.entries) {
    if (entry.tool->label == tool_label) entry.selection_weight = weight;
  }
}
const stats::VerbPropertiesWithSource& tool_verb(const Scene& scene, const ThingDef& def, std::string_view label,
                                                  std::vector<stats::VerbPropertiesWithSource>& storage) {
  storage = stats::all_verb_properties(*scene.pack, def.verbs, def.tools);
  for (const stats::VerbPropertiesWithSource& verb : storage) {
    if (verb.tool->label == label) return verb;
  }
  throw std::invalid_argument("no tool " + std::string(label));
}

// A skill 10 colonist with a Normal steel longsword and the verb list
// Pawn_MeleeVerbs.GetUpdatedAvailableVerbsList gives it. Initial weights:
// handle 9^2 = 81, point and edge 23^2 = 529, fists 8.2^2 * 0.3 = 20.172,
// teeth 8.2^2 * 0.07 * 0.3 = 1.412, head 5^2 * 0.2 * 0.3 = 1.5. The highest
// is 529: point and edge are Best (at least 0.95 * 529), the rest Worst
// (below 0.25 * 529 = 132.25), so VerbUtility.FinalSelectionWeight gives
// point and edge 1 / 2 * 0.75 = 0.375 each and the others 0.
struct SwordScene : Scene {
  Pawn& pawn = colonist();
  Thing& sword = make("MeleeWeapon_LongSword", "Steel");
  FixedMeleeVerbs verbs;

  SwordScene() {
    set_skill(pawn, "Melee", 10);
    equip(pawn, sword);
    add_tool_verbs(*this, verbs, thing_def("MeleeWeapon_LongSword"), &sword);
    add_tool_verbs(*this, verbs, *pawn.def, nullptr);
    set_weight(verbs, "point", 0.375f);
    set_weight(verbs, "edge", 0.375f);
    stats.set_melee_verb_source(&verbs);
  }
};

TEST_CASE("VerbStats selection weights follow AdjustedMeleeSelectionWeight") {
  SwordScene scene;
  const stats::VerbStats& math = scene.stats.verbs();
  std::vector<stats::VerbPropertiesWithSource> storage;
  const ThingDef& sword = scene.thing_def("MeleeWeapon_LongSword");
  const auto weapon_weight = [&](std::string_view label) {
    const stats::VerbPropertiesWithSource& verb = tool_verb(scene, sword, label, storage);
    return math.melee_selection_weight(*verb.verb_props, verb.tool, &scene.pawn, &scene.sword, nullptr, false);
  };
  const auto native_weight = [&](std::string_view label) {
    const stats::VerbPropertiesWithSource& verb = tool_verb(scene, *scene.pawn.def, label, storage);
    return math.melee_selection_weight(*verb.verb_props, verb.tool, &scene.pawn, static_cast<const Thing*>(nullptr),
                                       nullptr, true);
  };
  CHECK_NEAR(weapon_weight("handle"), 81.0f, 1e-4f);
  CHECK_NEAR(weapon_weight("point"), 529.0f, 1e-3f);
  CHECK_NEAR(native_weight("left fist"), 20.172f, 1e-4f);
  CHECK_NEAR(native_weight("teeth"), 1.41204f, 1e-5f);
  CHECK_NEAR(native_weight("head"), 1.5f, 1e-5f);
}

TEST_CASE("A fist's damage scales with its linked fingers' natural efficiency") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  const stats::VerbStats& math = scene.stats.verbs();
  std::vector<stats::VerbPropertiesWithSource> storage;
  const stats::VerbPropertiesWithSource& fist = tool_verb(scene, *pawn.def, "left fist", storage);
  const auto damage = [&] {
    return math.melee_damage_amount(*fist.verb_props, fist.tool, &pawn, static_cast<const Thing*>(nullptr), nullptr);
  };
  CHECK_NEAR(damage(), 8.2f, 1e-6f);
  // The LeftHand group is the five left fingers (Finger hitPoints 8, Outside
  // by inheritance). Cut 4 on the index finger: InverseLerp(0.1, 1, 0.5) =
  // 0.4444444, average (0.4444444 + 4) / 5 = 0.8888889
  // (PawnCapacityUtility.CalculateNaturalPartsAverageEfficiency), so 8.2 *
  // 0.8888889 = 7.288889.
  scene.injure(pawn, "Cut", "left index finger", 4.0f);
  CHECK_NEAR(damage(), 7.288889f, 1e-5f);
  // The average skips missing parts: without the left pinky the other four
  // fingers average (0.4444444 + 3) / 4 = 0.8611111, 8.2 * 0.8611111 =
  // 7.0611110.
  health::add_hediff(scene.world, pawn, scene.hediff("MissingBodyPart"), &Scene::part(pawn, "left pinky"));
  CHECK_NEAR(damage(), 7.061111f, 1e-5f);
}

TEST_CASE("MeleeDPS of a longsword wielder weights the available verbs") {
  SwordScene scene;
  // GetMeleeDamage: (0.375 * 23 + 0.375 * 23) / 0.75 = 23. MeleeHitChance at
  // skill 10: curve(10) = 0.8. GetMeleeCooldown: 2.6 s is 156 ticks, / 60 =
  // 2.6. 23 * 0.8 / 2.6 = 7.0769234.
  CHECK_NEAR(scene.value(scene.pawn, "MeleeDPS"), 7.0769234f, 1e-6f);
  // StatWorker_MeleeArmorPenetration: 23 * 0.015 = 0.345.
  CHECK_NEAR(scene.value(scene.pawn, "MeleeArmorPenetration"), 0.345f, 1e-6f);
}

TEST_CASE("MeleeDamageFactor of the attacker scales MeleeDPS and armor penetration") {
  SwordScene scene;
  scene.add_gene(scene.pawn, "MeleeDamage_Strong");
  // Damage 23 * 1.5 = 34.5: 34.5 * 0.8 / 2.6 = 10.615385 and 34.5 * 0.015 =
  // 0.5175.
  CHECK_NEAR(scene.value(scene.pawn, "MeleeDPS"), 10.615385f, 1e-5f);
  CHECK_NEAR(scene.value(scene.pawn, "MeleeArmorPenetration"), 0.5175f, 1e-6f);
}

TEST_CASE("MeleeDPS needs the melee verb source only for a pawn") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  CHECK_THROWS_AS(scene.value(pawn, "MeleeDPS"), std::logic_error);
  CHECK_THROWS_AS(scene.value(pawn, "MeleeArmorPenetration"), std::logic_error);
  // A thing that is not a pawn has no verbs: damage 0.
  CHECK_NEAR(scene.value(scene.make("MeleeWeapon_LongSword", "Steel"), "MeleeDPS"), 0.0f, 0.0f);
  // A pawn without usable verbs: damage 0, cooldown 1.
  FixedMeleeVerbs none;
  scene.stats.set_melee_verb_source(&none);
  CHECK_NEAR(scene.value(pawn, "MeleeDPS"), 0.0f, 0.0f);
  CHECK_NEAR(scene.value(pawn, "MeleeArmorPenetration"), 0.0f, 0.0f);
}

TEST_CASE("MeleeWeapon_AverageDPS weights the weapon's verbs without an attacker") {
  Scene scene;
  const Thing& sword = scene.make("MeleeWeapon_LongSword", "Steel");
  // Weights 81, 529, 529 (total 1139). Damage (9 * 81 + 23 * 1058) / 1139 =
  // 22.00439; cooldown (2 * 81 + 2.6 * 1058) / 1139 = 2.5573308; DPS
  // 22.00439 / 2.5573308 = 8.604437.
  CHECK_NEAR(scene.value(sword, "MeleeWeapon_AverageDPS"), 8.604437f, 1e-5f);
  CHECK_NEAR(scene.abstract("MeleeWeapon_LongSword", "MeleeWeapon_AverageDPS", "Steel"), 8.604437f, 1e-5f);
  // Armor penetration (0.135 * 81 + 0.345 * 1058) / 1139 = 0.33006585.
  CHECK_NEAR(scene.value(sword, "MeleeWeapon_AverageArmorPenetration"), 0.33006585f, 1e-6f);
  CHECK_NEAR(scene.abstract("MeleeWeapon_LongSword", "MeleeWeapon_AverageArmorPenetration", "Steel"), 0.33006585f,
             1e-6f);
}

TEST_CASE("MeleeWeapon_AverageDPS of a wielded weapon uses its wielder") {
  Scene scene;
  Pawn& pawn = scene.colonist();
  scene.add_gene(pawn, "MeleeDamage_Strong");
  Thing& sword = scene.make("MeleeWeapon_LongSword", "Steel");
  Scene::equip(pawn, sword);
  // StatWorker_MeleeAverageDPS.GetCurrentWeaponUser is the wielder: every
  // damage is x1.5 and every weight x2.25, so the averages scale by 1.5:
  // 8.604437 * 1.5 = 12.906656 and 0.33006585 * 1.5 = 0.49509877.
  CHECK_NEAR(scene.value(sword, "MeleeWeapon_AverageDPS"), 12.906656f, 1e-4f);
  CHECK_NEAR(scene.value(sword, "MeleeWeapon_AverageArmorPenetration"), 0.49509877f, 1e-5f);
}

TEST_CASE("MeleeWeapon_AverageDPS of a tech hediff item reads its install recipe's hediff") {
  Scene scene;
  // The PowerClaw item has no tools of its own. InstallPowerClaw, the first
  // recipe adding a hediff that takes the item as an ingredient, adds the
  // PowerClaw hediff, whose HediffCompProperties_VerbGiver gives one tool:
  // claw (Scratch, power 22, cooldown 2), and the Scratch maneuver gives it
  // one verb. With the item's MeleeWeapon_DamageMultiplier and
  // CooldownMultiplier at 1, the one-verb average is 22 / 2 = 11.
  CHECK_NEAR(scene.abstract("PowerClaw", "MeleeWeapon_AverageDPS"), 11.0f, 1e-5f);
  // StatWorker_MeleeAverageArmorPenetration has no such branch: over the
  // item's own empty tool list GenCollection.AverageWeighted divides 0 by 0,
  // and FinalizeValue's clamp keeps the NaN.
  CHECK(std::isnan(scene.abstract("PowerClaw", "MeleeWeapon_AverageArmorPenetration")));
}

}  // namespace
}  // namespace rwsim::stats_test
