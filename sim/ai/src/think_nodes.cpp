// The structural and conditional think nodes, the unmodeled classes and the
// node registry (think_internal.hpp). Job givers register from
// job_givers.cpp.

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/mind_state.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {

// The job givers' entries (job_givers.cpp).
void add_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);

namespace {

// ---- Structure ---------------------------------------------------------------

// Verse.AI.ThinkNode_PrioritySorter: sub nodes in a random insertion order,
// then repeatedly the one with the highest priority above zero and minPriority.
class PrioritySorter : public ThinkNode {
 public:
  float min_priority = 0.0f;

  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    std::vector<const ThinkNode*> working;
    Rand& rand = pawn_rand(world, pawn);
    for (const auto& node : sub_nodes) {
      const int at = rand.range(0, static_cast<int>(working.size()) - 1);
      working.insert(working.begin() + at, node.get());
    }
    while (!working.empty()) {
      float best = 0.0f;
      int best_index = -1;
      for (std::size_t j = 0; j < working.size(); ++j) {
        float priority_j = 0.0f;
        try {
          priority_j = working[j]->get_priority(world, ctx, pawn);
        } catch (const GameNullReference&) {
        }
        if (!(priority_j <= 0.0f) && !(priority_j < min_priority) && priority_j > best) {
          best = priority_j;
          best_index = static_cast<int>(j);
        }
      }
      if (best_index == -1) break;
      ThinkResult result = ThinkResult::no_job();
      try {
        result = working[static_cast<std::size_t>(best_index)]->try_issue_job_package(world, ctx, pawn, params);
      } catch (const GameNullReference&) {
      }
      if (result.is_valid()) return result;
      working.erase(working.begin() + best_index);
    }
    return ThinkResult::no_job();
  }
};

// Verse.AI.ThinkNode_Tagger: the result takes tagToGive unless it has a tag.
class Tagger : public ThinkNode_Priority {
 public:
  JobTag tag_to_give = JobTag::Misc;

  float get_priority(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (priority >= 0.0f) return priority;
    if (!sub_nodes.empty()) return sub_nodes.front()->get_priority(world, ctx, pawn);
    throw std::logic_error("ThinkNode_Tagger without a priority or sub nodes in a ThinkNode_PrioritySorter");
  }
  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    ThinkResult result = ThinkNode_Priority::try_issue_job_package(world, ctx, pawn, params);
    if (result.is_valid() && !result.tag.has_value()) result.tag = tag_to_give;
    return result;
  }

 protected:
  bool overrides_get_priority() const override { return true; }
};

// Verse.AI.ThinkNode_Subtree: a copy of the tree's root as its one sub node.
class Subtree : public ThinkNode {
 public:
  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    return sub_nodes.front()->try_issue_job_package(world, ctx, pawn, params);
  }
};

// Verse.AI.ThinkNode_SubtreesByTag: the trees inserted at the tag, by
// insertPriority descending. Their roots are shared, as in the game.
class SubtreesByTag : public ThinkNode {
 public:
  std::string insert_tag;
  std::vector<std::shared_ptr<const ThinkNode>> matched_trees;

  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    for (const auto& root : matched_trees) {
      ThinkResult result = root->try_issue_job_package(world, ctx, pawn, params);
      if (result.is_valid()) return result;
    }
    return ThinkResult::no_job();
  }
};

// Verse.AI.ThinkNode_QueuedJob.
class QueuedJobNode : public ThinkNode {
 public:
  bool in_bed_only = false;

  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    std::vector<QueuedJob>& queue = pawn.ai.job_queue;
    // Job.CanBeginNow: a downed pawn (or one in bed) asks its cached driver's
    // CanBeginNowWhileLyingDown, false for every ported driver. Asked of a
    // queued null job it raises the game's NullReferenceException.
    const auto can_begin_now = [&](const QueuedJob& queued) {
      if (queued.null_job()) throw GameNullReference("ThinkNode_QueuedJob, a queued null job");
      if (!(pawn.downed() || in_bed_only)) return true;
      job_get_cached_driver(world, queued.job, pawn);
      return false;
    };
    // JobQueue.AnyCanBeginNow, which stops at the first job that can begin,
    // is not asked of a downed pawn.
    if (pawn.downed() || std::ranges::any_of(queue, can_begin_now)) {
      while (!queue.empty() && !can_begin_now(queue.front())) {
        const QueuedJob dropped = queue.front();
        queue.erase(queue.begin());
        clear_reservations_for_queued_job(pawn, dropped);
      }
    }
    if (!params.ignore_queue && !queue.empty() && can_begin_now(queue.front())) {
      QueuedJob next = std::move(queue.front());
      queue.erase(queue.begin());
      ThinkResult result;
      result.job = std::move(next.job);
      result.source_node = this;
      result.tag = next.tag;
      result.from_queue = true;
      return result;
    }
    return ThinkResult::no_job();
  }

 private:
  // QueuedJob.Cleanup.
  static void clear_reservations_for_queued_job(Pawn& pawn, const QueuedJob& queued) {
    if (!pawn.spawned) return;
    pawn.map->attack_target_reservation_manager().release_claimed_by(pawn, queued.job.load_id);
    pawn.map->pawn_destination_reservation_manager().release_all(pawn);
  }
};

