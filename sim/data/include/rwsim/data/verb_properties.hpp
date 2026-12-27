#pragma once

// Attack definitions embedded in other defs: Verse.VerbProperties (a ranged or
// melee verb), RimWorld.TargetingParameters, Verse.Tool (a melee tool such as a
// knife blade or a fist) and Verse.SurpriseAttackProps.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/ce_def_fwd.hpp"
#include "rwsim/data/def.hpp"

namespace rwsim {

// RimWorld.TargetingParameters. The runtime members (onlyTargetFactions,
// validator, targetSpecificThing) are not def data.
struct TargetingParameters {
  bool can_target_locations = false;
  bool can_target_self = false;
  bool can_target_pawns = true;
  bool can_target_fires = false;
  bool can_target_buildings = true;
  bool can_target_items = false;
  bool can_target_animals = true;
  bool can_target_humans = true;
  bool can_target_mechs = true;
  bool can_target_plants = false;
  bool can_target_subhumans = true;
  bool can_target_entities = true;
  bool only_target_flammables = false;
  bool must_be_selectable = false;
  bool never_target_doors = false;
  bool never_target_incapacitated = false;
  bool never_target_hostile_faction = false;
  bool only_target_same_ideo = false;
  bool only_target_things_affecting_regions = false;
  bool only_target_damaged_things = false;
  bool map_object_targets_must_be_auto_attackable = true;
  bool only_target_incapacitated_pawns = false;
  bool only_target_colonists_or_prisoners = false;
  bool only_target_colonists_or_prisoners_or_slaves = false;
  bool only_target_colonists_or_prisoners_or_slaves_allow_minor_mental_breaks = false;
  bool only_target_controlled_pawns = false;
  bool only_target_colonists = false;
  bool only_target_prisoners_of_colony = false;
  bool only_target_psychic_sensitive = false;
  bool only_target_anima_trees = false;
  bool can_target_bloodfeeders = true;
  bool only_repairable_mechs = false;
  ThingCategory thing_category = ThingCategory::None;
  bool only_target_doors = false;
  bool can_target_corpses = false;
  bool only_target_corpses = false;
  int map_bounds_contracted_by = 0;

  template <class B>
  void bind(B& b) {
    b.field("canTargetLocations", can_target_locations);
    b.field("canTargetSelf", can_target_self);
    b.field("canTargetPawns", can_target_pawns);
    b.field("canTargetFires", can_target_fires);
    b.field("canTargetBuildings", can_target_buildings);
    b.field("canTargetItems", can_target_items);
    b.field("canTargetAnimals", can_target_animals);
    b.field("canTargetHumans", can_target_humans);
    b.field("canTargetMechs", can_target_mechs);
    b.field("canTargetPlants", can_target_plants);
    b.field("canTargetSubhumans", can_target_subhumans);
    b.field("canTargetEntities", can_target_entities);
    b.field("onlyTargetFlammables", only_target_flammables);
    b.field("mustBeSelectable", must_be_selectable);
    b.field("neverTargetDoors", never_target_doors);
    b.field("neverTargetIncapacitated", never_target_incapacitated);
    b.field("neverTargetHostileFaction", never_target_hostile_faction);
    b.field("onlyTargetSameIdeo", only_target_same_ideo);
    b.field("onlyTargetThingsAffectingRegions", only_target_things_affecting_regions);
    b.field("onlyTargetDamagedThings", only_target_damaged_things);
    b.field("mapObjectTargetsMustBeAutoAttackable", map_object_targets_must_be_auto_attackable);
    b.field("onlyTargetIncapacitatedPawns", only_target_incapacitated_pawns);
    b.field("onlyTargetColonistsOrPrisoners", only_target_colonists_or_prisoners);
    b.field("onlyTargetColonistsOrPrisonersOrSlaves", only_target_colonists_or_prisoners_or_slaves);
    b.field("onlyTargetColonistsOrPrisonersOrSlavesAllowMinorMentalBreaks",
            only_target_colonists_or_prisoners_or_slaves_allow_minor_mental_breaks);
    b.field("onlyTargetControlledPawns", only_target_controlled_pawns);
    b.field("onlyTargetColonists", only_target_colonists);
    b.field("onlyTargetPrisonersOfColony", only_target_prisoners_of_colony);
    b.field("onlyTargetPsychicSensitive", only_target_psychic_sensitive);
    b.field("onlyTargetAnimaTrees", only_target_anima_trees);
    b.field("canTargetBloodfeeders", can_target_bloodfeeders);
    b.field("onlyRepairableMechs", only_repairable_mechs);
    b.field("thingCategory", thing_category);
    b.field("onlyTargetDoors", only_target_doors);
    b.field("canTargetCorpses", can_target_corpses);
    b.field("onlyTargetCorpses", only_target_corpses);
    b.field("mapBoundsContractedBy", map_bounds_contracted_by);
  }
};

// Verse.SurpriseAttackProps.
struct SurpriseAttackProps {
  std::vector<ExtraDamage> extra_melee_damages;

