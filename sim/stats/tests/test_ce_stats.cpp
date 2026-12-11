// Combat Extended's stats on the CE pack set (vanilla.json with
// mods/combat_extended.json): the armor ratings with their stuff, quality,
// hit points and natural durability parts, the body part densities, the
// melee stats of a skilled pawn with a knife, a held weapon's toughness, and
// a gun's market value.

#include <stdexcept>

#include "../../world/tests/ce_pack_fixture.hpp"
#include "rwsim/test/test.hpp"
#include "stats_fixture.hpp"

using namespace rwsim;
using stats_test::Scene;

namespace {

Scene ce_scene() { return Scene(world_test::combat_extended_pack()); }

}  // namespace

TEST_CASE("ce stats: apparel armor is the stuff's power times the multiplier, by quality and hit points") {
  Scene scene(world_test::combat_extended_pack());
  // Apparel_FlakVest has StuffEffectMultiplierArmor 8 and no base rating;
  // Steel's StuffPower_Armor_Sharp is 1 and _Blunt 1.5 (StatPart_Stuff, the
  // first part by its priority 100).
  Thing& vest = scene.make("Apparel_FlakVest", "Steel");
  CHECK_EQ(scene.value(vest, "ArmorRating_Sharp"), 8.0f);
  CHECK_EQ(scene.value(vest, "ArmorRating_Blunt"), 12.0f);
  // StatPart_QualityConditional: factorGood 1.15.
  Thing& good = scene.make("Apparel_FlakVest", "Steel", QualityCategory::Good);
  CHECK_EQ(scene.value(good, "ArmorRating_Sharp"), 8.0f * 1.15f);
  // StatPart_Health over (0, 0), (0.5, 0.5), (0.8, 1): 50 of 125 hit points
  // is 0.4 and keeps 0.4 of the rating; 110 of 125 (0.88) keeps all of it.
  vest.hit_points = 50;
  CHECK_EQ(scene.value(vest, "ArmorRating_Sharp"), 8.0f * 0.4f);
  vest.hit_points = 110;
  CHECK_EQ(scene.value(vest, "ArmorRating_Sharp"), 8.0f);
  // Apparel_ArmorCataphract's own ratings, 28 mm RHA and 60 MPa.
  Thing& cataphract = scene.make("Apparel_ArmorCataphract");
  CHECK_EQ(scene.value(cataphract, "ArmorRating_Sharp"), 28.0f);
  CHECK_EQ(scene.value(cataphract, "ArmorRating_Blunt"), 60.0f);
}

TEST_CASE("ce stats: a mechanoid's natural armor falls with its durability toward the minimum") {
  Scene scene = ce_scene();
  Pawn& lancer = *as_pawn(make_thing(scene.world, &scene.thing_def("Mech_Lancer")));
  // CompProperties_ArmorDurability: Durability 1000, MinArmorPct 0.5; make_thing
  // starts the comp at full durability.
  REQUIRE(lancer.armor_durability.has_value());
  CHECK_EQ(lancer.armor_durability->cur_durability, 1000.0f);
  CHECK_EQ(scene.value(lancer, "ArmorRating_Sharp"), 4.0f);
  // StatPart_NaturalArmorDurability at half durability (Math.Round(0.5, 2)):
  // val - (val - 0.5 * val) * (1 - 0.5), so 4 becomes 3 and 6 becomes 4.5.
  lancer.armor_durability->cur_durability = 500.0f;
  CHECK_EQ(scene.value(lancer, "ArmorRating_Sharp"), 3.0f);
  CHECK_EQ(scene.value(lancer, "ArmorRating_Blunt"), 4.5f);
  // A human has no natural rating, which the part leaves at 0.
  CHECK_EQ(scene.value(scene.colonist(), "ArmorRating_Sharp"), 0.0f);
}

