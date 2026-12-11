// Verse.AI.Group: Lord, LordManager, LordMaker, StateGraph, Transition and the
// notifications pawns send their lord (lord.hpp).

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/ai/ai.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// WealthWatcher.MinCountInterval.
constexpr float kWealthMinCountInterval = 5000.0f;

void update_target(Pawn& pawn) {
  if (pawn.spawned) pawn.map->attack_targets_cache().update_target(pawn);
}

// Lord.CanExistWithoutPawns and ShouldExist. The map's deferred spawner holds
// no requests in the sim.
bool should_exist(const Lord& lord) {
  if (!lord.owned_pawns.empty() || lord.job().should_exist_without_pawns()) return true;
  if (!lord.owned_buildings.empty()) return lord.job().keep_existing_while_has_any_building();
  return false;
}

bool lord_is_active(const AiContext& ctx, const Lord& lord) {
  return std::ranges::any_of(ctx.lords, [&lord](const std::unique_ptr<Lord>& l) { return l.get() == &lord; });
}

// Lord.Cleanup.
void lord_cleanup(World& world, AiContext& ctx, Lord& lord) {
  // LordJob.Cleanup and PostCleanup do nothing for the modelled jobs.
  if (LordToil* toil = lord.cur_lord_toil()) toil->cleanup(world, ctx);
  for (std::size_t i = 0; i < lord.owned_pawns.size(); ++i) {
    Pawn& pawn = *lord.owned_pawns[i];
    pawn.ai.mind.duty.reset();
    if (pawn.ai.lord == lord.load_id) pawn.ai.lord = kNoLord;
    update_target(pawn);
    if (lord.job().end_pawn_job_on_cleanup(pawn) && pawn.spawned && pawn.ai.cur_job.has_value() &&
        (!lord.job().dont_interrupt_laying_pawns_on_cleanup() || !is_laying_for_job_cleanup(pawn))) {
      end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
    }
  }
}

// Lord.Destroy: the manager removes the lord; LordJob.Notify_LordDestroyed
// and the quest signals do nothing in a fight.
void destroy_lord(World& world, AiContext& ctx, Lord& lord) { remove_lord(world, ctx, lord); }

}  // namespace

Pawn* TriggerSignal::pawn() const { return thing == nullptr ? nullptr : as_pawn(*thing); }

// ---- Trigger, Transition and StateGraph ---------------------------------------

Trigger& Trigger::with_filter(std::unique_ptr<TriggerFilter> filter) {
  filters.push_back(std::move(filter));
  return *this;
}

Transition::Transition(LordToil* first_source, LordToil* target, bool can_move_to_same_state,
                       bool update_duties_if_moved_to_same_state)
    : target(target),
      can_move_to_same_state(can_move_to_same_state),
      update_duties_if_moved_to_same_state(update_duties_if_moved_to_same_state) {
  add_source(first_source);
}

void Transition::add_source(LordToil* source) {
  if (has_source(source)) throw std::logic_error("a transition got the same source toil twice");
  if (!can_move_to_same_state && target == source) {
    throw std::logic_error("a transition without canMoveToSameState has its target as a source");
  }
  sources.push_back(source);
}

void Transition::add_sources(std::span<LordToil* const> toils) {
  for (LordToil* toil : toils) add_source(toil);
}

Trigger& Transition::add_trigger(std::unique_ptr<Trigger> trigger) {
  triggers.push_back(std::move(trigger));
  return *triggers.back();
}

void Transition::add_pre_action(std::unique_ptr<TransitionAction> action) { pre_actions.push_back(std::move(action)); }
void Transition::add_post_action(std::unique_ptr<TransitionAction> action) {
  post_actions.push_back(std::move(action));
}

bool Transition::has_source(const LordToil* toil) const { return std::ranges::find(sources, toil) != sources.end(); }

void Transition::source_toil_became_active(World& world, const LordToil* previous) {
  for (const std::unique_ptr<Trigger>& trigger : triggers) trigger->source_toil_became_active(world, *this, previous);
}

