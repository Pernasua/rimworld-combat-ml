#pragma once

// Verse.AI.ThinkNode, ThinkResult, JobIssueParams, ThinkNode_JobGiver,
// ThinkNode_Conditional and the think trees of the pack (Verse.ThinkTreeDef)
// built through a registry keyed by the node's class name.
//
// Nodes are immutable and shared by every pawn, as in the game; per-pawn
// state lives in MindState and AiState. A node class binds its XML fields
// from ThinkNodeSpec::params with the C# defaults. make_think_node throws
// std::invalid_argument for a class the registry does not know, and
// build_think_trees reports every unknown class of the trees it resolves in
// one error, so a tree is never built with a node missing. The registry is
// the table in think_nodes.cpp; an out-of-scope class goes there as
// ThinkNode_Unmodeled, which keeps its class name and issues no job.

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/ai/ai_state.hpp"

namespace rwsim {

class World;
class DataPack;
struct AiContext;
struct Pawn;
struct ThinkNodeSpec;
class ThinkTreeBuilder;

// Verse.AI.ThinkResult.
struct ThinkResult {
  std::optional<Job> job;
  const ThinkNode* source_node = nullptr;
  std::optional<JobTag> tag;
  bool from_queue = false;

  bool is_valid() const { return job.has_value(); }
  static ThinkResult no_job() { return {}; }
};

// Verse.AI.JobIssueParams.
struct JobIssueParams {
  float max_dist_to_squad_flag = 0.0f;
  bool ignore_queue = false;
};

// Verse.AI.ThinkNode.
class ThinkNode {
 public:
  ThinkNode() = default;
  ThinkNode(const ThinkNode&) = delete;
  ThinkNode& operator=(const ThinkNode&) = delete;
  virtual ~ThinkNode() = default;

  // ThinkNode.TryIssueJobPackage.
  virtual ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                            const JobIssueParams& params) const = 0;
  // ThinkNode.GetPriority: the bound priority; a node without one and
  // without an override throws (the game logs an error and answers 0).
  virtual float get_priority(World& world, AiContext& ctx, Pawn& pawn) const;
  // ThinkNode.TryGetPriority: hasPriority is a bound priority or a class
  // that overrides GetPriority.
  bool try_get_priority(World& world, AiContext& ctx, Pawn& pawn, float& value) const;

  // The C# class name the node was made from.
  std::string class_name;
  // ThinkNode.subNodes, priority, tag, leaveJoinableLordIfIssuesJob and parent.
  std::vector<std::shared_ptr<const ThinkNode>> sub_nodes;
  float priority = -1.0f;
  std::string tag;
  bool leave_joinable_lord_if_issues_job = false;
  const ThinkNode* parent = nullptr;

 protected:
  // Whether the class overrides GetPriority (ThinkNode's constructor tests it
  // by reflection for hasPriority).
  virtual bool overrides_get_priority() const { return false; }
};

// Verse.AI.ThinkNode_Priority: the first sub node that issues a job wins.
class ThinkNode_Priority : public ThinkNode {
 public:
  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override;
};

// Verse.AI.ThinkNode_Conditional: its sub nodes run as a priority list when
// Satisfied differs from invert.
class ThinkNode_Conditional : public ThinkNode_Priority {
 public:
  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override;
  virtual bool satisfied(World& world, AiContext& ctx, Pawn& pawn) const = 0;

  bool invert = false;
};

// Verse.AI.ThinkNode_JobGiver: a leaf that gives one job or none.
// reportStringOverride and crawlingReportStringOverride are report text,
// which the sim does not keep.
class ThinkNode_JobGiver : public ThinkNode {
 public:
  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override;
  virtual std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const = 0;
};

// A node of a class the sim leaves out (needs, work, joy, social life and
// the rest, docs/ARCHITECTURE.md ai Deferred): it keeps its class name and
// issues no job.
class ThinkNode_Unmodeled : public ThinkNode {
 public:
  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override;
};

// Verse.ThinkTreeDef with its insertTag and insertPriority, for a tree added
// in code: the env passes one at Humanlike_PostMentalState whose root is a
// node class it defines. A tree inserted this way is resolved by the caller.
struct ThinkTreeInsert {
  std::string insert_tag;
  float insert_priority = 0.0f;
  std::shared_ptr<const ThinkNode> root;
  // The insert drives the pawns its root, a ThinkNode_Conditional, takes (the
  // env's external control: the policy's and the bots' pawns). A rule the
  // game applies outside the think tree that moves a pawn on its own (Combat
  // Extended's run for cover) leaves such a pawn to its controller
  // (ThinkTrees::externally_driven).
  bool drives_pawns = false;
};

// Which pack trees and duties build_think_trees resolves. The defaults are the
// main and constant combat trees, plus the duties used in scenarios.
inline constexpr std::string_view kMechControlTag = "Mechanoid_PostMentalState";

