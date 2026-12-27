#include "rwsim/ai/think_tree.hpp"

#include "rwsim/data/pawn_kind_defs.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/core/parse.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/pawn.hpp"
#include "think_internal.hpp"

namespace rwsim {

// ---- ThinkNode ------------------------------------------------------------

float ThinkNode::get_priority(World&, AiContext&, Pawn&) const {
  if (priority < 0.0f) {
    throw std::logic_error("think node " + class_name + " has no priority for ThinkNode_PrioritySorter");
  }
  return priority;
}

bool ThinkNode::try_get_priority(World& world, AiContext& ctx, Pawn& pawn, float& value) const {
  if (!(priority >= 0.0f || overrides_get_priority())) {
    value = 0.0f;
    return false;
  }
  value = get_priority(world, ctx, pawn);
  return true;
}

ThinkResult ThinkNode_Priority::try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                                      const JobIssueParams& params) const {
  // The game catches and logs an exception from a sub node and goes on. The
  // sim lets every exception propagate as a defect but the game's own
  // NullReferenceException in a fight (GameNullReference).
  for (const std::shared_ptr<const ThinkNode>& node : sub_nodes) {
    try {
      ThinkResult result = node->try_issue_job_package(world, ctx, pawn, params);
      if (result.is_valid()) return result;
    } catch (const GameNullReference&) {
    }
  }
  return ThinkResult::no_job();
}

ThinkResult ThinkNode_Conditional::try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                                         const JobIssueParams& params) const {
  if (satisfied(world, ctx, pawn) == !invert) return ThinkNode_Priority::try_issue_job_package(world, ctx, pawn, params);
  return ThinkResult::no_job();
}

ThinkResult ThinkNode_JobGiver::try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                                      const JobIssueParams&) const {
  std::optional<Job> job = try_give_job(world, ctx, pawn);
  if (!job) return ThinkResult::no_job();
  ThinkResult result;
  result.job = std::move(job);
  result.source_node = this;
  return result;
}

ThinkResult ThinkNode_Unmodeled::try_issue_job_package(World&, AiContext&, Pawn&, const JobIssueParams&) const {
  return ThinkResult::no_job();
}

// ---- Field binding ----------------------------------------------------------

const Json* ThinkNodeFields::take(std::string_view key) {
  const Json* value = spec_.params.is_object() ? spec_.params.find(key) : nullptr;
  if (value != nullptr) taken_.emplace(key);
  return value;
}

const DataPack& ThinkNodeFields::require_pack() const {
  if (pack_ == nullptr) throw std::invalid_argument(spec_.class_name + " needs the pack to resolve a def");
  return *pack_;
}

bool ThinkNodeFields::boolean(std::string_view key, bool fallback) {
  const Json* value = take(key);
  if (value == nullptr) return fallback;
  if (value->is_bool()) return value->as_bool();
  bool out = false;
  if (!parse::to_bool(value->as_string(), out)) {
    throw std::invalid_argument(spec_.class_name + "." + std::string(key) + " is not a bool");
  }
  return out;
}

int ThinkNodeFields::integer(std::string_view key, int fallback) {
  const Json* value = take(key);
  if (value == nullptr) return fallback;
  if (value->is_int()) return value->as_int();
  int out = 0;
  if (!parse::to_int(value->as_string(), out)) {
    throw std::invalid_argument(spec_.class_name + "." + std::string(key) + " is not an int");
  }
  return out;
}

float ThinkNodeFields::number(std::string_view key, float fallback) {
  const Json* value = take(key);
  if (value == nullptr) return fallback;
  if (value->is_number()) return value->as_float();
  float out = 0.0f;
  if (!parse::to_float(value->as_string(), out)) {
    throw std::invalid_argument(spec_.class_name + "." + std::string(key) + " is not a float");
  }
  return out;
}

