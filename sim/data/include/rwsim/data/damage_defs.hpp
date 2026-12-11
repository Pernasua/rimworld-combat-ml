#pragma once

// Damage definitions: Verse.DamageDef, its armor categories, and the small
// damage records other defs embed (ExtraDamage, DamageFactor).

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/data/def.hpp"

namespace rwsim {

struct DamageArmorCategoryDef : Def {
  static constexpr std::string_view kTypeName = "DamageArmorCategoryDef";

  const StatDef* mult_stat = nullptr;
  const StatDef* armor_rating_stat = nullptr;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("multStat", mult_stat);
    b.field("armorRatingStat", armor_rating_stat);
  }
};

// Verse.DamageDefAdditionalHediff.
struct DamageDefAdditionalHediff {
  const HediffDef* hediff = nullptr;
  float severity_per_damage_dealt = 0.1f;
  float severity_fixed = 0.0f;
  const StatDef* victim_severity_scaling = nullptr;
  bool inverse_stat_scaling = false;
  bool victim_severity_scaling_by_inv_body_size = false;

  template <class B>
  void bind(B& b) {
    b.field("hediff", hediff);
    b.field("severityPerDamageDealt", severity_per_damage_dealt);
    b.field("severityFixed", severity_fixed);
    b.field("victimSeverityScaling", victim_severity_scaling);
    b.field("inverseStatScaling", inverse_stat_scaling);
    b.field("victimSeverityScalingByInvBodySize", victim_severity_scaling_by_inv_body_size);
  }
};

struct DamageDef : Def {
  static constexpr std::string_view kTypeName = "DamageDef";

