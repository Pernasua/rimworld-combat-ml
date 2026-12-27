#pragma once

// Ability definitions: RimWorld.AbilityDef with its verb, stat bases and comp
// properties, RimWorld.AbilityCategoryDef and RimWorld.AbilityGroupDef.
//
// The comp properties bind the classes the full combat suite's abilities use
// (the Royalty combat psycasts, the Biotech gene abilities and Coagulate); a
// comp of any other class binds as AbilityCompProperties with its class name
// and resolves to AbilityCompClass::Other. The combat area runs the comps
// (combat/ability.hpp) by the class AbilityCompProperties::comp resolved.

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/enum_util.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/verb_properties.hpp"

namespace rwsim {

// RimWorld.AbilityCategoryDef.
struct AbilityCategoryDef : Def {
  static constexpr std::string_view kTypeName = "AbilityCategoryDef";

  int display_order = 0;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("displayOrder", display_order);
  }
};

// RimWorld.AbilityGroupDef: abilities that share one cooldown (the Ideology
// role abilities).
struct AbilityGroupDef : Def {
  static constexpr std::string_view kTypeName = "AbilityGroupDef";

  int cooldown_ticks = 0;
  bool send_message_on_cooldown_complete = false;
  std::vector<std::string> ritual_role_ids;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("cooldownTicks", cooldown_ticks);
    b.field("sendMessageOnCooldownComplete", send_message_on_cooldown_complete);
    b.field("ritualRoleIds", ritual_role_ids);
  }
};

// RimWorld.AbilityEffectDestination.
RWSIM_ENUM(AbilityEffectDestination, Caster, RandomInRange, Selected)

// The AbilityComp classes the combat area names, the System.Type an
// AbilityCompProperties.compClass resolves to when the pack loads; Other for
// every other class.
enum class AbilityCompClass : std::uint8_t {
  Other,
  Stun,
  GiveHediff,
  GiveMentalState,
  Teleport,
  ForceJob,
  Wallraise,
  Smokepop,
  Spawn,
  Flashstorm,
  FleckOnTarget,
  EffecterOnTarget,
  LaunchProjectile,
  SprayLiquid,
  FireSpew,
  FireBurst,
  ConsumeLeap,
  AnimalRoar,
  RequiresTrainable,
  OnlyTargetHostiles,
  EffecterOnCaster,
  Explosion,
  ResurrectMech,
  HemogenCost,
  Burner,
  Coagulate,
  RequiresCapacity,
};

// Verse.AbilityCompProperties. compClass keeps the value the properties
// class's constructor gives it unless the XML names one.
struct AbilityCompProperties : PolyBase {
  static constexpr std::string_view kClassName = "AbilityCompProperties";
  using PolyRoot = AbilityCompProperties;

  std::string comp_class;
  // comp_class resolved once the properties are bound (post_load).
  AbilityCompClass comp = AbilityCompClass::Other;

  // AbilityCompProperties.OverridesPsyfocusCost: only
  // CompProperties_AbilityStopMentalState overrides it (true), which the sim
  // binds as this base with its class name.
  bool overrides_psyfocus_cost() const { return class_name == "CompProperties_AbilityStopMentalState"; }

  void post_load();

  template <class B>
  void bind(B& b) {
    b.type_name("compClass", comp_class);
  }
};

// RimWorld.CompProperties_AbilityEffect. The sound, letter, message and
// screen shake members are presentation.
struct CompProperties_AbilityEffect : AbilityCompProperties {
  static constexpr std::string_view kClassName = "CompProperties_AbilityEffect";

  int goodwill_impact = 0;
  bool psychic = false;
  bool applicable_to_mechs = true;
  bool apply_goodwill_impact_to_lodgers = true;
  bool can_target_bosses = true;
  const ClamorDef* clamor_type = nullptr;
  int clamor_radius = 0;
  float weight = 1.0f;
  bool available_when_target_is_wounded = true;
  bool can_target_baby = true;

