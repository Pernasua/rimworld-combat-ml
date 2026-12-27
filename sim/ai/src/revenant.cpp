#include "revenant.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "rwsim/ai/cell_finders.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {
namespace {

using State = MindState::RevenantState;

// RevenantUtility scales both the warning distance and the time to rescue
// the victim by the number of free colonists still able to fight.
const SimpleCurve kRevealRange{{{2, 26}, {3, 18}, {8, 16}, {15, 10}}};
const SimpleCurve kHypnosisSeconds{{{2, 15}, {4, 11}, {10, 6}}};

bool hypnotized(const World& world, const Pawn& pawn) {
  return health::has_hediff(pawn, world.pack().get<HediffDef>("RevenantHypnosis"));
}

float colonists_left(const World& world) {
  int count = 0;
  for (const Pawn* colonist : world.map().map_pawns().free_colonists_spawned()) {
    if (!hypnotized(world, *colonist)) ++count;
  }
  return static_cast<float>(count);
}

bool valid_victim(const World& world, const Pawn& pawn) {
  const auto* faction = world.find_faction(pawn.faction);
  return humanlike(pawn) && !is_subhuman(pawn) && (!faction || faction->def->def_name != "Entities") &&
         !hypnotized(world, pawn);
}

int nearby_victims(const World& world, Cell cell, float radius) {
  int count = 0;
  for (const Pawn* other : world.map().map_pawns().all_pawns_spawned()) {
    if (!other->downed() && cell.in_hor_dist_of(other->position, radius) && valid_victim(world, *other)) ++count;
  }
  return count;
}

Pawn* closest_victim(World& world, Pawn& pawn, int radius) {
  Pawn* closest = nullptr;
  int limit = radius * radius;
  for (Pawn* other : world.map().map_pawns().all_pawns_spawned()) {
    const int distance = pawn.position.distance_to_squared(other->position);
    if (distance <= limit && valid_victim(world, *other) &&
        gen_sight::line_of_sight_to_thing(pawn.position, *other, world.map())) {
      closest = other;
      limit = distance - 1;
    }
  }
  return closest;
}

Pawn* scan_for_target(World& world, Pawn& pawn) {
  std::vector<Pawn*> targets;
  for (Pawn* other : world.map().map_pawns().all_pawns_spawned()) {
    if (valid_victim(world, *other) && pawn_can_reach(pawn, LocalTarget(other), PathEndMode::OnCell,
                                                     Danger::Deadly, false, false, TraverseMode::PassDoors)) {
      targets.push_back(other);
    }
  }
  if (targets.empty()) return nullptr;
  const int index = pawn_rand(world, pawn).range(0, static_cast<int>(targets.size()));
  Pawn* victim = targets[static_cast<std::size_t>(index)];
  return nearby_victims(world, victim->position, 12.0f) < 5 ? victim : nullptr;
}

// The def's ThinkNode_ConditionalRevenantState selects one of these job givers.
class JobGiver_Revenant final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    MindState& mind = pawn.ai.mind;
    if (mind.revenant_state == State::Sleep) return make_job(ctx, job_def(world, "RevenantSleep"));
    if (mind.revenant_state == State::Attack) {
      if (mind.enemy_target && mind.enemy_target->spawned && as_pawn(*mind.enemy_target)) {
        return make_job(ctx, job_def(world, "RevenantAttack"), LocalTarget(mind.enemy_target));
      }
      mind.enemy_target = nullptr;
      mind.revenant_state = State::Wander;
    }
    const bool escape = mind.revenant_state == State::Escape;
    Cell dest;
    const auto valid = [&](Cell cell) {
      if (!gen_grid::standable(cell, world.map())) return false;
      if (escape && nearby_victims(world, cell, 20.0f) > 0) return false;
      return pawn_can_reach(pawn, LocalTarget(cell), PathEndMode::OnCell, Danger::Deadly, false, false,
                            TraverseMode::PassDoors);
    };
    if (!try_find_random_cell_near(world.map(), pawn.position, escape ? 200 : 30, valid,
                                   pawn_rand(world, pawn), dest)) {
      return make_job(ctx, job_def(world, "Wait"), 60);
    }
    Job job = make_job(ctx, job_def(world, escape ? "RevenantEscape" : "RevenantWander"), LocalTarget(dest));
    job.locomotion_urgency = escape ? LocomotionUrgency::Sprint : LocomotionUrgency::Walk;
    return job;
  }
};

}  // namespace

void add_revenant_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table) {
  for (const auto* name : {"JobGiver_RevenantWander", "JobGiver_RevenantAttack", "JobGiver_RevenantEscape",
                           "JobGiver_RevenantSleep"}) {
    table[name] = [](ThinkNodeFields&, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
      return std::make_unique<JobGiver_Revenant>();
    };
  }
}

void JobDriver_Revenant::search(int delta) {
  MindState& mind = pawn_.ai.mind;
  Rand& rand = pawn_rand(world_, pawn_);
  Pawn* victim = nullptr;
  if (world_.tick() >= mind.next_hypnosis && rand.mtb_event_occurs(2500, 1, delta)) {
    victim = scan_for_target(world_, pawn_);
  }
  if (!victim && mind.revenant_state == State::Wander && rand.mtb_event_occurs(900, 1, delta)) {
    victim = closest_victim(world_, pawn_, 10);
  }
  if (!victim) return;
  mind.enemy_target = victim;
  mind.revenant_state = State::Attack;
  mind.hide_after_tick = -1;
  end_job_with(JobCondition::InterruptForced);
}

