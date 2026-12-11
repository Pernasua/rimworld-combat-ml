#pragma once

// The smaller def types the simulation reads: skills, work types, life stages,
// traits, genes, terrain, roofs, weather, apparel layers, stuff categories,
// tool capacities and difficulty.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/color.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/core/ranges.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/verb_properties.hpp"

namespace rwsim {

// RimWorld.ChemicalDef. Addiction generation events are outside combat setup.
struct ChemicalDef : Def {
  static constexpr std::string_view kTypeName = "ChemicalDef";
  const HediffDef* addiction_hediff = nullptr;
  const HediffDef* tolerance_hediff = nullptr;
  bool can_binge = true;
  bool can_be_addicted = true;
  bool generate_addiction_genes = true;
  float gene_overdose_chance_factor_resist = 1.0f;
  float gene_overdose_chance_factor_immune = 1.0f;
  float gene_tolerance_buildup_factor_resist = 1.0f;
  float gene_tolerance_buildup_factor_immune = 1.0f;
  float on_generated_addicted_tolerance_chance = 0.0f;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("addictionHediff", addiction_hediff);
    b.field("toleranceHediff", tolerance_hediff);
    b.field("canBinge", can_binge);
    b.field("canBeAddicted", can_be_addicted);
    b.field("generateAddictionGenes", generate_addiction_genes);
    b.field("geneOverdoseChanceFactorResist", gene_overdose_chance_factor_resist);
    b.field("geneOverdoseChanceFactorImmune", gene_overdose_chance_factor_immune);
    b.field("geneToleranceBuildupFactorResist", gene_tolerance_buildup_factor_resist);
    b.field("geneToleranceBuildupFactorImmune", gene_tolerance_buildup_factor_immune);
    b.field("onGeneratedAddictedToleranceChance", on_generated_addicted_tolerance_chance);
    b.ignore({"onGeneratedAddictedEvents"});
  }
};

struct SkillDef : Def {
  static constexpr std::string_view kTypeName = "SkillDef";

  bool usually_defined_in_backstories = true;
  bool pawn_creator_summary_visible = false;
  WorkTags disabling_work_tags = WorkTags::None;
  float list_order = 0.0f;
  bool never_disabled_based_on_work_types = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("usuallyDefinedInBackstories", usually_defined_in_backstories);
    b.field("pawnCreatorSummaryVisible", pawn_creator_summary_visible);
    b.field("disablingWorkTags", disabling_work_tags);
    b.field("listOrder", list_order);
    b.field("neverDisabledBasedOnWorkTypes", never_disabled_based_on_work_types);
    b.ignore({"skillLabel", "generalRules", "lessonInteraction"});
  }
};

// Verse.WorkTypeDef. The work givers (WorkGiverDef.workType links them) are
// not in the pack: the sim gives pawns no work.
struct WorkTypeDef : Def {
  static constexpr std::string_view kTypeName = "WorkTypeDef";

  WorkTags work_tags = WorkTags::None;
  bool visible = true;
  bool visible_only_with_children_in_colony = false;
  int natural_priority = 0;
  bool always_start_active = false;
  bool require_capable_colonist = false;
  std::vector<const SkillDef*> relevant_skills;
  bool disabled_for_slaves = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("workTags", work_tags);
    b.field("visible", visible);
    b.field("visibleOnlyWithChildrenInColony", visible_only_with_children_in_colony);
    b.field("naturalPriority", natural_priority);
    b.field("alwaysStartActive", always_start_active);
    b.field("requireCapableColonist", require_capable_colonist);
    b.field("relevantSkills", relevant_skills);
    b.field("disabledForSlaves", disabled_for_slaves);
    b.ignore({"labelShort", "pawnLabel", "gerundLabel", "verb"});
  }
};

struct LifeStageDef : Def {
  static constexpr std::string_view kTypeName = "LifeStageDef";