  template <class B>
  void bind(B& b) {
    AbilityCompProperties::bind(b);
    b.field("goodwillImpact", goodwill_impact);
    b.field("psychic", psychic);
    b.field("applicableToMechs", applicable_to_mechs);
    b.field("applyGoodwillImpactToLodgers", apply_goodwill_impact_to_lodgers);
    b.field("canTargetBosses", can_target_bosses);
    b.field("clamorType", clamor_type);
    b.field("clamorRadius", clamor_radius);
    b.field("weight", weight);
    b.field("availableWhenTargetIsWounded", available_when_target_is_wounded);
    b.field("canTargetBaby", can_target_baby);
    b.ignore({"screenShakeIntensity", "sound", "soundMale", "soundFemale", "customLetterLabel", "customLetterText",
              "sendLetter", "message", "messageType"});
  }
};

// RimWorld.CompProperties_AbilityEffectWithDuration.
struct CompProperties_AbilityEffectWithDuration : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityEffectWithDuration";

  const StatDef* duration_multiplier = nullptr;
  FloatRange duration_seconds_override{0.0f, 0.0f};

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("durationMultiplier", duration_multiplier);
    b.field("durationSecondsOverride", duration_seconds_override);
  }
};

// RimWorld.CompProperties_AbilityGiveHediff.
struct CompProperties_AbilityGiveHediff : CompProperties_AbilityEffectWithDuration {
  static constexpr std::string_view kClassName = "CompProperties_AbilityGiveHediff";

  const HediffDef* hediff_def = nullptr;
  bool only_brain = false;
  bool apply_to_self = false;
  bool only_apply_to_self = false;
  bool apply_to_target = true;
  bool replace_existing = false;
  float severity = -1.0f;
  bool ignore_self = false;

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffectWithDuration::bind(b);
    b.field("hediffDef", hediff_def);
    b.field("onlyBrain", only_brain);
    b.field("applyToSelf", apply_to_self);
    b.field("onlyApplyToSelf", only_apply_to_self);
    b.field("applyToTarget", apply_to_target);
    b.field("replaceExisting", replace_existing);
    b.field("severity", severity);
    b.field("ignoreSelf", ignore_self);
  }
};

struct CompProperties_AbilityGiveHediffPsychic final : CompProperties_AbilityGiveHediff {
  static constexpr std::string_view kClassName = "CompProperties_AbilityGiveHediffPsychic";
  CompProperties_AbilityGiveHediffPsychic() { comp_class = "CompAbilityEffect_GiveHediffPsychic"; }
};

// RimWorld.CompProperties_AbilityGiveMentalState. The caster and target
// effecters are presentation.
struct CompProperties_AbilityGiveMentalState final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityGiveMentalState";

  const MentalStateDef* state_def = nullptr;
  const MentalStateDef* state_def_for_mechs = nullptr;
  const StatDef* duration_multiplier = nullptr;
  bool apply_to_self = false;
  bool exclude_npc_factions = false;
  bool forced = false;

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("stateDef", state_def);
    b.field("stateDefForMechs", state_def_for_mechs);
    b.field("durationMultiplier", duration_multiplier);
    b.field("applyToSelf", apply_to_self);
    b.field("excludeNPCFactions", exclude_npc_factions);
    b.field("forced", forced);
    b.ignore({"casterEffect", "targetEffect"});
  }
};

// RimWorld.CompProperties_EffectWithDest: the second target of a dual-target
// ability (CompAbilityEffect_WithDest).
struct CompProperties_EffectWithDest : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_EffectWithDest";

  AbilityEffectDestination destination = AbilityEffectDestination::Caster;
  bool requires_line_of_sight = false;
  float range = 0.0f;
  FloatRange random_range{0.0f, 0.0f};
  const ClamorDef* dest_clamor_type = nullptr;
  int dest_clamor_radius = 0;

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("destination", destination);
    b.field("requiresLineOfSight", requires_line_of_sight);
    b.field("range", range);
    b.field("randomRange", random_range);
    b.field("destClamorType", dest_clamor_type);
    b.field("destClamorRadius", dest_clamor_radius);
  }
};

// RimWorld.CompProperties_AbilityTeleport (Skip, ChaosSkip, MassChaosSkip).
struct CompProperties_AbilityTeleport final : CompProperties_EffectWithDest {
  static constexpr std::string_view kClassName = "CompProperties_AbilityTeleport";

  IntRange stun_ticks{0, 0};
  float max_body_size = 3.5f;

  template <class B>
  void bind(B& b) {
    CompProperties_EffectWithDest::bind(b);
    b.field("stunTicks", stun_ticks);
    b.field("maxBodySize", max_body_size);
  }
};

