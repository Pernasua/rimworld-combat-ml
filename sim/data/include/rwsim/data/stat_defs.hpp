#pragma once

// Stat definitions: RimWorld.StatDef and the pieces a StatWorker combines.

#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/simple_curve.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def.hpp"

namespace rwsim {

struct StatCategoryDef : Def {
  static constexpr std::string_view kTypeName = "StatCategoryDef";

  int display_order = 0;
  bool display_all_by_default = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("displayOrder", display_order);
    b.field("displayAllByDefault", display_all_by_default);
  }
};

// RimWorld.StatModifier, written <StatName>value</StatName>.
struct StatModifier {
  static constexpr KeyedElement kKeyed{"stat", "value"};

  const StatDef* stat = nullptr;
  float value = 0.0f;

  template <class B>
  void bind(B& b) {
    b.field("stat", stat);
    b.field("value", value);
  }
};

// RimWorld.StatModifierQuality: one value per quality category.
struct StatModifierQuality {
  const StatDef* stat = nullptr;
  float awful = 0.0f;
  float poor = 0.0f;
  float normal = 0.0f;
  float good = 0.0f;
  float excellent = 0.0f;
  float masterwork = 0.0f;
  float legendary = 0.0f;

  // StatModifierQuality.GetValue.
  float value(QualityCategory quality) const {
    switch (quality) {
      case QualityCategory::Awful: return awful;
      case QualityCategory::Poor: return poor;
      case QualityCategory::Normal: return normal;
      case QualityCategory::Good: return good;
      case QualityCategory::Excellent: return excellent;
      case QualityCategory::Masterwork: return masterwork;
      case QualityCategory::Legendary: return legendary;
    }
    return normal;
  }

  template <class B>
  void bind(B& b) {
    b.field("stat", stat);
    b.field("awful", awful);
    b.field("poor", poor);
    b.field("normal", normal);
    b.field("good", good);
    b.field("excellent", excellent);
    b.field("masterwork", masterwork);
    b.field("legendary", legendary);
  }
};

// Verse.StatModifierBySeverity.
struct StatModifierBySeverity {
  const StatDef* stat = nullptr;
  SimpleCurve value_by_severity;

  template <class B>
  void bind(B& b) {
    b.field("stat", stat);
    b.field("valueBySeverity", value_by_severity);
  }
};

// RimWorld.SkillNeed and the subclasses StatDef uses for skill factors and offsets.
struct SkillNeed : PolyBase {
  static constexpr std::string_view kClassName = "SkillNeed";
  using PolyRoot = SkillNeed;

  const SkillDef* skill = nullptr;
  bool required = true;

  template <class B>
  void bind(B& b) {
    b.field("skill", skill);
    b.field("required", required);
  }
};

// RimWorld.Aptitude, loaded by LoadDataFromXmlCustom: <Social>-12</Social> names
// the skill and gives the level added to it.
struct Aptitude {
  static constexpr KeyedElement kKeyed{"skill", "level"};

  const SkillDef* skill = nullptr;
  int level = 0;

  template <class B>
  void bind(B& b) {
    b.field("skill", skill);
    b.field("level", level);
  }
};

struct SkillNeed_BaseBonus final : SkillNeed {
  static constexpr std::string_view kClassName = "SkillNeed_BaseBonus";

  float base_value = 0.5f;
  float bonus_per_level = 0.05f;

  template <class B>
  void bind(B& b) {
    SkillNeed::bind(b);
    b.field("baseValue", base_value);
    b.field("bonusPerLevel", bonus_per_level);
  }
};

struct SkillNeed_Direct final : SkillNeed {
  static constexpr std::string_view kClassName = "SkillNeed_Direct";

  std::vector<float> values_per_level;

  template <class B>
  void bind(B& b) {
    SkillNeed::bind(b);
    b.field("valuesPerLevel", values_per_level);
  }
};

template <>
struct PolyClasses<SkillNeed> {
  using type = TypeList<SkillNeed, SkillNeed_BaseBonus, SkillNeed_Direct>;
};