bool Transition::check_signal(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) {
  for (const std::unique_ptr<Trigger>& trigger : triggers) {
    if (!trigger->activate_on(world, ctx, lord, signal)) continue;
    const bool allowed = std::ranges::all_of(trigger->filters, [&](const std::unique_ptr<TriggerFilter>& filter) {
      return filter->allow_activation(world, ctx, lord, signal);
    });
    if (!allowed) continue;
    execute(world, ctx, lord, trigger.get());
    return true;
  }
  return false;
}

void Transition::execute(World& world, AiContext& ctx, Lord& lord, const Trigger* fired) {
  if (!can_move_to_same_state && target == lord.cur_lord_toil()) return;
  // The game logs an exception from an action and goes on; the sim lets it
  // propagate.
  for (const std::unique_ptr<TransitionAction>& action : pre_actions) action->do_action(world, ctx, *this);
  const LordToil* source = lord.cur_lord_toil();
  lord.last_transition = LordTransitionRecord{world.tick(), source != nullptr ? std::string(source->class_name()) : "",
                                              std::string(target->class_name()),
                                              fired != nullptr ? std::string(fired->class_name()) : ""};
  if (target != lord.cur_lord_toil() || update_duties_if_moved_to_same_state) lord.goto_toil(world, ctx, *target);
  for (const std::unique_ptr<TransitionAction>& action : post_actions) action->do_action(world, ctx, *this);
}

LordToil* StateGraph::starting_toil() const {
  if (lord_toils.empty()) throw std::logic_error("a state graph has no lord toils");
  return lord_toils.front().get();
}

void StateGraph::set_starting_toil(LordToil* toil) {
  const auto found = std::ranges::find_if(lord_toils, [toil](const std::unique_ptr<LordToil>& t) { return t.get() == toil; });
  if (found == lord_toils.end()) throw std::logic_error("the starting toil is not in the graph");
  std::unique_ptr<LordToil> moved = std::move(*found);
  lord_toils.erase(found);
  lord_toils.insert(lord_toils.begin(), std::move(moved));
}

LordToil* StateGraph::add_toil(std::unique_ptr<LordToil> toil) {
  lord_toils.push_back(std::move(toil));
  return lord_toils.back().get();
}

Transition& StateGraph::add_transition(std::unique_ptr<Transition> transition, bool high_priority) {
  if (high_priority) {
    transitions.insert(transitions.begin(), std::move(transition));
    return *transitions.front();
  }
  transitions.push_back(std::move(transition));
  return *transitions.back();
}

LordToil* StateGraph::attach_subgraph(StateGraph&& sub) {
  LordToil* start = sub.starting_toil();
  for (std::unique_ptr<LordToil>& toil : sub.lord_toils) lord_toils.push_back(std::move(toil));
  for (std::unique_ptr<Transition>& transition : sub.transitions) transitions.push_back(std::move(transition));
  sub.lord_toils.clear();
  sub.transitions.clear();
  return start;
}

int StateGraph::index_of(const LordToil* toil) const {
  for (std::size_t i = 0; i < lord_toils.size(); ++i) {
    if (lord_toils[i].get() == toil) return static_cast<int>(i);
  }
  return -1;
}

void StateGraph::error_check() const {
  // The toils are owned once by construction; a transition must link toils
  // of this graph (StateGraph.CheckForUnregisteredLinkedToilsRecursive).
  starting_toil();
  for (const std::unique_ptr<Transition>& transition : transitions) {
    if (index_of(transition->target) < 0) throw std::logic_error("a transition targets an unregistered lord toil");
    for (const LordToil* source : transition->sources) {
      if (index_of(source) < 0) throw std::logic_error("a transition leaves an unregistered lord toil");
    }
  }
}

// ---- Lord ---------------------------------------------------------------------

bool Lord::any_active_pawn() const {
  return std::ranges::any_of(owned_pawns, [](const Pawn* pawn) { return pawn->ai.mind.active; });
}