struct ThinkTreeBuildOptions {
  std::vector<std::string> trees{
      "Humanlike", "HumanlikeConstant", "Mechanoid", "MechConstant", "WarUrchinConstant",
      "Animal", "AnimalConstant", "Dryad", "Insect",
      "InsectConstant", "Drone", "HunterDroneConstant", "WaspDroneConstant", "SentryDroneConstant",
      "Gorehulk", "GorehulkConstant", "Devourer", "DevourerConstant", "Fleshbeast", "FleshbeastConstant",
      "FleshmassNucleus", "FleshmassNucleusConstant",
      "Shambler", "ShamblerConstant", "Ghoul", "GhoulConstant", "Noctol", "NoctolConstant",
      "Nociosphere", "NociosphereConstant", "Revenant", "RevenantConstant",
      "Chimera", "ChimeraConstant", "Metalhorror", "MetalhorrorConstant", "Sightstealer", "SightstealerConstant"};
  std::vector<std::string> duties{"AssaultColony",         "Defend",          "DefendBase",
                                  "Escort",                "Follow",          "HuntEnemiesIndividual",
                                  "HuntDownColonists",     "ExitMapBest",     "ExitMapRandom",
                                  "ExitMapBestAndDefendSelf", "ExitMapNearDutyTarget", "Idle",
                                  "IdleNoInteraction",     "WanderClose_NoNeeds", "ManClosestTurret",
                                  "GorehulkAssault", "DevourerAssault", "FleshbeastAssault", "ChimeraAttack",
                                  "SightstealerAssault", "ShamblerSwarm", "WanderNest"};
};

// The resolved trees: one root per built ThinkTreeDef (Verse.ThinkTreeDef.
// ResolveReferences), the duty nodes, and the classes built as unmodeled.
class ThinkTrees {
 public:
  // The root of a built tree; throws std::out_of_range for a tree not built.
  const ThinkNode& root(const ThinkTreeDef& def) const;
  const ThinkNode* find_root(const ThinkTreeDef& def) const;
  // The ThinkNode_Unmodeled classes built, sorted.
  const std::vector<std::string>& unmodeled_classes() const { return unmodeled_; }
  // A tree built in code (make_think_node) as the root of a def, replacing a
  // built one: tests and tools give pawns small trees this way.
  void set_root(const ThinkTreeDef& def, std::shared_ptr<const ThinkNode> root);
  // Whether an insert that drives pawns (ThinkTreeInsert::drives_pawns) takes
  // the pawn now: its root conditional passes (Satisfied differs from
  // invert).
  bool externally_driven(World& world, AiContext& ctx, Pawn& pawn) const;

 private:
  friend ThinkTrees build_think_trees(const DataPack& pack, std::span<const ThinkTreeInsert> inserts,
                                      const ThinkTreeBuildOptions& options);
  struct Tree {
    const ThinkTreeDef* def = nullptr;
    std::shared_ptr<const ThinkNode> root;
  };
  std::vector<Tree> trees_;
  std::vector<std::string> unmodeled_;
  // The roots of the inserts that drive pawns.
  std::vector<std::shared_ptr<const ThinkNode_Conditional>> driving_;
};

// Builds the trees and duties the options name, with the inserts joined to
// the pack trees of their tag. Throws std::invalid_argument naming every
// unregistered class met, sorted, before returning anything.
ThinkTrees build_think_trees(const DataPack& pack, std::span<const ThinkTreeInsert> inserts,
                             const ThinkTreeBuildOptions& options = {});

// The node registry's factory: one node (and its sub nodes) from a spec, for
// trees built in code and for the env's duty steps. Def references and
// ThinkNode_Subtree resolve in the pack; ThinkNode_SubtreesByTag joins the
// inserts to the pack trees of its tag, and ThinkNode_Duty and
// ThinkNode_DutyConstant resolve the duties given. Throws
// std::invalid_argument naming every unregistered class.
std::shared_ptr<const ThinkNode> make_think_node(const DataPack& pack, const ThinkNodeSpec& spec,
                                                 std::span<const ThinkTreeInsert> inserts = {},
                                                 std::span<const DutyDef* const> duties = {});
// A spec from JSON in the pack's ThinkNodeSpec shape ("@Class", "subNodes",
// the base fields and the class's own fields as strings).
ThinkNodeSpec think_node_spec_from_json(std::string_view json);

// Whether the registry knows the class (modeled or unmodeled).
bool think_node_class_registered(std::string_view class_name);

// The pawn's main and constant trees: Pawn_Thinker.MainThinkTree and
// ConstantThinkTree from the race (lifestage overrides and mutants are
// deferred). The constant root is null for a race without a constant tree.
const ThinkNode& main_think_root(const AiContext& ctx, const Pawn& pawn);
const ThinkNode* constant_think_root(const AiContext& ctx, const Pawn& pawn);
const ThinkTreeDef* main_think_tree(const Pawn& pawn);
const ThinkTreeDef* constant_think_tree(const Pawn& pawn);

}  // namespace rwsim
