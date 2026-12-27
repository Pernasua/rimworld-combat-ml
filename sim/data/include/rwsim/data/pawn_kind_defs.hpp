#pragma once

// Pawn kind definitions: Verse.PawnKindDef with the generation helpers it
// nests, RimWorld.BackstoryDef, RimWorld.XenotypeDef and the xenotype sets
// kinds and factions share.

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/thing_defs.hpp"

namespace rwsim {

// RimWorld.BackstoryCategoryFilter.
struct BackstoryCategoryFilter {
  std::vector<std::string> categories;
  std::vector<std::string> exclude;
  std::vector<std::string> categories_childhood;
  std::vector<std::string> exclude_childhood;
  std::vector<std::string> categories_adulthood;
  std::vector<std::string> exclude_adulthood;
  float commonality = 1.0f;

  template <class B>
  void bind(B& b) {
    b.field("categories", categories);
    b.field("exclude", exclude);
    b.field("categoriesChildhood", categories_childhood);
    b.field("excludeChildhood", exclude_childhood);
    b.field("categoriesAdulthood", categories_adulthood);
    b.field("excludeAdulthood", exclude_adulthood);
    b.field("commonality", commonality);
  }
};

// Verse.TraitRequirement, written <TraitName>degree</TraitName> or <li>TraitName</li>.
struct TraitRequirement {
  static constexpr KeyedElement kKeyed{"def", "degree", true};

  const TraitDef* def = nullptr;
  std::optional<int> degree;

  template <class B>
  void bind(B& b) {
    b.field("def", def);
    b.field("degree", degree);
  }
};

// Verse.SkillRange.
struct SkillRange {
  const SkillDef* skill = nullptr;
  IntRange range = IntRange::one();

  template <class B>
  void bind(B& b) {
    b.field("skill", skill);
    b.field("range", range);
  }
};

// Verse.StartingHediff.
struct StartingHediff {
  const HediffDef* def = nullptr;
  std::optional<float> severity;
  std::optional<float> chance;
  std::optional<IntRange> duration_ticks_range;

  template <class B>
  void bind(B& b) {
    b.field("def", def);
    b.field("severity", severity);
    b.field("chance", chance);
    b.field("durationTicksRange", duration_ticks_range);
  }
};

// Verse.MissingPart: a part a generated pawn of the kind lacks
// (PawnGenerator.GenerateInitialHediffs), with the injury its missing-part
// hediff names as the cause.
struct MissingPart {
  const BodyPartDef* body_part = nullptr;
  const HediffDef* injury = nullptr;
  std::optional<float> chance;

  template <class B>
  void bind(B& b) {
    b.field("bodyPart", body_part);
    b.field("injury", injury);
    b.field("chance", chance);
  }
};

// Verse.MiscDamage: damage a generated pawn already carries.
struct MiscDamage {
  const DamageDef* damage = nullptr;
  std::vector<const BodyPartGroupDef*> groups;
  std::optional<float> chance;

  template <class B>
  void bind(B& b) {
    b.field("damage", damage);
    b.field("groups", groups);
    b.field("chance", chance);
  }
};

// Verse.PawnInventoryOption: a tree of optional inventory items.
struct PawnInventoryOption {
  const ThingDef* thing_def = nullptr;
  IntRange count_range = IntRange::one();
  float choice_chance = 1.0f;
  float skip_chance = 0.0f;
  std::vector<PawnInventoryOption> sub_options_take_all;
  std::vector<PawnInventoryOption> sub_options_choose_one;

  template <class B>
  void bind(B& b) {
    b.field("thingDef", thing_def);
    b.field("countRange", count_range);
    b.field("choiceChance", choice_chance);
    b.field("skipChance", skip_chance);
    b.field("subOptionsTakeAll", sub_options_take_all);
    b.field("subOptionsChooseOne", sub_options_choose_one);
  }
};

// Verse.SpecificApparelRequirement. Style and color selection are visual; the
// item, stuff, tag, and quality constraints affect a generated combat loadout.
struct SpecificApparelRequirement {
  struct TagChance {
    std::string tag;
    float chance = 0.0f;