// RimWorld.StatPart and the subclasses the stats area implements, in the
// fields the game declares. StatDef.PostLoad orders a def's parts by priority,
// highest first, keeping XML order among equals (data_pack.cpp).
struct StatPart : PolyBase {
  static constexpr std::string_view kClassName = "StatPart";
  using PolyRoot = StatPart;

  float priority = 0.0f;

  template <class B>
  void bind(B& b) {
    b.field("priority", priority);
  }
};

struct StatPart_Quality : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Quality";

  bool apply_to_negative_values = false;
  float factor_awful = 1.0f;
  float factor_poor = 1.0f;
  float factor_normal = 1.0f;
  float factor_good = 1.0f;
  float factor_excellent = 1.0f;
  float factor_masterwork = 1.0f;
  float factor_legendary = 1.0f;
  float max_gain_awful = 9999999.0f;
  float max_gain_poor = 9999999.0f;
  float max_gain_normal = 9999999.0f;
  float max_gain_good = 9999999.0f;
  float max_gain_excellent = 9999999.0f;
  float max_gain_masterwork = 9999999.0f;
  float max_gain_legendary = 9999999.0f;

  // StatPart_Quality.QualityMultiplier.
  float factor(QualityCategory quality) const {
    switch (quality) {
      case QualityCategory::Awful: return factor_awful;
      case QualityCategory::Poor: return factor_poor;
      case QualityCategory::Normal: return factor_normal;
      case QualityCategory::Good: return factor_good;
      case QualityCategory::Excellent: return factor_excellent;
      case QualityCategory::Masterwork: return factor_masterwork;
      case QualityCategory::Legendary: return factor_legendary;
    }
    return factor_normal;
  }
  // StatPart_Quality.MaxGain.
  float max_gain(QualityCategory quality) const {
    switch (quality) {
      case QualityCategory::Awful: return max_gain_awful;
      case QualityCategory::Poor: return max_gain_poor;
      case QualityCategory::Normal: return max_gain_normal;
      case QualityCategory::Good: return max_gain_good;
      case QualityCategory::Excellent: return max_gain_excellent;
      case QualityCategory::Masterwork: return max_gain_masterwork;
      case QualityCategory::Legendary: return max_gain_legendary;
    }
    return max_gain_normal;
  }

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("applyToNegativeValues", apply_to_negative_values);
    b.field("factorAwful", factor_awful);
    b.field("factorPoor", factor_poor);
    b.field("factorNormal", factor_normal);
    b.field("factorGood", factor_good);
    b.field("factorExcellent", factor_excellent);
    b.field("factorMasterwork", factor_masterwork);
    b.field("factorLegendary", factor_legendary);
    b.field("maxGainAwful", max_gain_awful);
    b.field("maxGainPoor", max_gain_poor);
    b.field("maxGainNormal", max_gain_normal);
    b.field("maxGainGood", max_gain_good);
    b.field("maxGainExcellent", max_gain_excellent);
    b.field("maxGainMasterwork", max_gain_masterwork);
    b.field("maxGainLegendary", max_gain_legendary);
  }
};

struct StatPart_Stuff : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Stuff";

  const StatDef* stuff_power_stat = nullptr;
  const StatDef* multiplier_stat = nullptr;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("stuffPowerStat", stuff_power_stat);
    b.field("multiplierStat", multiplier_stat);
  }
};

struct StatPart_Age : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Age";

  SimpleCurve curve;
  bool use_biological_years = false;
  bool humanlike_only = false;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("curve", curve);
    b.field("useBiologicalYears", use_biological_years);
    b.field("humanlikeOnly", humanlike_only);
  }
};

// StatPart_Slave: the factor on a slave's value.
struct StatPart_Slave final : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Slave";

  float factor = 0.75f;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("factor", factor);
  }
};

// StatPart_OverseerStatOffset: the overseer's stat added to a mech's value
// (its label names it in the explanation).
struct StatPart_OverseerStatOffset final : StatPart {
  static constexpr std::string_view kClassName = "StatPart_OverseerStatOffset";

