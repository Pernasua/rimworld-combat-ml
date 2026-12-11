#include "rwsim/env/external_control.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "rwsim/ai/ai.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/mannable_jobs.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::env {

namespace {

// The duties whose combat drug step the insert runs: those the control
// table gives to the brain.
constexpr std::string_view kControlledDuties[] = {"AssaultColony", "HuntEnemiesIndividual", "HuntDownColonists",
                                                  "Defend",        "DefendBase",            "Escort"};

bool turret_crew_job(const Job& job, const Thing* turret) {
  return job.def != nullptr && job.target_a.thing == turret &&
         (job.def->def_name == "ManTurret" || job.def->def_name == "ReloadTurret");
}

void end_manning(World& world, AiContext& ctx, Pawn& pawn, Building& turret) {
  // Remove the suspended ManTurret before ending ReloadTurret, which would
  // otherwise allow the job tracker to take the old seat again.
  while (true) {
    const auto job = std::ranges::find_if(pawn.ai.job_queue, [&](const QueuedJob& queued) {
      return turret_crew_job(queued.job, &turret);
    });
    if (job == pawn.ai.job_queue.end()) break;
    end_current_or_queued_job(world, ctx, pawn, job->job.load_id, JobCondition::InterruptForced);
  }
  if (turret.mannable->last_man_pawn == pawn.id) {
    combat::order_turret_attack(world, turret, LocalTarget::invalid());
    turret.mannable->last_man_pawn = kNoThing;
  }
  if (pawn.ai.cur_job && turret_crew_job(*pawn.ai.cur_job, &turret)) {
    end_current_job(world, ctx, pawn, JobCondition::InterruptForced, false);
  }
}

bool same_intent(const PawnIntent& a, const PawnIntent& b) {
  return a.kind == b.kind && a.target == b.target && a.verb == b.verb;
}

// ThinkNode_ConditionalExternallyControlled.
class ConditionalExternallyControlled final : public ThinkNode_Conditional {
 public:
  explicit ConditionalExternallyControlled(const ControlTable& table) : table_(table) {
    class_name = "ThinkNode_ConditionalExternallyControlled";
  }
  bool satisfied(World& world, AiContext&, Pawn& pawn) const override {
    return table_.externally_controlled(world, pawn);
  }

 private:
  const ControlTable& table_;
};

// The duty's own JobGiver_TakeCombatEnhancingDrug, chosen by the pawn's
// current duty, for a bot's pawn: the policy times its own drugs through Use
// ability.
class DutyCombatDrugStep final : public ThinkNode {
 public:
  explicit DutyCombatDrugStep(const ControlTable& table) : table_(table) {
    class_name = "ThinkNode_DutyCombatDrugStep";
  }
  ThinkResult try_issue_job_package(World& world, AiContext& ctx, Pawn& pawn,
                                    const JobIssueParams& params) const override {
    const ControlEntry* entry = table_.find(pawn.id);
    if (entry == nullptr || entry->controller == ControllerKind::Policy || pawn.ai.intent.kind == IntentKind::ManTurret) {
      return ThinkResult::no_job();
    }
    const std::optional<Duty>& duty = pawn.ai.mind.duty;
    if (!duty.has_value()) return ThinkResult::no_job();
    for (const auto& [def, node] : steps) {
      if (def == duty->def) return node->try_issue_job_package(world, ctx, pawn, params);
    }
    return ThinkResult::no_job();
  }

  std::vector<std::pair<const DutyDef*, std::shared_ptr<const ThinkNode>>> steps;

 private:
  const ControlTable& table_;
};

// JobGiver_ExternalIntent.
class JobGiverExternalIntent final : public ThinkNode_JobGiver {
 public:
  explicit JobGiverExternalIntent(ControlTable& table) : table_(table) { class_name = "JobGiver_ExternalIntent"; }

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    // The conditional above passed: the pawn has an entry.
    ControlEntry& entry = *table_.find(pawn.id);
    const PawnIntent& intent = pawn.ai.intent;
    if (entry.intent_failed) return hold(world, ctx);
    switch (intent.kind) {
      case IntentKind::Native:
      case IntentKind::Idle:
        return hold(world, ctx);
      case IntentKind::Move: {
        const Cell cell = intent.target.cell_of();
        if (pawn.position == cell) return hold(world, ctx);
        // JobGiver_AIFightEnemy's Goto to its cast position: Jog, no pawn
        // collision, no door or fence bashing (the Job defaults).
        return make_job(ctx, job_def(world, "Goto"), LocalTarget(cell), kIntentJobExpiryTicks, true);
      }
      case IntentKind::ManTurret: {
        auto& turret = *as_building(*intent.target.thing);
        if (pawn.ai.cur_job && turret_crew_job(*pawn.ai.cur_job, &turret)) return *pawn.ai.cur_job;
        if (!pawn.ai.job_queue.empty() && turret_crew_job(pawn.ai.job_queue.front().job, &turret)) {
          return std::nullopt;
        }
        if (!can_man_turret(world, pawn, turret) || !turret_has_supply(world, pawn, turret)) {
          entry.intent_failed = true;
          return hold(world, ctx);
        }
        return make_job(ctx, job_def(world, "ManTurret"), LocalTarget(&turret));
      }
      case IntentKind::Attack: {
        std::optional<Job> job;
        if (attack_runnable(world, pawn, intent)) job = force_target_job(world, ctx, pawn, intent.verb, intent.target);
        if (!job) {
          entry.intent_failed = true;
          return hold(world, ctx);
        }
        job->player_forced = false;
        job->expiry_interval = kIntentJobExpiryTicks;
        job->check_override_on_expire = true;
        return job;
      }
    }
    return std::nullopt;
  }