    template <class B>
    void bind(B& b) {
      b.field("tag", tag);
      b.field("chance", chance);
    }
  };

  const BodyPartGroupDef* body_part_group = nullptr;
  const ApparelLayerDef* apparel_layer = nullptr;
  const ThingDef* apparel_def = nullptr;
  std::string required_tag;
  std::vector<TagChance> alternate_tag_choices;
  const ThingDef* stuff = nullptr;
  bool biocode = false;
  std::optional<QualityCategory> quality;
  bool ignore_naked = false;

  template <class B>
  void bind(B& b) {
    b.field("bodyPartGroup", body_part_group);
    b.field("apparelLayer", apparel_layer);
    b.field("apparelDef", apparel_def);
    b.field("requiredTag", required_tag);
    b.field("alternateTagChoices", alternate_tag_choices);
    b.field("stuff", stuff);
    b.field("biocode", biocode);
    b.field("quality", quality);
    b.field("ignoreNaked", ignore_naked);
    b.ignore({"styleDef", "color", "colorGenerator", "locked", "useRandomStyleDef"});
  }
};

// RimWorld.XenotypeChance, written <XenotypeName>chance</XenotypeName>.
struct XenotypeChance {
  static constexpr KeyedElement kKeyed{"xenotype", "chance", true};

  const XenotypeDef* xenotype = nullptr;
  float chance = 0.0f;

  template <class B>
  void bind(B& b) {
    b.field("xenotype", xenotype);
    b.field("chance", chance);
  }
};

// XenotypeDef lives here rather than with the other small defs because
// XenotypeSet::baseliner_chance needs its complete type.
struct XenotypeDef : Def {
  static constexpr std::string_view kTypeName = "XenotypeDef";

  std::vector<const GeneDef*> genes;
  bool inheritable = false;
  float combat_power_factor = 1.0f;
  bool can_generate_as_combatant = true;
  float factionless_generation_weight = 1.0f;
  float chance_to_use_name_maker = 0.0f;
  // WeaponClassDef names; weapon classes are not in the pack.
  std::vector<std::string> forbidden_weapon_classes;
  float generate_with_xenogerm_replicating_hediff_chance = 0.0f;
  FloatRange xenogerm_replicating_duration_left_days_range = FloatRange::zero();
  std::vector<XenotypeChance> double_xenotype_chances;
  float display_priority = 0.0f;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("genes", genes);
    b.field("inheritable", inheritable);
    b.field("combatPowerFactor", combat_power_factor);
    b.field("canGenerateAsCombatant", can_generate_as_combatant);
    b.field("factionlessGenerationWeight", factionless_generation_weight);
    b.field("chanceToUseNameMaker", chance_to_use_name_maker);
    b.field("forbiddenWeaponClasses", forbidden_weapon_classes);
    b.field("generateWithXenogermReplicatingHediffChance", generate_with_xenogerm_replicating_hediff_chance);
    b.field("xenogermReplicatingDurationLeftDaysRange", xenogerm_replicating_duration_left_days_range);
    b.field("doubleXenotypeChances", double_xenotype_chances);
    b.field("displayPriority", display_priority);
    b.ignore({"iconPath", "descriptionShort", "nameMaker", "nameMakerFemale", "soundDefOnImplant"});
  }
};

// RimWorld.XenotypeSet.
struct XenotypeSet {
  std::vector<XenotypeChance> xenotype_chances;

  // XenotypeSet.BaselinerChance: what the listed xenotypes leave over. The
  // Baseliner def itself is excluded by name because the set does not resolve it.
  float baseliner_chance() const {
    if (xenotype_chances.empty()) return 1.0f;
    float sum = 0.0f;
    for (const XenotypeChance& entry : xenotype_chances) {
      if (entry.xenotype == nullptr || entry.xenotype->def_name != "Baseliner") sum += entry.chance;
    }
    return 1.0f - sum;
  }

  template <class B>
  void bind(B& b) {
    b.field("xenotypeChances", xenotype_chances);
  }
};