const Duty& require_duty(const Pawn& pawn, const char* node) {
  if (!pawn.ai.mind.duty.has_value()) throw std::logic_error(describe(pawn) + " runs " + node + " with no duty");
  return *pawn.ai.mind.duty;
}

// Verse.AI.ThinkNode_Duty: the sub node for the pawn's duty. Lord.Notify_DutyResult
// passes the result through for every lord job but LordJob_PsychicRitual,
// which is outside a fight.
class DutyNode : public ThinkNode {
 public:
  std::vector<const DutyDef*> duties;

  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    const Lord* lord = lord_of(ctx, pawn);
    if (lord == nullptr) throw std::logic_error(describe(pawn) + " runs ThinkNode_Duty with no lord");
    const Duty& duty = require_duty(pawn, "ThinkNode_Duty");
    const auto found = std::ranges::find(duties, duty.def);
    if (found == duties.end()) {
      throw std::logic_error("duty " + duty.def->def_name + " has no resolved think node");
    }
    ThinkResult result =
        sub_nodes[static_cast<std::size_t>(found - duties.begin())]->try_issue_job_package(world, ctx, pawn, params);
    if (result.job.has_value()) {
      result.job->lord = lord->load_id;
      result.job->duty_tag = duty.tag;
    }
    return result;
  }
};

// Verse.AI.ThinkNode_DutyConstant: the constant node of the pawn's duty, none
// when the duty has none.
class DutyConstantNode : public ThinkNode {
 public:
  std::vector<const DutyDef*> duties;
  std::vector<int> sub_node_of_duty;

  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    const Lord* lord = lord_of(ctx, pawn);
    if (lord == nullptr) throw std::logic_error(describe(pawn) + " runs ThinkNode_DutyConstant with no lord");
    const Duty& duty = require_duty(pawn, "ThinkNode_DutyConstant");
    const auto found = std::ranges::find(duties, duty.def);
    if (found == duties.end()) {
      throw std::logic_error("duty " + duty.def->def_name + " has no resolved think node");
    }
    const int index = sub_node_of_duty[static_cast<std::size_t>(found - duties.begin())];
    if (index < 0) return ThinkResult::no_job();
    ThinkResult result = sub_nodes[static_cast<std::size_t>(index)]->try_issue_job_package(world, ctx, pawn, params);
    if (result.job.has_value()) {
      result.job->lord = lord->load_id;
      result.job->duty_tag = duty.tag;
    }
    return result;
  }
};

// RimWorld.ThinkNode_JoinVoluntarilyJoinableLord. No lord job the sim has is
// a LordJob_VoluntarilyJoinable, so the leave and join steps find nothing.
class JoinVoluntarilyJoinableLord : public ThinkNode_Priority {
 public:
  ThinkTreeDutyHook duty_hook = ThinkTreeDutyHook::None;

  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    const Lord* lord = lord_of(ctx, pawn);
    if (lord != nullptr && lord_job_voluntarily_joinable(*lord)) {
      throw std::logic_error("voluntarily joinable lords are deferred");
    }
    for (const std::unique_ptr<Lord>& other : ctx.lords) {
      if (lord_job_voluntarily_joinable(*other)) throw std::logic_error("voluntarily joinable lords are deferred");
    }
    const std::optional<Duty>& duty = pawn.ai.mind.duty;
    if (lord != nullptr && (!duty.has_value() || duty->def->hook == duty_hook)) {
      return ThinkNode_Priority::try_issue_job_package(world, ctx, pawn, params);
    }
    return ThinkResult::no_job();
  }
};

// Verse.AI.ThinkNode_ForbidOutsideFlagRadius: the squad flag radius holds
// while its sub nodes run.
class ForbidOutsideFlagRadius : public ThinkNode_Priority {
 public:
  float max_dist_to_squad_flag = -1.0f;

  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    struct Reset {
      Pawn& pawn;
      ~Reset() { pawn.ai.mind.max_dist_to_squad_flag = -1.0f; }
    } reset{pawn};
    if (max_dist_to_squad_flag > 0.0f) {
      // The game logs an error when the flag was left set.
      if (pawn.ai.mind.max_dist_to_squad_flag > 0.0f) throw std::logic_error("squad flag was not reset");
      pawn.ai.mind.max_dist_to_squad_flag = max_dist_to_squad_flag;
    }
    return ThinkNode_Priority::try_issue_job_package(world, ctx, pawn, params);
  }
};

