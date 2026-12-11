#include "rwsim/world/outfit_stand.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/thing_filter.hpp"
#include "rwsim/world/apparel_utility.hpp"
#include "rwsim/world/edifice_grid.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

const OutfitStandState& stand_state(const Building& stand) {
  if (!stand.outfit_stand.has_value()) throw std::logic_error(describe(stand) + " is not an outfit stand");
  return *stand.outfit_stand;
}

// Building_OutfitStand.Notify_ItemAdded's weapon test (holdingWeaponCached).
bool is_held_weapon(const Thing& thing) { return !thing.def->is_apparel() && thing.def->is_weapon(); }

}  // namespace

bool is_outfit_stand(const Thing& thing) { return is_a(thing, "Building_OutfitStand"); }

Building* outfit_stand_at(const Map& map, Cell cell) {
  if (!cell.in_bounds(map.size())) return nullptr;
  Building* edifice = map.edifice_grid()[cell];
  return edifice != nullptr && edifice->outfit_stand.has_value() ? edifice : nullptr;
}

bool def_within_category(const DataPack& pack, const ThingDef& def, std::string_view category) {
  for (const std::string& name : def.thing_categories) {
    for (const ThingCategoryDef* c = pack.find<ThingCategoryDef>(name); c != nullptr; c = c->parent) {
      if (c->def_name == category) return true;
    }
  }
  return false;
}

bool filter_allows(const DataPack& pack, const ThingFilter& filter, const ThingDef& def) {
  if (!filter.allows(def)) return false;
  for (const std::string& name : filter.special_filters_to_disallow) {
    if (name.starts_with("AllowCorpses") || name == "AllowLargeCorpses") continue;
    if (name == "AllowChildOnlyApparel" || name == "AllowAdultOnlyApparel") {
      // SpecialThingFilterWorker_ChildOnlyApparel and _AdultOnlyApparel, both
      // under the Apparel category.
      const DevelopmentalStage only =
          name == "AllowChildOnlyApparel" ? DevelopmentalStage::Child : DevelopmentalStage::Adult;
      if (def.is_apparel() && def.apparel->developmental_stage_filter == only &&
          def_within_category(pack, def, "Apparel")) {
        return false;
      }
      continue;
    }
    throw std::logic_error("ThingFilter.Allows of " + def.def_name + " reads the special filter " + name +
                           ", which the sim does not model");
  }
  return true;
}

Thing* stand_held_weapon(const Building& stand) {
  for (Thing* held : stand_state(stand).held) {
    if (is_held_weapon(*held)) return held;
  }
  return nullptr;
}

bool stand_has_room_for_apparel(const DataPack& pack, const Building& stand, const ThingDef& apparel) {
  const BodyDef& human = pack.get<BodyDef>("Human");
  return std::ranges::all_of(stand_state(stand).held, [&](const Thing* held) {
    return !held->def->is_apparel() || can_wear_together(pack, apparel, *held->def, human);
  });
}

bool stand_can_ever_store(const DataPack& pack, const ThingDef& stand, const ThingDef& def) {
  const BuildingProperties& building = *stand.building;
  return !building.fixed_storage_settings.has_value() ||
         filter_allows(pack, building.fixed_storage_settings->filter, def);
}

bool stand_settings_allow(const DataPack& pack, const ThingDef& stand, const std::vector<std::string>& allowed_categories,
                          const ThingDef& def) {
  const BuildingProperties& building = *stand.building;
  // The settings' filter: the def's defaultStorageSettings copied at
  // PostMake, then ThingFilter.SetAllow of each allowed category.
  bool allowed = building.default_storage_settings.has_value() &&
                 filter_allows(pack, building.default_storage_settings->filter, def);
  for (const std::string& category : allowed_categories) {
    allowed = allowed || def_within_category(pack, def, category);
  }
  return allowed && stand_can_ever_store(pack, stand, def);
}

bool stand_accepts(const DataPack& pack, const Building& stand, const Thing& thing) {
  const OutfitStandState& state = stand_state(stand);
  const bool holds = std::ranges::find(state.held, &thing) != state.held.end();
  const bool allowed = stand_settings_allow(pack, *stand.def, state.allowed_categories, *thing.def);
  if (thing.def->is_apparel()) return allowed && (holds || stand_has_room_for_apparel(pack, stand, *thing.def));
  if (thing.def->is_weapon()) {
    if (!allowed) return false;
    return stand_held_weapon(stand) == nullptr || holds;
  }
  return false;
}

void stand_add(Building& stand, Thing& thing) {
  if (!stand.outfit_stand.has_value()) throw std::logic_error(describe(stand) + " is not an outfit stand");
  if (thing.spawned || thing.holder != nullptr || thing.destroyed) {
    throw std::logic_error("tried to add " + describe(thing) + " to " + describe(stand) + " while it is elsewhere");
  }
  if (is_held_weapon(thing) && stand_held_weapon(stand) != nullptr) {
    throw std::logic_error(describe(stand) + " already holds a weapon");
  }
  stand.outfit_stand->held.push_back(&thing);
  thing.holder = &stand;
}

void stand_remove(Building& stand, Thing& thing) {
  if (!stand.outfit_stand.has_value()) throw std::logic_error(describe(stand) + " is not an outfit stand");
  std::vector<Thing*>& held = stand.outfit_stand->held;
  const auto at = std::ranges::find(held, &thing);
  if (at == held.end()) throw std::logic_error(describe(stand) + " does not hold " + describe(thing));
  held.erase(at);
  thing.holder = nullptr;
}

void stand_drop_all(World& world, Building& stand, Cell pos) {
  // ThingOwner.TryDropAll copies the list, then drops each.
  const std::vector<Thing*> held = stand_state(stand).held;
  for (Thing* thing : held) {
    stand_remove(stand, *thing);
    if (!try_drop_spawn(world, *thing, pos, ThingPlaceMode::Near)) stand_add(stand, *thing);
  }
}

}  // namespace rwsim
