#pragma once

// Verse.ThingFilter, the def filter recipes, factions, Combat Extended's
// loadouts and storage settings share, and the storage settings a building def
// gives (Verse.StorageSettings as BuildingProperties.fixedStorageSettings and
// defaultStorageSettings hold them).

#include <string>
#include <vector>

#include "rwsim/core/dotnet_hash_set.hpp"

namespace rwsim {

class DataPack;
struct StuffCategoryDef;
struct ThingDef;

// Verse.ThingFilter as far as it decides which defs it allows, with the names
// of the special filters it allows and disallows (SpecialThingFilterDef,
// which the pack does not bind; a storage building's Accepts reads them,
// world's gen_place). The members of ThingFilter.ResolveReferences that need
// data the pack does not bind (food preferability, comps, storability,
// thingSetMakerTags, market value) are not bound, so a pack that uses them
// shows them in BindReport::unbound_members.
struct ThingFilter {
  std::vector<const ThingDef*> thing_defs;
  // Category names: ResolveReferences skips names that are not defs.
  std::vector<std::string> categories;
  std::vector<std::string> trade_tags_to_allow;
  std::vector<std::string> trade_tags_to_disallow;
  std::vector<std::string> disallowed_categories;
  std::vector<const StuffCategoryDef*> stuff_categories_to_allow;
  std::vector<const ThingDef*> allow_all_who_can_make;
  bool disallow_doesnt_produce_meat = false;
  bool disallow_not_ever_storable = false;
  std::vector<const ThingDef*> disallowed_thing_defs;
  // SpecialThingFilterDef names.
  std::vector<std::string> special_filters_to_allow;
  std::vector<std::string> special_filters_to_disallow;

  // ThingFilter.allowedDefs, built by resolve_references; AnyAllowedDef is its
  // first element in the set's enumeration order.
  dotnet::HashSet<const ThingDef*> allowed_defs;

  // ThingFilter.Allows(ThingDef), AllowedDefCount and AnyAllowedDef.
  bool allows(const ThingDef& def) const { return allowed_defs.contains(&def); }
  int allowed_def_count() const { return static_cast<int>(allowed_defs.count()); }
  const ThingDef* any_allowed_def() const { return allowed_defs.empty() ? nullptr : *allowed_defs.begin(); }

  // ThingFilter.SetAllow(ThingDef, bool): also the def's virtualDefs.
  void set_allow(const ThingDef& def, bool allow);
  // ThingFilter.ResolveReferences, after the category tree is built.
  void resolve_references(const DataPack& pack);

  template <class B>
  void bind(B& b) {
    b.field("thingDefs", thing_defs);
    b.field("categories", categories);
    b.field("tradeTagsToAllow", trade_tags_to_allow);
    b.field("tradeTagsToDisallow", trade_tags_to_disallow);
    b.field("disallowedCategories", disallowed_categories);
    b.field("stuffCategoriesToAllow", stuff_categories_to_allow);
    b.field("allowAllWhoCanMake", allow_all_who_can_make);
    b.field("disallowDoesntProduceMeat", disallow_doesnt_produce_meat);
    b.field("disallowNotEverStorable", disallow_not_ever_storable);
    b.field("disallowedThingDefs", disallowed_thing_defs);
    b.field("specialFiltersToAllow", special_filters_to_allow);
    b.field("specialFiltersToDisallow", special_filters_to_disallow);
    b.ignore({"customSummary"});
  }
};

// RimWorld.StorageSettings as a def holds it: the filter (the priority is
// the haulers', outside a fight).
struct StorageSettingsProperties {
  ThingFilter filter;

  template <class B>
  void bind(B& b) {
    b.field("filter", filter);
    b.ignore({"priority"});
  }
};

}  // namespace rwsim
