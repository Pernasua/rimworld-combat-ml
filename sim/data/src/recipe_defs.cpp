#include "rwsim/data/recipe_defs.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"

namespace rwsim {

namespace {

void append_descendants(const ThingCategoryDef& category, std::vector<const ThingDef*>& out) {
  out.insert(out.end(), category.child_thing_defs.begin(), category.child_thing_defs.end());
  for (const ThingCategoryDef* child : category.child_categories) append_descendants(*child, out);
}

bool contains(const std::vector<std::string>& list, const std::string& value) {
  return std::ranges::find(list, value) != list.end();
}

}  // namespace

std::vector<const ThingDef*> ThingCategoryDef::descendant_thing_defs() const {
  std::vector<const ThingDef*> out;
  append_descendants(*this, out);
  return out;
}

void ThingFilter::set_allow(const ThingDef& def, bool allow) {
  if (allow == allows(def)) return;
  if (allow) {
    allowed_defs.add(&def);
  } else {
    allowed_defs.remove(&def);
  }
  for (const ThingDef* virtual_def : def.virtual_defs) set_allow(*virtual_def, allow);
}

void ThingFilter::resolve_references(const DataPack& pack) {
  // The special filters the method starts with only act on things, never on
  // the allowed defs.
  const Registry<ThingDef>& all_things = pack.defs<ThingDef>();
  // ThingFilter.SetAllow(ThingCategoryDef, bool).
  const auto set_allow_category = [&](const std::string& name, bool allow) {
    const ThingCategoryDef* category = pack.find<ThingCategoryDef>(name);
    if (category == nullptr) return;
    for (const ThingDef* def : category->descendant_thing_defs()) set_allow(*def, allow);
  };
  for (const ThingDef* def : thing_defs) set_allow(*def, true);
  for (const std::string& name : categories) set_allow_category(name, true);
  for (const std::string& tag : trade_tags_to_allow) {
    for (const ThingDef& def : all_things) {
      if (contains(def.trade_tags, tag)) set_allow(def, true);
    }
  }
  for (const std::string& tag : trade_tags_to_disallow) {
    for (const ThingDef& def : all_things) {
      if (contains(def.trade_tags, tag)) set_allow(def, false);
    }
  }
  for (const std::string& name : disallowed_categories) set_allow_category(name, false);
  // ThingFilter.SetAllow(StuffCategoryDef, bool).
  for (const StuffCategoryDef* stuff_category : stuff_categories_to_allow) {
    for (const ThingDef& def : all_things) {
      if (def.is_stuff() && std::ranges::find(def.stuff_props->categories, stuff_category) !=
                                def.stuff_props->categories.end()) {
        set_allow(def, true);
      }
    }
  }
  // ThingFilter.SetAllowAllWhoCanMake.
  for (const ThingDef* made : allow_all_who_can_make) {
    for (const ThingDef& def : all_things) {
      if (def.is_stuff() && def.stuff_props->can_make(*made)) set_allow(def, true);
    }
  }
  if (disallow_doesnt_produce_meat) {
    for (const ThingDef& def : all_things) {
      if (def.race.has_value() && !def.race->has_meat) set_allow(def, false);
    }
  }
  // ThingDef.EverStorable(willMinifyIfPossible: true): a minified thing
  // (MinifiedThing and its MinifiedTree), or a def with categories that is an
  // item or packs into a minified thing.
  if (disallow_not_ever_storable) {
    for (const ThingDef& def : all_things) {
      const bool minified = def.thing_class == "MinifiedThing" || def.thing_class == "MinifiedTree";
      const bool storable = minified || (!def.thing_categories.empty() &&
                                         (def.category == ThingCategory::Item || def.minified_def != nullptr));
      if (!storable) set_allow(def, false);
    }
  }
  for (const ThingDef* def : disallowed_thing_defs) set_allow(*def, false);
}

bool RecipeDef::is_ingredient(const ThingDef& th) const {
  return std::ranges::any_of(ingredients, [&](const IngredientCount& ingredient) {
    return ingredient.filter.allows(th) && (ingredient.is_fixed_ingredient() || fixed_ingredient_filter.allows(th));
  });
}

void RecipeDef::resolve_references(const DataPack& pack) {
  // StatDefOf members: null in a pack without the stat, as the game's DefOf.
  if (work_table_speed_stat == nullptr) work_table_speed_stat = pack.find<StatDef>("WorkTableWorkSpeedFactor");
  if (work_table_efficiency_stat == nullptr) {
    work_table_efficiency_stat = pack.find<StatDef>("WorkTableEfficiencyFactor");
  }
  for (IngredientCount& ingredient : ingredients) ingredient.filter.resolve_references(pack);
  fixed_ingredient_filter.resolve_references(pack);
}

}  // namespace rwsim
