#include "rwsim/data/body_defs.hpp"

#include <cmath>

#include "rwsim/data/data_pack.hpp"

namespace rwsim {

// BodyPartRecord.IsInGroup.
bool BodyPartRecord::is_in_group(const BodyPartGroupDef* group) const {
  for (const BodyPartGroupDef* own : groups) {
    if (own == group) return true;
  }
  return false;
}

// BodyDef.GetPartsWithTag.
std::vector<const BodyPartRecord*> BodyDef::parts_with_tag(const BodyPartTagDef* tag) const {
  std::vector<const BodyPartRecord*> result;
  for (const BodyPartRecord* part : all_parts) {
    for (const BodyPartTagDef* own : part->def->tags) {
      if (own == tag) {
        result.push_back(part);
        break;
      }
    }
  }
  return result;
}

// BodyDef.GetPartsWithDef.
std::vector<const BodyPartRecord*> BodyDef::parts_with_def(const BodyPartDef* part_def) const {
  std::vector<const BodyPartRecord*> result;
  for (const BodyPartRecord* part : all_parts) {
    if (part->def == part_def) result.push_back(part);
  }
  return result;
}

// BodyDef.HasPartWithTag.
bool BodyDef::has_part_with_tag(const BodyPartTagDef* tag) const {
  for (const BodyPartRecord* part : all_parts) {
    for (const BodyPartTagDef* own : part->def->tags) {
      if (own == tag) return true;
    }
  }
  return false;
}

const std::vector<const BodyPartRecord*>& BodyDef::parts_in_group(const BodyPartGroupDef& group) const {
  static const std::vector<const BodyPartRecord*> kNone;
  return group.index < parts_by_group_.size() ? parts_by_group_[group.index] : kNone;
}

// BodyDef.ResolveReferences, and the group lists.
void BodyDef::resolve_references(const DataPack& pack) {
  all_parts.clear();
  parts_vulnerable_to_frostbite.clear();
  if (core_part.has_value()) cache_data_recursive(*core_part);
  parts_by_group_.assign(pack.defs<BodyPartGroupDef>().size(), {});
  for (const BodyPartRecord* part : all_parts) {
    if (part->def->frostbite_vulnerability > 0.0f) parts_vulnerable_to_frostbite.push_back(part);
    for (const BodyPartGroupDef* group : part->groups) {
      if (group == nullptr) continue;
      std::vector<const BodyPartRecord*>& in_group = parts_by_group_[group->index];
      if (in_group.empty() || in_group.back() != part) in_group.push_back(part);
    }
  }
}

// BodyDef.CacheDataRecursive: parent links, absolute coverage, inherited height
// and depth, and the pre-order part list.
void BodyDef::cache_data_recursive(BodyPartRecord& node) {
  // The game logs an error and leaves the subtree out of AllParts; the binder
  // already counted the missing BodyPartDef reference.
  if (node.def == nullptr) return;
  node.body = this;
  for (BodyPartRecord& child : node.parts) child.parent = &node;
  node.coverage_abs_with_children = node.parent != nullptr ? node.parent->coverage_abs_with_children * node.coverage : 1.0f;
  float remainder = 1.0f;
  for (const BodyPartRecord& child : node.parts) remainder -= child.coverage;
  if (std::fabs(remainder) < 1e-05f) remainder = 0.0f;
  if (remainder <= 0.0f) remainder = 0.0f;
  node.coverage_abs = node.coverage_abs_with_children * remainder;
  if (node.height == BodyPartHeight::Undefined) node.height = BodyPartHeight::Middle;
  if (node.depth == BodyPartDepth::Undefined) node.depth = BodyPartDepth::Outside;
  for (BodyPartRecord& child : node.parts) {
    if (child.height == BodyPartHeight::Undefined) child.height = node.height;
    if (child.depth == BodyPartDepth::Undefined) child.depth = node.depth;
  }
  node.index = static_cast<int>(all_parts.size());
  all_parts.push_back(&node);
  for (BodyPartRecord& child : node.parts) cache_data_recursive(child);
}

}  // namespace rwsim