  const StatDef* stat = nullptr;
  std::string label;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("stat", stat);
    b.field("label", label);
  }
};

struct StatPart_Glow : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Glow";

  bool pawn_only = false;
  bool humanlike_only = false;
  SimpleCurve factor_from_glow_curve;
  bool ignore_if_prefers_darkness = false;
  bool ignore_if_incapable_of_sight = false;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("pawnOnly", pawn_only);
    b.field("humanlikeOnly", humanlike_only);
    b.field("factorFromGlowCurve", factor_from_glow_curve);
    b.field("ignoreIfPrefersDarkness", ignore_if_prefers_darkness);
    b.field("ignoreIfIncapableOfSight", ignore_if_incapable_of_sight);
  }
};

struct StatPart_RevenantSpeed : StatPart {
  static constexpr std::string_view kClassName = "StatPart_RevenantSpeed";
};

struct StatPart_TerrainMoveSpeed : StatPart {
  static constexpr std::string_view kClassName = "StatPart_TerrainMoveSpeed";
};

struct StatPart_ShamblerCrawling : StatPart {
  static constexpr std::string_view kClassName = "StatPart_ShamblerCrawling";

  float factor = 0.0f;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("factor", factor);
  }
};

// RimWorld.StatPart_Pain: a pawn's value times 1 + its pain total times the
// factor (PsychicEntropyRecoveryRate).
struct StatPart_Pain : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Pain";

  float factor = 1.0f;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("factor", factor);
  }
};

struct StatPart_Deathresting : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Deathresting";

  float factor = 0.0f;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("factor", factor);
  }
};

struct StatPart_BodySize : StatPart {
  static constexpr std::string_view kClassName = "StatPart_BodySize";
};

struct StatPart_NaturalNotMissingBodyPartsCoverage : StatPart {
  static constexpr std::string_view kClassName = "StatPart_NaturalNotMissingBodyPartsCoverage";
};

struct StatPart_GearAndInventoryMass : StatPart {
  static constexpr std::string_view kClassName = "StatPart_GearAndInventoryMass";
};

struct StatPart_UnfinishedThingIngredientsMass : StatPart {
  static constexpr std::string_view kClassName = "StatPart_UnfinishedThingIngredientsMass";
};

struct StatPart_AddedBodyPartsMass : StatPart {
  static constexpr std::string_view kClassName = "StatPart_AddedBodyPartsMass";
};

struct StatPart_GearStatOffset : StatPart {
  static constexpr std::string_view kClassName = "StatPart_GearStatOffset";

  const StatDef* apparel_stat = nullptr;
  bool subtract = false;
  bool include_weapon = false;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("apparelStat", apparel_stat);
    b.field("subtract", subtract);
    b.field("includeWeapon", include_weapon);
  }
};

struct StatPart_GearStatFactor : StatPart {
  static constexpr std::string_view kClassName = "StatPart_GearStatFactor";

  const StatDef* apparel_stat = nullptr;
  bool include_weapon = false;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("apparelStat", apparel_stat);
    b.field("includeWeapon", include_weapon);
  }
};

struct StatPart_SightPsychicSensitivityOffset : StatPart {
  static constexpr std::string_view kClassName = "StatPart_SightPsychicSensitivityOffset";

  float starts_at = 0.5f;
  float min_bonus = 0.0f;
  float max_bonus = 0.5f;
  float ends_at = 0.0f;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("startsAt", starts_at);
    b.field("minBonus", min_bonus);
    b.field("maxBonus", max_bonus);
    b.field("endsAt", ends_at);
  }
};

struct StatPart_BlindPsychicSensitivityOffset : StatPart {
  static constexpr std::string_view kClassName = "StatPart_BlindPsychicSensitivityOffset";
};

// The market value parts that only read a thing.
struct StatPart_WornByCorpse : StatPart {
  static constexpr std::string_view kClassName = "StatPart_WornByCorpse";
};