  bool visible = true;
  bool reproductive = false;
  bool milkable = false;
  bool shearable = false;
  bool caravan_rideable = false;
  bool always_downed = false;
  bool claimable = false;
  DevelopmentalStage developmental_stage = DevelopmentalStage::Adult;
  std::string worker_class = "LifeStageWorker";
  bool involuntary_sleep_is_negative_event = true;
  const ThinkTreeDef* think_tree_main_override = nullptr;
  const ThinkTreeDef* think_tree_constant_override = nullptr;
  bool can_do_random_mental_breaks = true;
  bool can_sleep_while_held = false;
  bool can_voluntarily_sleep = true;
  bool can_sleep_when_starving = true;
  bool can_initiate_social_interaction = true;
  float equipment_draw_distance_factor = 1.0f;
  float sound_attack_chance = 0.25f;
  std::vector<StatModifier> stat_offsets;
  std::vector<StatModifier> stat_factors;
  float body_size_factor = 1.0f;
  float health_scale_factor = 1.0f;
  float hunger_rate_factor = 1.0f;
  float market_value_factor = 1.0f;
  float food_max_factor = 1.0f;
  float attach_point_scale_factor = 1.0f;
  float melee_damage_factor = 1.0f;
  SimpleCurve involuntary_sleep_mtb_days_from_rest;
  std::optional<float> fall_asleep_max_threshold_override;
  std::optional<float> natural_wake_threshold_override;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("visible", visible);
    b.field("reproductive", reproductive);
    b.field("milkable", milkable);
    b.field("shearable", shearable);
    b.field("caravanRideable", caravan_rideable);
    b.field("alwaysDowned", always_downed);
    b.field("claimable", claimable);
    b.field("developmentalStage", developmental_stage);
    b.type_name("workerClass", worker_class);
    b.field("involuntarySleepIsNegativeEvent", involuntary_sleep_is_negative_event);
    b.field("thinkTreeMainOverride", think_tree_main_override);
    b.field("thinkTreeConstantOverride", think_tree_constant_override);
    b.field("canDoRandomMentalBreaks", can_do_random_mental_breaks);
    b.field("canSleepWhileHeld", can_sleep_while_held);
    b.field("canVoluntarilySleep", can_voluntarily_sleep);
    b.field("canSleepWhenStarving", can_sleep_when_starving);
    b.field("canInitiateSocialInteraction", can_initiate_social_interaction);
    b.field("equipmentDrawDistanceFactor", equipment_draw_distance_factor);
    b.field("soundAttackChance", sound_attack_chance);
    b.field("statOffsets", stat_offsets);
    b.field("statFactors", stat_factors);
    b.field("bodySizeFactor", body_size_factor);
    b.field("healthScaleFactor", health_scale_factor);
    b.field("hungerRateFactor", hunger_rate_factor);
    b.field("marketValueFactor", market_value_factor);
    b.field("foodMaxFactor", food_max_factor);
    b.field("attachPointScaleFactor", attach_point_scale_factor);
    b.field("meleeDamageFactor", melee_damage_factor);
    b.field("involuntarySleepMTBDaysFromRest", involuntary_sleep_mtb_days_from_rest);
    b.field("fallAsleepMaxThresholdOverride", fall_asleep_max_threshold_override);
    b.field("naturalWakeThresholdOverride", natural_wake_threshold_override);
    b.ignore({"adjective", "customMoodTipString", "voxPitch", "voxVolume", "icon",
              "silhouetteGraphicData", "bodyWidth", "bodyDrawOffset", "headSizeFactor", "eyeSizeFactor",
              "sittingOffset", "hairStyleFilter"});
  }
};

// RimWorld.TraitDegreeData: one degree of a trait spectrum.
struct TraitDegreeData {
  std::string label;
  int degree = 0;
  float commonality = 1.0f;
  std::vector<StatModifier> stat_offsets;
  std::vector<StatModifier> stat_factors;
  const ThinkTreeDef* think_tree = nullptr;
  const MentalStateDef* random_mental_state = nullptr;
  SimpleCurve random_mental_state_mtb_days_mood_curve;
  const MentalStateDef* forced_mental_state = nullptr;
  float forced_mental_state_mtb_days = -1.0f;
  std::vector<const MentalStateDef*> disallowed_mental_states;
  // TraitSet.IsThoughtDisallowed.
  std::vector<const ThoughtDef*> disallowed_thoughts;
  std::vector<SkillGain> skill_gains;
  float social_fight_chance_factor = 1.0f;
  float market_value_factor_offset = 0.0f;
  float random_disease_mtb_days = 0.0f;
  float hunger_rate_factor = 1.0f;
  float pain_offset = 0.0f;
  float pain_factor = 1.0f;
  std::string mental_state_giver_class = "TraitMentalStateGiver";
  std::vector<Aptitude> aptitudes;
  std::vector<const AbilityDef*> abilities;
  std::vector<const NeedDef*> enables_needs;
  std::vector<const NeedDef*> disables_needs;

  template <class B>
  void bind(B& b) {
    b.field("label", label);
    b.field("degree", degree);
    b.field("commonality", commonality);
    b.field("statOffsets", stat_offsets);
    b.field("statFactors", stat_factors);
    b.field("thinkTree", think_tree);
    b.field("randomMentalState", random_mental_state);
    b.field("randomMentalStateMtbDaysMoodCurve", random_mental_state_mtb_days_mood_curve);
    b.field("forcedMentalState", forced_mental_state);
    b.field("forcedMentalStateMtbDays", forced_mental_state_mtb_days);
    b.field("disallowedMentalStates", disallowed_mental_states);
    b.field("disallowedThoughts", disallowed_thoughts);
    b.field("skillGains", skill_gains);
    b.field("socialFightChanceFactor", social_fight_chance_factor);
    b.field("marketValueFactorOffset", market_value_factor_offset);
    b.field("randomDiseaseMtbDays", random_disease_mtb_days);
    b.field("hungerRateFactor", hunger_rate_factor);
    b.field("painOffset", pain_offset);
    b.field("painFactor", pain_factor);
    b.type_name("mentalStateGiverClass", mental_state_giver_class);
    b.field("abilities", abilities);
    b.field("aptitudes", aptitudes);
    b.field("enablesNeeds", enables_needs);
    b.field("disablesNeeds", disables_needs);
    b.ignore({"labelMale", "labelFemale", "description", "disallowedThoughtsFromIngestion",
              "extraThoughtsFromIngestion", "disallowedInspirations", "mentalBreakInspirationGainSet",
              "mentalBreakInspirationGainReasonText", "allowedMeditationFocusTypes",
              "disallowedMeditationFocusTypes", "mentalBreakInspirationGainChance", "theOnlyAllowedMentalBreaks",
              "ingestibleModifiers", "renderNodeProperties", "possessions"});
  }
};

struct TraitDef : Def {
  static constexpr std::string_view kTypeName = "TraitDef";