// RimWorld.SkillGain, written <SkillName>amount</SkillName>.
struct SkillGain {
  static constexpr KeyedElement kKeyed{"skill", "amount", true};

  const SkillDef* skill = nullptr;
  int amount = 0;

  template <class B>
  void bind(B& b) {
    b.field("skill", skill);
    b.field("amount", amount);
  }
};

// RimWorld.BackstoryTrait, written <TraitName>degree</TraitName>.
struct BackstoryTrait {
  static constexpr KeyedElement kKeyed{"def", "degree", true};

  const TraitDef* def = nullptr;
  int degree = 0;

  template <class B>
  void bind(B& b) {
    b.field("def", def);
    b.field("degree", degree);
  }
};

struct BackstoryDef : Def {
  static constexpr std::string_view kTypeName = "BackstoryDef";

  BackstorySlot slot = BackstorySlot::Childhood;
  std::vector<SkillGain> skill_gains;
  WorkTags work_disables = WorkTags::None;
  WorkTags required_work_tags = WorkTags::None;
  std::vector<std::string> spawn_categories;
  std::vector<BackstoryTrait> forced_traits;
  std::vector<BackstoryTrait> disallowed_traits;
  bool shuffleable = true;
  bool requires_spawn_category = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("slot", slot);
    b.field("skillGains", skill_gains);
    b.field("workDisables", work_disables);
    b.field("requiredWorkTags", required_work_tags);
    b.field("spawnCategories", spawn_categories);
    b.field("forcedTraits", forced_traits);
    b.field("disallowedTraits", disallowed_traits);
    b.field("shuffleable", shuffleable);
    b.field("requiresSpawnCategory", requires_spawn_category);
    b.ignore({"baseDesc", "identifier", "title", "titleFemale", "titleShort", "titleShortFemale", "bodyTypeGlobal",
              "bodyTypeFemale", "bodyTypeMale", "nameMaker", "possessions"});
  }
};

// RimWorld.MutantDef. Turning a pawn can replace its jobs, tools and abilities
// without changing its race. A turned gorehulk is still a gorehulk ThingDef.
struct MutantDef : Def {
  static constexpr std::string_view kTypeName = "MutantDef";