  template <class B>
  void bind(B& b) {
    b.field("extraMeleeDamages", extra_melee_damages);
  }
};

// Verse.VerbProperties.
struct VerbProperties {
  VerbCategory category = VerbCategory::Misc;
  std::string verb_class = "Verb";
  std::string label;
  bool is_primary = true;
  bool violent = true;
  float min_range = 0.0f;
  float range = 1.42f;
  const StatDef* range_stat = nullptr;
  int burst_shot_count = 1;
  int ticks_between_burst_shots = 15;
  float noise_radius = 3.0f;
  bool has_standard_command = false;
  bool targetable = true;
  bool non_interrupting_self_cast = false;
  TargetingParameters target_params;
  bool require_line_of_sight = true;
  bool must_cast_on_open_ground = false;
  bool force_normal_time_speed = true;
  bool only_manual_cast = false;
  bool stop_burst_without_los = true;
  std::optional<SurpriseAttackProps> surprise_attack;
  float commonality = 1.0f;
  Intelligence min_intelligence = Intelligence::Animal;
  float consume_fuel_per_shot = 0.0f;
  float consume_fuel_per_burst = 0.0f;
  bool stun_target_on_cast_start = false;
  float commonality_vs_edifice_factor = 1.0f;
  SimpleCurve flammability_attach_fire_chance_curve;
  bool useable_in_pocket_maps = true;
  bool useable_in_vacuum = true;
  float warmup_time = 0.0f;
  float default_cooldown_time = 0.0f;
  // Drawing only in the game's rules; Combat Extended's LightingTracker
  // lights the shooter's cells with it (Verb_LaunchProjectileCE.TryCastShot).
  float muzzle_flash_scale = 0.0f;
  bool draw_aim_pie = true;
  const BodyPartGroupDef* linked_body_parts_group = nullptr;
  bool ensure_linked_body_parts_group_always_usable = false;
  const DamageDef* melee_damage_def = nullptr;
  int melee_damage_base_amount = 1;
  float melee_armor_penetration_base = -1.0f;
  bool ai_is_weapon = true;
  bool ai_is_building_destroyer = false;
  float ai_avoid_friendly_fire_radius = 0.0f;
  // The game's spelling (VerbProperties.ai_RangedAlawaysShootGroundBelowTarget).
  bool ai_ranged_always_shoot_ground_below_target = false;
  bool ai_is_door_destroyer = false;
  bool ai_projectile_launching_ignores_melee_threats = false;
  float ai_target_has_ranged_attack_score_offset = 0.0f;
  const ThingDef* default_projectile = nullptr;
  // VerbProperties.forcedMissRadius; the classic-mortars difficulty override is
  // VerbProperties.ForcedMissRadius, applied by combat.
  float forced_miss_radius = 0.0f;
  float forced_miss_radius_classic_mortars = -1.0f;
  bool forced_miss_even_dispersal = false;
  bool is_mortar = false;
  float accuracy_touch = 1.0f;
  float accuracy_short = 1.0f;
  float accuracy_medium = 1.0f;
  float accuracy_long = 1.0f;
  bool can_go_wild = true;
  const DamageDef* beam_damage_def = nullptr;
  float beam_width = 1.0f;
  float beam_max_deviation = 0.0f;
  float beam_curvature = 0.0f;
  float beam_chance_to_start_fire = 0.0f;
  float beam_chance_to_attach_fire = 0.0f;
  float beam_start_offset = 0.0f;
  float beam_full_width_range = 0.0f;
  FloatRange beam_fire_size_range{0.0f, 1.0f};
  bool beam_targets_ground = false;
  bool beam_sets_ground_on_fire = false;
  float beam_total_damage = 0.0f;
  bool beam_hits_neighbor_cells = false;
  bool beam_cant_hit_within_min_range = false;
  bool beam_hits_neighbor_cells_requires_los = false;
  bool ai_beam_is_incendiary = false;
  float spray_width = 0.0f;
  float spray_arching = 0.0f;
  int spray_num_extra_cells = 0;
  int spray_thickness_cells = 1;
  const ThingDef* spawn_def = nullptr;
  int affected_cell_count = 0;
  const BodyPartTagDef* bodypart_tag_target = nullptr;
  bool fly_with_carried_thing = true;
  // Combat Extended's VerbPropertiesCE fields when the Class names it
  // (data/ce_defs.hpp); null otherwise.
  Poly<VerbPropertiesCE> ce;

