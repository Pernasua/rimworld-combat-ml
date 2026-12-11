#include "rwsim/stats/ce_stat_def_of.hpp"

#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/stat_defs.hpp"

namespace rwsim::stats {

CeStatDefOf::CeStatDefOf(const DataPack& pack)
    : armor_rating_electric(pack.get<StatDef>("ArmorRating_Electric")),
      body_part_sharp_armor(pack.get<StatDef>("BodyPartSharpArmor")),
      body_part_blunt_armor(pack.get<StatDef>("BodyPartBluntArmor")),
      melee_parry_chance(pack.get<StatDef>("MeleeParryChance")),
      melee_crit_chance(pack.get<StatDef>("MeleeCritChance")),
      melee_penetration_factor(pack.get<StatDef>("MeleePenetrationFactor")),
      melee_counter_parry_bonus(pack.get<StatDef>("MeleeCounterParryBonus")),
      unarmed_damage(pack.get<StatDef>("UnarmedDamage")),
      toughness_rating(pack.get<StatDef>("ToughnessRating")),
      carry_bulk(pack.get<StatDef>("CarryBulk")),
      carry_weight(pack.get<StatDef>("CarryWeight")),
      bulk(pack.get<StatDef>("Bulk")),
      worn_bulk(pack.get<StatDef>("WornBulk")),
      magazine_capacity(pack.get<StatDef>("MagazineCapacity")),
      reload_time(pack.get<StatDef>("ReloadTime")),
      reload_speed(pack.get<StatDef>("ReloadSpeed")),
      ranged_weapon_reload_factor(pack.get<StatDef>("CE_RangedWeapon_ReloadFactor")),
      ammo_gen_per_mag_override(pack.get<StatDef>("AmmoGenPerMagOverride")),
      head_attack_tool(pack.get<BodyPartGroupDef>("HeadAttackTool")) {}

const CeStatDefOf& CeStatDefOf::of(const DataPack& pack) { return pack.derived<CeStatDefOf>(); }

}  // namespace rwsim::stats