  std::vector<TraitDegreeData> degree_datas;
  std::vector<const TraitDef*> conflicting_traits;
  std::vector<std::string> exclusion_tags;
  std::vector<const SkillDef*> conflicting_passions;
  std::vector<const SkillDef*> forced_passions;
  std::vector<const WorkTypeDef*> required_work_types;
  WorkTags required_work_tags = WorkTags::None;
  std::vector<const WorkTypeDef*> disabled_work_types;
  WorkTags disabled_work_tags = WorkTags::None;
  const FactionDef* disable_hostility_from_faction = nullptr;
  bool can_be_suppressed = true;
  float commonality = 1.0f;
  float commonality_female = -1.0f;
  bool allow_on_hostile_spawn = true;

  // TraitDef.DataAtDegree: the entry for the degree, else the first one (the
  // game logs an error there); null only when the trait has no degrees.
  const TraitDegreeData* data_at_degree(int degree) const {
    for (const TraitDegreeData& data : degree_datas) {
      if (data.degree == degree) return &data;
    }
    return degree_datas.empty() ? nullptr : &degree_datas.front();
  }

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("degreeDatas", degree_datas);
    b.field("conflictingTraits", conflicting_traits);
    b.field("exclusionTags", exclusion_tags);
    b.field("conflictingPassions", conflicting_passions);
    b.field("forcedPassions", forced_passions);
    b.field("requiredWorkTypes", required_work_types);
    b.field("requiredWorkTags", required_work_tags);
    b.field("disabledWorkTypes", disabled_work_types);
    b.field("disabledWorkTags", disabled_work_tags);
    b.field("disableHostilityFromFaction", disable_hostility_from_faction);
    b.field("canBeSuppressed", can_be_suppressed);
    b.field("commonality", commonality);
    b.field("commonalityFemale", commonality_female);
    b.field("allowOnHostileSpawn", allow_on_hostile_spawn);
    b.ignore({"disableHostilityFromAnimalType"});
  }
};

// Verse.GeneticTraitData.
struct GeneticTraitData {
  const TraitDef* def = nullptr;
  int degree = 0;

  template <class B>
  void bind(B& b) {
    b.field("def", def);
    b.field("degree", degree);
  }
};

// Verse.ConditionalStatAffecter: stat changes that apply while the named
// condition class holds. The stats area knows each class by name.
struct ConditionalStatAffecter {
  std::string class_name;
  std::vector<StatModifier> stat_factors;
  std::vector<StatModifier> stat_offsets;

  template <class B>
  void bind(B& b) {
    b.type_name("@Class", class_name);
    b.field("statFactors", stat_factors);
    b.field("statOffsets", stat_offsets);
  }
};

// Verse.GeneCategoryDef: the display category GeneUtility.GenesInOrder sorts by.
struct GeneCategoryDef : Def {
  static constexpr std::string_view kTypeName = "GeneCategoryDef";

  float display_priority_in_xenotype = 0.0f;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("displayPriorityInXenotype", display_priority_in_xenotype);
    b.ignore({"displayPriorityInGenepack"});
  }
};

// Verse.EndogeneCategory.
RWSIM_ENUM(EndogeneCategory, None, Melanin, HairColor, Ears, Nose, Jaw, Hands, Headbone, Head, BodyType, Voice)
// Verse.GeneticBodyType.
RWSIM_ENUM(GeneticBodyType, Fat, Thin, Hulk, Standard)

// Verse.PassionMod.PassionModType.
RWSIM_ENUM(PassionModType, None, AddOneLevel, DropAll)

// Verse.PassionMod.
struct PassionMod {
  const SkillDef* skill = nullptr;
  PassionModType mod_type = PassionModType::None;

  template <class B>
  void bind(B& b) {
    b.field("skill", skill);
    b.field("modType", mod_type);
  }
};

// Verse.TagFilter.
struct TagFilter {
  std::vector<std::string> tags;
  bool whitelist = true;

  template <class B>
  void bind(B& b) {
    b.field("tags", tags);
    b.field("whitelist", whitelist);
  }
};

// Verse.GeneDef, keeping the members that change a pawn's body, stats, mind or
// generation, and the appearance members GeneDef.RandomChosen tests;
// the other appearance, resource gizmo and UI members are ignored.
struct GeneDef : Def {
  static constexpr std::string_view kTypeName = "GeneDef";

