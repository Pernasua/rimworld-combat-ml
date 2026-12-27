#pragma once

// The think tree builder and the field binder the node factories use
// (think_tree.cpp, think_nodes.cpp). Private to the ai area's sources.

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/ai/think_tree.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/world/thing_request.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "rwsim/data/enum_util.hpp"
#include "rwsim/data/job_defs.hpp"

namespace rwsim {

// Binds a node class's own XML fields from ThinkNodeSpec::params. Every field
// the class declares is read with its C# default; a field the class does not
// declare throws from finish(), so a pack field is never dropped unseen.
class ThinkNodeFields {
 public:
  ThinkNodeFields(const ThinkNodeSpec& spec, const DataPack* pack) : spec_(spec), pack_(pack) {}

  bool boolean(std::string_view key, bool fallback);
  int integer(std::string_view key, int fallback);
  float number(std::string_view key, float fallback);
  std::string string(std::string_view key, std::string fallback = {});
  std::vector<std::string> strings(std::string_view key);
  IntRange int_range(std::string_view key, IntRange fallback);
  FloatRange float_range(std::string_view key, FloatRange fallback);
  template <NamedEnum E>
  E enumeration(std::string_view key, E fallback) {
    const Json* value = take(key);
    if (value == nullptr) return fallback;
    E out = fallback;
    if (!parse_enum(value->as_string(), out)) throw_bad_field(key);
    return out;
  }
  // An unmodeled class reads none of its fields.
  void ignore_remaining() { ignore_remaining_ = true; }
  // A def reference by name; null when absent. Throws when the pack is
  // missing or does not hold the def.
  template <class T>
  const T* def(std::string_view key) {
    const Json* value = take(key);
    if (value == nullptr) return nullptr;
    return &require_pack().template get<T>(value->as_string());
  }
  template <class T>
  std::vector<const T*> defs(std::string_view key) {
    std::vector<const T*> result;
    for (const std::string& name : strings(key)) result.push_back(&require_pack().template get<T>(name));
    return result;
  }

  void finish() const;
  const ThinkNodeSpec& spec() const { return spec_; }

 private:
  const Json* take(std::string_view key);
  const DataPack& require_pack() const;
  [[noreturn]] void throw_bad_field(std::string_view key) const;

  const ThinkNodeSpec& spec_;
  const DataPack* pack_;
  std::set<std::string, std::less<>> taken_;
  bool ignore_remaining_ = false;
};

using ThinkNodeFactory = std::unique_ptr<ThinkNode> (*)(ThinkNodeFields&, ThinkTreeBuilder&);

// The registry: class name to factory. Unmodeled classes map to the
// ThinkNode_Unmodeled factory (think_nodes.cpp).
const std::map<std::string, ThinkNodeFactory, std::less<>>& think_node_registry();
// The ThinkNode_Unmodeled factory, for a class modelled under one ruleset
// only (JobGiver_KeepLyingDown).
std::unique_ptr<ThinkNode> make_unmodeled(ThinkNodeFields& fields, ThinkTreeBuilder& builder);

class ThinkTreeBuilder {
 public:
  ThinkTreeBuilder(const DataPack* pack, std::span<const ThinkTreeInsert> inserts) : pack_(pack), inserts_(inserts) {}

  // One node and its sub nodes. An unregistered class is recorded and
  // yields null, so one pass can report every unknown class.
  std::unique_ptr<ThinkNode> build(const ThinkNodeSpec& spec);
  // A fresh copy of a pack tree's root (ThinkNode_Subtree's DeepCopy).
  std::unique_ptr<ThinkNode> copy_of_tree(const ThinkTreeDef& def);
  // The roots ThinkNode_SubtreesByTag runs for a tag, by insertPriority
  // descending: the pack trees in def order, then the inserts in order.
  std::vector<std::shared_ptr<const ThinkNode>> trees_with_tag(std::string_view tag);
  // The duties ThinkNode_Duty and ThinkNode_DutyConstant resolve.
  void set_duties(std::vector<const DutyDef*> duties) { duties_ = std::move(duties); }
  const std::vector<const DutyDef*>& duties() const { return duties_; }
  // The shared root of a pack tree, built once.
  std::shared_ptr<const ThinkNode> shared_tree(const ThinkTreeDef& def);

  const DataPack& pack() const;
  bool has_pack() const { return pack_ != nullptr; }
  const std::set<std::string>& unknown_classes() const { return unknown_; }
  const std::set<std::string>& unmodeled_classes() const { return unmodeled_; }
  // Throws std::invalid_argument naming every unknown class, sorted.
  void require_no_unknown_classes() const;

 private:
  const DataPack* pack_;
  std::span<const ThinkTreeInsert> inserts_;
  std::vector<const DutyDef*> duties_;
  std::vector<const ThinkTreeDef*> building_;
  std::map<const ThinkTreeDef*, std::shared_ptr<const ThinkNode>> shared_trees_;
  std::set<std::string> unknown_;
  std::set<std::string> unmodeled_;
};

// GenClosest.ClosestThingReachable from the pawn (no custom set): the
// closest thing the request matches within the distance that the traversal
// reaches and the validator passes, region by region over the first
// search_regions_max regions (30 when not positive), then, for -1, over the
// map (ce_reload.cpp).
Thing* closest_thing_reachable(const Pawn& pawn, const ThingRequest& request, PathEndMode mode,
                               const TraverseParms& parms, float max_distance,
                               const std::function<bool(Thing&)>& validator, int search_regions_max = -1,
                               bool look_in_haul_sources = false);

}  // namespace rwsim
