#include "rwsim/stats/stat_def_of.hpp"

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"

namespace rwsim::stats {

StatDefOf::StatDefOf(const DataPack& pack)
    : move_speed(pack.get<StatDef>("MoveSpeed")),
      crawl_speed(pack.get<StatDef>("CrawlSpeed")),
      melee_hit_chance(pack.get<StatDef>("MeleeHitChance")),
      melee_dodge_chance(pack.get<StatDef>("MeleeDodgeChance")),
      melee_damage_factor(pack.get<StatDef>("MeleeDamageFactor")),
      melee_cooldown_factor(pack.get<StatDef>("MeleeCooldownFactor")),
      melee_armor_penetration(pack.get<StatDef>("MeleeArmorPenetration")),
      melee_dps(pack.get<StatDef>("MeleeDPS")),
      shooting_accuracy_pawn(pack.get<StatDef>("ShootingAccuracyPawn")),
      shooting_accuracy_turret(pack.get<StatDef>("ShootingAccuracyTurret")),
      shooting_accuracy_child_factor(pack.get<StatDef>("ShootingAccuracyChildFactor")),
      shooting_accuracy_factor_touch(pack.get<StatDef>("ShootingAccuracyFactor_Touch")),
      shooting_accuracy_factor_short(pack.get<StatDef>("ShootingAccuracyFactor_Short")),
      shooting_accuracy_factor_medium(pack.get<StatDef>("ShootingAccuracyFactor_Medium")),
      shooting_accuracy_factor_long(pack.get<StatDef>("ShootingAccuracyFactor_Long")),
      shooting_accuracy_outdoors_lit_offset(pack.get<StatDef>("ShootingAccuracyOutdoorsLitOffset")),
      shooting_accuracy_outdoors_dark_offset(pack.get<StatDef>("ShootingAccuracyOutdoorsDarkOffset")),
      shooting_accuracy_indoors_lit_offset(pack.get<StatDef>("ShootingAccuracyIndoorsLitOffset")),
      shooting_accuracy_indoors_dark_offset(pack.get<StatDef>("ShootingAccuracyIndoorsDarkOffset")),
      aiming_delay_factor(pack.get<StatDef>("AimingDelayFactor")),
      ranged_cooldown_factor(pack.get<StatDef>("RangedCooldownFactor")),
      mortar_miss_radius_factor(pack.get<StatDef>("MortarMissRadiusFactor")),
      armor_rating_sharp(pack.get<StatDef>("ArmorRating_Sharp")),
      armor_rating_blunt(pack.get<StatDef>("ArmorRating_Blunt")),
      armor_rating_heat(pack.get<StatDef>("ArmorRating_Heat")),
      incoming_damage_factor(pack.get<StatDef>("IncomingDamageFactor")),
      sharp_damage_multiplier(pack.get<StatDef>("SharpDamageMultiplier")),
      blunt_damage_multiplier(pack.get<StatDef>("BluntDamageMultiplier")),
      pain_shock_threshold(pack.get<StatDef>("PainShockThreshold")),
      stagger_duration_factor(pack.get<StatDef>("StaggerDurationFactor")),
      injury_healing_factor(pack.get<StatDef>("InjuryHealingFactor")),
      toxic_resistance(pack.get<StatDef>("ToxicResistance")),
      emp_resistance(pack.get<StatDef>("EMPResistance")),
      psychic_sensitivity(pack.get<StatDef>("PsychicSensitivity")),
      mental_break_threshold(pack.get<StatDef>("MentalBreakThreshold")),
      cancer_rate(pack.get<StatDef>("CancerRate")),
      pawn_trap_spring_chance(pack.get<StatDef>("PawnTrapSpringChance")),
      carrying_capacity(pack.get<StatDef>("CarryingCapacity")),
      melee_weapon_damage_multiplier(pack.get<StatDef>("MeleeWeapon_DamageMultiplier")),
      melee_weapon_cooldown_multiplier(pack.get<StatDef>("MeleeWeapon_CooldownMultiplier")),
      melee_weapon_average_dps(pack.get<StatDef>("MeleeWeapon_AverageDPS")),
      melee_weapon_average_armor_penetration(pack.get<StatDef>("MeleeWeapon_AverageArmorPenetration")),
      ranged_weapon_damage_multiplier(pack.get<StatDef>("RangedWeapon_DamageMultiplier")),
      ranged_weapon_cooldown(pack.get<StatDef>("RangedWeapon_Cooldown")),
      ranged_weapon_armor_penetration_multiplier(pack.get<StatDef>("RangedWeapon_ArmorPenetrationMultiplier")),
      ranged_weapon_range_multiplier(pack.get<StatDef>("RangedWeapon_RangeMultiplier")),
      ranged_weapon_warmup_multiplier(pack.get<StatDef>("RangedWeapon_WarmupMultiplier")),
      accuracy_touch(pack.get<StatDef>("AccuracyTouch")),
      accuracy_short(pack.get<StatDef>("AccuracyShort")),
      accuracy_medium(pack.get<StatDef>("AccuracyMedium")),
      accuracy_long(pack.get<StatDef>("AccuracyLong")),
      max_hit_points(pack.get<StatDef>("MaxHitPoints")),
      mass(pack.get<StatDef>("Mass")),
      flammability(pack.get<StatDef>("Flammability")),
      door_open_speed(pack.get<StatDef>("DoorOpenSpeed")),
      energy_shield_recharge_rate(pack.get<StatDef>("EnergyShieldRechargeRate")),
      energy_shield_energy_max(pack.get<StatDef>("EnergyShieldEnergyMax")),
      market_value(pack.get<StatDef>("MarketValue")),
      market_value_ignore_hp(pack.get<StatDef>("MarketValueIgnoreHp")),
      work_to_make(pack.get<StatDef>("WorkToMake")),
      work_to_build(pack.get<StatDef>("WorkToBuild")),
      sight(pack.get<PawnCapacityDef>("Sight")),
      shambler_corpse(pack.get<HediffDef>("ShamblerCorpse")),
      deathrest(pack.get<HediffDef>("Deathrest")),
      revenant(pack.get<PawnKindDef>("Revenant")) {}

const StatDefOf& StatDefOf::of(const DataPack& pack) { return pack.derived<StatDefOf>(); }

}  // namespace rwsim::stats