std::string ThinkNodeFields::string(std::string_view key, std::string fallback) {
  const Json* value = take(key);
  return value == nullptr ? fallback : value->as_string();
}

std::vector<std::string> ThinkNodeFields::strings(std::string_view key) {
  std::vector<std::string> result;
  const Json* value = take(key);
  if (value == nullptr) return result;
  for (const Json& item : value->as_array()) result.push_back(item.as_string());
  return result;
}

FloatRange ThinkNodeFields::float_range(std::string_view key, FloatRange fallback) {
  const Json* value = take(key);
  if (value == nullptr) return fallback;
  FloatRange out;
  if (!parse::float_range(value->as_string(), out.min, out.max)) throw_bad_field(key);
  return out;
}

IntRange ThinkNodeFields::int_range(std::string_view key, IntRange fallback) {
  const Json* value = take(key);
  if (value == nullptr) return fallback;
  IntRange out;
  if (!parse::int_range(value->as_string(), out.min, out.max)) {
    throw std::invalid_argument(spec_.class_name + "." + std::string(key) + " is not an IntRange");
  }
  return out;
}

void ThinkNodeFields::throw_bad_field(std::string_view key) const {
  throw std::invalid_argument("think node " + spec_.class_name + " has a bad value for " + std::string(key));
}

void ThinkNodeFields::finish() const {
  if (ignore_remaining_ || !spec_.params.is_object()) return;
  for (const JsonMember& member : spec_.params.as_object()) {
    if (!taken_.contains(member.key)) {
      throw std::invalid_argument("think node " + spec_.class_name + " has no field " + member.key);
    }
  }
}

// ---- Builder ----------------------------------------------------------------

const DataPack& ThinkTreeBuilder::pack() const {
  if (pack_ == nullptr) throw std::invalid_argument("building this think node needs the pack");
  return *pack_;
}

std::unique_ptr<ThinkNode> ThinkTreeBuilder::build(const ThinkNodeSpec& spec) {
  const auto& registry = think_node_registry();
  const auto factory = registry.find(spec.class_name);
  if (factory == registry.end()) {
    unknown_.insert(spec.class_name);
    // Still walk the sub nodes so one pass names every unknown class.
    for (const ThinkNodeSpec& sub : spec.sub_nodes) build(sub);
    return nullptr;
  }
  ThinkNodeFields fields(spec, pack_);
  std::unique_ptr<ThinkNode> node = factory->second(fields, *this);
  fields.finish();
  if (dynamic_cast<const ThinkNode_Unmodeled*>(node.get()) != nullptr) unmodeled_.insert(spec.class_name);
  node->class_name = spec.class_name;
  node->priority = spec.priority;
  node->tag = spec.tag;
  node->leave_joinable_lord_if_issues_job = spec.leave_joinable_lord_if_issues_job;
  for (const ThinkNodeSpec& sub : spec.sub_nodes) {
    std::unique_ptr<ThinkNode> child = build(sub);
    if (child == nullptr) continue;
    child->parent = node.get();
    node->sub_nodes.push_back(std::move(child));
  }
  return node;
}

std::unique_ptr<ThinkNode> ThinkTreeBuilder::copy_of_tree(const ThinkTreeDef& def) {
  if (!def.think_root) throw std::invalid_argument("ThinkTreeDef " + def.def_name + " has no thinkRoot");
  if (std::ranges::find(building_, &def) != building_.end()) {
    throw std::invalid_argument("ThinkTreeDef " + def.def_name + " includes itself through ThinkNode_Subtree");
  }
  building_.push_back(&def);
  std::unique_ptr<ThinkNode> root;
  if (def.def_name == "Mechanoid") {
    // The live mod patches this same point in Core's Mechanoid.xml.
    ThinkNodeSpec spec = *def.think_root;
    const auto queued = std::ranges::find(spec.sub_nodes, "ThinkNode_QueuedJob", &ThinkNodeSpec::class_name);
    if (queued == spec.sub_nodes.end()) throw std::invalid_argument("Mechanoid think tree has no queued job node");
    ThinkNodeSpec hook;
    hook.class_name = "ThinkNode_SubtreesByTag";
    hook.params = Json::object();
    hook.params.set("insertTag", std::string(kMechControlTag));
    spec.sub_nodes.insert(queued, std::move(hook));
    root = build(spec);
  } else {
    root = build(*def.think_root);
  }
  building_.pop_back();
  return root;
}