  const HediffDef* hediff = nullptr;
  const ThinkTreeDef* think_tree = nullptr;
  const ThinkTreeDef* think_tree_constant = nullptr;
  std::vector<const GeneDef*> disables_genes;
  bool can_open_doors = true;
  bool can_open_any_door = false;
  std::vector<Tool> tools;
  std::vector<const AbilityDef*> abilities;
  std::vector<const AbilityDef*> ability_whitelist;
  bool considered_subhuman = false;
  bool can_be_drafted = true;
  bool can_bleed = true;
  bool breathes_air = true;
  bool prevents_mental_breaks = false;
  bool disable_needs = false;
  bool disable_flying = false;
  std::vector<const NeedDef*> need_whitelist;
  std::vector<StartingHediff> gives_hediffs;
  std::vector<const HediffDef*> removes_hediffs;
  WorkTags work_disables = WorkTags::None;
  bool disable_apparel = false;
  bool psychic_shock_untargetable = false;
  bool can_attack_while_crawling = false;
  float death_on_downed_chance = -1.0f;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("hediff", hediff);
    b.field("thinkTree", think_tree);
    b.field("thinkTreeConstant", think_tree_constant);
    b.field("disablesGenes", disables_genes);
    b.field("canOpenDoors", can_open_doors);
    b.field("canOpenAnyDoor", can_open_any_door);
    b.field("tools", tools);
    b.field("abilities", abilities);
    b.field("abilityWhitelist", ability_whitelist);
    b.field("consideredSubhuman", considered_subhuman);
    b.field("canBeDrafted", can_be_drafted);
    b.field("canBleed", can_bleed);
    b.field("breathesAir", breathes_air);
    b.field("preventsMentalBreaks", prevents_mental_breaks);
    b.field("disableNeeds", disable_needs);
    b.field("disableFlying", disable_flying);
    b.field("needWhitelist", need_whitelist);
    b.field("givesHediffs", gives_hediffs);
    b.field("removesHediffs", removes_hediffs);
    b.field("workDisables", work_disables);
    b.field("disableApparel", disable_apparel);
    b.field("psychicShockUntargetable", psychic_shock_untargetable);
    b.field("canAttackWhileCrawling", can_attack_while_crawling);
    b.field("deathOnDownedChance", death_on_downed_chance);
    // Graphics, colony management and changes applied when raising an existing corpse.
    b.ignore({"allowEatingCorpses", "allowedDevelopmentalStages", "anomalyKnowledgeOffset", "beardTagFilter",
              "bloodDef", "bloodSmearDef", "bodyTypeGraphicPaths", "canBeCapturedToHoldingPlatform",
              "canCarryPawns", "canGainXP", "canOwnCaravan", "canTend", "canTravelInCaravan", "canUseDrugs",
              "clearMutantStatusOnDeath", "clearsEgo", "codexEntry", "deathLetter", "deathLetterExtra",
              "defaultFaction", "disableAging", "disableEatingAtTable",
              "disableHostilityResponse", "disableOwnership", "disablePolicies", "disableTitles", "disablesIdeo",
              "drugWhitelist", "entitledToMedicalCare", "foodType", "forcedHeadTypes", "hairColorOverride",
              "hairTagFilter", "hediffGivers", "hideLabel", "incapableOfSocialInteractions", "isConsideredCorpse",
              "isImmuneToInfections", "knowledgeCategory", "makesFootprints", "namePrefix", "overrideFoodType",
              "overrideInspectString", "overrideLabel", "partsCleanAndDroppable", "producesBioferrite",
              "relativeTurnedThought", "removeAddictions", "removeAllInjuries", "removeChronicIllnesses",
              "removePermanentInjuries", "renderNodeProperties", "respectsAllowedArea", "restoreLegs",
              "showInScenarioEditor", "showJobReport", "skinColorOverride", "soundAttack", "soundAttackChance",
              "soundCall", "soundDeath", "soundWounded", "standingAnimation", "tameable", "terminatePregnancy",
              "useCorpseGraphics", "whitelistedFloatMenuProviders", "woundColor"});
  }
};

struct PawnKindDef : Def {
  static constexpr std::string_view kTypeName = "PawnKindDef";

