// The C# default values of the recipe, filter and work type structs and of the
// hediff givers added with them (tools/reference/cs_fields), and the def-level
// rules of ThingFilter and RecipeDef on hand-built defs.

#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("RecipeDef, IngredientCount and WorkTypeDef defaults match the C# field initializers") {
  RecipeDef recipe;
  CHECK_EQ(recipe.worker_class, "RecipeWorker");
  CHECK(recipe.required_giver_work_type == nullptr);
  CHECK_EQ(recipe.work_amount, -1.0f);
  CHECK(recipe.work_table_speed_stat == nullptr);
  CHECK(recipe.ingredients.empty());
  CHECK_EQ(recipe.fixed_ingredient_filter.allowed_def_count(), 0);
  CHECK_EQ(recipe.ingredient_value_getter_class, "IngredientValueGetter_Volume");
  CHECK(recipe.auto_strip_corpses);
  CHECK(!recipe.interrupt_if_ingredient_is_rotting);
  CHECK(recipe.products.empty());
  CHECK_EQ(recipe.work_skill_learn_factor, 1.0f);
  CHECK(recipe.recipe_users.empty());
  CHECK_EQ(recipe.hediff_level_offset, 0);
  CHECK_EQ(recipe.surgery_success_chance_factor, 1.0f);
  CHECK_EQ(recipe.death_on_failed_surgery_chance, 0.0f);
  CHECK(recipe.targets_body_part);
  CHECK(recipe.anesthetize);
  CHECK_EQ(recipe.min_part_count, -1);
  CHECK(!recipe.gender_prerequisite.has_value());
  CHECK(recipe.allowed_for_quest_lodgers);
  CHECK_EQ(recipe.min_allowed_age, -1);
  CHECK(!recipe.developmental_stage_filter.has_value());
  CHECK_EQ(recipe.smelting_work_amount, -1.0f);
  CHECK_EQ(recipe.forming_ticks, 0);
  CHECK_EQ(recipe.gestation_cycles, 0);

  IngredientCount ingredient;
  CHECK_EQ(ingredient.count, 1.0f);
  CHECK(!ingredient.is_fixed_ingredient());
  CHECK(ingredient.fixed_ingredient() == nullptr);

  SkillRequirement requirement;
  CHECK(requirement.skill == nullptr);
  CHECK_EQ(requirement.min_level, 0);

  WorkTypeDef work;
  CHECK(work.work_tags == WorkTags::None);
  CHECK(work.visible);
  CHECK(!work.visible_only_with_children_in_colony);
  CHECK_EQ(work.natural_priority, 0);
  CHECK(!work.always_start_active);
  CHECK(!work.require_capable_colonist);
  CHECK(work.relevant_skills.empty());
  CHECK(!work.disabled_for_slaves);

  ThingCategoryDef category;
  CHECK(category.parent == nullptr);
  CHECK(category.child_categories.empty());
  CHECK(category.child_thing_defs.empty());

  HediffGiver_Birthday birthday;
  CHECK(birthday.age_fraction_chance_curve.empty());
  CHECK_EQ(birthday.average_severity_per_day_before_generation, 0.0f);
  CHECK_EQ(birthday.count_to_affect, 1);
  HediffGiver_RandomAgeCurved curved;
  CHECK_EQ(curved.min_player_population, 0);
  HediffGiver_Hypothermia hypothermia;
  CHECK(hypothermia.hediff_insectoid == nullptr);
}

TEST_CASE("ThingFilter set_allow follows virtual defs and categories list their descendants in preorder") {
  ThingDef corpse;
  corpse.def_name = "Corpse_A";
  ThingDef a;
  a.def_name = "A";
  a.virtual_defs.push_back(&corpse);
  ThingDef b;
  b.def_name = "B";

  // ThingFilter.SetAllow(ThingDef): allowing A allows its virtual def too, and
  // disallowing it removes both.
  ThingFilter filter;
  filter.set_allow(a, true);
  CHECK(filter.allows(a));
  CHECK(filter.allows(corpse));
  CHECK_EQ(filter.allowed_def_count(), 2);
  filter.set_allow(b, true);
  filter.set_allow(a, false);
  CHECK(!filter.allows(corpse));
  REQUIRE(filter.allowed_def_count() == 1);
  CHECK(filter.any_allowed_def() == &b);

  // DescendantThingDefs: root's things, then each child subtree in order.
  ThingCategoryDef root;
  ThingCategoryDef child;
  ThingCategoryDef grandchild;
  ThingCategoryDef second_child;
  root.child_categories = {&child, &second_child};
  child.child_categories = {&grandchild};
  root.child_thing_defs = {&a};
  child.child_thing_defs = {&b};
  grandchild.child_thing_defs = {&corpse};
  second_child.child_thing_defs = {&a};
  const std::vector<const ThingDef*> expected{&a, &b, &corpse, &a};
  CHECK(root.descendant_thing_defs() == expected);
}

TEST_CASE("RecipeDef is_ingredient needs the fixed filter only for ingredients that are not fixed") {
  ThingDef steel;
  ThingDef plasteel;
  ThingDef gold;
  RecipeDef recipe;
  IngredientCount fixed;
  fixed.filter.set_allow(steel, true);
  IngredientCount open;
  open.filter.set_allow(plasteel, true);
  open.filter.set_allow(gold, true);
  recipe.ingredients = {fixed, open};
  recipe.fixed_ingredient_filter.set_allow(gold, true);

  CHECK(recipe.is_ingredient(steel));     // fixed ingredient: its own filter decides
  CHECK(!recipe.is_ingredient(plasteel)); // open ingredient, but the fixed filter refuses it
  CHECK(recipe.is_ingredient(gold));      // open ingredient that the fixed filter allows
  CHECK(recipe.ingredients[0].is_fixed_ingredient());
  CHECK(recipe.ingredients[0].fixed_ingredient() == &steel);
  CHECK(!recipe.ingredients[1].is_fixed_ingredient());
}