  std::string gene_class = "Gene";
  // GeneDef.ResolveReferences makes a missing category Miscellaneous (the
  // pack loader's post-load step).
  const GeneCategoryDef* display_category = nullptr;
  float display_order_in_category = 0.0f;
  // Only the count is read (GeneDef.HasDefinedGraphicProperties).
  std::vector<Json> render_node_properties;
  float resource_loss_per_day = 0.0f;
  std::vector<const AbilityDef*> abilities;
  std::vector<GeneticTraitData> forced_traits;
  std::vector<GeneticTraitData> suppressed_traits;
  std::vector<const NeedDef*> enables_needs;
  std::vector<const NeedDef*> disables_needs;
  WorkTags disabled_work_tags = WorkTags::None;
  bool ignore_darkness = false;
  EndogeneCategory endogene_category = EndogeneCategory::None;
  bool dislikes_sunlight = false;
  float min_age_active = 0.0f;
  float lovin_mtb_factor = 1.0f;
  bool immune_to_tox_gas_exposure = false;
  bool immune_to_vacuum_burns = false;
  bool random_chosen = false;
  std::optional<int> water_cell_cost;
  std::vector<Aptitude> aptitudes;
  std::optional<PassionMod> passion_mod;
  std::vector<StatModifier> stat_offsets;
  std::vector<StatModifier> stat_factors;
  std::vector<ConditionalStatAffecter> conditional_stat_affecters;
  float pain_offset = 0.0f;
  float pain_factor = 1.0f;
  float food_poisoning_chance_factor = 1.0f;
  std::vector<DamageFactor> damage_factors;
  SimpleCurve biological_age_tick_factor_from_age_curve;
  std::vector<const HediffDef*> make_immune_to;
  std::vector<const HediffDef*> hediff_givers_cannot_give;
  const ChemicalDef* chemical = nullptr;
  float addiction_chance_factor = 1.0f;
  float overdose_chance_factor = 1.0f;
  float tolerance_buildup_factor = 1.0f;
  bool sterilize = false;
  std::vector<PawnCapacityModifier> cap_mods;
  bool prevent_permanent_wounds = false;
  bool dont_mind_raw_food = false;
  // The colours are kept as their XML text: only their presence is read.
  std::optional<std::string> hair_color_override;
  std::optional<std::string> skin_color_base;
  std::optional<std::string> skin_color_override;
  std::optional<TagFilter> hair_tag_filter;
  std::optional<TagFilter> beard_tag_filter;
  std::optional<GeneticBodyType> body_type;
  // HeadTypeDef names; head types are not in the pack.
  std::vector<std::string> forced_head_types;
  bool women_can_have_beards = false;
  float social_fight_chance_factor = 1.0f;
  float aggro_mental_break_selection_chance_factor = 1.0f;
  float mental_break_mtb_days = 0.0f;
  // MentalBreakDef name; mental breaks are not in the pack.
  std::string mental_break_def;
  float missing_gene_romance_chance_factor = 1.0f;
  float prison_break_mtb_factor = 1.0f;
  int biostat_cpx = 1;
  int biostat_met = 0;
  int biostat_arc = 0;
  std::vector<std::string> exclusion_tags;
  const GeneDef* prerequisite = nullptr;
  float selection_weight = 1.0f;
  bool can_generate_in_gene_set = true;
  float market_value_factor = 1.0f;
  bool remove_on_redress = false;
  bool pass_on_directly = true;
  float selection_weight_factor_dark_skin = 1.0f;
  float selection_weight_cultist = 1.0f;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("geneClass", gene_class);
    b.field("displayCategory", display_category);
    b.field("displayOrderInCategory", display_order_in_category);
    b.field("renderNodeProperties", render_node_properties);
    b.field("resourceLossPerDay", resource_loss_per_day);
    b.field("abilities", abilities);
    b.field("forcedTraits", forced_traits);
    b.field("suppressedTraits", suppressed_traits);
    b.field("enablesNeeds", enables_needs);
    b.field("disablesNeeds", disables_needs);
    b.field("disabledWorkTags", disabled_work_tags);
    b.field("ignoreDarkness", ignore_darkness);
    b.field("endogeneCategory", endogene_category);
    b.field("dislikesSunlight", dislikes_sunlight);
    b.field("minAgeActive", min_age_active);
    b.field("lovinMTBFactor", lovin_mtb_factor);
    b.field("immuneToToxGasExposure", immune_to_tox_gas_exposure);
    b.field("immuneToVacuumBurns", immune_to_vacuum_burns);
    b.field("randomChosen", random_chosen);
    b.field("waterCellCost", water_cell_cost);
    b.field("aptitudes", aptitudes);
    b.field("passionMod", passion_mod);
    b.field("statOffsets", stat_offsets);
    b.field("statFactors", stat_factors);
    b.field("conditionalStatAffecters", conditional_stat_affecters);
    b.field("painOffset", pain_offset);
    b.field("painFactor", pain_factor);
    b.field("foodPoisoningChanceFactor", food_poisoning_chance_factor);
    b.field("damageFactors", damage_factors);
    b.field("biologicalAgeTickFactorFromAgeCurve", biological_age_tick_factor_from_age_curve);
    b.field("makeImmuneTo", make_immune_to);
    b.field("hediffGiversCannotGive", hediff_givers_cannot_give);
    b.field("chemical", chemical);
    b.field("addictionChanceFactor", addiction_chance_factor);
    b.field("overdoseChanceFactor", overdose_chance_factor);
    b.field("toleranceBuildupFactor", tolerance_buildup_factor);
    b.field("sterilize", sterilize);
    b.field("capMods", cap_mods);
    b.field("preventPermanentWounds", prevent_permanent_wounds);
    b.field("dontMindRawFood", dont_mind_raw_food);
    b.field("hairColorOverride", hair_color_override);
    b.field("skinColorBase", skin_color_base);
    b.field("skinColorOverride", skin_color_override);
    b.field("hairTagFilter", hair_tag_filter);
    b.field("beardTagFilter", beard_tag_filter);
    b.field("bodyType", body_type);
    b.field("forcedHeadTypes", forced_head_types);
    b.field("womenCanHaveBeards", women_can_have_beards);
    b.field("socialFightChanceFactor", social_fight_chance_factor);
    b.field("aggroMentalBreakSelectionChanceFactor", aggro_mental_break_selection_chance_factor);
    b.field("mentalBreakMtbDays", mental_break_mtb_days);
    b.field("mentalBreakDef", mental_break_def);
    b.field("missingGeneRomanceChanceFactor", missing_gene_romance_chance_factor);
    b.field("prisonBreakMTBFactor", prison_break_mtb_factor);
    b.field("biostatCpx", biostat_cpx);
    b.field("biostatMet", biostat_met);
    b.field("biostatArc", biostat_arc);
    b.field("exclusionTags", exclusion_tags);
    b.field("prerequisite", prerequisite);
    b.field("selectionWeight", selection_weight);
    b.field("canGenerateInGeneSet", can_generate_in_gene_set);
    b.field("marketValueFactor", market_value_factor);
    b.field("removeOnRedress", remove_on_redress);
    b.field("passOnDirectly", pass_on_directly);
    b.field("selectionWeightFactorDarkSkin", selection_weight_factor_dark_skin);
    b.field("selectionWeightCultist", selection_weight_cultist);
    b.ignore({"labelShortAdj", "customEffectDescriptions", "iconPath", "iconColor", "neverGrayHair",
              "skinIsHairColor", "tattoosVisible", "fur", "soundCall", "soundDeath", "soundWounded",
              "resourceGizmoType", "resourceLabel", "resourceDescription", "resourceGizmoThresholds",
              "showGizmoOnWorldView", "showGizmoWhenDrafted", "showGizmoOnMultiSelect", "deathHistoryEvent",
              "randomBrightnessFactor", "minMelanin", "forcedHair", "symbolPack"});
  }

  // GeneDef.RandomChosen: a gene with no biostats whose only effect is its
  // look is picked at random among the conflicting ones instead of overriding
  // (Pawn_GeneTracker.CheckForOverrides skips it).
  bool is_random_chosen() const {
    if (random_chosen) return true;
    if (biostat_arc > 0 || biostat_cpx != 0 || biostat_met != 0) return false;
    if (!hair_color_override.has_value() && !skin_color_base.has_value() && !skin_color_override.has_value() &&
        !body_type.has_value() && forced_head_types.empty() && !hair_tag_filter.has_value() &&
        !beard_tag_filter.has_value()) {
      return !render_node_properties.empty();
    }
    return true;
  }
};