// RimWorld.CompProperties_AbilityForceJob (Beckon).
struct CompProperties_AbilityForceJob final : CompProperties_EffectWithDest {
  static constexpr std::string_view kClassName = "CompProperties_AbilityForceJob";

  const JobDef* job_def = nullptr;
  const StatDef* duration_multiplier = nullptr;

  template <class B>
  void bind(B& b) {
    CompProperties_EffectWithDest::bind(b);
    b.field("jobDef", job_def);
    b.field("durationMultiplier", duration_multiplier);
  }
};

// RimWorld.CompProperties_AbilityWallraise.
struct CompProperties_AbilityWallraise final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityWallraise";

  std::vector<IntVec2> pattern;

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("pattern", pattern);
  }
};

// RimWorld.CompProperties_AbilitySmokepop.
struct CompProperties_AbilitySmokepop final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilitySmokepop";

  float smoke_radius = 0.0f;

  CompProperties_AbilitySmokepop() { comp_class = "CompAbilityEffect_Smokepop"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("smokeRadius", smoke_radius);
  }
};

// RimWorld.CompProperties_AbilitySpawn (BulletShield, SolarPinhole).
struct CompProperties_AbilitySpawn final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilitySpawn";

  const ThingDef* thing_def = nullptr;
  bool allow_on_buildings = true;
  bool send_skip_signal = true;

  CompProperties_AbilitySpawn() { comp_class = "CompAbilityEffect_Spawn"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("thingDef", thing_def);
    b.field("allowOnBuildings", allow_on_buildings);
    b.field("sendSkipSignal", send_skip_signal);
  }
};

// RimWorld.CompProperties_AbilityFlashstorm.
struct CompProperties_AbilityFlashstorm final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityFlashstorm";

  CompProperties_AbilityFlashstorm() { comp_class = "CompAbilityEffect_Flashstorm"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
  }
};

// RimWorld.CompProperties_AbilityFleckOnTarget: its comp only spawns flecks
// and plays a sound, so every member is presentation.
struct CompProperties_AbilityFleckOnTarget final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityFleckOnTarget";

  CompProperties_AbilityFleckOnTarget() { comp_class = "CompAbilityEffect_FleckOnTarget"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.ignore({"fleckDef", "fleckDefs", "scale", "preCastTicks"});
  }
};

// RimWorld.CompProperties_AbilityEffecterOnTarget: its comp spawns an
// effecter, presentation.
struct CompProperties_AbilityEffecterOnTarget final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityEffecterOnTarget";

  CompProperties_AbilityEffecterOnTarget() { comp_class = "CompAbilityEffect_EffecterOnTarget"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.ignore({"effecterDef", "maintainForTicks", "scale"});
  }
};

// RimWorld.CompProperties_AbilityLaunchProjectile (PiercingSpine).
struct CompProperties_AbilityLaunchProjectile final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityLaunchProjectile";

  const ThingDef* projectile_def = nullptr;

  CompProperties_AbilityLaunchProjectile() { comp_class = "CompAbilityEffect_LaunchProjectile"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("projectileDef", projectile_def);
  }
};

// RimWorld.CompProperties_AbilitySprayLiquid (AcidSpray, FoamSpray).
struct CompProperties_AbilitySprayLiquid final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilitySprayLiquid";

  const ThingDef* projectile_def = nullptr;
  int num_cells_to_hit = 0;

  CompProperties_AbilitySprayLiquid() { comp_class = "CompAbilityEffect_SprayLiquid"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("projectileDef", projectile_def);
    b.field("numCellsToHit", num_cells_to_hit);
    b.ignore({"sprayEffecter"});
  }
};

// RimWorld.CompProperties_AbilityFireSpew. The effecter is presentation.
struct CompProperties_AbilityFireSpew final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityFireSpew";

  float range = 0.0f;
  float line_width_end = 0.0f;
  const ThingDef* filth_def = nullptr;
  int dam_amount = -1;
  bool can_hit_filled_cells = false;

  CompProperties_AbilityFireSpew() { comp_class = "CompAbilityEffect_FireSpew"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("range", range);
    b.field("lineWidthEnd", line_width_end);
    b.field("filthDef", filth_def);
    b.field("damAmount", dam_amount);
    b.field("canHitFilledCells", can_hit_filled_cells);
    b.ignore({"effecterDef"});
  }
};