struct StatPart_IsCorpseFresh : StatPart {
  static constexpr std::string_view kClassName = "StatPart_IsCorpseFresh";
};

struct StatPart_WeaponTraitsMarketValueOffset : StatPart {
  static constexpr std::string_view kClassName = "StatPart_WeaponTraitsMarketValueOffset";
};

struct StatPart_Biocoded : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Biocoded";
};

struct StatPart_ReloadMarketValue : StatPart {
  static constexpr std::string_view kClassName = "StatPart_ReloadMarketValue";
};

struct StatPart_Genes : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Genes";
};

// StatPart_Health is a StatPart_Curve, whose curve field it inherits.
struct StatPart_Health : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Health";

  SimpleCurve curve;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("curve", curve);
  }
};

// Combat Extended's stat parts (CE 1.6.7.4.0,
// Source/CombatExtended/CombatExtended/StatParts), each with the C# fields
// the XML sets, in declaration order with their defaults.

// CombatExtended.StatPart_Attachments: a WeaponPlatform's attachment links.
struct StatPart_Attachments : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Attachments";
};

// CombatExtended.Bipod_Recoil_StatPart and Bipod_Sway_StatPart: a weapon's
// BipodComp, set up or not.
struct Bipod_Recoil_StatPart : StatPart {
  static constexpr std::string_view kClassName = "Bipod_Recoil_StatPart";
};

struct Bipod_Sway_StatPart : StatPart {
  static constexpr std::string_view kClassName = "Bipod_Sway_StatPart";
};

// CombatExtended.StatPart_StatSelect: a pawn's stat against its worn
// apparel's, its weapon's and its added parts' (StatPart_StatMaxima keeps the
// higher, StatPart_StatMinima the lower).
struct StatPart_StatSelect : StatPart {
  bool include_weapons = false;
  const StatDef* weapon_stat = nullptr;
  const StatDef* apparel_stat = nullptr;
  bool sum_apparels_stat = false;
  const StatDef* implant_stat = nullptr;
  bool sum_implants_stat = true;

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("includeWeapons", include_weapons);
    b.field("weaponStat", weapon_stat);
    b.field("apparelStat", apparel_stat);
    b.field("sumApparelsStat", sum_apparels_stat);
    b.field("implantStat", implant_stat);
    b.field("sumImplantsStat", sum_implants_stat);
  }
};

struct StatPart_StatMaxima : StatPart_StatSelect {
  static constexpr std::string_view kClassName = "StatPart_StatMaxima";
};

struct StatPart_StatMinima : StatPart_StatSelect {
  static constexpr std::string_view kClassName = "StatPart_StatMinima";
};

// CombatExtended.StatPart_QualityConditional: StatPart_Quality's factors and
// maximum gains, skipped for a def whose QualityConditionalModExt says so.
struct StatPart_QualityConditional final : StatPart {
  static constexpr std::string_view kClassName = "StatPart_QualityConditional";

  bool apply_to_negative_values = false;
  float factor_awful = 1.0f;
  float factor_poor = 1.0f;
  float factor_normal = 1.0f;
  float factor_good = 1.0f;
  float factor_excellent = 1.0f;
  float factor_masterwork = 1.0f;
  float factor_legendary = 1.0f;
  float max_gain_awful = 9999999.0f;
  float max_gain_poor = 9999999.0f;
  float max_gain_normal = 9999999.0f;
  float max_gain_good = 9999999.0f;
  float max_gain_excellent = 9999999.0f;
  float max_gain_masterwork = 9999999.0f;
  float max_gain_legendary = 9999999.0f;

