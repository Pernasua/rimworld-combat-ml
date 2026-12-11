#pragma once

// Recipes and the def filters they test ingredients with: Verse.ThingCategoryDef,
// Verse.IngredientCount and Verse.RecipeDef (Verse.ThingFilter is
// thing_filter.hpp's). The pack holds the XML recipes only; the recipes the
// game generates at load (RecipeDefGenerator: Make_ from recipeMaker,
// Administer_ for drugs) are not in it (docs/data-pack.md).

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/dotnet_hash_set.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/thing_filter.hpp"

namespace rwsim {

class DataPack;

// Verse.ThingCategoryDef. The loader derives the child lists the way
// ThingCategoryNodeDatabase.FinalizeInit does: childCategories from each
// category's parent and childThingDefs from each ThingDef's thingCategories,
// both in database order.
struct ThingCategoryDef : Def {
  static constexpr std::string_view kTypeName = "ThingCategoryDef";

  const ThingCategoryDef* parent = nullptr;

  std::vector<const ThingCategoryDef*> child_categories;
  std::vector<const ThingDef*> child_thing_defs;

  // ThingCategoryDef.DescendantThingDefs: the things of this category and of
  // its descendants in preorder (ThisAndChildCategoryDefs), each category's
  // own list in order; a thing listed under two of them comes twice.
  std::vector<const ThingDef*> descendant_thing_defs() const;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("parent", parent);
    b.ignore({"iconPath", "resourceReadoutRoot"});
  }
};

// Verse.IngredientCount: count is in the units of the recipe's ingredient value
// getter (volume or nutrition).
struct IngredientCount {
  ThingFilter filter;
  float count = 1.0f;

  // IngredientCount.IsFixedIngredient and FixedIngredient (the game logs an
  // error for a filter that allows more than one def and still returns its
  // first).
  bool is_fixed_ingredient() const { return filter.allowed_def_count() == 1; }
  const ThingDef* fixed_ingredient() const { return filter.any_allowed_def(); }

  template <class B>
  void bind(B& b) {
    b.field("filter", filter);
    b.field("count", count);
  }
};

// Verse.SkillRequirement, loaded by LoadDataFromXmlCustom: <Crafting>8</Crafting>.
struct SkillRequirement {
  static constexpr KeyedElement kKeyed{"skill", "minLevel"};

  const SkillDef* skill = nullptr;
  int min_level = 0;

  template <class B>
  void bind(B& b) {
    b.field("skill", skill);
    b.field("minLevel", min_level);
  }
};

// Verse.RecipeDef. Members that only steer bills, the work tab or the interface
// are not bound. Def types the pack does not register (SurgeryOutcomeEffectDef,
// MutantDef) keep their names.
struct RecipeDef : Def {
  static constexpr std::string_view kTypeName = "RecipeDef";

  std::string worker_class = "RecipeWorker";
  const WorkTypeDef* required_giver_work_type = nullptr;
  float work_amount = -1.0f;
  const StatDef* work_speed_stat = nullptr;
  const StatDef* efficiency_stat = nullptr;
  // Filled with WorkTableEfficiencyFactor and WorkTableWorkSpeedFactor when the
  // XML leaves them out (RecipeDef.ResolveReferences).
  const StatDef* work_table_efficiency_stat = nullptr;
  const StatDef* work_table_speed_stat = nullptr;
  std::vector<IngredientCount> ingredients;
  ThingFilter fixed_ingredient_filter;
  bool allow_mixing_ingredients = false;
  bool ignore_ingredient_count_take_entire_stacks = false;
  std::string ingredient_value_getter_class = "IngredientValueGetter_Volume";
  bool auto_strip_corpses = true;
  bool interrupt_if_ingredient_is_rotting = false;
  std::vector<ThingDefCountClass> products;
  bool product_has_ingredient_stuff = false;
  const ThingDef* unfinished_thing_def = nullptr;
  std::vector<SkillRequirement> skill_requirements;
  const SkillDef* work_skill = nullptr;
  float work_skill_learn_factor = 1.0f;
  std::vector<const ThingDef*> recipe_users;
  std::vector<const BodyPartDef*> applied_on_fixed_body_parts;
  std::vector<const BodyPartGroupDef*> applied_on_fixed_body_part_groups;
  const HediffDef* adds_hediff = nullptr;
  const HediffDef* removes_hediff = nullptr;
  const HediffDef* adds_hediff_on_failure = nullptr;
  const HediffDef* changes_hediff_level = nullptr;
  std::vector<std::string> incompatible_with_hediff_tags;
  int hediff_level_offset = 0;
  bool is_violation = false;
  float surgery_success_chance_factor = 1.0f;
  float death_on_failed_surgery_chance = 0.0f;
  bool targets_body_part = true;
  bool anesthetize = true;
  int min_part_count = -1;
  bool surgery_ignore_environment = false;
  std::string surgery_outcome_effect;
  std::optional<Gender> gender_prerequisite;
  bool must_be_fertile = false;
  bool allowed_for_quest_lodgers = true;
  int min_allowed_age = -1;
  std::optional<DevelopmentalStage> developmental_stage_filter;
  bool humanlike_only = false;
  std::vector<std::string> mutant_prerequisite;
  std::vector<std::string> mutant_blacklist;
  float smelting_work_amount = -1.0f;
  int forming_ticks = 0;
  bool mechanitor_only_recipe = false;
  int gestation_cycles = 0;
  bool mech_resurrection = false;