  const ThingDef* race = nullptr;
  const FactionDef* default_faction_def = nullptr;
  std::vector<BackstoryCategoryFilter> backstory_filters;
  std::vector<BackstoryCategoryFilter> backstory_filters_override;
  // Folded into backstory_filters by the loader (PawnKindDef.PostLoad).
  std::vector<std::string> backstory_categories;
  std::vector<TraitRequirement> forced_traits;
  std::vector<TraitRequirement> disallowed_traits_with_degree;
  std::vector<const TraitDef*> disallowed_traits;
  const MutantDef* mutant = nullptr;
  std::optional<XenotypeSet> xenotype_set;
  bool use_faction_xenotypes = true;
  std::vector<const AbilityDef*> abilities;
  bool is_boss = false;
  // Dictionary<string, float>, in XML order.
  std::vector<std::pair<std::string, float>> move_speed_factor_by_terrain_tag;
  std::vector<const BackstoryDef*> fixed_child_backstories;
  std::vector<const BackstoryDef*> fixed_adult_backstories;
  float backstory_cryptosleep_commonality = 0.0f;
  std::optional<FloatRange> chronological_age_range;
  int min_generation_age = 0;
  int max_generation_age = 999999;
  bool faction_leader = false;
  std::optional<Gender> fixed_gender;
  bool allow_old_age_injuries = true;
  std::optional<DevelopmentalStage> pawn_group_development_stage;
  bool destroy_gear_on_drop = false;
  bool can_strip = true;
  float defend_point_radius = -1.0f;
  bool faction_hostile_on_kill = false;
  bool faction_hostile_on_death = false;
  bool hostile_to_all = false;
  std::optional<FloatRange> initial_resistance_range;
  std::optional<FloatRange> initial_will_range;
  // CompAbilityEffect_Teleport.CanSkipTarget refuses a skip-resistant kind.
  bool skip_resistant = false;
  std::optional<float> override_death_on_downed_chance;
  bool force_death_on_downed = false;
  bool immune_to_game_condition_effects = false;
  bool immune_to_traps = false;
  bool collides_with_pawns = true;
  bool ignores_pain_shock = false;
  bool can_melee_attack = true;
  bool use_fixed_rotation = false;
  Rot4 fixed_rotation;
  bool can_open_any_door = false;
  bool can_open_doors = true;
  // The royal title PawnGenerator gives a pawn of the kind: titleRequired,
  // else one of titleSelectOne by commonality on royalTitleChance, raised to
  // minTitleRequired.
  float royal_title_chance = 0.0f;
  const RoyalTitleDef* title_required = nullptr;
  const RoyalTitleDef* min_title_required = nullptr;
  std::vector<const RoyalTitleDef*> title_select_one;
  bool is_fighter = true;
  float combat_power = -1.0f;
  bool can_arrive_manhunter = true;
  bool can_be_sapper = false;
  bool is_good_breacher = false;
  bool allow_in_mech_clusters = true;
  int max_per_group = 2147483647;
  bool can_be_scattered = true;
  bool appears_randomly_in_combat_groups = true;
  bool ai_avoid_cover = false;
  FloatRange flee_health_threshold_range{-0.4f, 0.4f};
  float accept_arrest_chance_factor = 1.0f;
  bool can_use_avoid_grid = false;
  QualityCategory item_quality = QualityCategory::Normal;
  std::optional<QualityCategory> force_weapon_quality;
  bool force_normal_gear_quality = false;
  FloatRange gear_health_range = FloatRange::one();
  FloatRange weapon_money = FloatRange::zero();
  std::vector<std::string> weapon_tags;
  const ThingDef* weapon_stuff_override = nullptr;
  FloatRange apparel_money = FloatRange::zero();
  std::vector<const ThingDef*> apparel_required;
  std::vector<std::string> apparel_tags;
  std::vector<std::string> apparel_disallow_tags;
  std::vector<SpecificApparelRequirement> specific_apparel_requirements;
  float apparel_allow_headgear_chance = 1.0f;
  bool ignore_apparel_allow_chance = false;
  bool apparel_ignore_seasons = false;
  bool apparel_ignore_pollution = false;
  bool ignore_faction_apparel_stuff_requirements = false;
  std::vector<const ThingDef*> tech_hediffs_required;
  FloatRange tech_hediffs_money = FloatRange::zero();
  std::vector<std::string> tech_hediffs_tags;
  std::vector<std::string> tech_hediffs_disallow_tags;
  float tech_hediffs_chance = 0.0f;
  int tech_hediffs_max_amount = 1;
  float biocode_weapon_chance = 0.0f;
  std::vector<StartingHediff> starting_hediffs;
  std::vector<MissingPart> missing_parts;
  float naked_chance = 0.0f;
  std::vector<MiscDamage> existing_damage;
  QualityCategory min_apparel_quality = QualityCategory::Awful;
  QualityCategory max_apparel_quality = QualityCategory::Excellent;
  std::vector<ThingDefCountClass> fixed_inventory;
  std::optional<PawnInventoryOption> inventory_options;
  float inv_nutrition = 0.0f;
  const ThingDef* inv_food_def = nullptr;
  float chemical_addiction_chance = 0.0f;
  float combat_enhancing_drugs_chance = 0.0f;
  IntRange combat_enhancing_drugs_count = IntRange::zero();
  bool trader = false;
  std::vector<SkillRange> skills;
  WorkTags required_work_tags = WorkTags::None;
  WorkTags disabled_work_tags = WorkTags::None;
  int extra_skill_levels = 0;
  int min_total_skill_levels = 0;
  int min_best_skill_level = 0;
  IntRange wild_group_size = IntRange::one();
  float eco_system_weight = 1.0f;