// Verse.TerrainDef, with the Verse.BuildableDef members the sim reads first.
struct TerrainDef : Def {
  static constexpr std::string_view kTypeName = "TerrainDef";

  // BuildableDef
  std::vector<StatModifier> stat_bases;
  Traversability passability = Traversability::Standable;
  int path_cost = 0;
  bool path_cost_ignore_repeat = true;
  float fertility = -1.0f;
  std::vector<ThingDefCountClass> cost_list;
  bool force_passable_by_flying_pawns = false;
  // TerrainAffordanceDef name; affordances are not in the pack.
  std::string terrain_affordance_needed;
  // TerrainDef
  TerrainEdgeType edge_type = TerrainEdgeType::Hard;
  int render_precedence = 0;
  std::vector<std::string> affordances;
  bool layerable = false;
  bool take_footprints = false;
  bool natural = false;
  bool take_splashes = false;
  bool avoid_wander = false;
  bool changeable = true;
  const TerrainDef* smoothed_terrain = nullptr;
  bool hold_snow_or_sand = true;
  bool is_paintable = false;
  bool extinguishes_fire = false;
  const TerrainDef* dries_to = nullptr;
  std::vector<std::string> tags;
  const TerrainDef* burned_def = nullptr;
  std::vector<Tool> tools;
  float extra_deterioration_factor = 0.0f;
  float destroy_on_bomb_damage_threshold = -1.0f;
  bool destroy_buildings_on_destroyed = false;
  // The memory a flesh pawn with mood gains standing on the terrain
  // (Pawn_MindState.MindStateTickInterval's 120-tick check).
  const ThoughtDef* traversed_thought = nullptr;
  int extra_drafted_perceived_path_cost = 0;
  int extra_non_drafted_perceived_path_cost = 0;
  bool auto_rebuildable = false;
  TerrainCategoryType category_type = TerrainCategoryType::Misc;
  float melt_snow_radius = 0.0f;
  float heat_per_tick = 0.0f;
  float ignite_radius = 0.0f;
  float ignite_pawns_interval_ticks = 0.0f;
  int burn_damage = 0;
  float burn_interval_ticks = 0.0f;
  bool supports_rock = true;
  float toxic_buildup_factor = 0.0f;
  bool exposes_to_vacuum = false;
  bool can_freeze = false;
  bool dangerous = false;
  bool prevent_craters = false;
  bool can_ever_terraform = true;
  WaterBodyType water_body_type = WaterBodyType::None;
  // TerrainDef.glowRadius and glowColor: glowing terrain registers a GlowLight.
  float glow_radius = 0.0f;
  ColorInt glow_color;
  bool is_foundation = false;
  bool bridge = false;
  bool temporary = false;
  const TerrainDef* flood_terrain = nullptr;
  bool can_be_polluted = true;
  const ThingDef* generated_filth = nullptr;
  FilthSourceFlags filth_acceptance_mask = FilthSourceFlags::Any;