  // VerbProperties.IsMeleeAttack: verbClass is Verb_MeleeAttack or one of its
  // subclasses (Verb_MeleeAttackDamage, Verb_MeleeApplyHediff, and Combat
  // Extended's Verb_MeleeAttackCE).
  bool is_melee_attack() const {
    return verb_class == "Verb_MeleeAttack" || verb_class == "Verb_MeleeAttackDamage" ||
           verb_class == "Verb_MeleeApplyHediff" || verb_class == "Verb_MeleeAttackCE";
  }

  // VerbProperties.LaunchesProjectile: verbClass derives from
  // Verb_LaunchProjectile. Verb_ShootBeam, Verb_Spray and the Verb_CastBase
  // family do not. Combat Extended's Harmony_VerbProperties postfix adds the
  // classes derived from its Verb_LaunchProjectileCE (is_ce_launch_verb).
  bool launches_projectile() const {
    return verb_class == "Verb_LaunchProjectile" || verb_class == "Verb_Shoot" || verb_class == "Verb_ShootOneUse" ||
           verb_class == "Verb_AbilityShoot" || verb_class == "Verb_LaunchProjectileStatic" ||
           verb_class == "Verb_LaunchProjectileStaticOneUse" || verb_class == "Verb_LaunchProjectileStaticPsychic" ||
           is_ce_launch_verb();
  }

  bool shoots_beam() const {
    return verb_class == "Verb_ShootBeam" || verb_class == "Verb_ArcSprayIncinerator";
  }

  // VerbProperties.Ranged also includes the Verb_Spray family.
  bool ranged() const {
    return launches_projectile() || shoots_beam() || verb_class == "Verb_SpewFire" ||
           verb_class == "Verb_Spray" || verb_class == "Verb_ArcSpray" || verb_class == "Verb_ArcSprayProjectile";
  }

  // Whether verbClass derives from CombatExtended.Verb_LaunchProjectileCE
  // (CombatExtended.dll 1.6.7.4.0). Those verbs read their VerbPropertiesCE
  // unconditionally and every one of the Combat Extended pack has them, so a
  // verb without the CE part (every vanilla one) is answered by that alone.
  bool is_ce_launch_verb() const {
    if (ce == nullptr) return false;
    return verb_class == "Verb_LaunchProjectileCE" || verb_class == "Verb_ShootCE" ||
           verb_class == "Verb_ShootCEOneUse" || verb_class == "Verb_ShootCEOneUseStatic" ||
           verb_class == "Verb_LaunchProjectileStaticCE" || verb_class == "Verb_ShootMortarCE" ||
           verb_class == "Verb_ShootFlareCE" || verb_class == "Verb_AbilityShootCE" ||
           verb_class == "Verb_MarkForArtillery" || verb_class == "Verb_ThrowGrenade" ||
           verb_class == "Verb_LaunchProjectileChangeAble" || verb_class == "VerbShootCE_AdvancedUBGL" ||
           verb_class == "VerbCIWSProjectile" || verb_class == "VerbCIWSSkyfaller";
  }
  // Whether verbClass derives from CombatExtended.Verb_ShootCE.
  bool is_shoot_ce_verb() const {
    if (ce == nullptr) return false;
    return verb_class == "Verb_ShootCE" || verb_class == "Verb_ShootCEOneUse" ||
           verb_class == "Verb_ShootCEOneUseStatic" || verb_class == "Verb_ShootMortarCE" ||
           verb_class == "Verb_ShootFlareCE" || verb_class == "Verb_AbilityShootCE" ||
           verb_class == "Verb_ThrowGrenade" || verb_class == "Verb_LaunchProjectileChangeAble" ||
           verb_class == "VerbShootCE_AdvancedUBGL" || verb_class == "VerbCIWSProjectile" ||
           verb_class == "VerbCIWSSkyfaller";
  }

