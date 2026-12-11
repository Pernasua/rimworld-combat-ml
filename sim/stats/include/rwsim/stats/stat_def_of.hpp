#pragma once

// RimWorld.StatDefOf for the stats the sim evaluates, resolved once per pack
// so hot paths never look a stat up by name, and the other DefOf handles the
// stat rules read. Every member names a def of the vanilla pack, so a pack
// without one fails at construction (DataPack::get names it).

#include "rwsim/data/def_fwd.hpp"

namespace rwsim {
class DataPack;
}

namespace rwsim::stats {

struct StatDefOf {
  explicit StatDefOf(const DataPack& pack);
  // The pack's own StatDefOf, made once (DataPack::derived), for code that
  // reaches the stats through a World rather than a StatWorkerSource.
  static const StatDefOf& of(const DataPack& pack);

  // Pawn movement, melee and shooting.
  const StatDef& move_speed;
  const StatDef& crawl_speed;
  const StatDef& melee_hit_chance;
  const StatDef& melee_dodge_chance;
  const StatDef& melee_damage_factor;
  const StatDef& melee_cooldown_factor;
  const StatDef& melee_armor_penetration;
  const StatDef& melee_dps;
  const StatDef& shooting_accuracy_pawn;
  const StatDef& shooting_accuracy_turret;
  const StatDef& shooting_accuracy_child_factor;
  const StatDef& shooting_accuracy_factor_touch;
  const StatDef& shooting_accuracy_factor_short;
  const StatDef& shooting_accuracy_factor_medium;
  const StatDef& shooting_accuracy_factor_long;
  const StatDef& shooting_accuracy_outdoors_lit_offset;
  const StatDef& shooting_accuracy_outdoors_dark_offset;
  const StatDef& shooting_accuracy_indoors_lit_offset;
  const StatDef& shooting_accuracy_indoors_dark_offset;
  const StatDef& aiming_delay_factor;
  const StatDef& ranged_cooldown_factor;
  const StatDef& mortar_miss_radius_factor;

  // Damage taken and resistances.
  const StatDef& armor_rating_sharp;
  const StatDef& armor_rating_blunt;
  const StatDef& armor_rating_heat;
  const StatDef& incoming_damage_factor;
  const StatDef& sharp_damage_multiplier;
  const StatDef& blunt_damage_multiplier;
  const StatDef& pain_shock_threshold;
  const StatDef& stagger_duration_factor;
  const StatDef& injury_healing_factor;
  const StatDef& toxic_resistance;
  const StatDef& emp_resistance;
  const StatDef& psychic_sensitivity;
  const StatDef& mental_break_threshold;
  // Read by the pawn generator's birthday givers (AgeInjuryUtility.RandomHediffsToGainOnBirthday).
  const StatDef& cancer_rate;
  const StatDef& pawn_trap_spring_chance;
  const StatDef& carrying_capacity;

  // Weapons.
  const StatDef& melee_weapon_damage_multiplier;
  const StatDef& melee_weapon_cooldown_multiplier;
  const StatDef& melee_weapon_average_dps;
  const StatDef& melee_weapon_average_armor_penetration;
  const StatDef& ranged_weapon_damage_multiplier;
  const StatDef& ranged_weapon_cooldown;
  const StatDef& ranged_weapon_armor_penetration_multiplier;
  const StatDef& ranged_weapon_range_multiplier;
  const StatDef& ranged_weapon_warmup_multiplier;
  const StatDef& accuracy_touch;
  const StatDef& accuracy_short;
  const StatDef& accuracy_medium;
  const StatDef& accuracy_long;

  // Things.
  const StatDef& max_hit_points;
  const StatDef& mass;
  const StatDef& flammability;
  const StatDef& door_open_speed;
  const StatDef& energy_shield_recharge_rate;
  const StatDef& energy_shield_energy_max;
  const StatDef& market_value;
  const StatDef& market_value_ignore_hp;
  const StatDef& work_to_make;
  const StatDef& work_to_build;

  // PawnCapacityDefOf.Sight, HediffDefOf.ShamblerCorpse and Deathrest, and
  // PawnKindDefOf.Revenant.
  const PawnCapacityDef& sight;
  const HediffDef& shambler_corpse;
  const HediffDef& deathrest;
  const PawnKindDef& revenant;
};

}  // namespace rwsim::stats