  // StatPart_QualityConditional.QualityMultiplier.
  float factor(QualityCategory quality) const {
    switch (quality) {
      case QualityCategory::Awful: return factor_awful;
      case QualityCategory::Poor: return factor_poor;
      case QualityCategory::Normal: return factor_normal;
      case QualityCategory::Good: return factor_good;
      case QualityCategory::Excellent: return factor_excellent;
      case QualityCategory::Masterwork: return factor_masterwork;
      case QualityCategory::Legendary: return factor_legendary;
    }
    return factor_normal;
  }
  // StatPart_QualityConditional.MaxGain.
  float max_gain(QualityCategory quality) const {
    switch (quality) {
      case QualityCategory::Awful: return max_gain_awful;
      case QualityCategory::Poor: return max_gain_poor;
      case QualityCategory::Normal: return max_gain_normal;
      case QualityCategory::Good: return max_gain_good;
      case QualityCategory::Excellent: return max_gain_excellent;
      case QualityCategory::Masterwork: return max_gain_masterwork;
      case QualityCategory::Legendary: return max_gain_legendary;
    }
    return max_gain_normal;
  }

  template <class B>
  void bind(B& b) {
    StatPart::bind(b);
    b.field("applyToNegativeValues", apply_to_negative_values);
    b.field("factorAwful", factor_awful);
    b.field("factorPoor", factor_poor);
    b.field("factorNormal", factor_normal);
    b.field("factorGood", factor_good);
    b.field("factorExcellent", factor_excellent);
    b.field("factorMasterwork", factor_masterwork);
    b.field("factorLegendary", factor_legendary);
    b.field("maxGainAwful", max_gain_awful);
    b.field("maxGainPoor", max_gain_poor);
    b.field("maxGainNormal", max_gain_normal);
    b.field("maxGainGood", max_gain_good);
    b.field("maxGainExcellent", max_gain_excellent);
    b.field("maxGainMasterwork", max_gain_masterwork);
    b.field("maxGainLegendary", max_gain_legendary);
  }
};

// CombatExtended.StatPart_NaturalArmorDurability: a natural armor rating worn
// down with its CompArmorDurability.
struct StatPart_NaturalArmorDurability final : StatPart {
  static constexpr std::string_view kClassName = "StatPart_NaturalArmorDurability";
};

// CombatExtended.StatPart_NonHumanParry: an animal's parry chance raised by
// the body parts its tools are linked to.
struct StatPart_NonHumanParry final : StatPart {
  static constexpr std::string_view kClassName = "StatPart_NonHumanParry";
};

// CombatExtended.StatPart_Bulk: the melee hit chance lowered by the bulk a
// pawn carries.
struct StatPart_Bulk final : StatPart {
  static constexpr std::string_view kClassName = "StatPart_Bulk";
};

template <>
struct PolyClasses<StatPart> {
  using type =
      TypeList<StatPart, StatPart_Quality, StatPart_Stuff, StatPart_Age, StatPart_Glow, StatPart_RevenantSpeed,
               StatPart_TerrainMoveSpeed, StatPart_ShamblerCrawling, StatPart_Deathresting, StatPart_BodySize,
               StatPart_NaturalNotMissingBodyPartsCoverage, StatPart_GearAndInventoryMass,
               StatPart_UnfinishedThingIngredientsMass, StatPart_AddedBodyPartsMass, StatPart_GearStatOffset,
               StatPart_GearStatFactor, StatPart_SightPsychicSensitivityOffset,
               StatPart_BlindPsychicSensitivityOffset, StatPart_WornByCorpse, StatPart_IsCorpseFresh,
               StatPart_WeaponTraitsMarketValueOffset, StatPart_Biocoded, StatPart_ReloadMarketValue, StatPart_Genes,
               StatPart_Health, StatPart_Pain, StatPart_Slave, StatPart_OverseerStatOffset,
               // Combat Extended's.
               StatPart_QualityConditional, StatPart_NaturalArmorDurability, StatPart_NonHumanParry,
               StatPart_Bulk, StatPart_Attachments, Bipod_Recoil_StatPart, Bipod_Sway_StatPart,
               StatPart_StatMaxima, StatPart_StatMinima>;
};

struct PawnCapacityFactor {
  const PawnCapacityDef* capacity = nullptr;
  float weight = 1.0f;
  float max = 9999.0f;
  bool use_reciprocal = false;
  float allowed_defect = 0.0f;