  // PawnKindDef.RaceProps; null until the race resolves.
  const RaceProperties* race_props() const {
    return race != nullptr && race->race.has_value() ? &*race->race : nullptr;
  }

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("race", race);
    b.field("defaultFactionDef", "defaultFactionType", default_faction_def);
    b.field("backstoryFilters", backstory_filters);
    b.field("backstoryFiltersOverride", backstory_filters_override);
    b.field("backstoryCategories", backstory_categories);
    b.field("forcedTraits", forced_traits);
    b.field("disallowedTraitsWithDegree", disallowed_traits_with_degree);
    b.field("disallowedTraits", disallowed_traits);
    b.field("mutant", mutant);
    b.field("xenotypeSet", xenotype_set);
    b.field("useFactionXenotypes", use_faction_xenotypes);
    b.field("abilities", abilities);
    b.field("isBoss", is_boss);
    b.field("moveSpeedFactorByTerrainTag", move_speed_factor_by_terrain_tag);
    b.field("fixedChildBackstories", fixed_child_backstories);
    b.field("fixedAdultBackstories", fixed_adult_backstories);
    b.field("backstoryCryptosleepCommonality", backstory_cryptosleep_commonality);
    b.field("chronologicalAgeRange", chronological_age_range);
    b.field("minGenerationAge", min_generation_age);
    b.field("maxGenerationAge", max_generation_age);
    b.field("factionLeader", faction_leader);
    b.field("fixedGender", fixed_gender);
    b.field("allowOldAgeInjuries", allow_old_age_injuries);
    b.field("pawnGroupDevelopmentStage", pawn_group_development_stage);
    b.field("destroyGearOnDrop", destroy_gear_on_drop);
    b.field("canStrip", can_strip);
    b.field("defendPointRadius", defend_point_radius);
    b.field("factionHostileOnKill", faction_hostile_on_kill);
    b.field("factionHostileOnDeath", faction_hostile_on_death);
    b.field("hostileToAll", hostile_to_all);
    b.field("initialResistanceRange", initial_resistance_range);
    b.field("initialWillRange", initial_will_range);
    b.field("skipResistant", skip_resistant);
    b.field("overrideDeathOnDownedChance", override_death_on_downed_chance);
    b.field("forceDeathOnDowned", force_death_on_downed);
    b.field("immuneToGameConditionEffects", immune_to_game_condition_effects);
    b.field("immuneToTraps", immune_to_traps);
    b.field("collidesWithPawns", collides_with_pawns);
    b.field("ignoresPainShock", ignores_pain_shock);
    b.field("canMeleeAttack", can_melee_attack);
    b.field("useFixedRotation", use_fixed_rotation);
    b.field("fixedRotation", fixed_rotation);
    b.field("canOpenAnyDoor", can_open_any_door);
    b.field("canOpenDoors", can_open_doors);
    b.field("royalTitleChance", royal_title_chance);
    b.field("titleRequired", title_required);
    b.field("minTitleRequired", min_title_required);
    b.field("titleSelectOne", title_select_one);
    b.field("isFighter", is_fighter);
    b.field("combatPower", combat_power);
    b.field("canArriveManhunter", can_arrive_manhunter);
    b.field("canBeSapper", can_be_sapper);
    b.field("isGoodBreacher", is_good_breacher);
    b.field("allowInMechClusters", allow_in_mech_clusters);
    b.field("maxPerGroup", max_per_group);
    b.field("canBeScattered", can_be_scattered);
    b.field("appearsRandomlyInCombatGroups", appears_randomly_in_combat_groups);
    b.field("aiAvoidCover", ai_avoid_cover);
    b.field("fleeHealthThresholdRange", flee_health_threshold_range);
    b.field("acceptArrestChanceFactor", accept_arrest_chance_factor);
    b.field("canUseAvoidGrid", can_use_avoid_grid);
    b.field("itemQuality", item_quality);
    b.field("forceWeaponQuality", force_weapon_quality);
    b.field("forceNormalGearQuality", force_normal_gear_quality);
    b.field("gearHealthRange", gear_health_range);
    b.field("weaponMoney", weapon_money);
    b.field("weaponTags", weapon_tags);
    b.field("weaponStuffOverride", weapon_stuff_override);
    b.field("apparelMoney", apparel_money);
    b.field("apparelRequired", apparel_required);
    b.field("apparelTags", apparel_tags);
    b.field("apparelDisallowTags", apparel_disallow_tags);
    b.field("specificApparelRequirements", specific_apparel_requirements);
    b.field("apparelAllowHeadgearChance", apparel_allow_headgear_chance);
    b.field("ignoreApparelAllowChance", ignore_apparel_allow_chance);
    b.field("apparelIgnoreSeasons", apparel_ignore_seasons);
    b.field("apparelIgnorePollution", apparel_ignore_pollution);
    b.field("ignoreFactionApparelStuffRequirements", ignore_faction_apparel_stuff_requirements);
    b.field("techHediffsRequired", tech_hediffs_required);
    b.field("techHediffsMoney", tech_hediffs_money);
    b.field("techHediffsTags", tech_hediffs_tags);
    b.field("techHediffsDisallowTags", tech_hediffs_disallow_tags);
    b.field("techHediffsChance", tech_hediffs_chance);
    b.field("techHediffsMaxAmount", tech_hediffs_max_amount);
    b.field("biocodeWeaponChance", biocode_weapon_chance);
    b.field("startingHediffs", starting_hediffs);
    b.field("missingParts", missing_parts);
    b.field("nakedChance", naked_chance);
    b.field("existingDamage", existing_damage);
    b.field("minApparelQuality", min_apparel_quality);
    b.field("maxApparelQuality", max_apparel_quality);
    b.field("fixedInventory", fixed_inventory);
    b.field("inventoryOptions", inventory_options);
    b.field("invNutrition", inv_nutrition);
    b.field("invFoodDef", inv_food_def);
    b.field("chemicalAddictionChance", chemical_addiction_chance);
    b.field("combatEnhancingDrugsChance", combat_enhancing_drugs_chance);
    b.field("combatEnhancingDrugsCount", combat_enhancing_drugs_count);
    b.field("trader", trader);
    b.field("skills", skills);
    b.field("requiredWorkTags", required_work_tags);
    b.field("disabledWorkTags", disabled_work_tags);
    b.field("extraSkillLevels", extra_skill_levels);
    b.field("minTotalSkillLevels", min_total_skill_levels);
    b.field("minBestSkillLevel", min_best_skill_level);
    b.field("wildGroupSize", wild_group_size);
    b.field("ecoSystemWeight", eco_system_weight);
    b.ignore({"labelPlural", "lifeStages", "alternateGraphics", "alternateGraphicChance", "styleItemTags",
              "hairTags", "forcedHair", "forcedHairColor", "nameMaker", "nameMakerFemale",
              "preventIdeo", "studiableAsPrisoner", "generateInitialNonFamilyRelations",
              "forceNoDeathNotification", "controlGroupPortraitZoom", "basePrisonBreakMtbDays",
              "showInDebugSpawner", "overrideDebugActionCategory", "allowRoyalRoomRequirements",
              "allowRoyalApparelRequirements",
              "meleeAttackInfectionPathways", "rangedAttackInfectionPathways", "isGoodPsychicRitualInvoker",
              "weaponStyleDef", "apparelColor", "skinColorOverride", "favoriteColor", "ignoreIdeoApparelColors",
              "humanPregnancyChance", "forcedAddictions", "labelMale", "labelMalePlural", "labelFemale",
              "labelFemalePlural", "flyingAnimationFramePathPrefix", "flyingAnimationFramePathPrefixFemale",
              "flyingAnimationFrameCount", "flyingAnimationTicksPerFrame", "flyingAnimationDrawSize",
              "flyingAnimationDrawSizeIsMultiplier", "flyingAnimationInheritColors",
              // CreepJoinerFormKindDef (Anomaly creep joiner forms, folded under
              // PawnKindDef by the pack) and its cosmetic members.
              "letterLabel", "letterPrompt", "weight", "requires", "excludes", "hairTagFilter",
              "beardTagFilter", "forcedHeadTypes", "bodyTypeGraphicPaths"});
  }
};

}  // namespace rwsim