  // TerrainDef.HasTag and the tag getters built on it.
  bool has_tag(std::string_view tag) const {
    for (const std::string& own : tags) {
      if (own == tag) return true;
    }
    return false;
  }
  bool is_water() const { return has_tag("Water"); }
  bool is_river() const { return has_tag("River"); }
  bool is_ocean() const { return has_tag("Ocean"); }
  bool is_ice() const { return has_tag("Ice"); }
  bool is_soil() const { return has_tag("Soil"); }
  bool is_road() const { return has_tag("Road"); }
  bool is_substructure() const { return has_tag("Substructure"); }
  bool is_floor() const { return has_tag("Floor"); }
  bool is_rock() const { return has_tag("NaturalRock"); }
  // TerrainDef.Removable.
  bool removable() const { return layerable; }

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("statBases", stat_bases);
    b.field("passability", passability);
    b.field("pathCost", path_cost);
    b.field("pathCostIgnoreRepeat", path_cost_ignore_repeat);
    b.field("fertility", fertility);
    b.field("costList", cost_list);
    b.field("forcePassableByFlyingPawns", force_passable_by_flying_pawns);
    b.field("terrainAffordanceNeeded", terrain_affordance_needed);
    b.field("edgeType", edge_type);
    b.field("renderPrecedence", render_precedence);
    b.field("affordances", affordances);
    b.field("layerable", layerable);
    b.field("takeFootprints", take_footprints);
    b.field("natural", natural);
    b.field("takeSplashes", take_splashes);
    b.field("avoidWander", avoid_wander);
    b.field("changeable", changeable);
    b.field("smoothedTerrain", smoothed_terrain);
    b.field("holdSnowOrSand", hold_snow_or_sand);
    b.field("isPaintable", is_paintable);
    b.field("extinguishesFire", extinguishes_fire);
    b.field("driesTo", dries_to);
    b.field("tags", tags);
    b.field("burnedDef", burned_def);
    b.field("tools", tools);
    b.field("extraDeteriorationFactor", extra_deterioration_factor);
    b.field("destroyOnBombDamageThreshold", destroy_on_bomb_damage_threshold);
    b.field("destroyBuildingsOnDestroyed", destroy_buildings_on_destroyed);
    b.field("traversedThought", traversed_thought);
    b.field("extraDraftedPerceivedPathCost", extra_drafted_perceived_path_cost);
    b.field("extraNonDraftedPerceivedPathCost", extra_non_drafted_perceived_path_cost);
    b.field("autoRebuildable", auto_rebuildable);
    b.field("categoryType", category_type);
    b.field("meltSnowRadius", melt_snow_radius);
    b.field("heatPerTick", heat_per_tick);
    b.field("igniteRadius", ignite_radius);
    b.field("ignitePawnsIntervalTicks", ignite_pawns_interval_ticks);
    b.field("burnDamage", burn_damage);
    b.field("burnIntervalTicks", burn_interval_ticks);
    b.field("supportsRock", supports_rock);
    b.field("toxicBuildupFactor", toxic_buildup_factor);
    b.field("exposesToVacuum", exposes_to_vacuum);
    b.field("canFreeze", can_freeze);
    b.field("dangerous", dangerous);
    b.field("preventCraters", prevent_craters);
    b.field("canEverTerraform", can_ever_terraform);
    b.field("waterBodyType", water_body_type);
    b.field("glowRadius", glow_radius);
    b.field("glowColor", glow_color);
    b.field("isFoundation", is_foundation);
    b.field("bridge", bridge);
    b.field("temporary", temporary);
    b.field("floodTerrain", flood_terrain);
    b.field("canBePolluted", can_be_polluted);
    b.field("generatedFilth", generated_filth);
    b.field("filthAcceptanceMask", filth_acceptance_mask);
    b.ignore({// BuildableDef
              "costStuffCount", "stuffCategories", "stuffCategorySummary", "costListForDifficulty",
              "drawStyleCategory", "clearBuildingArea", "defaultPlacingRot", "resourcesFractionWhenDeconstructed",
              "blocksAltitudes", "dominantStyleCategory", "forceMoveItemsBeforeConstruction", "isAltar",
              "useStuffTerrainAffordance", "buildingPrerequisites", "discoveryPrerequisites",
              "researchPrerequisites", "minMonolithLevel", "constructionSkillPrerequisite",
              "artisticSkillPrerequisite", "minTechLevelToBuild", "maxTechLevelToBuild",
              "requireInspectedGravEngine", "altitudeLayer", "repairEffect", "constructEffect", "colorPerStuff",
              "canGenerateDefaultDesignator", "ideoBuilding", "specialDisplayRadius", "placeWorkers",
              "designationCategory", "designatorDropdown", "designationHotKey", "uiOrder", "uiIconPath",
              "uiIconPathsStuff", "uiIconOffset", "uiIconColor", "uiIconColorTwo", "uiIconForStackCount",
              // TerrainDef
              "texturePath", "customShader", "customShaderParameters", "waterDepthShader",
              "waterDepthShaderParameters", "scatterType", "gravshipReplacementTerrain", "color", "colorDef",
              "destroyEffect", "destroyEffectWater", "dontRender", "cropIcon",
              "throwFleckChance", "fleckData", "bridgePropsPath", "spaceBridgePropsPath",
              "tempTerrain", "pollutedTexturePath", "pollutionOverlayTexturePath", "pollutionShaderType",
              "pollutionColor", "pollutionOverlayScrollSpeed", "pollutionOverlayScale", "pollutionCloudColor",
              "pollutionTintColor", "spaceEdgeGraphicData"});
  }
};

struct RoofDef : Def {
  static constexpr std::string_view kTypeName = "RoofDef";