TEST_CASE("ce stats: body part density is 20 * 0.011 mm RHA and 0.72 MPa of flesh, 4 and 2 of a machine") {
  Scene scene = ce_scene();
  // StatWorker_BodyPartSharpArmor and _BluntArmor times HealthScale (1 for an
  // adult human and for a lancer).
  Pawn& human = scene.colonist();
  CHECK_EQ(scene.value(human, "BodyPartSharpArmor"), 20.0f * 0.011f);
  CHECK_EQ(scene.value(human, "BodyPartBluntArmor"), 0.72f);
  Pawn& lancer = *as_pawn(make_thing(scene.world, &scene.thing_def("Mech_Lancer")));
  CHECK_EQ(scene.value(lancer, "BodyPartSharpArmor"), 4.0f);
  CHECK_EQ(scene.value(lancer, "BodyPartBluntArmor"), 2.0f);
}

TEST_CASE("ce stats: a melee 10 knife fighter's hit, dodge, parry and crit chances, and the knife's toughness") {
  Scene scene = ce_scene();
  Pawn& pawn = scene.colonist();
  scene.set_skill(pawn, "Melee", 10);
  Thing& knife = scene.make("MeleeWeapon_Knife", "Steel");
  pawn.equipment.push_back(&knife);
  knife.holder = &pawn;
  // MeleeHitChance: the skill's offset 10 (no gear offset), StatPart_Age 1 and
  // StatPart_Bulk 1 (nothing carried), through the curve's (10, 0.9).
  CHECK_EQ(scene.value(pawn, "MeleeHitChance"), 0.9f);
  // The knife's equippedStatOffsets add to the base 1, then the skill factor
  // (SkillNeed_BaseBonus) multiplies; full sight and manipulation leave it,
  // and the curves are the identity below 0.3:
  // MeleeDodgeChance (1 + 0.05) * (0.05 + 0.0175 * 10), StatWorker_MoveSpeed
  // with no bulk or weight carried;
  CHECK_EQ(scene.value(pawn, "MeleeDodgeChance"), (1.0f + 0.05f) * (0.05f + 0.0175f * 10.0f));
  // MeleeParryChance (1 + 0.15) * (0.1 + 0.0125 * 10), StatPart_NonHumanParry
  // leaving a humanlike;
  CHECK_EQ(scene.value(pawn, "MeleeParryChance"), (1.0f + 0.15f) * (0.1f + 0.0125f * 10.0f));
  // MeleeCritChance (1 + 0.5) * (0.08 + 0.01 * 10).
  CHECK_EQ(scene.value(pawn, "MeleeCritChance"), (1.0f + 0.5f) * (0.08f + 0.01f * 10.0f));
  // ToughnessRating (StatWorker_WeaponToughness): Steel's StuffPower_Armor_Sharp
  // 1 times StuffEffectMultiplierToughness 1, Normal quality and full hit
  // points, times the holder's MeleeParryChance without its gear
  // (0.1 + 0.0125 * 10) times parryChanceFactor 5.
  CHECK_EQ(scene.value(knife, "ToughnessRating"), (0.1f + 0.0125f * 10.0f) * 5.0f);
  // Unheld, the knife keeps its own 1.
  pawn.equipment.clear();
  knife.holder = nullptr;
  CHECK_EQ(scene.value(knife, "ToughnessRating"), 1.0f);
  // Without the knife the offsets go: (0.1 + 0.0125 * 10) parry.
  CHECK_EQ(scene.value(pawn, "MeleeParryChance"), 0.1f + 0.0125f * 10.0f);
}