// RimWorld.ThinkNode_CrawlInterrupt: crawl jobs alternate with Wait_Downed breaks.
class CrawlInterrupt : public ThinkNode_Priority {
 public:
  IntRange crawl_duration_ticks_range{720, 1440};
  IntRange ticks_between_crawls_range{240, 480};

  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    pawn.ai.mind.next_move_order_is_wait = false;
    ThinkResult result = ThinkNode_Priority::try_issue_job_package(world, ctx, pawn, params);
    if (!result.is_valid()) return ThinkResult::no_job();
    if (pawn.ai.mind.next_move_order_is_crawl_break) {
      pawn.ai.mind.next_move_order_is_crawl_break = false;
      Job wait = make_job(ctx, job_def(world, "Wait_Downed"));
      wait.expiry_interval = ticks_between_crawls_range.random_in_range(pawn_rand(world, pawn));
      ThinkResult crawl_break;
      crawl_break.job = std::move(wait);
      crawl_break.source_node = this;
      return crawl_break;
    }
    pawn.ai.mind.next_move_order_is_crawl_break = true;
    result.job->expiry_interval = crawl_duration_ticks_range.random_in_range(pawn_rand(world, pawn));
    return result;
  }
};

// ---- Conditions ----------------------------------------------------------------

class Conditional : public ThinkNode_Conditional {
 public:
  using Predicate = bool (*)(World&, AiContext&, Pawn&, const Conditional&);
  Predicate predicate = nullptr;
  // The fields of the conditions that have them.
  float number = 0.0f;
  int integer = 0;
  float number_b = 0.0f;
  int integer_b = 0;
  Intelligence intelligence = Intelligence::ToolUser;
  const MentalStateDef* state = nullptr;
  std::vector<const MentalStateDef*> states;
  std::string state_class;
  const PawnKindDef* pawn_kind = nullptr;
  const AbilityDef* ability = nullptr;

  bool satisfied(World& world, AiContext& ctx, Pawn& pawn) const override { return predicate(world, ctx, pawn, *this); }
};

bool spawned_or_any_parent_spawned(const Thing& thing) {
  const Thing* outer = &thing;
  while (outer->holder != nullptr) outer = outer->holder;
  return outer->spawned;
}

bool is_of_player(const World& world, FactionId faction) {
  const Faction* player = world.player_faction();
  return player != nullptr && faction == player->id;
}

// Map.IsPlayerHome: the fight's map is the colony's home map.
bool map_is_player_home(const Map&) { return true; }

using Table = std::map<std::string, ThinkNodeFactory, std::less<>>;

template <class Node>
std::unique_ptr<ThinkNode> plain(ThinkNodeFields&, ThinkTreeBuilder&) {
  return std::make_unique<Node>();
}

std::unique_ptr<Conditional> conditional(ThinkNodeFields& fields, Conditional::Predicate predicate) {
  auto node = std::make_unique<Conditional>();
  node->invert = fields.boolean("invert", false);
  node->predicate = predicate;
  return node;
}

