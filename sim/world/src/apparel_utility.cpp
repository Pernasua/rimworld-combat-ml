#include "rwsim/world/apparel_utility.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>

#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"

namespace rwsim {

namespace {

std::vector<const BodyPartGroupDef*> interfering_groups(const ThingDef& apparel, const BodyDef& body,
                                                         const std::vector<const BodyPartGroupDef*>& relevant_groups) {
  std::vector<const BodyPartGroupDef*> result;
  for (const BodyPartRecord* part : body.all_parts) {
    bool includes_apparel_group = false;
    for (const BodyPartGroupDef* group : apparel.apparel->body_part_groups) {
      if (std::ranges::find(part->groups, group) != part->groups.end()) {
        includes_apparel_group = true;
        break;
      }
    }
    if (!includes_apparel_group) continue;
    for (const BodyPartGroupDef* group : part->groups) {
      if (std::ranges::find(relevant_groups, group) != relevant_groups.end() &&
          std::ranges::find(result, group) == result.end()) {
        result.push_back(group);
      }
    }
  }
  return result;
}

template <class Def>
std::uint64_t def_mask(const std::vector<const Def*>& defs, const std::vector<const Def*>& positions) {
  std::uint64_t mask = 0;
  for (const Def* def : defs) {
    const auto it = std::ranges::find(positions, def);
    if (it != positions.end()) mask |= std::uint64_t{1} << (it - positions.begin());
  }
  return mask;
}

struct ApparelCompatibility {
  struct Item {
    const ThingDef* def = nullptr;
    std::uint64_t layers = 0;
    std::uint64_t groups = 0;
  };
  struct Body {
    const BodyDef* def = nullptr;
    std::array<std::uint64_t, 64> overlaps{};
  };

  explicit ApparelCompatibility(const DataPack& pack) : groups(relevant_apparel_groups(pack)) {
    if (groups.size() > 64) return;
    std::vector<const ApparelLayerDef*> layers;
    for (const ThingDef& def : pack.defs<ThingDef>()) {
      if (!def.apparel) continue;
      for (const ApparelLayerDef* layer : def.apparel->layers) {
        if (std::ranges::find(layers, layer) == layers.end()) layers.push_back(layer);
      }
    }
    if (layers.size() > 64) return;

    items.resize(pack.defs<ThingDef>().size());
    for (const ThingDef& def : pack.defs<ThingDef>()) {
      if (!def.apparel) continue;
      items[def.index] = {&def, def_mask(def.apparel->layers, layers), def_mask(def.apparel->body_part_groups, groups)};
    }
    bodies.resize(pack.defs<BodyDef>().size());
    for (const BodyDef& def : pack.defs<BodyDef>()) {
      Body& body = bodies[def.index];
      body.def = &def;
      for (const BodyPartRecord* part : def.all_parts) {
        const std::uint64_t part_groups = def_mask(part->groups, groups);
        for (std::uint64_t remaining = part_groups; remaining != 0; remaining &= remaining - 1) {
          body.overlaps[std::countr_zero(remaining)] |= part_groups;
        }
      }
    }
  }

  std::vector<const BodyPartGroupDef*> groups;
  std::vector<Item> items;
  std::vector<Body> bodies;
};

}  // namespace

std::vector<const BodyPartGroupDef*> relevant_apparel_groups(const DataPack& pack) {
  std::vector<const BodyPartGroupDef*> groups;
  for (const ThingDef& def : pack.defs<ThingDef>()) {
    if (!def.apparel.has_value()) continue;
    for (const BodyPartGroupDef* group : def.apparel->body_part_groups) {
      if (std::ranges::find(groups, group) == groups.end()) groups.push_back(group);
    }
  }
  return groups;
}

bool can_wear_together(const ThingDef& a, const ThingDef& b, const BodyDef& body,
                       const std::vector<const BodyPartGroupDef*>& relevant_groups) {
  bool share_layer = false;
  for (const ApparelLayerDef* layer : a.apparel->layers) {
    if (std::ranges::find(b.apparel->layers, layer) != b.apparel->layers.end()) {
      share_layer = true;
      break;
    }
  }
  if (!share_layer) return true;
  const std::vector<const BodyPartGroupDef*> a_interfering = interfering_groups(a, body, relevant_groups);
  const std::vector<const BodyPartGroupDef*> b_interfering = interfering_groups(b, body, relevant_groups);
  for (const BodyPartGroupDef* group : a.apparel->body_part_groups) {
    if (std::ranges::find(b_interfering, group) != b_interfering.end()) return false;
  }
  for (const BodyPartGroupDef* group : b.apparel->body_part_groups) {
    if (std::ranges::find(a_interfering, group) != a_interfering.end()) return false;
  }
  return true;
}

bool can_wear_together(const DataPack& pack, const ThingDef& a, const ThingDef& b, const BodyDef& body) {
  const auto& compatibility = pack.derived<ApparelCompatibility>();
  if (a.index >= compatibility.items.size() || b.index >= compatibility.items.size() ||
      body.index >= compatibility.bodies.size()) {
    return can_wear_together(a, b, body, compatibility.groups);
  }
  const auto& first = compatibility.items[a.index];
  const auto& second = compatibility.items[b.index];
  const auto& covered = compatibility.bodies[body.index];
  if (first.def != &a || second.def != &b || covered.def != &body) {
    return can_wear_together(a, b, body, compatibility.groups);
  }
  if ((first.layers & second.layers) == 0) return true;

  // A shared body part is symmetric when both items' groups belong to the pack.
  for (std::uint64_t remaining = first.groups; remaining != 0; remaining &= remaining - 1) {
    if ((covered.overlaps[std::countr_zero(remaining)] & second.groups) != 0) return false;
  }
  return true;
}

}  // namespace rwsim