void Lord::set_job(World& world, AiContext& ctx, std::unique_ptr<LordJob> job) {
  // LordJob.Cleanup and Notify_AddedToLord do nothing for the modelled jobs.
  job_ = std::move(job);
  cur_lord_toil_ = nullptr;
  job_->lord = this;
  // Rand.PushState; Rand.Seed = loadID * 193; CreateGraph; Rand.PopState.
  SeededRand rand(static_cast<std::int32_t>(static_cast<std::uint32_t>(load_id) * 193u));
  graph_ = job_->create_graph(world, ctx, rand);
  graph_.error_check();
  const Faction* lord_faction = world.find_faction(faction);
  // Map.CanEverExit: the fight's map is not a pocket map.
  if (lord_faction != nullptr && !is_player(*lord_faction) && lord_faction->def->auto_flee && !lord_faction->never_flee &&
      job_->add_flee_toil()) {
    auto panic = std::make_unique<LordToil_PanicFlee>();
    panic->use_avoid_grid = true;
    const FloatRange& range = lord_faction->def->attackers_down_percentage_range_for_auto_flee;
    // FloatRange.RandomInRangeSeeded(loadID): one value of the game's
    // generator reseeded with the lord's id, the same for every toil.
    const float fraction = rand_range_seeded(range.min, range.max, load_id);
    const std::size_t toil_count = graph_.lord_toils.size();
    for (std::size_t i = 0; i < toil_count; ++i) {
      auto transition = std::make_unique<Transition>(graph_.lord_toils[i].get(), panic.get());
      transition->add_pre_action(std::make_unique<TransitionAction_Message>());
      transition->add_trigger(std::make_unique<Trigger_FractionPawnsLost>(fraction));
      // The post action sends the quest's "Fleeing" signal, outside a fight.
      graph_.add_transition(std::move(transition), true);
    }
    graph_.add_toil(std::move(panic));
  }
  for (const std::unique_ptr<LordToil>& toil : graph_.lord_toils) toil->lord = this;
  for (Pawn* pawn : owned_pawns) update_target(*pawn);
}

void Lord::goto_toil(World& world, AiContext& ctx, LordToil& toil) {
  LordToil* previous = cur_lord_toil_;
  if (previous != nullptr) previous->cleanup(world, ctx);
  cur_lord_toil_ = &toil;
  ticks_in_toil = 0;
  // The game logs an error for a toil of another lord (one never added to
  // the graph) and adopts it; the sim throws.
  if (toil.lord != this) throw std::logic_error("GotoToil with a lord toil that is not in the lord's graph");
  toil.init(world, ctx);
  for (const std::unique_ptr<Transition>& transition : graph_.transitions) {
    if (transition->has_source(&toil)) transition->source_toil_became_active(world, previous);
  }
  toil.update_all_duties(world, ctx);
}

void Lord::lord_tick(World& world, AiContext& ctx) {
  // The free world pawn check only logs.
  if (!initialized) {
    // Lord.Init.
    initialized = true;
    initial_colony_health_total = colony_health_total(world, ctx);
  }
  job_->lord_job_tick(world, ctx);
  cur_lord_toil_->lord_toil_tick(world, ctx);
  TriggerSignal tick;
  tick.type = TriggerSignalType::Tick;
  check_transition_on_signal(world, ctx, tick);
  ++ticks_in_toil;
}

bool Lord::check_transition_on_signal(World& world, AiContext& ctx, const TriggerSignal& signal) {
  if (Trigger_PawnHarmed::signal_is_harm(signal)) last_pawn_harm_tick = world.tick();
  for (std::size_t i = 0; i < graph_.transitions.size(); ++i) {
    Transition& transition = *graph_.transitions[i];
    if (transition.has_source(cur_lord_toil_) && transition.check_signal(world, ctx, *this, signal)) return true;
  }
  return false;
}