  template <class B>
  void bind(B& b) {
    b.field("capacity", capacity);
    b.field("weight", weight);
    b.field("max", max);
    b.field("useReciprocal", use_reciprocal);
    b.field("allowedDefect", allowed_defect);
  }
};

struct PawnCapacityOffset {
  const PawnCapacityDef* capacity = nullptr;
  float scale = 1.0f;
  float max = 9999.0f;

  template <class B>
  void bind(B& b) {
    b.field("capacity", capacity);
    b.field("scale", scale);
    b.field("max", max);
  }
};

struct StatDef : Def {
  static constexpr std::string_view kTypeName = "StatDef";

  const StatCategoryDef* category = nullptr;
  std::string worker_class = "StatWorker";
  bool never_disabled = false;
  bool finalize_equipped_stat_offset = true;
  float default_base_value = 1.0f;
  std::vector<Poly<SkillNeed>> skill_need_offsets;
  float no_skill_offset = 0.0f;
  std::vector<PawnCapacityOffset> capacity_offsets;
  std::vector<const StatDef*> stat_factors;
  bool apply_factors_if_negative = true;
  std::vector<Poly<SkillNeed>> skill_need_factors;
  float no_skill_factor = 1.0f;
  std::vector<PawnCapacityFactor> capacity_factors;
  SimpleCurve post_process_curve;
  std::vector<const StatDef*> post_process_stat_factors;
  float min_value = -9999999.0f;
  float max_value = 9999999.0f;
  float value_if_missing = 0.0f;
  bool round_value = false;
  float round_to_five_over = 3.40282347e+38f;
  bool cacheable = false;
  const SkillDef* disable_if_skill_disabled = nullptr;
  std::vector<Poly<StatPart>> parts;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("category", category);
    b.type_name("workerClass", worker_class);
    b.field("neverDisabled", never_disabled);
    b.field("finalizeEquippedStatOffset", finalize_equipped_stat_offset);
    b.field("defaultBaseValue", default_base_value);
    b.field("skillNeedOffsets", skill_need_offsets);
    b.field("noSkillOffset", no_skill_offset);
    b.field("capacityOffsets", capacity_offsets);
    b.field("statFactors", stat_factors);
    b.field("applyFactorsIfNegative", apply_factors_if_negative);
    b.field("skillNeedFactors", skill_need_factors);
    b.field("noSkillFactor", no_skill_factor);
    b.field("capacityFactors", capacity_factors);
    b.field("postProcessCurve", post_process_curve);
    b.field("postProcessStatFactors", post_process_stat_factors);
    b.field("minValue", min_value);
    b.field("maxValue", max_value);
    b.field("valueIfMissing", value_if_missing);
    b.field("roundValue", round_value);
    b.field("roundToFiveOver", round_to_five_over);
    b.field("cacheable", cacheable);
    b.field("disableIfSkillDisabled", disable_if_skill_disabled);
    b.field("parts", parts);
    b.ignore({"labelForFullStatList", "forInformationOnly", "offsetLabel", "hideAtValue", "alwaysHide",
              "showNonAbstract", "showIfUndefined", "showOnPawns", "showOnHumanlikes", "showOnNonWildManHumanlikes",
              "showOnAnimals", "showOnMechanoids", "showOnNonWorkTables", "showOnEntities", "showOnDrones",
              "showOnNonPowerPlants", "showOnDefaultValue", "showOnUnhaulables", "showOnUntradeables",
              "showIfModsLoaded", "showIfModsLoadedAny", "showIfHediffsPresent", "showZeroBaseValue",
              "showOnSlavesOnly", "showOnPlayerMechanoids", "showDevelopmentalStageFilter", "hideInClassicMode",
              "showOnPawnKind", "overridesHideStats", "displayPriorityInCategory", "toStringNumberSense",
              "toStringStyle", "toStringStyleUnfinalized", "formatString", "formatStringUnfinalized",
              "statFactorsExplanationHeader", "minifiedThingInherits", "supressDisabledError",
              "displayMaxWhenAboveOrEqual", "scenarioRandomizable"});
  }
};

}  // namespace rwsim
