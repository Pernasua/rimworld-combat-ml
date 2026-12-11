#include "rwsim/world/lister_things.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

namespace {

void remove_first(std::vector<Thing*>& list, const Thing* thing) {
  const auto it = std::ranges::find(list, thing);
  if (it != list.end()) list.erase(it);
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
}

void ListerThings::remove(Thing& thing) {
  if (use_ == ListerThingsUse::Region && thing.def->category == ThingCategory::Projectile) return;
  if (const auto it = lists_by_def_.find(thing.def); it != lists_by_def_.end()) remove_first(it->second, &thing);
  for (const ThingRequestGroup group : supported_thing_request_groups()) {
    if (stores(group) && includes(group, *thing.def)) {
      remove_first(lists_by_group_[static_cast<std::size_t>(group)], &thing);
    }
  }
}

bool ListerThings::contains(const Thing& thing) const {
  return std::ranges::find(all_things(), &thing) != all_things().end();
}

void ListerThings::clear() {
  lists_by_def_.clear();
  for (std::vector<Thing*>& list : lists_by_group_) list.clear();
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