void add_conditions(Table& table) {
  table["ThinkNode_ConditionalRevenantState"] = [](ThinkNodeFields& f,
                                                   ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World&, AiContext&, Pawn& p, const Conditional& c) {
      using State = MindState::RevenantState;
      switch (p.ai.mind.revenant_state) {
        case State::Wander: return c.state_class == "Wander";
        case State::Attack: return c.state_class == "Attack";
        case State::Escape: return c.state_class == "Escape";
        case State::Sleep: return c.state_class == "Sleep";
      }
      return false;
    });
    node->state_class = f.string("state");
    return node;
  };
  table["ThinkNode_ConditionalSentryDroneMode"] = [](ThinkNodeFields& f,
                                                     ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional& c) {
      const bool attacking = w.tick() - p.ai.mind.sentry_last_sensed_tick < 3600;
      return attacking == (c.state_class == "Attack");
    });
    node->state_class = f.string("mode");
    return node;
  };
  table["ThinkNode_ConditionalDowned"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) { return p.downed(); });
  };
  table["ThinkNode_ConditionalCanCrawl"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    // A LordJob_PsychicRitual lord forbids crawling; it is outside a fight.
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) { return health::can_crawl(w, p); });
  };
  table["ThinkNode_ConditionalIsCrawling"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) { return health::crawling(w, p); });
  };
  table["ThinkNode_ConditionalBurning"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    // Thing.HasAttachment(ThingDefOf.Fire).
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) {
      return combat::attached_fire(p) != nullptr;
    });
  };
  table["ThinkNode_ConditionalIntelligence"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World&, AiContext&, Pawn& p, const Conditional& c) {
      return race_props(p).intelligence >= c.intelligence;
    });
    node->intelligence = f.enumeration("minIntelligence", Intelligence::ToolUser);
    return node;
  };
  table["ThinkNode_ConditionalMentalState"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World&, AiContext&, Pawn& p, const Conditional& c) {
      const MentalStateDef* def = p.mental_state_def();
      return def != nullptr && def == c.state;
    });
    node->state = f.def<MentalStateDef>("state");
    return node;
  };
  table["ThinkNode_ConditionalMentalStates"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World&, AiContext&, Pawn& p, const Conditional& c) {
      return std::ranges::find(c.states, p.mental_state_def()) != c.states.end();
    });
    node->states = f.defs<MentalStateDef>("states");
    return node;
  };
  table["ThinkNode_ConditionalMentalStateClass"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    // Type.IsInstanceOfType: the modelled mental state classes derive from
    // MentalState directly.
    auto node = conditional(f, [](World&, AiContext&, Pawn& p, const Conditional& c) {
      const MentalStateDef* def = p.mental_state_def();
      return def != nullptr && (def->state_class == c.state_class || c.state_class == "MentalState");
    });
    node->state_class = f.string("stateClass");
    return node;
  };
  table["ThinkNode_ConditionalSpawned"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) { return p.spawned; });
  };
  table["ThinkNode_ConditionalSpawnedOrAnyParentSpawned"] = [](ThinkNodeFields& f,
                                                              ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) { return spawned_or_any_parent_spawned(p); });
  };
  table["ThinkNode_ConditionalColonist"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) { return is_colonist(w, p); });
  };
  table["ThinkNode_ConditionalPlayerControlledColonist"] = [](ThinkNodeFields& f,
                                                             ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) {
      return is_colonist_player_controlled(w, p);
    });
  };
  table["ThinkNode_ConditionalOfPlayerFaction"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) { return is_of_player(w, p.faction); });
  };
  table["ThinkNode_ConditionalPlayerMech"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    // Pawn.IsColonyMech: the scenario models free, assigned colony mechs.
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) {
      return race_props(p).is_mechanoid() && is_of_player(w, p.faction) && !p.in_mental_state();
    });
  };
  table["ThinkNode_ConditionalPlayerControlledMech"] =
      [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) {
      return p.spawned && race_props(p).is_mechanoid() && is_of_player(w, p.faction) && !p.in_mental_state();
    });
  };
  table["ThinkNode_ConditionalAbilityCastLastTick"] = [](ThinkNodeFields& f,
                                                         ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World& w, AiContext&, Pawn& pawn, const Conditional& c) {
      const auto* spell = combat::get_ability(pawn, *c.ability);
      if (!spell || spell->last_cast_tick < 0) return false;
      const int elapsed = w.tick() - spell->last_cast_tick;
      return elapsed >= c.integer && elapsed <= c.integer_b;
    });
    node->ability = f.def<AbilityDef>("ability");
    if (!node->ability) throw std::invalid_argument("ThinkNode_ConditionalAbilityCastLastTick needs an ability");
    node->integer = f.integer("minTicksAgo", 0);
    node->integer_b = f.integer("maxTicksAgo", std::numeric_limits<int>::max());
    return node;
  };
  table["ThinkNode_ConditionalHasTarget"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) { return p.ai.mind.enemy_target != nullptr; });
  };
  table["ThinkNode_ConditionalShotRecently"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional& c) {
      const int last = p.ai.mind.last_ranged_harm_tick;
      return last > 0 && w.tick() < last + c.integer;
    });
    node->integer = f.integer("thresholdTicks", 2500);
    return node;
  };
  table["ThinkNode_ConditionalHasLordDuty"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    // LordToil.AssignsDuties is false only for two Anomaly toils.
    return conditional(f, [](World&, AiContext& ctx, Pawn& p, const Conditional&) { return lord_of(ctx, p) != nullptr; });
  };
  table["ThinkNode_ConditionalHasVoluntarilyJoinableLord"] = [](ThinkNodeFields& f,
                                                               ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext& ctx, Pawn& p, const Conditional&) {
      const Lord* lord = lord_of(ctx, p);
      return lord != nullptr && lord_job_voluntarily_joinable(*lord);
    });
  };
  table["ThinkNode_ConditionalHasFallbackLocation"] = [](ThinkNodeFields& f,
                                                        ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) {
      return p.ai.mind.duty.has_value() && p.ai.mind.duty->focus_second.is_valid();
    });
  };
  table["ThinkNode_ConditionalCanDoConstantThinkTreeJobNow"] = [](ThinkNodeFields& f,
                                                                 ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) {
      return (!p.downed() || health::can_crawl(w, p)) && !combat::is_burning(p) && !p.in_mental_state() && !p.drafted &&
             combat::awake(w, p);
    });
  };
  table["ThinkNode_ConditionalCanDoLordJobNow"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    // PawnUtility.DutyActiveWhenDown: LordJob.DutyActiveWhenDown is false for
    // the sim's lord jobs.
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) {
      return !combat::is_burning(p) && !p.in_mental_state() && !p.drafted && combat::awake(w, p) && !p.downed();
    });
  };
  table["ThinkNode_ConditionalCloseToDutyTarget"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World&, AiContext&, Pawn& p, const Conditional& c) {
      const Duty& duty = require_duty(p, "ThinkNode_ConditionalCloseToDutyTarget");
      return duty.focus.is_valid() && p.position.in_hor_dist_of(duty.focus.cell_of(), c.number);
    });
    node->number = f.number("maxDistToDutyTarget", 10.0f);
    return node;
  };
  table["ThinkNode_HarmedRecently"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional& c) {
      const int last = p.ai.mind.last_harm_tick;
      return last > 0 && w.tick() < last + c.integer;
    });
    node->integer = f.integer("thresholdTicks", 2500);
    return node;
  };
  table["ThinkNode_ConditionalCanPickupOpportunisticWeapon"] = [](ThinkNodeFields& f,
                                                                 ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) {
      return p.ai.mind.duty.has_value() && p.ai.mind.duty->pickup_opportunistic_weapon;
    });
  };
  table["ThinkNode_ConditionalPrisoner"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) { return p.is_prisoner(); });
  };
  table["ThinkNode_ConditionalGuest"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) {
      return p.host_faction != kNoFaction && !p.is_prisoner();
    });
  };
  table["ThinkNode_ConditionalReleased"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) { return p.released; });
  };
  // A scenario places dryads without a connected Gauranlen tree. Their
  // normal combat reactions run before the unlinked dryad's exit job.
  table["ThinkNode_ConditionalNoConnectedThings"] = [](ThinkNodeFields& f,
                                                       ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn&, const Conditional&) { return true; });
  };
  table["ThinkNode_ConditionalCanReachMapEdge"] = [](ThinkNodeFields& f,
                                                     ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    // Only migrating animals use the optional fly-out job.
    static_cast<void>(f.boolean("allowFlyOutInstead", false));
    return conditional(f, [](World& world, AiContext&, Pawn& p, const Conditional&) {
      return p.spawned && world.map().reachability().can_reach_map_edge(p.position, TraverseParms::for_pawn(world, p));
    });
  };
  table["ThinkNode_ConditionalPawnKind"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World&, AiContext&, Pawn& p, const Conditional& c) { return p.kind_def == c.pawn_kind; });
    node->pawn_kind = f.def<PawnKindDef>("pawnKind");
    return node;
  };
  // ThinkNode_ConditionalHasAbility: Pawn_AbilityTracker.GetAbility of the
  // pawn's own abilities.
  table["ThinkNode_ConditionalHasAbility"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(
        f, [](World&, AiContext&, Pawn& p, const Conditional& c) { return combat::get_ability(p, *c.ability) != nullptr; });
    node->ability = f.def<AbilityDef>("ability");
    if (node->ability == nullptr) throw std::invalid_argument("ThinkNode_ConditionalHasAbility needs an ability");
    return node;
  };
  table["ThinkNode_ConditionalInNonPlayerHomeMap"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) {
      const Thing* outer = &p;
      while (outer->holder != nullptr) outer = outer->holder;
      return outer->map != nullptr && !map_is_player_home(*outer->map);
    });
  };
  table["ThinkNode_ConditionalNonPlayerNonHostileFactionOrFactionless"] =
      [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) {
      if (p.faction == kNoFaction) return true;
      if (is_of_player(w, p.faction)) return false;
      return !hostile_to(w.find_faction(p.faction), w.player_faction());
    });
  };
  table["ThinkNode_ConditionalAnyUndownedColonistSpawnedNearby"] =
      [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) {
      if (!p.spawned) return false;
      const std::vector<Pawn*> colonists = p.map->map_pawns().free_colonists_spawned();
      return std::ranges::any_of(colonists, [](const Pawn* x) { return !x->downed(); });
    });
  };
  table["ThinkNode_ConditionalOfPlayerFactionOrPlayerGuestOrPlayerPrisoner"] =
      [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) {
      return is_of_player(w, p.faction) || is_of_player(w, p.host_faction);
    });
  };
  table["ThinkNode_ConditionalWildManNeedsToReachOutside"] =
      [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) {
      return wild_man_should_reach_outside_now(w, p);
    });
  };
  table["ThinkNode_ConditionalHashIntervalTick"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional& c) {
      return gen::is_hash_interval_tick(w.tick(), p.id, c.integer);
    });
    node->integer = f.integer("interval", 0);
    return node;
  };
  table["ThinkNode_ConditionalTotalDamage"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World&, AiContext&, Pawn& p, const Conditional& c) {
      float total = 0.0f;
      for (const HediffRecord& hediff : p.health.hediffs) {
        if (health::is_injury(hediff)) total += hediff.severity;
      }
      return total / health::lethal_damage_threshold(p) > c.number;
    });
    node->number = f.number("thresholdPercent", 0.25f);
    return node;
  };
  table["ThinkNode_ConditionalUnderCombatPressure"] = [](ThinkNodeFields& f,
                                                        ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional& c) {
      return p.spawned && !p.downed() && enemies_are_nearby(w, p, 9, true, c.number, c.integer);
    });
    node->number = f.number("maxThreatDistance", 2.0f);
    node->integer = f.integer("minCloseTargets", 2);
    return node;
  };
  table["ThinkNode_ConditionalLyingDown"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    // PawnPosture.Laying: the laying bit.
    return conditional(f, [](World&, AiContext&, Pawn& p, const Conditional&) {
      return (static_cast<std::uint8_t>(health::posture(p)) & 1) != 0;
    });
  };
  table["ThinkNode_ConditionalRandom"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional& c) {
      return pawn_rand(w, p).value() < c.number;
    });
    node->number = f.number("chance", 0.5f);
    return node;
  };
  table["ThinkNode_ConditionalExitTimedOut"] = [](ThinkNodeFields& f,
                                                  ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return conditional(f, [](World& w, AiContext&, Pawn& p, const Conditional&) {
      return p.ai.mind.exit_map_after_tick >= 0 && w.tick() > p.ai.mind.exit_map_after_tick;
    });
  };
}