// RimWorld.CompProperties_AbilityFireBurst.
struct CompProperties_AbilityFireBurst final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityFireBurst";

  float radius = 6.0f;

  CompProperties_AbilityFireBurst() { comp_class = "CompAbilityEffect_FireBurst"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("radius", radius);
  }
};

struct CompProperties_ConsumeLeap final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_ConsumeLeap";
  float max_body_size = 2.0f;

  CompProperties_ConsumeLeap() { comp_class = "CompAbilityEffect_ConsumeLeap"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("maxBodySize", max_body_size);
  }
};

struct CompProperties_AbilityAnimalRoar final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityAnimalRoar";
  SimpleCurve chance_from_hearing_curve;

  CompProperties_AbilityAnimalRoar() { comp_class = "CompAbilityEffect_AnimalRoar"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("chanceFromHearingCurve", chance_from_hearing_curve);
  }
};

struct CompProperties_AbilityRequiresTrainable final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityRequiresTrainable";
  bool ai_can_cast_without_trainable = false;

  CompProperties_AbilityRequiresTrainable() { comp_class = "CompAbilityEffect_RequiresTrainable"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.ignore({"trainableDef"});
    b.field("aiCanCastWithoutTrainable", ai_can_cast_without_trainable);
  }
};

struct CompProperties_AbilityEffecterOnCaster final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityEffecterOnCaster";

  CompProperties_AbilityEffecterOnCaster() { comp_class = "CompAbilityEffect_EffecterOnCaster"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.ignore({"effecterDef", "maintainTicks"});
  }
};

struct MechChargeCost {
  std::string weight_class;
  int cost = 0;

  template <class B>
  void bind(B& b) {
    b.field("weightClass", weight_class);
    b.field("cost", cost);
  }
};

struct CompProperties_ResurrectMech final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_ResurrectMech";
  int max_corpse_age_ticks = std::numeric_limits<int>::max();
  std::vector<MechChargeCost> costs;

  CompProperties_ResurrectMech() { comp_class = "CompAbilityEffect_ResurrectMech"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("maxCorpseAgeTicks", max_corpse_age_ticks);
    b.field("costs", costs);
    b.ignore({"appliedEffecterDef", "centerEffecterDef"});
  }
};

// The pulse from a weapon trait uses the caster's cell. CE can exclude the caster.
struct CompProperties_AbilityExplosion : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityExplosion";
  const DamageDef* damage_def = nullptr;
  int damage_amount = -1;
  float armor_penetration = -1.0f;
  float explosion_radius = 0.0f;

  CompProperties_AbilityExplosion() { comp_class = "CompAbilityEffect_Explosion"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("damageDef", damage_def);
    b.field("damageAmount", damage_amount);
    b.field("armorPenetration", armor_penetration);
    b.field("explosionRadius", explosion_radius);
  }
};

struct CompProperties_AbilityExplosionCE final : CompProperties_AbilityExplosion {
  static constexpr std::string_view kClassName = "CompProperties_AbilityExplosionCE";
  bool ignore_self = false;

  CompProperties_AbilityExplosionCE() { comp_class = "CompAbilityEffect_ExplosionCE"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityExplosion::bind(b);
    b.field("ignoreSelf", ignore_self);
  }
};

// RimWorld.CompProperties_AbilityHemogenCost (PiercingSpine, Longjump).
struct CompProperties_AbilityHemogenCost final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityHemogenCost";

  float hemogen_cost = 0.0f;

  CompProperties_AbilityHemogenCost() { comp_class = "CompAbilityEffect_HemogenCost"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("hemogenCost", hemogen_cost);
  }
};

// RimWorld.CompProperties_AbilityCoagulate (Coagulate): the quality range of
// the tend each wound gets.
struct CompProperties_AbilityCoagulate final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityCoagulate";

  FloatRange tend_quality_range{0.0f, 0.0f};

  CompProperties_AbilityCoagulate() { comp_class = "CompAbilityEffect_Coagulate"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("tendQualityRange", tend_quality_range);
  }
};