TEST_CASE("ce stats: a gun's magazine and reload time, and the mass its loaded rounds add") {
  Scene scene = ce_scene();
  // StatWorker_Magazine: the def's CompProperties_AmmoUser.magazineSize
  // (Patches/Core/ThingDefs_Misc/Weapons_Guns.xml: Gun_AssaultRifle 30), a
  // turret def's gun's (Turret_MiniTurret's Gun_MiniTurret, 100); the
  // StatPart_Attachments and StatPart_ExtendedMagazine of a plain weapon
  // change nothing.
  Thing& rifle = scene.make("Gun_AssaultRifle");
  CHECK_EQ(scene.value(rifle, "MagazineCapacity"), 30.0f);
  CHECK_EQ(scene.abstract("Gun_AssaultRifle", "MagazineCapacity"), 30.0f);
  CHECK_EQ(scene.abstract("Turret_MiniTurret", "MagazineCapacity"), 100.0f);
  CHECK_EQ(scene.abstract("MeleeWeapon_Knife", "MagazineCapacity", "Steel"), 0.0f);
  // DefUtility.ProcessWeapons' ReloadTime from the AmmoUser's reloadTime 4;
  // CE_RangedWeapon_ReloadFactor's default 1.
  CHECK_EQ(scene.value(rifle, "ReloadTime"), 4.0f);
  CHECK_EQ(scene.value(rifle, "CE_RangedWeapon_ReloadFactor"), 1.0f);
  CHECK_EQ(scene.value(rifle, "AmmoGenPerMagOverride"), 0.0f);
  // CompAmmoUser.Initialize: the set's first round, FMJ, loaded and selected,
  // the magazine empty; StatPart_LoadedAmmo adds nothing.
  REQUIRE(rifle.ammo_user.has_value());
  const ThingDef& fmj = scene.thing_def("Ammo_556x45mmNATO_FMJ");
  CHECK(rifle.ammo_user->current_ammo == &fmj);
  CHECK(rifle.ammo_user->selected_ammo == &fmj);
  CHECK_EQ(rifle.ammo_user->cur_mag_count, 0);
  CHECK_EQ(scene.value(rifle, "Mass"), 3.26f);
  // Thirty FMJ rounds (Mass 0.013, Bulk 0.02) add 30 * 0.013 kg; the
  // AmmoUser's loadedAmmoBulkFactor, 0, keeps them out of the bulk.
  rifle.ammo_user->cur_mag_count = 30;
  CHECK_EQ(scene.value(rifle, "Mass"), 3.26f + 0.013f * 30.0f);
  CHECK_EQ(scene.value(rifle, "Bulk"), 10.03f);
  CHECK_EQ(scene.abstract("Gun_AssaultRifle", "Mass"), 3.26f);
  // ReloadSpeed: SkillNeed_Direct over Shooting (0.75 at level 0, 1 at 6,
  // 1.5 at 20) times full manipulation; the post-process curve passes values
  // from 0.5 up through.
  Pawn& shooter = scene.colonist();
  scene.set_skill(shooter, "Shooting", 0);
  CHECK_EQ(scene.value(shooter, "ReloadSpeed"), 0.75f);
  scene.set_skill(shooter, "Shooting", 6);
  CHECK_EQ(scene.value(shooter, "ReloadSpeed"), 1.0f);
  scene.set_skill(shooter, "Shooting", 20);
  CHECK_EQ(scene.value(shooter, "ReloadSpeed"), 1.5f);
}

TEST_CASE("ce stats: a gun's market value is its def's price with its quality and wear") {
  Scene scene(world_test::combat_extended_pack());
  // JobGiver_TakeAndEquip's weapon search reads it, the one reader of a
  // thing's price, so it runs under the Combat Extended ruleset. The assault
  // rifle's calculated price: 50 Steel at 1.9, 5 ComponentIndustrial at 32,
  // 10 Chemfuel at 2.3 and WorkToMake 30000 at 0.0036 make 386; at normal
  // quality and full hit points (StatPart_Health's curve at 1 is 1) the
  // finalization rounds it to 385 (roundToFiveOver 200), as the def's.
  Thing& rifle = scene.make("Gun_AssaultRifle");
  CHECK_EQ(scene.value(rifle, "MarketValue"), 385.0f);
  CHECK_EQ(scene.value(rifle, "MarketValue"), scene.abstract("Gun_AssaultRifle", "MarketValue"));
  // At 60 of its 100 hit points the curve gives 0.5: 193, under 200, so not
  // rounded.
  rifle.hit_points = 60;
  CHECK_NEAR(scene.value(rifle, "MarketValue"), 193.0f, 1e-3f);
  // A pawn's price (PriceUtility) is not modelled.
  CHECK_THROWS_AS(scene.value(scene.colonist(), "MarketValue"), std::logic_error);
}