void Lord::add_pawn_internal(World& world, AiContext& ctx, Pawn& pawn, bool update_duties) {
  if (std::ranges::find(owned_pawns, &pawn) != owned_pawns.end()) {
    throw std::invalid_argument("a lord was given " + describe(pawn) + ", whom it already controls");
  }
  if (pawn.ai.lord != kNoLord) {
    throw std::invalid_argument(describe(pawn) + " is already a member of another lord");
  }
  owned_pawns.push_back(&pawn);
  pawn.ai.lord = load_id;
  ++num_pawns_ever_gained;
  update_target(pawn);
  if (update_duties) cur_lord_toil_->update_all_duties(world, ctx);
  // LordJob.Notify_PawnAdded does nothing for the modelled jobs.
}

void Lord::add_pawn(World& world, AiContext& ctx, Pawn& pawn) {
  // LordToil.CanAddPawn is true for every modelled toil.
  add_pawn_internal(world, ctx, pawn, true);
}

void Lord::remove_pawn(World&, Pawn& pawn) {
  const auto found = std::ranges::find(owned_pawns, &pawn);
  if (found != owned_pawns.end()) owned_pawns.erase(found);
  pawn.ai.mind.duty.reset();
  if (pawn.ai.lord == load_id) pawn.ai.lord = kNoLord;
  update_target(pawn);
}

// ---- LordMaker and LordManager --------------------------------------------------

LordId make_lord(World& world, AiContext& ctx, const Faction& faction, std::unique_ptr<LordJob> job,
                 std::span<Pawn* const> pawns) {
  if (job == nullptr) throw std::invalid_argument("make_lord needs a lord job");
  job->require_supported(world);
  for (std::size_t i = 0; i < pawns.size(); ++i) {
    const Pawn* pawn = pawns[i];
    if (pawn == nullptr || pawn->dead() || !pawn->spawned) {
      throw std::invalid_argument("a lord's starting pawns must be live and spawned");
    }
    if (std::find(pawns.begin(), pawns.begin() + static_cast<std::ptrdiff_t>(i), pawn) !=
        pawns.begin() + static_cast<std::ptrdiff_t>(i)) {
      throw std::invalid_argument("a lord's starting pawns list " + describe(*pawn) + " twice");
    }
    if (pawn->ai.lord != kNoLord) throw std::invalid_argument(describe(*pawn) + " is already in a lord");
  }
  auto made = std::make_unique<Lord>();
  Lord& lord = *made;
  lord.load_id = ctx.next_lord_id++;
  lord.faction = faction.id;
  // LordManager.AddLord: the signal receiver and map event are outside a fight.
  ctx.lords.push_back(std::move(made));
  for (Pawn* pawn : pawns) lord.add_pawn_internal(world, ctx, *pawn, false);
  lord.set_job(world, ctx, std::move(job));
  lord.goto_toil(world, ctx, *lord.graph().starting_toil());
  // LordJob.Notify_PawnAdded does nothing for the modelled jobs.
  return lord.load_id;
}

void remove_lord(World& world, AiContext& ctx, Lord& lord) {
  const auto found =
      std::ranges::find_if(ctx.lords, [&lord](const std::unique_ptr<Lord>& l) { return l.get() == &lord; });
  if (found == ctx.lords.end()) throw std::logic_error("RemoveLord for a lord the manager does not hold");
  ctx.removed_lords.push_back(std::move(*found));
  ctx.lords.erase(found);
  lord_cleanup(world, ctx, lord);
}

void lord_tick(World& world, AiContext& ctx) {
  // The game catches and logs an exception from a lord's tick; the sim lets
  // it propagate. A lord a tick removes shifts the later ones down, as in the
  // game's list.
  for (std::size_t i = 0; i < ctx.lords.size(); ++i) {
    Lord& lord = *ctx.lords[i];
    lord.lord_tick(world, ctx);
  }
  for (std::size_t i = ctx.lords.size(); i-- > 0;) {
    if (i >= ctx.lords.size()) continue;
    Lord& lord = *ctx.lords[i];
    const LordToil* toil = lord.cur_lord_toil();
    if (toil == nullptr || toil->should_fail()) remove_lord(world, ctx, lord);
  }
}