std::shared_ptr<const ThinkNode> ThinkTreeBuilder::shared_tree(const ThinkTreeDef& def) {
  const auto found = shared_trees_.find(&def);
  if (found != shared_trees_.end()) return found->second;
  std::shared_ptr<const ThinkNode> root = copy_of_tree(def);
  shared_trees_.emplace(&def, root);
  return root;
}

std::vector<std::shared_ptr<const ThinkNode>> ThinkTreeBuilder::trees_with_tag(std::string_view tag) {
  struct Match {
    float priority;
    std::shared_ptr<const ThinkNode> root;
  };
  std::vector<Match> matches;
  if (pack_ != nullptr) {
    for (const ThinkTreeDef& def : pack_->defs<ThinkTreeDef>()) {
      if (def.insert_tag == tag) matches.push_back({def.insert_priority, shared_tree(def)});
    }
  }
  for (const ThinkTreeInsert& insert : inserts_) {
    if (insert.insert_tag != tag) continue;
    if (insert.root == nullptr) throw std::invalid_argument("ThinkTreeInsert at " + insert.insert_tag + " has no root");
    matches.push_back({insert.insert_priority, insert.root});
  }
  // Enumerable.OrderByDescending is a stable sort.
  std::ranges::stable_sort(matches, [](const Match& a, const Match& b) { return a.priority > b.priority; });
  std::vector<std::shared_ptr<const ThinkNode>> roots;
  for (Match& match : matches) roots.push_back(std::move(match.root));
  return roots;
}

void ThinkTreeBuilder::require_no_unknown_classes() const {
  if (unknown_.empty()) return;
  std::string message = "think node classes with no registered node:";
  for (const std::string& name : unknown_) message += " " + name;
  throw std::invalid_argument(message);
}

// ---- Trees ------------------------------------------------------------------

const ThinkNode* ThinkTrees::find_root(const ThinkTreeDef& def) const {
  for (const Tree& tree : trees_) {
    if (tree.def == &def) return tree.root.get();
  }
  return nullptr;
}

const ThinkNode& ThinkTrees::root(const ThinkTreeDef& def) const {
  const ThinkNode* found = find_root(def);
  if (found == nullptr) throw std::out_of_range("think tree " + def.def_name + " was not built");
  return *found;
}

void ThinkTrees::set_root(const ThinkTreeDef& def, std::shared_ptr<const ThinkNode> root) {
  if (root == nullptr) throw std::invalid_argument("think tree " + def.def_name + " needs a root");
  for (Tree& tree : trees_) {
    if (tree.def == &def) {
      tree.root = std::move(root);
      return;
    }
  }
  trees_.push_back({&def, std::move(root)});
}

ThinkTrees build_think_trees(const DataPack& pack, std::span<const ThinkTreeInsert> inserts,
                             const ThinkTreeBuildOptions& options) {
  ThinkTreeBuilder builder(&pack, inserts);
  std::vector<const DutyDef*> duties;
  for (const std::string& name : options.duties) duties.push_back(&pack.get<DutyDef>(name));
  builder.set_duties(std::move(duties));
  ThinkTrees trees;
  for (const std::string& name : options.trees) {
    const ThinkTreeDef& def = pack.get<ThinkTreeDef>(name);
    trees.trees_.push_back({&def, builder.copy_of_tree(def)});
  }
  builder.require_no_unknown_classes();
  trees.unmodeled_.assign(builder.unmodeled_classes().begin(), builder.unmodeled_classes().end());
  for (const ThinkTreeInsert& insert : inserts) {
    if (!insert.drives_pawns) continue;
    auto conditional = std::dynamic_pointer_cast<const ThinkNode_Conditional>(insert.root);
    if (conditional == nullptr) {
      throw std::invalid_argument("a think tree insert that drives pawns needs a ThinkNode_Conditional root");
    }
    trees.driving_.push_back(std::move(conditional));
  }
  return trees;
}