// RimWorld.CompProperties_AbilityRequiresCapacity (Bloodfeed, Coagulate,
// ReimplantXenogerm): an AbilityComp, not an effect, whose GizmoDisabled
// refuses a caster not capable of the capacity.
struct CompProperties_AbilityRequiresCapacity final : AbilityCompProperties {
  static constexpr std::string_view kClassName = "CompProperties_AbilityRequiresCapacity";

  const PawnCapacityDef* capacity = nullptr;

  CompProperties_AbilityRequiresCapacity() { comp_class = "CompAbility_RequiresCapacity"; }

  template <class B>
  void bind(B& b) {
    AbilityCompProperties::bind(b);
    b.field("capacity", capacity);
  }
};

// RimWorld.CompProperties_AbilityBurner (the Anomaly burners' flame streams,
// HellcatBurner and IncineratorBurner). The mote and the effecter are
// presentation.
struct CompProperties_AbilityBurner final : CompProperties_AbilityEffect {
  static constexpr std::string_view kClassName = "CompProperties_AbilityBurner";

  int num_streams = 0;
  float cone_size_degrees = 0.0f;
  float range = 0.0f;
  float range_noise = 0.0f;
  float barrel_offset_distance = 0.0f;
  int lifespan_noise = 0;
  float size_reduction_distance_threshold = 0.0f;

  CompProperties_AbilityBurner() { comp_class = "CompAbilityEffect_Burner"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AbilityEffect::bind(b);
    b.field("numStreams", num_streams);
    b.field("coneSizeDegrees", cone_size_degrees);
    b.field("range", range);
    b.field("rangeNoise", range_noise);
    b.field("barrelOffsetDistance", barrel_offset_distance);
    b.field("lifespanNoise", lifespan_noise);
    b.field("sizeReductionDistanceThreshold", size_reduction_distance_threshold);
    b.ignore({"moteDef", "effecterDef"});
  }
};

template <>
struct PolyClasses<AbilityCompProperties> {
  using type = TypeList<AbilityCompProperties, CompProperties_AbilityEffect, CompProperties_AbilityEffectWithDuration,
                        CompProperties_AbilityGiveHediff, CompProperties_AbilityGiveHediffPsychic,
                        CompProperties_AbilityGiveMentalState,
                        CompProperties_EffectWithDest, CompProperties_AbilityTeleport, CompProperties_AbilityForceJob,
                        CompProperties_AbilityWallraise, CompProperties_AbilitySmokepop, CompProperties_AbilitySpawn,
                        CompProperties_AbilityFlashstorm, CompProperties_AbilityFleckOnTarget,
                        CompProperties_AbilityEffecterOnTarget, CompProperties_AbilityLaunchProjectile,
                        CompProperties_AbilitySprayLiquid, CompProperties_AbilityFireSpew,
                        CompProperties_AbilityFireBurst, CompProperties_ConsumeLeap, CompProperties_AbilityAnimalRoar,
                        CompProperties_AbilityRequiresTrainable, CompProperties_AbilityEffecterOnCaster,
                        CompProperties_AbilityExplosion, CompProperties_AbilityExplosionCE,
                        CompProperties_ResurrectMech, CompProperties_AbilityHemogenCost,
                        CompProperties_AbilityBurner, CompProperties_AbilityCoagulate,
                        CompProperties_AbilityRequiresCapacity>;
};

// RimWorld.AbilityDef. The members after verbProperties that only the gizmo,
// the warmup motes, effecters and sounds, the letters and the battle log read
// are presentation.
struct AbilityDef : Def {
  static constexpr std::string_view kTypeName = "AbilityDef";

  // AbilityDef.abilityClass: Ability or Psycast in vanilla (Psycast for every
  // PsycastBase child).
  std::string ability_class = "Ability";
  std::vector<Poly<AbilityCompProperties>> comps;
  const AbilityCategoryDef* category = nullptr;
  int display_order = 0;
  std::vector<StatModifier> stat_bases;
  // AbilityDef.verbProperties: null in C# until the XML sets it; every
  // vanilla ability sets it.
  std::optional<VerbProperties> verb_properties;
  const JobDef* job_def = nullptr;
  bool can_use_aoe_to_get_targets = true;
  bool target_required = true;
  bool target_world_cell = false;
  bool ai_can_use = false;
  bool ai_search_aoe_for_targets = false;
  bool ai_is_offensive = true;
  bool ai_is_incendiary = true;
  bool group_ability = false;
  int level = 0;
  IntRange cooldown_ticks_range{0, 0};
  bool cooldown_per_charge = false;
  bool has_externally_handled_cooldown = false;
  int charges = -1;
  const AbilityGroupDef* group_def = nullptr;
  bool override_group_cooldown = false;
  // MemeDef names; memes are not in the pack.
  std::vector<std::string> required_memes;
  bool display_gizmo_while_undrafted = false;
  bool disable_gizmo_while_undrafted = true;
  bool stun_target_while_casting = false;
  float detection_chance_override = -1.0f;
  bool wait_for_job_end = false;
  bool show_when_drafted = true;
  bool hostile = true;
  bool caster_must_be_capable_of_violence = true;