  // VerbProperties.CausesTimeSlowdown.
  bool causes_time_slowdown() const { return ai_is_weapon && force_normal_time_speed; }

  template <class B>
  void bind(B& b) {
    b.field("category", category);
    b.type_name("verbClass", verb_class);
    b.field("label", label);
    b.field("isPrimary", is_primary);
    b.field("violent", violent);
    b.field("minRange", min_range);
    b.field("range", range);
    b.field("rangeStat", range_stat);
    b.field("burstShotCount", burst_shot_count);
    b.field("ticksBetweenBurstShots", ticks_between_burst_shots);
    b.field("noiseRadius", noise_radius);
    b.field("hasStandardCommand", has_standard_command);
    b.field("targetable", targetable);
    b.field("nonInterruptingSelfCast", non_interrupting_self_cast);
    b.field("targetParams", target_params);
    b.field("requireLineOfSight", require_line_of_sight);
    b.field("mustCastOnOpenGround", must_cast_on_open_ground);
    b.field("forceNormalTimeSpeed", force_normal_time_speed);
    b.field("onlyManualCast", only_manual_cast);
    b.field("stopBurstWithoutLos", stop_burst_without_los);
    b.field("surpriseAttack", surprise_attack);
    b.field("commonality", commonality);
    b.field("minIntelligence", min_intelligence);
    b.field("consumeFuelPerShot", consume_fuel_per_shot);
    b.field("consumeFuelPerBurst", consume_fuel_per_burst);
    b.field("stunTargetOnCastStart", stun_target_on_cast_start);
    b.field("commonalityVsEdificeFactor", commonality_vs_edifice_factor);
    b.field("flammabilityAttachFireChanceCurve", flammability_attach_fire_chance_curve);
    b.field("useableInPocketMaps", useable_in_pocket_maps);
    b.field("useableInVacuum", useable_in_vacuum);
    b.field("warmupTime", warmup_time);
    b.field("defaultCooldownTime", default_cooldown_time);
    b.field("muzzleFlashScale", muzzle_flash_scale);
    b.field("drawAimPie", draw_aim_pie);
    b.field("linkedBodyPartsGroup", linked_body_parts_group);
    b.field("ensureLinkedBodyPartsGroupAlwaysUsable", ensure_linked_body_parts_group_always_usable);
    b.field("meleeDamageDef", melee_damage_def);
    b.field("meleeDamageBaseAmount", melee_damage_base_amount);
    b.field("meleeArmorPenetrationBase", melee_armor_penetration_base);
    b.field("ai_IsWeapon", ai_is_weapon);
    b.field("ai_IsBuildingDestroyer", ai_is_building_destroyer);
    b.field("ai_AvoidFriendlyFireRadius", ai_avoid_friendly_fire_radius);
    b.field("ai_RangedAlawaysShootGroundBelowTarget", ai_ranged_always_shoot_ground_below_target);
    b.field("ai_IsDoorDestroyer", ai_is_door_destroyer);
    b.field("ai_ProjectileLaunchingIgnoresMeleeThreats", ai_projectile_launching_ignores_melee_threats);
    b.field("ai_TargetHasRangedAttackScoreOffset", ai_target_has_ranged_attack_score_offset);
    b.field("defaultProjectile", default_projectile);
    b.field("forcedMissRadius", forced_miss_radius);
    b.field("forcedMissRadiusClassicMortars", forced_miss_radius_classic_mortars);
    b.field("forcedMissEvenDispersal", forced_miss_even_dispersal);
    b.field("isMortar", is_mortar);
    b.field("accuracyTouch", accuracy_touch);
    b.field("accuracyShort", accuracy_short);
    b.field("accuracyMedium", accuracy_medium);
    b.field("accuracyLong", accuracy_long);
    b.field("canGoWild", can_go_wild);
    b.field("beamDamageDef", beam_damage_def);
    b.field("beamWidth", beam_width);
    b.field("beamMaxDeviation", beam_max_deviation);
    b.field("beamCurvature", beam_curvature);
    b.field("beamChanceToStartFire", beam_chance_to_start_fire);
    b.field("beamChanceToAttachFire", beam_chance_to_attach_fire);
    b.field("beamStartOffset", beam_start_offset);
    b.field("beamFullWidthRange", beam_full_width_range);
    b.field("beamFireSizeRange", beam_fire_size_range);
    b.field("beamTargetsGround", beam_targets_ground);
    b.field("beamSetsGroundOnFire", beam_sets_ground_on_fire);
    b.field("beamTotalDamage", beam_total_damage);
    b.field("beamHitsNeighborCells", beam_hits_neighbor_cells);
    b.field("beamCantHitWithinMinRange", beam_cant_hit_within_min_range);
    b.field("beamHitsNeighborCellsRequiresLOS", beam_hits_neighbor_cells_requires_los);
    b.field("ai_BeamIsIncendiary", ai_beam_is_incendiary);
    b.field("sprayWidth", spray_width);
    b.field("sprayArching", spray_arching);
    b.field("sprayNumExtraCells", spray_num_extra_cells);
    b.field("sprayThicknessCells", spray_thickness_cells);
    b.field("spawnDef", spawn_def);
    b.field("affectedCellCount", affected_cell_count);
    b.field("bodypartTagTarget", bodypart_tag_target);
    b.field("flyWithCarriedThing", fly_with_carried_thing);
    b.ignore({"showBurstShotStats", "invalidTargetPawn", "mouseTargetingText", "layerWhitelist", "layerBlacklist",
              "commandIcon", "soundCast", "soundCastTail", "soundAiming", "impactMote",
              "impactFleck", "warmupEffecter", "drawHighlightWithLineOfSight", "aimingLineMote",
              "aimingLineMoteFixedLength", "aimingChargeMote", "aimingChargeMoteOffset", "aimingTargetMote",
              "aimingTargetEffecter", "explosionRadiusRingColor", "beamGroundFleckDef", "beamEndEffecterDef",
              "beamMoteDef", "beamFleckChancePerTick", "beamLineFleckDef", "beamLineFleckChanceCurve",
              "soundCastBeam", "sprayEffecterDef", "highlightColor", "secondaryHighlightColor",
              "colonyWideTaleDef", "rangedFireRulepack", "soundLanding", "flightEffecterDef", "workModeDef"});
    b.subclass("VerbProperties", ce);
  }
};

// Verse.Tool.
struct Tool {
  // Tool.id is [Unsaved]: ThingDef.PostLoad sets it to the tool's index as text
  // (DataPack resolve pass).
  std::string id;
  std::string label;
  bool label_used_in_logging = true;
  std::vector<const ToolCapacityDef*> capacities;
  float power = 0.0f;
  float armor_penetration = -1.0f;
  float cooldown_time = 0.0f;
  std::optional<SurpriseAttackProps> surprise_attack;
  const HediffDef* hediff = nullptr;
  float chance_factor = 1.0f;
  bool always_treat_as_weapon = false;
  std::vector<ExtraDamage> extra_melee_damages;
  const BodyPartGroupDef* linked_body_parts_group = nullptr;
  bool ensure_linked_body_parts_group_always_usable = false;
  // Combat Extended's ToolCE fields when the Class names it (data/ce_defs.hpp);
  // null otherwise.
  Poly<ToolCE> ce;

  template <class B>
  void bind(B& b) {
    b.field("label", label);
    b.field("labelUsedInLogging", label_used_in_logging);
    b.field("capacities", capacities);
    b.field("power", power);
    b.field("armorPenetration", armor_penetration);
    b.field("cooldownTime", cooldown_time);
    b.field("surpriseAttack", surprise_attack);
    b.field("hediff", hediff);
    b.field("chanceFactor", chance_factor);
    b.field("alwaysTreatAsWeapon", always_treat_as_weapon);
    b.field("extraMeleeDamages", extra_melee_damages);
    b.field("linkedBodyPartsGroup", linked_body_parts_group);
    b.field("ensureLinkedBodyPartsGroupAlwaysUsable", ensure_linked_body_parts_group_always_usable);
    b.ignore({"labelNoLocation", "soundMeleeHit", "soundMeleeMiss"});
    b.subclass("Tool", ce);
  }
};

}  // namespace rwsim