  bool is_natural = false;
  bool is_thick_roof = false;
  const ThingDef* collapse_leaving_thing_def = nullptr;
  const ThingDef* filth_leaving = nullptr;
  bool can_collapse = true;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("isNatural", is_natural);
    b.field("isThickRoof", is_thick_roof);
    b.field("collapseLeavingThingDef", collapse_leaving_thing_def);
    b.field("filthLeaving", filth_leaving);
    b.field("canCollapse", can_collapse);
    b.ignore({"soundPunchThrough"});
  }
};

// Verse.PathGridDef: one pathing context's grid. The game builds a PathGrid
// of workerType for each def (Pathing constructor).
struct PathGridDef : Def {
  static constexpr std::string_view kTypeName = "PathGridDef";

  std::string worker_type = "PathGrid";
  bool fence_passable = false;
  bool flying = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("workerType", worker_type);
    b.field("fencePassable", fence_passable);
    b.field("flying", flying);
  }
};

struct WeatherDef : Def {
  static constexpr std::string_view kTypeName = "WeatherDef";

  IntRange duration_range{16000, 160000};
  bool repeatable = false;
  bool is_bad = false;
  bool can_occur_as_random_forced_event = true;
  Favorability favorability = Favorability::Neutral;
  FloatRange temperature_range{-999.0f, 999.0f};
  SimpleCurve commonality_rainfall_factor;
  int transition_ticks_override = 2147483647;
  int min_monolith_level = 0;
  bool can_occur_in_ambient_horror = false;
  float rain_rate = 0.0f;
  float snow_rate = 0.0f;
  float sand_rate = 0.0f;
  float wind_speed_factor = 1.0f;
  float wind_speed_offset = 0.0f;
  float move_speed_multiplier = 1.0f;
  float accuracy_multiplier = 1.0f;
  float max_range_cap = -1.0f;
  float perceive_priority = 0.0f;
  bool do_toxic_buildup = false;
  float max_glow = 1.0f;
  bool prevent_skygaze = false;
  bool prevents_shuttle_launch = false;
  std::string worker_class = "WeatherWorker";

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("durationRange", duration_range);
    b.field("repeatable", repeatable);
    b.field("isBad", is_bad);
    b.field("canOccurAsRandomForcedEvent", can_occur_as_random_forced_event);
    b.field("favorability", favorability);
    b.field("temperatureRange", temperature_range);
    b.field("commonalityRainfallFactor", commonality_rainfall_factor);
    b.field("transitionTicksOverride", transition_ticks_override);
    b.field("minMonolithLevel", min_monolith_level);
    b.field("canOccurInAmbientHorror", can_occur_in_ambient_horror);
    b.field("rainRate", rain_rate);
    b.field("snowRate", snow_rate);
    b.field("sandRate", sand_rate);
    b.field("windSpeedFactor", wind_speed_factor);
    b.field("windSpeedOffset", wind_speed_offset);
    b.field("moveSpeedMultiplier", move_speed_multiplier);
    b.field("accuracyMultiplier", accuracy_multiplier);
    b.field("maxRangeCap", max_range_cap);
    b.field("perceivePriority", perceive_priority);
    b.field("doToxicBuildup", do_toxic_buildup);
    b.field("maxGlow", max_glow);
    b.field("preventSkygaze", prevent_skygaze);
    b.field("preventsShuttleLaunch", prevents_shuttle_launch);
    b.type_name("workerClass", worker_class);
    b.ignore({"letterText", "letterLabel", "letterDef", "weatherThought", "ambientSounds", "eventMakers",
              "overlayClasses", "skyColorsNightMid", "skyColorsNightEdge", "skyColorsDay", "skyColorsDusk"});
  }
};

struct ApparelLayerDef : Def {
  static constexpr std::string_view kTypeName = "ApparelLayerDef";

  int draw_order = 0;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("drawOrder", draw_order);
  }
};

struct StuffCategoryDef : Def {
  static constexpr std::string_view kTypeName = "StuffCategoryDef";

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.ignore({"noun", "destroySoundSmall", "destroySoundMedium", "destroySoundLarge"});
  }
};

struct ToolCapacityDef : Def {
  static constexpr std::string_view kTypeName = "ToolCapacityDef";

  template <class B>
  void bind(B& b) {
    Def::bind(b);
  }
};

struct DifficultyDef : Def {
  static constexpr std::string_view kTypeName = "DifficultyDef";

