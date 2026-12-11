#pragma once

// Combat Extended's armor and penetration as an observer reads them (CE
// 1.6.7.4.0, under its ruleset): the armor of each body part the gear tab's
// overall armor averages (CombatExtended.ITab_Inventory.RebuildArmorCache and
// TryDrawOverallArmor), and the penetration a round or a melee blow carries
// into ArmorUtilityCE, sharp in mm RHA and blunt in MPa. The rules that apply
// armor to a hit are ce_armor.cpp's (ArmorUtilityCE.GetAfterArmorDamage);
// these reads change nothing and draw nothing.

#include <span>
#include <vector>

#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
struct BodyPartRecord;
}

namespace rwsim::combat::ce {

// One part of ITab_Inventory's armor cache.
struct PartArmor {
  const BodyPartRecord* part = nullptr;
  float rating = 0.0f;
};

// ITab_Inventory.RebuildArmorCache for an armor rating stat: over the race's
// body parts (BodyDef.AllParts, missing ones included) that are outside and
// cover at least 0.1, or are a breathing pathway or a sight source, the
// pawn's ArmorUtilityCE.PartialStat of the part, plus each worn apparel's
// but the first Apparel_Shield, plus that shield's rating where it does not
// cover the part as apparel but its ShieldDefExtension does (its crouch
// coverage too while the pawn crouches, CE_Utility.IsCrouching). In AllParts
// order.
void part_armor(const World& world, const Pawn& pawn, const StatDef& rating, std::vector<PartArmor>& out);
// part_armor as if the pawn wore the apparel listed instead (a wear or an
// outfit swap the env weighs), the first Apparel_Shield among them apart.
void part_armor(const World& world, const Pawn& pawn, std::span<Thing* const> apparel, const StatDef& rating,
                std::vector<PartArmor>& out);
// ITab_Inventory.TryDrawOverallArmor's average of part_armor's parts, each
// weighted by its coverage (BodyPartRecord.coverage); 0 without a part.
float overall_armor(const std::vector<PartArmor>& parts);

// The penetration of a hit, sharp in mm RHA and blunt in MPa.
struct Penetration {
  float sharp = 0.0f;
  float blunt = 0.0f;
};
// A round fired from the weapon: its ProjectilePropertiesCE
// armorPenetrationSharp and armorPenetrationBlunt, each times the weapon's
// RangedWeapon_ArmorPenetrationMultiplier as ProjectileCE.PenetrationAmount
// applies it, at full speed (the lerped trajectory keeps it). Zero for a
// projectile without Combat Extended's properties.
Penetration round_penetration(const World& world, const ThingDef& projectile, const Thing* weapon);
// Verb_MeleeAttackCE.ArmorPenetrationSharp and ArmorPenetrationBlunt of the
// pawn's melee verb (zero for a verb whose tool is no ToolCE); throws
// std::logic_error for a ref that does not resolve.
Penetration melee_penetration(World& world, const Pawn& pawn, VerbRef verb);

}  // namespace rwsim::combat::ce