  std::string worker_class = "DamageWorker";
  bool external_violence = false;
  bool external_violence_for_mechanoids = false;
  bool has_forceful_impact = true;
  bool harms_health = true;
  bool makes_blood = true;
  bool can_interrupt_jobs = true;
  bool is_ranged = false;
  // An execution's damage gives no death thoughts to witnesses
  // (PawnDiedOrDownedThoughtsUtility.AppendThoughts_ForHumanlike).
  bool execution = false;
  float building_damage_factor = 1.0f;
  float building_damage_factor_passable = 1.0f;
  float building_damage_factor_impassable = 1.0f;
  float plant_damage_factor = 1.0f;
  float corpse_damage_factor = 1.0f;
  bool cause_stun = false;
  int stun_adaptation_ticks = 0;
  std::optional<int> constant_stun_duration_ticks;
  const StatDef* stun_resist_stat = nullptr;
  int default_damage = -1;
  float default_armor_penetration = -1.0f;
  float default_stopping_power = 0.0f;
  std::vector<DamageDefAdditionalHediff> additional_hediffs;
  std::vector<const HediffDef*> additional_hediffs_this_part;
  // DamageDef.applyAdditionalHediffsIfHuntingForFood: false keeps
  // Pawn_HealthTracker.PostApplyDamage from adding additionalHediffs when the
  // instigator is on a PredatorHunt job.
  bool apply_additional_hediffs_if_hunting_for_food = true;
  const DamageArmorCategoryDef* armor_category = nullptr;
  int min_damage_to_fragment = 99999;
  FloatRange overkill_pct_to_destroy_part{0.0f, 0.7f};
  bool considered_helpful = false;
  SimpleCurve ignite_chance_by_target_flammability;
  float ignite_cell_chance = 0.0f;
  bool ignore_shields = false;
  bool harm_all_layers_until_outside = false;
  const HediffDef* hediff = nullptr;
  const HediffDef* hediff_skin = nullptr;
  const HediffDef* hediff_solid = nullptr;
  bool is_explosive = false;
  bool explosion_affect_outside_parts_only = true;
  // The EffecterDef's name (the pack carries no effecters): DamageWorker.ExplosionAffectCell
  // rolls explosionCellEffecterChance for each cell within explosionCellEffecterMaxRadius
  // (0: any distance) when the def has one.
  std::string explosion_cell_effecter;
  float explosion_cell_effecter_chance = 0.0f;
  float explosion_cell_effecter_max_radius = 0.0f;
  // The game's spelling (DamageDef.expolosionPropagationSpeed).
  float explosion_propagation_speed = 1.0f;
  float stab_chance_of_forced_internal = 0.0f;
  SimpleCurve cut_extra_targets_curve;
  float cut_cleave_bonus = 0.0f;
  float blunt_inner_hit_chance = 0.0f;
  FloatRange blunt_inner_hit_damage_fraction_to_convert;
  FloatRange blunt_inner_hit_damage_fraction_to_add;
  float blunt_stun_duration = 1.0f;
  SimpleCurve blunt_stun_chance_per_damage_pct_of_core_part_to_head_curve;
  SimpleCurve blunt_stun_chance_per_damage_pct_of_core_part_to_body_curve;
  float scratch_split_percentage = 0.5f;
  bool scale_damage_to_buildings_based_on_flammability = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("workerClass", worker_class);
    b.field("externalViolence", external_violence);
    b.field("externalViolenceForMechanoids", external_violence_for_mechanoids);
    b.field("hasForcefulImpact", has_forceful_impact);
    b.field("harmsHealth", harms_health);
    b.field("makesBlood", makes_blood);
    b.field("canInterruptJobs", can_interrupt_jobs);
    b.field("isRanged", is_ranged);
    b.field("execution", execution);
    b.field("buildingDamageFactor", building_damage_factor);
    b.field("buildingDamageFactorPassable", building_damage_factor_passable);
    b.field("buildingDamageFactorImpassable", building_damage_factor_impassable);
    b.field("plantDamageFactor", plant_damage_factor);
    b.field("corpseDamageFactor", corpse_damage_factor);
    b.field("causeStun", cause_stun);
    b.field("stunAdaptationTicks", stun_adaptation_ticks);
    b.field("constantStunDurationTicks", constant_stun_duration_ticks);
    b.field("stunResistStat", stun_resist_stat);
    b.field("defaultDamage", default_damage);
    b.field("defaultArmorPenetration", default_armor_penetration);
    b.field("defaultStoppingPower", default_stopping_power);
    b.field("additionalHediffs", additional_hediffs);
    b.field("additionalHediffsThisPart", additional_hediffs_this_part);
    b.field("applyAdditionalHediffsIfHuntingForFood", apply_additional_hediffs_if_hunting_for_food);
    b.field("armorCategory", armor_category);
    b.field("minDamageToFragment", min_damage_to_fragment);
    b.field("overkillPctToDestroyPart", overkill_pct_to_destroy_part);
    b.field("consideredHelpful", considered_helpful);
    b.field("igniteChanceByTargetFlammability", ignite_chance_by_target_flammability);
    b.field("igniteCellChance", ignite_cell_chance);
    b.field("ignoreShields", ignore_shields);
    b.field("harmAllLayersUntilOutside", harm_all_layers_until_outside);
    b.field("hediff", hediff);
    b.field("hediffSkin", hediff_skin);
    b.field("hediffSolid", hediff_solid);
    b.field("isExplosive", is_explosive);
    b.field("explosionAffectOutsidePartsOnly", explosion_affect_outside_parts_only);
    b.field("explosionCellEffecter", explosion_cell_effecter);
    b.field("explosionCellEffecterChance", explosion_cell_effecter_chance);
    b.field("explosionCellEffecterMaxRadius", explosion_cell_effecter_max_radius);
    b.field("expolosionPropagationSpeed", explosion_propagation_speed);
    b.field("stabChanceOfForcedInternal", stab_chance_of_forced_internal);
    b.field("cutExtraTargetsCurve", cut_extra_targets_curve);
    b.field("cutCleaveBonus", cut_cleave_bonus);
    b.field("bluntInnerHitChance", blunt_inner_hit_chance);
    b.field("bluntInnerHitDamageFractionToConvert", blunt_inner_hit_damage_fraction_to_convert);
    b.field("bluntInnerHitDamageFractionToAdd", blunt_inner_hit_damage_fraction_to_add);
    b.field("bluntStunDuration", blunt_stun_duration);
    b.field("bluntStunChancePerDamagePctOfCorePartToHeadCurve",
            blunt_stun_chance_per_damage_pct_of_core_part_to_head_curve);
    b.field("bluntStunChancePerDamagePctOfCorePartToBodyCurve",
            blunt_stun_chance_per_damage_pct_of_core_part_to_body_curve);
    b.field("scratchSplitPercentage", scratch_split_percentage);
    b.field("scaleDamageToBuildingsBasedOnFlammability", scale_damage_to_buildings_based_on_flammability);
    b.ignore({"makesAnimalsFlee", "combatLogRules", "displayAdaptedTextMote",
              "adaptedText", "canUseDeflectMetalEffect", "impactSoundType", "deathMessage", "damageEffecter",
              "explosionSnowMeltAmount", "explosionCellMote",
              "explosionCellFleck", "explosionColorCenter", "explosionColorEdge", "explosionInteriorEffecter",
              "explosionInteriorMote", "explosionInteriorFleck", "explosionCenterMote", "explosionCenterFleck",
              "explosionCenterEffecter", "explosionHeatEnergyPerCell", "soundExplosion",
              "explosionInteriorCellCountMultiplier", "explosionInteriorCellDistanceMultiplier"});
  }
};

// Verse.ExtraDamage (projectile and melee tool extra damages).
struct ExtraDamage {
  const DamageDef* def = nullptr;
  float amount = 0.0f;
  float armor_penetration = -1.0f;
  float chance = 1.0f;

  template <class B>
  void bind(B& b) {
    b.field("def", def);
    b.field("amount", amount);
    b.field("armorPenetration", armor_penetration);
    b.field("chance", chance);
  }
};

// Verse.DamageFactor, written <Bullet>0.5</Bullet>; empty text keeps factor 1
// (DamageFactor.LoadDataFromXmlCustom).
struct DamageFactor {
  static constexpr KeyedElement kKeyed{"damageDef", "factor"};

  const DamageDef* damage_def = nullptr;
  float factor = 1.0f;

  template <class B>
  void bind(B& b) {
    b.field("damageDef", damage_def);
    b.field("factor", factor);
  }
};

}  // namespace rwsim