Lord* find_lord(AiContext& ctx, LordId id) {
  if (id == kNoLord) return nullptr;
  for (const std::unique_ptr<Lord>& lord : ctx.lords) {
    if (lord->load_id == id) return lord.get();
  }
  return nullptr;
}

Lord* lord_of(AiContext& ctx, const Pawn& pawn) { return find_lord(ctx, pawn.ai.lord); }

const Lord* lord_of(const AiContext& ctx, const Pawn& pawn) {
  if (pawn.ai.lord == kNoLord) return nullptr;
  for (const std::unique_ptr<Lord>& lord : ctx.lords) {
    if (lord->load_id == pawn.ai.lord) return lord.get();
  }
  return nullptr;
}

bool lord_job_voluntarily_joinable(const Lord&) { return false; }

Rand& lord_rand(World& world, AiContext&, Lord& lord) {
  if (!lord.rand.has_value() || lord.rand_tick != world.tick()) {
    lord.rand.emplace(world.rand(rng_purpose::kAiLord, static_cast<ThingId>(lord.load_id), 0));
    lord.rand_tick = world.tick();
  }
  return *lord.rand;
}

// ---- Notifications ----------------------------------------------------------------

void lord_notify_pawn_lost(World& world, AiContext& ctx, Pawn& pawn, PawnLostCondition condition,
                           const DamageInfo* dinfo) {
  Lord* lord = lord_of(ctx, pawn);
  if (lord == nullptr) {
    pawn.ai.lord = kNoLord;
    return;
  }
  if (!lord->job().should_remove_pawn(pawn, condition)) return;
  if (std::ranges::find(lord->owned_pawns, &pawn) == lord->owned_pawns.end()) {
    // The game logs an error for a lost pawn the lord did not have.
    throw std::logic_error("a lord lost " + describe(pawn) + ", which it did not have");
  }
  lord->remove_pawn(world, pawn);
  if (condition == PawnLostCondition::Incapped || condition == PawnLostCondition::Killed ||
      condition == PawnLostCondition::MadePrisoner) {
    ++lord->num_pawns_lost_violently;
  }
  // LordJob.Notify_PawnLost does nothing for the modelled jobs.
  if (!lord_is_active(ctx, *lord)) return;
  if (!should_exist(*lord)) {
    destroy_lord(world, ctx, *lord);
    return;
  }
  lord->cur_lord_toil()->notify_pawn_lost(world, ctx, pawn, condition);
  TriggerSignal signal;
  signal.type = TriggerSignalType::PawnLost;
  signal.thing = &pawn;
  signal.condition = condition;
  if (dinfo != nullptr) signal.dinfo = *dinfo;
  lord->check_transition_on_signal(world, ctx, signal);
}

void lord_notify_pawn_job_done(World& world, AiContext& ctx, Pawn& pawn, JobCondition condition) {
  Lord* lord = lord_of(ctx, pawn);
  if (lord == nullptr) return;
  // LordJob.Notify_PawnJobDone does nothing for the modelled jobs.
  lord->cur_lord_toil()->notify_pawn_job_done(world, ctx, pawn, condition);
}

void lord_notify_pawn_damaged(World& world, AiContext& ctx, Pawn& victim, const DamageInfo& dinfo) {
  Lord* lord = lord_of(ctx, victim);
  if (lord == nullptr) return;
  if (LordToil* toil = lord->cur_lord_toil()) toil->notify_pawn_damaged(world, ctx, victim, dinfo);
  TriggerSignal signal;
  signal.type = TriggerSignalType::PawnDamaged;
  signal.thing = &victim;
  signal.dinfo = dinfo;
  lord->check_transition_on_signal(world, ctx, signal);
}