  // AbilityDef.IsPsycast: typeof(Psycast).IsAssignableFrom(abilityClass).
  bool is_psycast() const { return ability_class == "Psycast"; }
  // statBases.GetStatValueFromList(stat, default) for a stat named by its def.
  float stat_base(std::string_view stat_def_name, float default_value) const;
  // AbilityDef.EntropyGain, PsyfocusCost and EffectRadius: the stat bases
  // (Ability_EntropyGain, Ability_PsyfocusCost, Ability_EffectRadius), 0
  // when the ability does not list them.
  float entropy_gain() const { return stat_base("Ability_EntropyGain", 0.0f); }
  float psyfocus_cost() const { return stat_base("Ability_PsyfocusCost", 0.0f); }
  float effect_radius() const { return stat_base("Ability_EffectRadius", 0.0f); }
  // AbilityDef.HasAreaOfEffect.
  bool has_area_of_effect() const;
  // AbilityDef.AnyCompOverridesPsyfocusCost.
  bool any_comp_overrides_psyfocus_cost() const;
  // The verb properties, which every vanilla ability has; throws
  // std::logic_error for a def without them (the game logs a config error).
  const VerbProperties& verb() const;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("abilityClass", ability_class);
    b.field("comps", comps);
    b.field("category", category);
    b.field("displayOrder", display_order);
    b.field("statBases", stat_bases);
    b.field("verbProperties", verb_properties);
    b.field("jobDef", job_def);
    b.field("canUseAoeToGetTargets", can_use_aoe_to_get_targets);
    b.field("targetRequired", target_required);
    b.field("targetWorldCell", target_world_cell);
    b.field("aiCanUse", ai_can_use);
    b.field("ai_SearchAOEForTargets", ai_search_aoe_for_targets);
    b.field("ai_IsOffensive", ai_is_offensive);
    b.field("ai_IsIncendiary", ai_is_incendiary);
    b.field("groupAbility", group_ability);
    b.field("level", level);
    b.field("cooldownTicksRange", cooldown_ticks_range);
    b.field("cooldownPerCharge", cooldown_per_charge);
    b.field("hasExternallyHandledCooldown", has_externally_handled_cooldown);
    b.field("charges", charges);
    b.field("groupDef", group_def);
    b.field("overrideGroupCooldown", override_group_cooldown);
    b.field("requiredMemes", required_memes);
    b.field("displayGizmoWhileUndrafted", display_gizmo_while_undrafted);
    b.field("disableGizmoWhileUndrafted", disable_gizmo_while_undrafted);
    b.field("stunTargetWhileCasting", stun_target_while_casting);
    b.field("detectionChanceOverride", detection_chance_override);
    b.field("waitForJobEnd", wait_for_job_end);
    b.field("showWhenDrafted", show_when_drafted);
    b.field("hostile", hostile);
    b.field("casterMustBeCapableOfViolence", caster_must_be_capable_of_violence);
    b.ignore({"gizmoClass", "hotKey", "warmupMote", "warmupEffecter", "emittedFleck", "emissionInterval",
              "warmupMoteSocialSymbol", "warmupStartSound", "warmupSound", "warmupPreEndSound",
              "warmupPreEndSoundSeconds", "moteDrawOffset", "moteOffsetAmountTowardsTarget",
              "useAverageTargetPositionForWarmupEffecter", "showGizmoOnWorldView", "sendLetterOnCooldownComplete",
              "sendMessageOnCooldownComplete", "writeCombatLog", "showPsycastEffects", "showCastingProgressBar",
              "uiOrder", "showOnCharacterCard", "confirmationDialogText", "iconPath"});
  }
};

}  // namespace rwsim