void add_structure(Table& table) {
  table["ThinkNode_Priority"] = &plain<ThinkNode_Priority>;
  table["ThinkNode_PrioritySorter"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<PrioritySorter>();
    node->min_priority = f.number("minPriority", 0.0f);
    return node;
  };
  table["ThinkNode_Tagger"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<Tagger>();
    node->tag_to_give = f.enumeration("tagToGive", JobTag::Misc);
    return node;
  };
  table["ThinkNode_Subtree"] = [](ThinkNodeFields& f, ThinkTreeBuilder& builder) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<Subtree>();
    const ThinkTreeDef* def = f.def<ThinkTreeDef>("treeDef");
    if (def == nullptr) throw std::invalid_argument("ThinkNode_Subtree without a treeDef");
    std::unique_ptr<ThinkNode> root = builder.copy_of_tree(*def);
    if (root != nullptr) {
      root->parent = node.get();
      node->sub_nodes.push_back(std::move(root));
    }
    return node;
  };
  table["ThinkNode_SubtreesByTag"] = [](ThinkNodeFields& f, ThinkTreeBuilder& builder) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<SubtreesByTag>();
    node->insert_tag = f.string("insertTag");
    node->matched_trees = builder.trees_with_tag(node->insert_tag);
    return node;
  };
  table["ThinkNode_QueuedJob"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<QueuedJobNode>();
    node->in_bed_only = f.boolean("inBedOnly", false);
    return node;
  };
  table["ThinkNode_Duty"] = [](ThinkNodeFields&, ThinkTreeBuilder& builder) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<DutyNode>();
    for (const DutyDef* duty : builder.duties()) {
      if (!duty->think_node) throw std::invalid_argument("DutyDef " + duty->def_name + " has no thinkNode");
      std::unique_ptr<ThinkNode> sub = builder.build(*duty->think_node);
      if (sub == nullptr) continue;
      sub->parent = node.get();
      node->duties.push_back(duty);
      node->sub_nodes.push_back(std::move(sub));
    }
    return node;
  };
  table["ThinkNode_DutyConstant"] = [](ThinkNodeFields&, ThinkTreeBuilder& builder) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<DutyConstantNode>();
    for (const DutyDef* duty : builder.duties()) {
      node->duties.push_back(duty);
      if (!duty->constant_think_node) {
        node->sub_node_of_duty.push_back(-1);
        continue;
      }
      std::unique_ptr<ThinkNode> sub = builder.build(*duty->constant_think_node);
      if (sub == nullptr) {
        node->sub_node_of_duty.push_back(-1);
        continue;
      }
      sub->parent = node.get();
      node->sub_node_of_duty.push_back(static_cast<int>(node->sub_nodes.size()));
      node->sub_nodes.push_back(std::move(sub));
    }
    return node;
  };
  table["ThinkNode_JoinVoluntarilyJoinableLord"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<JoinVoluntarilyJoinableLord>();
    node->duty_hook = f.enumeration("dutyHook", ThinkTreeDutyHook::None);
    return node;
  };
  table["ThinkNode_ForbidOutsideFlagRadius"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<ForbidOutsideFlagRadius>();
    node->max_dist_to_squad_flag = f.number("maxDistToSquadFlag", -1.0f);
    return node;
  };
  table["ThinkNode_CrawlInterrupt"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<CrawlInterrupt>();
    node->crawl_duration_ticks_range = f.int_range("crawlDurationTicksRange", IntRange(720, 1440));
    node->ticks_between_crawls_range = f.int_range("ticksBetweenCrawlsRange", IntRange(240, 480));
    return node;
  };
}

