#pragma once

// CombatExtended.CE_StatDefOf and the vanilla StatDefOf members Combat
// Extended adds (ArmorRating_Electric is CE's own), for the stats the Combat
// Extended rules read, resolved once per pack like StatDefOf. Only a pack set
// with the Combat Extended overlay has them: building it from another pack
// throws (DataPack::get names the stat).

#include "rwsim/data/def_fwd.hpp"

namespace rwsim {
class DataPack;
}

namespace rwsim::stats {

struct CeStatDefOf {
  explicit CeStatDefOf(const DataPack& pack);
  // The pack's own CeStatDefOf, made once (DataPack::derived).
  static const CeStatDefOf& of(const DataPack& pack);

  // Armor.
  const StatDef& armor_rating_electric;
  const StatDef& body_part_sharp_armor;
  const StatDef& body_part_blunt_armor;

  // Melee.
  const StatDef& melee_parry_chance;
  const StatDef& melee_crit_chance;
  const StatDef& melee_penetration_factor;
  const StatDef& melee_counter_parry_bonus;
  const StatDef& unarmed_damage;
  const StatDef& toughness_rating;

  // Inventory.
  const StatDef& carry_bulk;
  const StatDef& carry_weight;
  const StatDef& bulk;
  const StatDef& worn_bulk;

  // Ammunition.
  const StatDef& magazine_capacity;
  const StatDef& reload_time;
  const StatDef& reload_speed;
  const StatDef& ranged_weapon_reload_factor;
  const StatDef& ammo_gen_per_mag_override;

  // CombatExtended.CE_BodyPartGroupDefOf.HeadAttackTool, which
  // StatPart_NonHumanParry leaves out.
  const BodyPartGroupDef& head_attack_tool;
};

}  // namespace rwsim::stats