 private:
  static Job hold(World& world, AiContext& ctx) {
    return make_job(ctx, job_def(world, "Wait_Combat"), LocalTarget::invalid(), kIntentJobExpiryTicks, true);
  }

  // The target is still there to attack and the verb can be used.
  static bool attack_runnable(World& world, Pawn& pawn, const PawnIntent& intent) {
    if (!intent.target.is_valid() || !intent.verb.is_valid()) return false;
    if (const Thing* thing = intent.target.thing) {
      if (thing->destroyed || !thing->spawned || thing->map != pawn.map) return false;
      if (const Pawn* victim = as_pawn(*thing); victim != nullptr && (victim->dead() || victim->downed())) return false;
    }
    if (!combat::verb_info(world, pawn, intent.verb, intent.target)) return false;
    return combat::verb_available(world, pawn, intent.verb);
  }

  ControlTable& table_;
};

// The first spec of the class in the tree, depth first in XML order.
const ThinkNodeSpec* find_spec(const ThinkNodeSpec& spec, std::string_view class_name) {
  if (spec.class_name == class_name) return &spec;
  for (const ThinkNodeSpec& sub : spec.sub_nodes) {
    if (const ThinkNodeSpec* found = find_spec(sub, class_name)) return found;
  }
  return nullptr;
}

}  // namespace

ExternalController::ExternalController(const DataPack& pack, ControlTable& table) : table_(table) {
  auto drug_step = std::make_shared<DutyCombatDrugStep>(table);
  for (const std::string_view name : kControlledDuties) {
    const DutyDef* duty = pack.find<DutyDef>(name);
    if (duty == nullptr || !duty->think_node.has_value()) continue;
    if (const ThinkNodeSpec* spec = find_spec(*duty->think_node, "JobGiver_TakeCombatEnhancingDrug")) {
      drug_step->steps.emplace_back(duty, make_think_node(pack, *spec));
      drug_givers_.push_back(drug_step->steps.back().second.get());
    }
  }
  auto giver = std::make_shared<JobGiverExternalIntent>(table);
  giver_ = giver.get();
  auto root = std::make_shared<ConditionalExternallyControlled>(table);
  drug_step->parent = root.get();
  giver->parent = root.get();
  root->sub_nodes.push_back(std::move(drug_step));
  root->sub_nodes.push_back(std::move(giver));
  insert_.insert_tag = "Humanlike_PostMentalState";
  insert_.insert_priority = 0.0f;
  insert_.root = std::move(root);
  // The controlled pawns' moves are their controller's (Combat Extended's run
  // for cover leaves them alone).
  insert_.drives_pawns = true;
}

bool ExternalController::runs_intent_job(const Pawn& pawn) const {
  return pawn.ai.cur_job.has_value() && pawn.ai.cur_job->job_giver == giver_;
}

bool ExternalController::runs_insert_job(const Pawn& pawn) const {
  if (!pawn.ai.cur_job.has_value()) return false;
  const ThinkNode* giver = pawn.ai.cur_job->job_giver;
  return giver == giver_ || std::ranges::find(drug_givers_, giver) != drug_givers_.end();
}

bool ExternalController::set_intent(World& world, AiContext& ctx, Pawn& pawn, const PawnIntent& intent) {
  ControlEntry* entry = table_.find(pawn.id);
  if (entry == nullptr || !entry->external()) {
    throw std::invalid_argument(describe(pawn) + " is not under external control");
  }
  if (intent.kind == IntentKind::Native) throw std::invalid_argument("an external intent cannot be Native");
  const Faction* player = world.player_faction();
  if (player != nullptr && pawn.faction == player->id && pawn.ai.lord == kNoLord && !pawn.drafted && !pawn.downed()) {
    set_drafted(world, ctx, pawn, true);
  }
  if (same_intent(pawn.ai.intent, intent) && !entry->intent_failed) return false;
  Building* previous = pawn.ai.intent.kind == IntentKind::ManTurret
                           ? as_building(*pawn.ai.intent.target.thing) : nullptr;
  rwsim::set_intent(pawn, intent);
  const bool leaving = previous != nullptr && (intent.kind != IntentKind::ManTurret || intent.target.thing != previous);
  if (leaving) {
    end_manning(world, ctx, pawn, *previous);
  }
  entry->intent_failed = false;
  entry->failure_noticed = false;
  entry->intent_tick = world.tick();
  if (runs_intent_job(pawn)) end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
  else if (leaving && !pawn.ai.cur_job) check_for_job_override(world, ctx, pawn);
  return true;
}

bool ExternalController::fail_intent(World& world, AiContext& ctx, Pawn& pawn) {
  ControlEntry* entry = table_.find(pawn.id);
  if (entry == nullptr || entry->intent_failed || pawn.ai.intent.kind == IntentKind::Native) return false;
  entry->intent_failed = true;
  // The intent's job gives way to the wait at once (a burst already fired
  // keeps going: the soft cancel ends only a warmup).
  if (runs_intent_job(pawn) && pawn.ai.cur_job->def->def_name != "Wait_Combat") {
    end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
  }
  return true;
}

void ExternalController::release(World& world, AiContext& ctx, Pawn& pawn) {
  Building* turret = pawn.ai.intent.kind == IntentKind::ManTurret ? as_building(*pawn.ai.intent.target.thing) : nullptr;
  rwsim::set_intent(pawn, PawnIntent{});
  if (turret != nullptr) end_manning(world, ctx, pawn, *turret);
  if (ControlEntry* entry = table_.find(pawn.id)) {
    entry->intent_failed = false;
    entry->failure_noticed = false;
  }
}

}  // namespace rwsim::env