  bool is_extreme = false;
  bool is_custom = false;
  int difficulty = -1;
  float threat_scale = 1.0f;
  bool allow_big_threats = true;
  bool allow_intro_threats = true;
  bool allow_cave_hives = true;
  bool peaceful_temples = false;
  bool allow_violent_quests = true;
  bool predators_hunt_humanlikes = true;
  bool babies_are_healthy = false;
  bool no_babies_or_children = false;
  float scaria_rot_chance = 0.0f;
  float colonist_mood_offset = 0.0f;
  float trade_price_factor_loss = 0.0f;
  float crop_yield_factor = 1.0f;
  float mine_yield_factor = 1.0f;
  float butcher_yield_factor = 1.0f;
  float fishing_yield_factor = 1.0f;
  float research_speed_factor = 1.0f;
  float disease_interval_factor = 1.0f;
  float enemy_reproduction_rate_factor = 1.0f;
  float player_pawn_infection_chance_factor = 1.0f;
  float manhunter_chance_on_damage_factor = 1.0f;
  float deep_drill_infestation_chance_factor = 1.0f;
  float wastepack_infestation_chance_factor = 1.0f;
  float nomadic_mineable_resources_factor = 1.0f;
  float food_poison_chance_factor = 1.0f;
  float threats_generator_threat_count_factor = 1.0f;
  float maintenance_cost_factor = 1.0f;
  float enemy_death_on_downed_chance_factor = 1.0f;
  float adaptation_growth_rate_factor_over_zero = 1.0f;
  float adaptation_effect_factor = 1.0f;
  float quest_reward_value_factor = 1.0f;
  float raid_loot_points_factor = 1.0f;
  bool allow_traps = true;
  bool allow_turrets = true;
  bool allow_mortars = true;
  bool classic_mortars = false;
  bool allow_extreme_weather_incidents = true;
  bool fixed_wealth_mode = false;
  float low_pop_conversion_boost = 3.0f;
  float min_threat_points_range_ceiling = 70.0f;
  float child_aging_rate = 4.0f;
  float adult_aging_rate = 1.0f;
  bool unwavering_prisoners = true;
  bool child_raiders_allowed = false;
  float anomaly_threats_inactive_fraction = 0.08f;
  float anomaly_threats_active_fraction = 0.3f;
  float study_efficiency_factor = 1.0f;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("isExtreme", is_extreme);
    b.field("isCustom", is_custom);
    b.field("difficulty", difficulty);
    b.field("threatScale", threat_scale);
    b.field("allowBigThreats", allow_big_threats);
    b.field("allowIntroThreats", allow_intro_threats);
    b.field("allowCaveHives", allow_cave_hives);
    b.field("peacefulTemples", peaceful_temples);
    b.field("allowViolentQuests", allow_violent_quests);
    b.field("predatorsHuntHumanlikes", predators_hunt_humanlikes);
    b.field("babiesAreHealthy", babies_are_healthy);
    b.field("noBabiesOrChildren", no_babies_or_children);
    b.field("scariaRotChance", scaria_rot_chance);
    b.field("colonistMoodOffset", colonist_mood_offset);
    b.field("tradePriceFactorLoss", trade_price_factor_loss);
    b.field("cropYieldFactor", crop_yield_factor);
    b.field("mineYieldFactor", mine_yield_factor);
    b.field("butcherYieldFactor", butcher_yield_factor);
    b.field("fishingYieldFactor", fishing_yield_factor);
    b.field("researchSpeedFactor", research_speed_factor);
    b.field("diseaseIntervalFactor", disease_interval_factor);
    b.field("enemyReproductionRateFactor", enemy_reproduction_rate_factor);
    b.field("playerPawnInfectionChanceFactor", player_pawn_infection_chance_factor);
    b.field("manhunterChanceOnDamageFactor", manhunter_chance_on_damage_factor);
    b.field("deepDrillInfestationChanceFactor", deep_drill_infestation_chance_factor);
    b.field("wastepackInfestationChanceFactor", wastepack_infestation_chance_factor);
    b.field("nomadicMineableResourcesFactor", nomadic_mineable_resources_factor);
    b.field("foodPoisonChanceFactor", food_poison_chance_factor);
    b.field("threatsGeneratorThreatCountFactor", threats_generator_threat_count_factor);
    b.field("maintenanceCostFactor", maintenance_cost_factor);
    b.field("enemyDeathOnDownedChanceFactor", enemy_death_on_downed_chance_factor);
    b.field("adaptationGrowthRateFactorOverZero", adaptation_growth_rate_factor_over_zero);
    b.field("adaptationEffectFactor", adaptation_effect_factor);
    b.field("questRewardValueFactor", quest_reward_value_factor);
    b.field("raidLootPointsFactor", raid_loot_points_factor);
    b.field("allowTraps", allow_traps);
    b.field("allowTurrets", allow_turrets);
    b.field("allowMortars", allow_mortars);
    b.field("classicMortars", classic_mortars);
    b.field("allowExtremeWeatherIncidents", allow_extreme_weather_incidents);
    b.field("fixedWealthMode", fixed_wealth_mode);
    b.field("lowPopConversionBoost", low_pop_conversion_boost);
    b.field("minThreatPointsRangeCeiling", min_threat_points_range_ceiling);
    b.field("childAgingRate", child_aging_rate);
    b.field("adultAgingRate", adult_aging_rate);
    b.field("unwaveringPrisoners", unwavering_prisoners);
    b.field("childRaidersAllowed", child_raiders_allowed);
    b.field("anomalyThreatsInactiveFraction", anomaly_threats_inactive_fraction);
    b.field("anomalyThreatsActiveFraction", anomaly_threats_active_fraction);
    b.field("studyEfficiencyFactor", study_efficiency_factor);
    b.ignore({"drawColor"});
  }
};

// Verse.InventoryStockGroupDef: a group of items a colonist keeps in its
// inventory through Pawn_InventoryStockTracker (the Medicine group: herbal,
// industrial or ultratech medicine), one of its things at a count from min to
// max (SetCountForGroup clamps to them).
struct InventoryStockGroupDef : Def {
  static constexpr std::string_view kTypeName = "InventoryStockGroupDef";

  std::vector<const ThingDef*> thing_defs;
  int min = 0;
  int max = 3;
  const ThingDef* default_thing_def = nullptr;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("thingDefs", thing_defs);
    b.field("min", min);
    b.field("max", max);
    b.field("defaultThingDef", default_thing_def);
  }
};

}  // namespace rwsim