void lord_notify_pawn_acquired_target(World& world, AiContext& ctx, Pawn& detector, Thing& target) {
  Lord* lord = lord_of(ctx, detector);
  if (lord == nullptr) return;
  if (LordToil* toil = lord->cur_lord_toil()) toil->notify_pawn_acquired_target(world, ctx, detector, target);
  TriggerSignal signal;
  signal.type = TriggerSignalType::AcquiredTarget;
  signal.thing = &detector;
  signal.other_thing = &target;
  lord->check_transition_on_signal(world, ctx, signal);
}

void lord_notify_clamor(World& world, AiContext& ctx, Pawn& hearer, Thing& source, const ClamorDef& type) {
  Lord* lord = lord_of(ctx, hearer);
  if (lord == nullptr) return;
  TriggerSignal signal;
  signal.type = TriggerSignalType::Clamor;
  signal.thing = &source;
  signal.clamor_type = &type;
  lord->check_transition_on_signal(world, ctx, signal);
}

void lord_notify_in_mental_state(World& world, AiContext& ctx, Pawn& pawn, const MentalStateDef& def) {
  Lord* lord = lord_of(ctx, pawn);
  if (lord == nullptr) return;
  lord->job().notify_in_mental_state(world, ctx, pawn, def);
}

void lord_notify_dormancy_wakeup(World& world, AiContext& ctx, Pawn& pawn) {
  Lord* lord = lord_of(ctx, pawn);
  if (lord == nullptr) return;
  TriggerSignal signal;
  signal.type = TriggerSignalType::DormancyWakeup;
  lord->check_transition_on_signal(world, ctx, signal);
}

void lord_notify_pawn_downed(World& world, AiContext& ctx, Pawn& pawn) {
  Lord* lord = lord_of(ctx, pawn);
  if (lord == nullptr) return;
  // LordJob.Notify_PawnDowned.
  if (LordToil* toil = lord->cur_lord_toil()) toil->update_all_duties(world, ctx);
}

void lord_notify_pawn_undowned(World& world, AiContext& ctx, Pawn& pawn) {
  Lord* lord = lord_of(ctx, pawn);
  if (lord == nullptr) return;
  // LordJob.Notify_PawnUndowned.
  if (LordToil* toil = lord->cur_lord_toil()) toil->update_all_duties(world, ctx);
}

void lords_notify_building_damaged(World& world, AiContext& ctx, Building& building, const DamageInfo& dinfo) {
  // Building.PreApplyDamage: each lord of the building's faction, in the
  // manager's order. A lord a transition removes shifts the later ones.
  for (std::size_t i = 0; i < ctx.lords.size(); ++i) {
    Lord& lord = *ctx.lords[i];
    if (lord.faction != building.faction) continue;
    TriggerSignal signal;
    signal.type = TriggerSignalType::BuildingDamaged;
    signal.thing = &building;
    signal.dinfo = dinfo;
    lord.check_transition_on_signal(world, ctx, signal);
  }
}

int colony_health_total(World& world, AiContext& ctx) {
  if (static_cast<float>(world.tick()) - ctx.wealth_last_count_tick > kWealthMinCountInterval) {
    // WealthWatcher.ForceRecount, its health part.
    int total = 0;
    const Faction* player = world.player_faction();
    const Map& map = world.map();
    for (const Thing* thing : map.lister_things().things_in_group(ThingRequestGroup::BuildingArtificial)) {
      if (player != nullptr && thing->faction == player->id) total += thing->hit_points;
    }
    if (player != nullptr) {
      for (const Pawn* pawn : map.map_pawns().pawns_in_faction(player->id)) {
        // Pawn.IsQuestLodger is outside a fight.
        if (is_free_colonist(world, *pawn)) {
          total += mathf::round_to_int(health::summary_health_percent(*pawn) * 100.0f);
        }
      }
    }
    ctx.wealth_total_health = total;
    ctx.wealth_last_count_tick = static_cast<float>(world.tick());
  }
  return ctx.wealth_total_health;
}

}  // namespace rwsim