  // RecipeDef.IsIngredient: some ingredient's filter allows th, and either that
  // ingredient is fixed or the fixed ingredient filter allows th too.
  bool is_ingredient(const ThingDef& th) const;
  // RecipeDef.ResolveReferences: the work table stat defaults, then the
  // ingredient filters, then the fixed ingredient filter.
  void resolve_references(const DataPack& pack);

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("workerClass", worker_class);
    b.field("requiredGiverWorkType", required_giver_work_type);
    b.field("workAmount", work_amount);
    b.field("workSpeedStat", work_speed_stat);
    b.field("efficiencyStat", efficiency_stat);
    b.field("workTableEfficiencyStat", work_table_efficiency_stat);
    b.field("workTableSpeedStat", work_table_speed_stat);
    b.field("ingredients", ingredients);
    b.field("fixedIngredientFilter", fixed_ingredient_filter);
    b.field("allowMixingIngredients", allow_mixing_ingredients);
    b.field("ignoreIngredientCountTakeEntireStacks", ignore_ingredient_count_take_entire_stacks);
    b.type_name("ingredientValueGetterClass", ingredient_value_getter_class);
    b.field("autoStripCorpses", auto_strip_corpses);
    b.field("interruptIfIngredientIsRotting", interrupt_if_ingredient_is_rotting);
    b.field("products", products);
    b.field("productHasIngredientStuff", product_has_ingredient_stuff);
    b.field("unfinishedThingDef", unfinished_thing_def);
    b.field("skillRequirements", skill_requirements);
    b.field("workSkill", work_skill);
    b.field("workSkillLearnFactor", work_skill_learn_factor);
    b.field("recipeUsers", recipe_users);
    b.field("appliedOnFixedBodyParts", applied_on_fixed_body_parts);
    b.field("appliedOnFixedBodyPartGroups", applied_on_fixed_body_part_groups);
    b.field("addsHediff", adds_hediff);
    b.field("removesHediff", removes_hediff);
    b.field("addsHediffOnFailure", adds_hediff_on_failure);
    b.field("changesHediffLevel", changes_hediff_level);
    b.field("incompatibleWithHediffTags", incompatible_with_hediff_tags);
    b.field("hediffLevelOffset", hediff_level_offset);
    b.field("isViolation", is_violation);
    b.field("surgerySuccessChanceFactor", surgery_success_chance_factor);
    b.field("deathOnFailedSurgeryChance", death_on_failed_surgery_chance);
    b.field("targetsBodyPart", targets_body_part);
    b.field("anesthetize", anesthetize);
    b.field("minPartCount", min_part_count);
    b.field("surgeryIgnoreEnvironment", surgery_ignore_environment);
    b.field("surgeryOutcomeEffect", surgery_outcome_effect);
    b.field("genderPrerequisite", gender_prerequisite);
    b.field("mustBeFertile", must_be_fertile);
    b.field("allowedForQuestLodgers", allowed_for_quest_lodgers);
    b.field("minAllowedAge", min_allowed_age);
    b.field("developmentalStageFilter", developmental_stage_filter);
    b.field("humanlikeOnly", humanlike_only);
    b.field("mutantPrerequisite", mutant_prerequisite);
    b.field("mutantBlacklist", mutant_blacklist);
    b.field("smeltingWorkAmount", smelting_work_amount);
    b.field("formingTicks", forming_ticks);
    b.field("mechanitorOnlyRecipe", mechanitor_only_recipe);
    b.field("gestationCycles", gestation_cycles);
    b.field("mechResurrection", mech_resurrection);
    b.ignore({"workerCounterClass", "jobString", "defaultIngredientFilter", "forceHiddenSpecialFilters",
              "specialProducts", "useIngredientsForColor", "targetCountAdjustment", "effectWorking", "soundWorking",
              "uiIconThing", "uiIconPath", "hideBodyPartNames", "successfullyRemovedHediffMessage",
              "researchPrerequisite", "memePrerequisitesAny", "researchPrerequisites", "factionPrerequisiteTags",
              "fromIdeoBuildingPreceptOnly", "conceptLearned", "dontShowIfAnyIngredientMissing", "displayPriority"});
  }
};

}  // namespace rwsim