void JobDriver_Revenant::check_escape(int delta) {
  MindState& mind = pawn_.ai.mind;
  if (mind.escape_started < 0) {
    if (world_.tick() > mind.last_engage_target_tick + 300 &&
        pawn_rand(world_, pawn_).mtb_event_occurs(120, 1, delta) &&
        nearby_victims(world_, pawn_.position, 20.0f) == 0) mind.escape_started = world_.tick();
  } else if (world_.tick() > mind.escape_started + 600 && nearby_victims(world_, pawn_.position, 20.0f) == 0) {
    mind.revenant_state = State::Sleep;
    end_job_with(JobCondition::Succeeded);
  }
}

bool JobDriver_Revenant::is_continuation(const Job& other) const {
  return pawn_.ai.mind.revenant_state != State::Attack || job().target_a == other.target_a;
}

void JobDriver_Revenant::retarget() {
  auto& mind = pawn_.ai.mind;
  Pawn* next = closest_victim(world_, pawn_, 20);
  job().target_a = next;
  mind.enemy_target = next;
  if (!next) mind.revenant_state = State::Wander;
}

void JobDriver_Revenant::notify_pather_failed() {
  if (pawn_.ai.mind.revenant_state == State::Attack) retarget();
  JobDriver::notify_pather_failed();
}

void JobDriver_Revenant::track_target(int delta) {
  if (pawn_rand(world_, pawn_).mtb_event_occurs(180, 1, delta)) {
    if (Pawn* nearer = closest_victim(world_, pawn_, 10)) {
      job().target_a = nearer;
      pawn_.ai.mind.enemy_target = nearer;
    }
  }
  if (!invisibility_should_be_visible(pawn_) &&
      pawn_.position.in_hor_dist_of(job().target_a.cell_of(), kRevealRange.evaluate(colonists_left(world_)))) {
    pawn_.health.invisibility.last_became_visible_tick = world_.tick();
  }
}

void JobDriver_Revenant::hypnotize() {
  if (pawn_.combat.stunner.stunned() || world_.tick() < hypnosis_end_tick_) return;
  Pawn& victim = *victim_;
  MindState& mind = pawn_.ai.mind;
  if (!victim.dead()) {
    health::add_hediff(world_, victim, world_.pack().get<HediffDef>("RevenantHypnosis"));
    victim.ai.mind.hypnotized_by = &pawn_;
    mind.last_engage_target_tick = world_.tick();
    mind.next_hypnosis = world_.tick() + static_cast<int>(pawn_rand(world_, pawn_).range(1.8f, 3.2f) * ticks::kPerDay);
  }
  mind.enemy_target = nullptr;
  mind.escape_started = -1;
  mind.revenant_state = State::Escape;
  end_job_with(JobCondition::Succeeded);
}

std::vector<std::unique_ptr<Toil>> JobDriver_Revenant::make_new_toils() {
  std::vector<std::unique_ptr<Toil>> toils;
  MindState& mind = pawn_.ai.mind;
  if (mind.revenant_state != State::Attack) {
    const bool sleeping = mind.revenant_state == State::Sleep;
    if (sleeping) toils.push_back(toils::stop_dead(*this));
    else mind.hide_after_tick = world_.tick() + 140;
    auto travel = sleeping ? std::make_unique<Toil>("RevenantSleep") :
                             toils::goto_cell(*this, TargetIndex::A, PathEndMode::OnCell);
    if (sleeping) travel->default_complete_mode = ToilCompleteMode::Never;
    travel->pre_tick_interval_actions.push_back([this](int delta) {
      if (pawn_.ai.mind.revenant_state == State::Escape) check_escape(delta);
      else search(delta);
    });
    toils.push_back(std::move(travel));
    return toils;
  }

  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  auto stalk = toils::follow_and_melee_attack(*this, TargetIndex::A, TargetIndex::B, [this] {
    if (!pawn_.combat.full_body_busy()) ready_for_next_toil();
  });
  stalk->pre_tick_interval_actions.push_back([this](int delta) { track_target(delta); });
  stalk->add_finish_action([this] {
    Thing* target = job().target_a.thing;
    if (!target || !target->spawned) retarget();
  });
  toils.push_back(std::move(stalk));

  auto hold = std::make_unique<Toil>("Hypnotize");
  hold->default_complete_mode = ToilCompleteMode::Never;
  hold->add_end_condition(fail_on_cannot_touch(*this, TargetIndex::A, PathEndMode::Touch));
  hold->init_action = [this] {
    Thing* target = job().target_a.thing;
    victim_ = target ? as_pawn(*target) : nullptr;
    if (!victim_) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    victim_->combat.stunner.hypnosis_ticks_left = 2500;
    hypnosis_end_tick_ = world_.tick() + ticks::seconds_to_ticks(kHypnosisSeconds.evaluate(colonists_left(world_)));
  };
  hold->tick_action = [this] { hypnotize(); };
  hold->add_finish_action([this] {
    if (victim_) victim_->combat.stunner.hypnosis_ticks_left = 0;
  });
  toils.push_back(std::move(hold));
  return toils;
}

}  // namespace rwsim