bool ThinkTrees::externally_driven(World& world, AiContext& ctx, Pawn& pawn) const {
  for (const auto& root : driving_) {
    if (root->satisfied(world, ctx, pawn) != root->invert) return true;
  }
  return false;
}

std::shared_ptr<const ThinkNode> make_think_node(const DataPack& pack, const ThinkNodeSpec& spec,
                                                 std::span<const ThinkTreeInsert> inserts,
                                                 std::span<const DutyDef* const> duties) {
  ThinkTreeBuilder builder(&pack, inserts);
  builder.set_duties(std::vector<const DutyDef*>(duties.begin(), duties.end()));
  std::shared_ptr<const ThinkNode> node = builder.build(spec);
  builder.require_no_unknown_classes();
  return node;
}

bool think_node_class_registered(std::string_view class_name) {
  return think_node_registry().contains(class_name);
}

namespace {

ThinkNodeSpec spec_from(const Json& json) {
  ThinkNodeSpec spec;
  spec.params = Json::object();
  for (const JsonMember& member : json.as_object()) {
    const std::string& key = member.key;
    const Json& value = member.value;
    if (key == "@Class") {
      spec.class_name = value.as_string();
    } else if (key == "subNodes") {
      for (const Json& sub : value.as_array()) spec.sub_nodes.push_back(spec_from(sub));
    } else if (key == "priority") {
      if (!parse::to_float(value.as_string(), spec.priority)) throw std::invalid_argument("priority is not a float");
    } else if (key == "tag") {
      spec.tag = value.as_string();
    } else if (key == "leaveJoinableLordIfIssuesJob") {
      if (!parse::to_bool(value.as_string(), spec.leave_joinable_lord_if_issues_job)) {
        throw std::invalid_argument("leaveJoinableLordIfIssuesJob is not a bool");
      }
    } else {
      spec.params.as_object().push_back(JsonMember{key, value});
    }
  }
  if (spec.class_name.empty()) throw std::invalid_argument("think node spec has no @Class");
  return spec;
}

}  // namespace

ThinkNodeSpec think_node_spec_from_json(std::string_view json) { return spec_from(Json::parse(json)); }

// ---- The pawn's trees ---------------------------------------------------------

const ThinkTreeDef* main_think_tree(const Pawn& pawn) {
  return pawn.mutant != nullptr ? pawn.mutant->think_tree : race_props(pawn).think_tree_main;
}

const ThinkTreeDef* constant_think_tree(const Pawn& pawn) {
  return pawn.mutant != nullptr ? pawn.mutant->think_tree_constant : race_props(pawn).think_tree_constant;
}

const ThinkNode& main_think_root(const AiContext& ctx, const Pawn& pawn) {
  if (ctx.trees == nullptr) throw std::logic_error("the AiContext has no think trees");
  const ThinkTreeDef* def = main_think_tree(pawn);
  if (def == nullptr) throw std::logic_error(describe(pawn) + " has no thinkTreeMain");
  return ctx.trees->root(*def);
}

const ThinkNode* constant_think_root(const AiContext& ctx, const Pawn& pawn) {
  const ThinkTreeDef* def = constant_think_tree(pawn);
  if (def == nullptr) return nullptr;
  if (ctx.trees == nullptr) throw std::logic_error("the AiContext has no think trees");
  return &ctx.trees->root(*def);
}

}  // namespace rwsim
