#include "rwsim/world/lister_things.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/power_net.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim {

namespace {

constexpr float kStructureCoverFillPercent = 0.2f;

template <class T>
void remove_first(std::vector<T>& list, const Thing* thing) {
  const auto it = std::ranges::find(list, thing);
  if (it != list.end()) list.erase(it);
}

bool is_blocking_edifice(const Thing& thing) {
  const Building* building = as_building(thing);
  if (building == nullptr || !building->def->is_edifice()) return false;
  return building->door.has_value() || building->def->passability == Traversability::Impassable ||
         (building->def->building.has_value() && building->def->building->is_fence);
}

bool is_combat_structure_candidate(const Thing& thing) {
  const ThingDef& def = *thing.def;
  if (const Building* building = as_building(thing)) {
    if (is_untargetable_power_infrastructure(def)) return false;
    const bool turret = def.building.has_value() && def.building->is_turret();
    const bool cover = def.passability != Traversability::Impassable && def.fill_percent >= kStructureCoverFillPercent;
    return turret || building->door.has_value() || cover || has_power_trader(def) ||
           has_comp_class(def, "CompPowerBattery") || building->explosive.has_value() || is_exposed_power_target(def);
  }
  return def.category == ThingCategory::Item && thing.explosive.has_value() && def.use_hit_points && def.destroyable;
}

bool is_hazard_candidate(const Thing& thing) {
  if (as_fire(thing) != nullptr) return true;
  if (thing.explosive || thing.hunter_drone) return true;
  if (const Building* building = as_building(thing); building != nullptr && building->power.has_value()) return true;
  if (as_projectile(thing) != nullptr || thing.projectile_ce.has_value()) {
    return thing.def->projectile.has_value() && thing.def->projectile->explosion_radius > 0.0f;
  }
  return false;
}

bool is_lifespan_impassable(const Thing& thing) {
  return thing.kind == ThingKind::Building && thing.def->passability == Traversability::Impassable &&
         thing.def->comp_properties<CompProperties_Lifespan>() != nullptr;
}

bool is_mannable_turret(const Thing& thing) {
  const Building* building = as_building(thing);
  return building != nullptr && building->mannable.has_value() && building->turret.has_value() &&
         includes(ThingRequestGroup::BuildingArtificial, *building->def);
}

bool is_outfit_stand(const Thing& thing) {
  const Building* building = as_building(thing);
  return building != nullptr && building->outfit_stand.has_value() &&
         includes(ThingRequestGroup::BuildingArtificial, *building->def);
}

}  // namespace

bool ListerThings::stores(ThingRequestGroup group) const {
  return use_ != ListerThingsUse::Region || store_in_region(group);
}

void ListerThings::add(Thing& thing) {
  // EverListable: a region keeps no projectile (motes are never made).
  if (use_ == ListerThingsUse::Region && thing.def->category == ThingCategory::Projectile) return;
  lists_by_def_[thing.def].push_back(&thing);
  for (const ThingRequestGroup group : supported_thing_request_groups()) {
    if (stores(group) && includes(group, *thing.def)) {
      lists_by_group_[static_cast<std::size_t>(group)].push_back(&thing);
    }
  }
  if (use_ == ListerThingsUse::Global) {
    if (is_blocking_edifice(thing)) ++blocking_edifice_count_;
    if (is_combat_structure_candidate(thing)) combat_structure_candidates_.push_back(&thing);
    if (is_hazard_candidate(thing)) hazard_candidates_.push_back(&thing);
    if (is_lifespan_impassable(thing)) lifespan_impassable_buildings_.push_back(&thing);
    if (is_mannable_turret(thing)) mannable_turrets_.push_back(as_building(thing));
    if (is_outfit_stand(thing)) outfit_stands_.push_back(as_building(thing));
  }
}

void ListerThings::remove(Thing& thing) {
  if (use_ == ListerThingsUse::Region && thing.def->category == ThingCategory::Projectile) return;
  if (const auto it = lists_by_def_.find(thing.def); it != lists_by_def_.end()) remove_first(it->second, &thing);
  for (const ThingRequestGroup group : supported_thing_request_groups()) {
    if (stores(group) && includes(group, *thing.def)) {
      remove_first(lists_by_group_[static_cast<std::size_t>(group)], &thing);
    }
  }
  if (use_ == ListerThingsUse::Global) {
    if (is_blocking_edifice(thing) && blocking_edifice_count_ > 0) --blocking_edifice_count_;
    if (is_combat_structure_candidate(thing)) remove_first(combat_structure_candidates_, &thing);
    if (is_hazard_candidate(thing)) remove_first(hazard_candidates_, &thing);
    if (is_lifespan_impassable(thing)) remove_first(lifespan_impassable_buildings_, &thing);
    if (is_mannable_turret(thing)) remove_first(mannable_turrets_, &thing);
    if (is_outfit_stand(thing)) remove_first(outfit_stands_, &thing);
  }
}

bool ListerThings::contains(const Thing& thing) const {
  return std::ranges::find(all_things(), &thing) != all_things().end();
}

void ListerThings::clear() {
  lists_by_def_.clear();
  for (std::vector<Thing*>& list : lists_by_group_) list.clear();
  blocking_edifice_count_ = 0;
  combat_structure_candidates_.clear();
  hazard_candidates_.clear();
  lifespan_impassable_buildings_.clear();
  mannable_turrets_.clear();
  outfit_stands_.clear();
}

const std::vector<Thing*>& ListerThings::things_of_def(const ThingDef* def) const {
  if (def != nullptr && def->def_name == "MinifiedThing") {
    throw std::logic_error("ThingsOfDef of MinifiedThing; the MinifiedThing group lists those");
  }
  return things_matching(ThingRequest::for_def(def));
}

bool ListerThings::any_thing_with_def(const ThingDef* def) const {
  const auto it = lists_by_def_.find(def);
  return it != lists_by_def_.end() && !it->second.empty();
}

const std::vector<Thing*>& ListerThings::things_matching(const ThingRequest& request) const {
  if (request.single_def != nullptr) {
    const auto it = lists_by_def_.find(request.single_def);
    return it != lists_by_def_.end() ? it->second : empty_;
  }
  if (request.group == ThingRequestGroup::Undefined) throw std::logic_error("Invalid ThingRequest: undefined");
  require_supported(request.group);
  if (!stores(request.group)) {
    throw std::logic_error("ThingRequestGroup " + enum_name(request.group) + " is never stored in regions");
  }
  return group_list(request.group);
}

}  // namespace rwsim
