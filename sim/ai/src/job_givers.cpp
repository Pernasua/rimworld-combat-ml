// The job givers of the think tree (ThinkNode_JobGiver subclasses) and their
// registry entries: the drafted orders and idle givers here, the fighting
// givers in job_givers_fight.cpp and the moving ones in job_givers_move.cpp.

#include <map>
#include <memory>
#include <stdexcept>
#include <string>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/ruleset.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {

namespace {

// Verse.AI.JobGiver_Orders: a drafted pawn holds its cell. Under the Combat
// Extended ruleset its Harmony_JobGiver_Orders_TryGiveJob postfix gives a job
// without an expiry GenTicks.TicksPerRealSecond * 5 ticks, so the think tree
// runs again and a reload (JobGiver_CheckReload) can start.
class JobGiver_Orders final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (!pawn.drafted) return std::nullopt;
    Job job = make_job(ctx, job_def(world, "Wait_Combat"), LocalTarget(pawn.position));
    if (world.ruleset() == Ruleset::CombatExtended && job.expiry_interval < 0) job.expiry_interval = 5 * 60;
    return job;
  }
};

// Verse.AI.JobGiver_MoveToStandable: a drafted pawn that is not moving leaves
// a cell it cannot stand on, or one it shares with a drafted pawn of its
// faction that is not moving either.
class JobGiver_MoveToStandable final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (!pawn.drafted || pawn.pather.moving) return std::nullopt;
    const Map& map = *pawn.map;
    if (!gen_grid::standable(pawn.position, map)) return find_better_position_job(world, ctx, pawn);
    for (const Thing* thing : gen_grid::get_thing_list(pawn.position, map)) {
      const Pawn* other = as_pawn(*thing);
      // Pawn_PathFollower.MovingNow: moving and not about to collide.
      if (other != nullptr && other != &pawn && other->faction == pawn.faction && other->drafted &&
          !(other->pather.moving && !other->pather.cached_will_collide_next_cell)) {
        return find_better_position_job(world, ctx, pawn);
      }
    }
    return std::nullopt;
  }

 private:
  static std::optional<Job> find_better_position_job(World& world, AiContext& ctx, Pawn& pawn) {
    const Cell cell = best_ordered_goto_dest_near(world, pawn.position, pawn);
    if (cell.is_valid() && cell != pawn.position) return make_job(ctx, job_def(world, "Goto"), LocalTarget(cell));
    return std::nullopt;
  }
};

// Verse.AI.JobGiver_Idle: wait `ticks`. PawnDuty.overrideFacing only turns the
// pawn.
class JobGiver_Idle final : public ThinkNode_JobGiver {
 public:
  int ticks = 50;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn&) const override {
    Job job = make_job(ctx, job_def(world, "Wait"));
    job.expiry_interval = ticks;
    return job;
  }
};

// Verse.AI.JobGiver_IdleError: the tree's last resort waits 100 ticks (the
// game also logs once that the tree should not get here).
class JobGiver_IdleError final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn&) const override {
    Job job = make_job(ctx, job_def(world, "Wait"));
    job.expiry_interval = 100;
    return job;
  }
};

// Verse.AI.JobGiver_IdleForever: a downed pawn waits, checking every 2500
// ticks. Deathrest (forceSleep) is outside a fight.
class JobGiver_IdleForever final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn&) const override {
    Job job = make_job(ctx, job_def(world, "Wait_Downed"));
    job.expiry_interval = 2500;
    return job;
  }
};

// Verse.AI.JobGiver_Carried (the Despawned subtree): a pawn held by a spawned
// holder (a pawn in a PawnFlyer's flight) keeps its job while asleep, else
// gets the Carried job.
class JobGiver_Carried final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (!combat::awake(world, pawn) && pawn.ai.cur_job.has_value()) return pawn.ai.cur_job;
    return make_job(ctx, job_def(world, "Carried"));
  }
};

// Verse.AI.JobGiver_IdleWhileDespawned (the Despawned subtree, after
// JobGiver_Carried): a pawn that is not spawned and has no spawned holder (one
// that left the map, a world pawn in the game) gets the IdleWhileDespawned
// job, so its main tree never runs.
class JobGiver_IdleWhileDespawned final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn&) const override {
    return make_job(ctx, job_def(world, "IdleWhileDespawned"));
  }
};

// RimWorld.JobGiver_KeepLyingDown: a pawn laying in its job keeps the job;
// else LayDown on its cell (Pawn.InBed never holds in a fight).
class JobGiver_KeepLyingDown final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if ((static_cast<int>(health::posture(pawn)) & 1) != 0 && pawn.ai.cur_job.has_value()) return pawn.ai.cur_job;
    return make_job(ctx, job_def(world, "LayDown"), LocalTarget(pawn.position));
  }
};

// ThinkNode_JobGiver's reportStringOverride and crawlingReportStringOverride
// are report text, which the sim does not keep.
void take_report_text(ThinkNodeFields& fields) {
  static_cast<void>(fields.string("reportStringOverride"));
  static_cast<void>(fields.string("crawlingReportStringOverride"));
}

template <class Node>
std::unique_ptr<ThinkNode> plain(ThinkNodeFields& fields, ThinkTreeBuilder&) {
  take_report_text(fields);
  return std::make_unique<Node>();
}

}  // namespace

void add_mech_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);
void add_revenant_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);
void add_entity_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);
void add_fight_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);
void add_move_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);
void add_ability_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);
void add_suppression_think_node_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);
void add_ce_reload_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);
void add_ce_take_and_equip_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);
void add_gear_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);
void add_mortar_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table);

void add_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table) {
  add_fight_job_giver_factories(table);
  add_entity_job_giver_factories(table);
  add_revenant_job_giver_factories(table);
  add_mech_job_giver_factories(table);
  add_move_job_giver_factories(table);
  add_ability_job_giver_factories(table);
  add_suppression_think_node_factories(table);
  add_ce_reload_job_giver_factories(table);
  add_ce_take_and_equip_factories(table);
  add_gear_job_giver_factories(table);
  add_mortar_job_giver_factories(table);
  table["JobGiver_Orders"] = &plain<JobGiver_Orders>;
  // Combat Extended's ShellShock (MentalStateCritical) reaches this giver in a
  // fight; the vanilla trees hold it only under the unmodeled
  // ThinkNode_ConditionalMustKeepLyingDown, so a vanilla pack builds it
  // unmodeled, as the ai tests pin.
  table["JobGiver_KeepLyingDown"] = [](ThinkNodeFields& f, ThinkTreeBuilder& b) -> std::unique_ptr<ThinkNode> {
    if (!b.has_pack() || b.pack().ruleset() != Ruleset::CombatExtended) return make_unmodeled(f, b);
    take_report_text(f);
    // useBed picks the pawn's bed while it lies in one, which no pawn of a
    // fight does.
    static_cast<void>(f.boolean("useBed", false));
    return std::make_unique<JobGiver_KeepLyingDown>();
  };
  table["JobGiver_MoveToStandable"] = &plain<JobGiver_MoveToStandable>;
  table["JobGiver_Idle"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    take_report_text(f);
    auto node = std::make_unique<JobGiver_Idle>();
    node->ticks = f.integer("ticks", 50);
    return node;
  };
  table["JobGiver_IdleError"] = &plain<JobGiver_IdleError>;
  table["JobGiver_IdleForever"] = &plain<JobGiver_IdleForever>;
  table["JobGiver_Carried"] = &plain<JobGiver_Carried>;
  table["JobGiver_IdleWhileDespawned"] = &plain<JobGiver_IdleWhileDespawned>;
}

}  // namespace rwsim