// The classes the sim leaves out, reached from the Humanlike and
// HumanlikeConstant trees and the modelled duties: needs, joy, work, social
// life, lovin, prisoners and slaves, caravans, roping, apparel and styling,
// self tend, hemogen and deathrest, gravships, sappers, wild men,
// trait behaviours, and the mental states other than PanicFlee, Berserk and
// WanderConfused (docs/ARCHITECTURE.md, ai Deferred).
constexpr std::string_view kUnmodeledClasses[] = {
    // The encounter starts with active attackers. No holding platforms, staged travel or patrol routes.
    "ThinkNode_ActivityModePassive", "JobGiver_ActivityDormant", "JobGiver_NociosphereDepart",
    "ThinkNodeConditional_EscapingHoldingPlatform", "JobGiver_EscapingHoldingPlatform",
    "JobGiver_GotoTravelDestination", "JobGiver_SentryPatrol", "JobGiver_AIWaitAmbush",
    "JobGiver_AISapper", "JobGiver_Autofeed", "JobGiver_Berserk_Warcall", "JobGiver_BingeDrug",
    "JobGiver_BingeFood", "JobGiver_BoardOrLeaveGravship", "JobGiver_BringBabyToSafety",
    "JobGiver_CubeSculpting", "JobGiver_DoLovin",
    "JobGiver_DropRandomGearOrApparel", "JobGiver_DropUnusedInventory", "JobGiver_DyeHair",
    "JobGiver_FireStartingSpree", "JobGiver_FleeAllPawns",
    "JobGiver_FleeFire", "JobGiver_FollowRoper",
    "JobGiver_GetAgeReversal", "JobGiver_GetDeathrest", "JobGiver_GetFood",
    "JobGiver_GetHemogen", "JobGiver_GetJoy", "JobGiver_GetJoyInBed",
    "JobGiver_GetNeuralSupercharge", "JobGiver_GetRest", "JobGiver_HaulCorpseToPublicPlace",
    "JobGiver_IdleJoy", "JobGiver_InducePrisonerToEscape", "JobGiver_InduceSlaveToRebel",
    "JobGiver_InsultingSpree", "JobGiver_Learn",
    "JobGiver_Meditate", "JobGiver_MeditateInBed",
    "JobGiver_MoveDrugsToInventory", "JobGiver_MurderousRage", "JobGiver_OptimizeApparel",
    "JobGiver_PackFood", "JobGiver_PatientGoToBed", "JobGiver_PlayWithGoldenCube",
    "JobGiver_PrisonerEscape", "JobGiver_PrisonerGetDressed", "JobGiver_PrisonerWaitInsteadOfEscaping",
    "JobGiver_ReachOutside", "JobGiver_ReleaseEntity", "JobGiver_Reload",
    "JobGiver_SatifyChemicalDependency", "JobGiver_SatisfyChemicalNeed", "JobGiver_SeekAllowedArea",
    "JobGiver_SeekSafeTemperature", "JobGiver_SelfTend", "JobGiver_SlaughterEntity",
    "JobGiver_SlaughterRandomAnimal", "JobGiver_SocialFighting", "JobGiver_TakeDrugsForDrugPolicy",
    "JobGiver_TakeForInventoryStock", "JobGiver_Tantrum", "JobGiver_UnloadYourInventory",
    "JobGiver_UseStylingStationAutomatic", "JobGiver_WanderColony", "JobGiver_WanderCurrentRoom",
    "JobGiver_WanderMapEdge", "JobGiver_WanderNearRoamingExit", "JobGiver_WanderOwnRoom",
    "JobGiver_WanderRoped", "JobGiver_Work", "ThinkNode_ChancePerHour_Constant",
    "ThinkNode_ChancePerHour_Lovin", "ThinkNode_ConditionalAnyAutoJoinableCaravan",
    "ThinkNode_ConditionalAnyColonistTryingToExitMap", "ThinkNode_ConditionalExhausted",
    "ThinkNode_ConditionalMustKeepLyingDown", "ThinkNode_ConditionalNPCCanSelfTendNow",
    "ThinkNode_ConditionalNeedPercentageAbove",
    "ThinkNode_ConditionalRoped", "ThinkNode_ConditionalShouldFollowMaster", "ThinkNode_ConditionalStarving",
    "ThinkNode_ConditionalWantsLookChange", "ThinkNode_Priority_GetJoy", "ThinkNode_Priority_Learn",
    "ThinkNode_TraitBehaviors",
    // Mechanoid and MechConstant: a combat scenario starts with awake,
    // powered mechs. Overseer modes and rescue/healing work are colony
    // simulation.
    "ThinkNode_ConditionalDeactivated", "ThinkNode_ConditionalLowEnergy", "ThinkNode_ConditionalNotFormingCaravan",
    "ThinkNode_ConditionalRecharging", "ThinkNode_ConditionalWorkMode", "ThinkNode_ConditionalWorkMech",
    "ThinkNode_ConditionalDoingJob",
    "JobGiver_Deactivated", "JobGiver_SelfShutdown", "JobGiver_GetEnergy_Charger", "JobGiver_GetEnergy_SelfShutdown",
    "JobGiver_ExitMapFollowOverseer", "JobGiver_AIDefendOverseer", "JobGiver_AIFollowOverseer",
    "JobGiver_AIWaitWithOverseer", "JobGiver_WanderOverseer", "JobGiver_AIJumpToJobTarget",
    "JobGiver_AIJumpToJobRescueTarget",
    // Vanilla combat givers left out, each reached only through state the
    // sim never has: JobGiver_AIFollowEscortee (JobDriver_FollowClose) runs
    // in the Escort and Follow duties, which only escort, caravan, trader
    // and prisoner lord toils give; JobGiver_ExitMapNearDutyTarget runs in
    // the ExitMapNearDutyTarget duty of LordToil_ExitMapNear
    // (LordJob_ExitMapNear).
    "JobGiver_AIFollowEscortee", "JobGiver_ExitMapNearDutyTarget",
    // Tree connections and changing dryad castes require a colony.
    "JobGiver_FightFiresNearConnectedTree", "JobGiver_ReturnToGauranlenTree", "JobGiver_CreateAndEnterCocoon",
    "JobGiver_CreateAndEnterHealingPod", "JobGiver_MergeIntoGaumakerPod", "JobGiver_WanderNearConnectedTree",
    // Animal / AnimalConstant non-combat nodes (manhunter swarms use MentalStateNonCritical -> JobGiver_Manhunter).
    "JobGiver_AIDefendMaster", "JobGiver_AIFollowMaster", "JobGiver_AnimalFlee", "JobGiver_EatRandom",
    "JobGiver_Forage", "JobGiver_ForcedGoto", "JobGiver_Haul", "JobGiver_LayEgg", "JobGiver_Mate",
    "JobGiver_Mine", "JobGiver_Nuzzle", "JobGiver_RescueNearby", "JobGiver_StartRoaming",
    "JobGiver_WanderHerd", "JobGiver_WanderInPen", "JobGiver_WanderInRoofedCellsInPen",
    "JobGiver_WanderNearMaster", "ThinkNode_ChancePerDay_Roam", "ThinkNode_ChancePerHour_Forage",
    "ThinkNode_ChancePerHour_Mate", "ThinkNode_ChancePerHour_Nuzzle", "ThinkNode_ConditionalAnimalShouldDig",
    "ThinkNode_ConditionalAnimalShouldForage", "ThinkNode_ConditionalAnimalWrongSeason",
    "ThinkNode_ConditionalAnyEnemyInHostileMap", "ThinkNode_ConditionalBodySize",
    "ThinkNode_ConditionalCannotReachMapEdge",
    "ThinkNode_ConditionalDangerousTemperature",
    "ThinkNode_ConditionalForcedGoto", "ThinkNode_ConditionalHasFaction", "ThinkNode_ConditionalHerdAnimal",
    "ThinkNode_ConditionalNoLord", "ThinkNode_ConditionalNonPlayerNonHostileFaction",
    "ThinkNode_ConditionalOutdoorTemperature", "ThinkNode_ConditionalRequireCapacities",
    "ThinkNode_ConditionalRoamer", "ThinkNode_ConditionalTrainableCompleted",
    // Combat Extended's nodes that its think tree patches insert
    // (Patches/Core/ThinkTreeDefs) besides the reload givers (ce_reload.cpp)
    // and JobGiver_TakeAndEquip (ce_take_and_equip.cpp), each out of a fight's
    // reach: ThinkNode_ConditionalHasLoadout guards only the colonists' food
    // packing (JobGiver_PackFood under a food need), which needs leave out;
    // JobGiver_UpdateLoadout gives a pawn with the default loadout (every pawn:
    // loadouts are the player's) no job but JobGiver_OptimizeApparel's, an
    // apparel job outside a fight; JobGiver_ModifyCarriedWeapon acts only on a
    // WeaponPlatform primary, a class the pack has no thing of (its priority
    // is -1 for any other weapon).
    "JobGiver_ModifyCarriedWeapon", "JobGiver_UpdateLoadout", "ThinkNode_ConditionalHasLoadout",
};

// An unmodeled class keeps its XML fields unread: they configure behaviour
// the sim leaves out. Inside a ThinkNode_PrioritySorter it has no priority.
class Unmodeled final : public ThinkNode_Unmodeled {
 public:
  float get_priority(World&, AiContext&, Pawn&) const override { return 0.0f; }

 protected:
  bool overrides_get_priority() const override { return true; }
};

Table make_registry() {
  Table table;
  add_structure(table);
  add_conditions(table);
  add_job_giver_factories(table);
  for (const std::string_view name : kUnmodeledClasses) {
    if (!table.emplace(std::string(name), &make_unmodeled).second) {
      throw std::logic_error("think node class " + std::string(name) + " is both modelled and unmodeled");
    }
  }
  return table;
}

}  // namespace

std::unique_ptr<ThinkNode> make_unmodeled(ThinkNodeFields& fields, ThinkTreeBuilder&) {
  fields.ignore_remaining();
  return std::make_unique<Unmodeled>();
}

const std::map<std::string, ThinkNodeFactory, std::less<>>& think_node_registry() {
  static const Table registry = make_registry();
  return registry;
}

}  // namespace rwsim
