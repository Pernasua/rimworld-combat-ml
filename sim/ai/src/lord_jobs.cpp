// The modelled lord jobs, lord toils, triggers, trigger filters and
// transition actions (lord_jobs.hpp).

#include "rwsim/ai/lord_jobs.hpp"

#include <stdexcept>
#include <utility>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/mental_state.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

const DutyDef& duty_def(const World& world, std::string_view name) { return world.pack().get<DutyDef>(name); }

[[noreturn]] void throw_deferred(const std::string& rule) {
  throw std::invalid_argument("LordJob_AssaultColony: " + rule + " is deferred");
}

FactionId faction_id_of(const Faction* faction) { return faction == nullptr ? kNoFaction : faction->id; }

}  // namespace

// ---- LordJob_AssaultColony ----------------------------------------------------

LordJob_AssaultColony::LordJob_AssaultColony(const Faction* assaulter_faction, bool can_kidnap,
                                             bool can_timeout_or_flee, bool sappers, bool use_avoid_grid_smart,
                                             bool can_steal, bool breachers, bool can_pick_up_opportunistic_weapons)
    : assaulter_faction_(faction_id_of(assaulter_faction)),
      can_kidnap_(can_kidnap),
      can_timeout_or_flee_(can_timeout_or_flee),
      sappers_(sappers),
      use_avoid_grid_smart_(use_avoid_grid_smart),
      can_steal_(can_steal),
      breachers_(breachers),
      can_pick_up_opportunistic_weapons_(can_pick_up_opportunistic_weapons) {}

void LordJob_AssaultColony::require_supported(const World& world) const {
  const Faction* faction = world.find_faction(assaulter_faction_);
  const bool humanlike = faction != nullptr && faction->def->humanlike_faction;
  if (sappers_) throw_deferred("the sapper branch (LordToil_AssaultColonySappers, Trigger_NoFightingSappers)");
  if (breachers_) throw_deferred("the breacher branch (LordToil_AssaultColonyBreaching)");
  if (humanlike && can_kidnap_) throw_deferred("the kidnap branch (LordJob_Kidnap, Trigger_KidnapVictimPresent)");
  if (humanlike && can_steal_) throw_deferred("the steal branch (LordJob_Steal, Trigger_HighValueThingsAround)");
}

StateGraph LordJob_AssaultColony::create_graph(World& world, AiContext&, SeededRand& rand) {
  require_supported(world);
  const Faction* faction = world.find_faction(assaulter_faction_);
  const bool humanlike = faction != nullptr && faction->def->humanlike_faction;
  StateGraph graph;
  // The sapper and breacher toils, which join the assault toil as sources,
  // are deferred, so the list of extra sources is empty.
  auto* assault = graph.add_toil<LordToil_AssaultColony>(false, can_pick_up_opportunistic_weapons_);
  if (use_avoid_grid_smart_) assault->use_avoid_grid = true;
  auto* exit = graph.add_toil<LordToil_ExitMap>(LocomotionUrgency::Jog, false, true);
  exit->use_avoid_grid = true;
  if (humanlike) {
    if (can_timeout_or_flee_) {
      auto give_up = std::make_unique<Transition>(assault, exit);
      give_up->add_trigger(std::make_unique<Trigger_TicksPassed>(
              rand.range_inclusive(kAssaultTimeBeforeGiveUp.min, kAssaultTimeBeforeGiveUp.max)))
          .with_filter(std::make_unique<TriggerFilter_MapExitable>());
      give_up->add_pre_action(std::make_unique<TransitionAction_Message>());
      graph.add_transition(std::move(give_up));
      auto satisfied = std::make_unique<Transition>(assault, exit);
      // new FloatRange(0.25f, 0.35f).RandomInRange.
      satisfied->add_trigger(std::make_unique<Trigger_FractionColonyDamageTaken>(rand.range(0.25f, 0.35f), 900.0f))
          .with_filter(std::make_unique<TriggerFilter_MapExitable>());
      satisfied->add_pre_action(std::make_unique<TransitionAction_Message>());
      graph.add_transition(std::move(satisfied));
    }
  }
  if (faction != nullptr && faction->def->def_name == "Mechanoid") {
    auto moving_on = std::make_unique<Transition>(assault, exit);
    moving_on->add_trigger(std::make_unique<Trigger_GameEnding>());
    moving_on->add_pre_action(std::make_unique<TransitionAction_Message>());
    graph.add_transition(std::move(moving_on));
  }
  if (faction != nullptr) {
    auto leaving = std::make_unique<Transition>(assault, exit);
    leaving->add_trigger(std::make_unique<Trigger_BecameNonHostileToPlayer>());
    leaving->add_pre_action(std::make_unique<TransitionAction_Message>());
    graph.add_transition(std::move(leaving));
  }
  return graph;
}

// ---- LordJob_StageThenAttack ------------------------------------------------------

LordJob_StageThenAttack::LordJob_StageThenAttack(const Faction& faction, Cell stage_loc, int raid_seed,
                                                 bool can_timeout_flee, bool can_kidnap, bool can_steal,
                                                 std::optional<IntRange> delay)
    : faction_(faction.id),
      stage_loc_(stage_loc),
      raid_seed_(raid_seed),
      can_timeout_flee_(can_timeout_flee),
      can_kidnap_(can_kidnap),
      can_steal_(can_steal),
      delay_(delay.value_or(IntRange(5000, 15000))) {}

int LordJob_StageThenAttack::tick_limit() const {
  // Rand.RangeSeeded(min, max, raidSeed): Rand.Range(int, int) after a reseed.
  SeededRand seeded(raid_seed_);
  return seeded.range(delay_.min, delay_.max);
}

void LordJob_StageThenAttack::require_supported(const World& world) const {
  LordJob_AssaultColony(world.find_faction(faction_), can_kidnap_, can_timeout_flee_, false, false, can_steal_)
      .require_supported(world);
}

StateGraph LordJob_StageThenAttack::create_graph(World& world, AiContext& ctx, SeededRand& rand) {
  StateGraph graph;
  auto* stage = graph.add_toil<LordToil_Stage>(stage_loc_);
  graph.set_starting_toil(stage);
  const Faction* faction = world.find_faction(faction_);
  LordJob_AssaultColony assault_job(faction, can_kidnap_, can_timeout_flee_, false, false, can_steal_);
  LordToil* assault = graph.attach_subgraph(assault_job.create_graph(world, ctx, rand));
  auto attack = std::make_unique<Transition>(stage, assault);
  attack->add_trigger(std::make_unique<Trigger_TicksPassed>(tick_limit()));
  attack->add_trigger(std::make_unique<Trigger_FractionPawnsLost>(0.3f));
  attack->add_pre_action(std::make_unique<TransitionAction_Message>());
  attack->add_post_action(std::make_unique<TransitionAction_WakeAll>());
  graph.add_transition(std::move(attack));
  for (const std::unique_ptr<Transition>& transition : graph.transitions) {
    const bool non_hostile = std::ranges::any_of(transition->triggers, [](const std::unique_ptr<Trigger>& trigger) {
      return dynamic_cast<const Trigger_BecameNonHostileToPlayer*>(trigger.get()) != nullptr;
    });
    if (non_hostile) {
      transition->add_source(stage);
      break;
    }
  }
  return graph;
}

// ---- LordJob_DefendPoint and LordJob_ExitMapBest --------------------------------------

// isCaravanSendable only lets the player form a caravan from the lord.
LordJob_DefendPoint::LordJob_DefendPoint(Cell point, std::optional<float> wander_radius,
                                         std::optional<float> defend_radius, bool is_caravan_sendable,
                                         bool add_flee_toil)
    : point_(point), wander_radius_(wander_radius), defend_radius_(defend_radius), add_flee_toil_(add_flee_toil) {}

StateGraph LordJob_DefendPoint::create_graph(World&, AiContext&, SeededRand&) {
  StateGraph graph;
  graph.add_toil<LordToil_DefendPoint>(point_, defend_radius_, wander_radius_);
  return graph;
}

LordJob_ExitMapBest::LordJob_ExitMapBest(LocomotionUrgency locomotion, bool can_dig, bool can_defend_self)
    : locomotion_(locomotion), can_dig_(can_dig), can_defend_self_(can_defend_self) {}

void LordJob_ExitMapBest::require_supported(const World&) const {
  if (can_dig_) throw std::invalid_argument("LordJob_ExitMapBest: canDig (DigUtility) is deferred");
}

StateGraph LordJob_ExitMapBest::create_graph(World&, AiContext&, SeededRand&) {
  StateGraph graph;
  auto* exit = graph.add_toil<LordToil_ExitMap>(locomotion_, can_dig_);
  exit->use_avoid_grid = true;
  if (can_defend_self_) {
    auto* fighting = graph.add_toil<LordToil_ExitMapFighting>(LocomotionUrgency::Jog, can_dig_);
    auto harmed = std::make_unique<Transition>(exit, fighting);
    harmed->add_trigger(std::make_unique<Trigger_PawnHarmed>());
    harmed->add_post_action(std::make_unique<TransitionAction_WakeAll>());
    harmed->add_post_action(std::make_unique<TransitionAction_EndAllJobs>());
    graph.add_transition(std::move(harmed));
  }
  return graph;
}

namespace {

class LordToil_ManClosestTurrets final : public LordToil {
 public:
  std::string_view class_name() const override { return "LordToil_ManClosestTurrets"; }
  void update_all_duties(World& world, AiContext&) override {
    const DutyDef& def = duty_def(world, "ManClosestTurret");
    for (Pawn* pawn : lord->owned_pawns) {
      Duty duty;
      duty.def = &def;
      duty.focus = LocalTarget(pawn->position);
      pawn->ai.mind.duty = std::move(duty);
    }
  }
};

}  // namespace

StateGraph LordJob_ManTurrets::create_graph(World&, AiContext&, SeededRand&) {
  StateGraph graph;
  graph.add_toil<LordToil_ManClosestTurrets>();
  return graph;
}

// ---- Lord toils --------------------------------------------------------------

// Scenario assault squads can contain different kinds. Use the actual entity
// assault duty for each pawn, while the squad retains one shared lord.
static std::string_view assault_duty(const Pawn& pawn) {
  if (is_shambler(pawn)) return "ShamblerSwarm";
  const auto* main = race_props(pawn).think_tree_main;
  if (!main) return "AssaultColony";
  const auto& tree = main->def_name;
  if (tree == "Gorehulk") return "GorehulkAssault";
  if (tree == "Devourer") return "DevourerAssault";
  if (tree == "Fleshbeast") return "FleshbeastAssault";
  if (tree == "Sightstealer") return "SightstealerAssault";
  if (tree == "Chimera") return "ChimeraAttack";
  return "AssaultColony";
}

void LordToil_AssaultColony::update_all_duties(World& world, AiContext& ctx) {
  for (std::size_t i = 0; i < lord->owned_pawns.size(); ++i) {
    Pawn& pawn = *lord->owned_pawns[i];
    const DutyDef& assault = duty_def(world, assault_duty(pawn));
    if (pawn.ai.mind.duty.has_value() && pawn.ai.mind.duty->def == &assault) continue;
    Duty duty;
    duty.def = &assault;
    duty.attack_downed_if_starving = attack_downed_if_starving_;
    duty.pickup_opportunistic_weapon = can_pick_up_opportunistic_weapons_;
    pawn.ai.mind.duty = std::move(duty);
    // CompCanBeDormant.WakeUp: humanlikes have no dormancy comp.
    end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
  }
}

void LordToil_ExitMap::update_all_duties(World& world, AiContext& ctx) {
  const DutyDef& def = duty_def(world, exit_duty());
  for (std::size_t i = 0; i < lord->owned_pawns.size(); ++i) {
    Pawn& pawn = *lord->owned_pawns[i];
    Duty duty;
    duty.def = &def;
    duty.locomotion = locomotion_;
    duty.can_dig = can_dig_;
    pawn.ai.mind.duty = std::move(duty);
    if (interrupt_current_job_ && pawn.ai.cur_job.has_value()) {
      end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
    }
  }
}

void LordToil_Stage::update_all_duties(World& world, AiContext&) {
  const DutyDef& defend = duty_def(world, "Defend");
  for (Pawn* pawn : lord->owned_pawns) {
    Duty duty;
    duty.def = &defend;
    duty.focus = LocalTarget(staging_point_);
    duty.radius = 28.0f;
    pawn->ai.mind.duty = std::move(duty);
  }
}

void LordToil_DefendPoint::update_all_duties(World& world, AiContext&) {
  const DutyDef& defend = duty_def(world, "Defend");
  for (Pawn* pawn : lord->owned_pawns) {
    Duty duty;
    duty.def = &defend;
    duty.focus = LocalTarget(defend_point_);
    duty.focus_second = LocalTarget(defend_point_);
    const float kind_radius = kind_def_of(*pawn).defend_point_radius;
    duty.radius = kind_radius >= 0.0f ? kind_radius : defend_radius_;
    duty.wander_radius = wander_radius_;
    pawn->ai.mind.duty = std::move(duty);
  }
}

namespace {

// LordToil_PanicFlee.HasFleeingDuty.
bool has_fleeing_duty(const Pawn& pawn) {
  if (!pawn.ai.mind.duty.has_value()) return false;
  const std::string& name = pawn.ai.mind.duty->def->def_name;
  return name == "ExitMapRandom" || name == "Steal" || name == "Kidnap";
}

}  // namespace

void LordToil_PanicFlee::init(World& world, AiContext& ctx) {
  for (std::size_t i = 0; i < lord->owned_pawns.size(); ++i) {
    Pawn& pawn = *lord->owned_pawns[i];
    if (!in_aggro_mental_state(pawn) &&
        (!has_fleeing_duty(pawn) || pawn.ai.mind.duty->def->def_name == "ExitMapRandom")) {
      try_start_mental_state(world, ctx, pawn, mental_state_def(world, "PanicFlee"));
    }
  }
}

void LordToil_PanicFlee::update_all_duties(World& world, AiContext&) {
  const DutyDef& exit = duty_def(world, "ExitMapRandom");
  for (Pawn* pawn : lord->owned_pawns) {
    if (has_fleeing_duty(*pawn)) continue;
    Duty duty;
    duty.def = &exit;
    pawn->ai.mind.duty = std::move(duty);
  }
}

// ---- Triggers -------------------------------------------------------------------

bool Trigger_TicksPassed::activate_on(World&, AiContext&, Lord&, const TriggerSignal& signal) {
  if (signal.type != TriggerSignalType::Tick) return false;
  ++ticks_passed_;
  return ticks_passed_ > duration_;
}

void Trigger_TicksPassed::source_toil_became_active(World&, const Transition& transition, const LordToil* previous) {
  if (!transition.has_source(previous)) ticks_passed_ = 0;
}

bool Trigger_FractionPawnsLost::activate_on(World&, AiContext&, Lord& lord, const TriggerSignal& signal) {
  if (signal.type != TriggerSignalType::PawnLost) return false;
  return static_cast<float>(lord.num_pawns_lost_violently) >= static_cast<float>(lord.num_pawns_ever_gained) * fraction_;
}

float Trigger_FractionColonyDamageTaken::damage_needed(const Lord& lord) const {
  return std::max(static_cast<float>(lord.initial_colony_health_total) * desired_colony_damage_fraction_, min_damage_);
}

bool Trigger_FractionColonyDamageTaken::activate_on(World& world, AiContext&, Lord& lord, const TriggerSignal& signal) {
  if (signal.type != TriggerSignalType::Tick) return false;
  return world.damage_taken_ever() > start_colony_damage_ + damage_needed(lord);
}

void Trigger_FractionColonyDamageTaken::source_toil_became_active(World& world, const Transition& transition,
                                                                  const LordToil* previous) {
  // DamageWatcher.DamageTakenEver of the transition's map, the fight's.
  if (!transition.has_source(previous)) start_colony_damage_ = world.damage_taken_ever();
}

bool Trigger_BecameNonHostileToPlayer::activate_on(World& world, AiContext&, Lord& lord, const TriggerSignal& signal) {
  if (signal.type != TriggerSignalType::FactionRelationsChanged) return false;
  if (signal.previous_relation_kind != FactionRelationKind::Hostile || lord.faction == kNoFaction) return false;
  return !hostile_to(world.find_faction(lord.faction), world.player_faction());
}

bool Trigger_GameEnding::activate_on(World& world, AiContext&, Lord& lord, const TriggerSignal& signal) {
  if (signal.type != TriggerSignalType::Tick) return false;
  if (require_active_pawns_ && !lord.any_active_pawn()) return false;
  // Find.GameEnder.gameEnding: the sim has no game ender, so it never holds
  // and the start tick stays unset.
  game_ending_since_tick_ = -1;
  return game_ending_since_tick_ > 0 && world.tick() - game_ending_since_tick_ > trigger_after_ticks_;
}

Trigger_PawnHarmed::Trigger_PawnHarmed(float chance, bool require_instigator_with_faction,
                                       const Faction* require_instigator_with_specific_faction,
                                       const DutyDef* skip_duty, std::optional<int> min_ticks)
    : chance_(chance),
      require_instigator_with_faction_(require_instigator_with_faction),
      require_instigator_with_specific_faction_(faction_id_of(require_instigator_with_specific_faction)),
      skip_duty_(skip_duty),
      min_ticks_(min_ticks) {}

void Trigger_PawnHarmed::source_toil_became_active(World& world, const Transition&, const LordToil*) {
  if (min_ticks_.has_value()) min_tick_ = world.tick() + *min_ticks_;
}

bool Trigger_PawnHarmed::signal_is_harm(const TriggerSignal& signal) {
  if (signal.type == TriggerSignalType::PawnDamaged) {
    const Pawn* pawn = signal.pawn();
    return signal.dinfo.def != nullptr && pawn != nullptr && health::external_violence_for(*signal.dinfo.def, *pawn);
  }
  if (signal.type == TriggerSignalType::PawnLost) {
    return signal.condition == PawnLostCondition::MadePrisoner || signal.condition == PawnLostCondition::Incapped ||
           signal.condition == PawnLostCondition::Killed;
  }
  return signal.type == TriggerSignalType::PawnArrestAttempted;
}

bool Trigger_PawnHarmed::activate_on(World& world, AiContext& ctx, Lord& lord, const TriggerSignal& signal) {
  if (!signal_is_harm(signal)) return false;
  const Thing* instigator = signal.dinfo.instigator;
  if (require_instigator_with_faction_ && (instigator == nullptr || instigator->faction == kNoFaction)) return false;
  if (require_instigator_with_specific_faction_ != kNoFaction &&
      (instigator == nullptr || instigator->faction != require_instigator_with_specific_faction_)) {
    return false;
  }
  if (const Pawn* target = signal.dinfo.intended_target != nullptr ? as_pawn(*signal.dinfo.intended_target) : nullptr) {
    const DutyDef* duty = target->ai.mind.duty.has_value() ? target->ai.mind.duty->def : nullptr;
    if (duty == skip_duty_) return false;
  }
  if (min_tick_.has_value() && world.tick() < *min_tick_) return false;
  return lord_rand(world, ctx, lord).value() < chance_;
}

bool TriggerFilter_MapExitable::allow_activation(World&, AiContext&, Lord&, const TriggerSignal&) const { return true; }

// ---- Transition actions ----------------------------------------------------------

void TransitionAction_WakeAll::do_action(World& world, AiContext& ctx, Transition& transition) {
  Lord& lord = *transition.target->lord;
  for (std::size_t i = 0; i < lord.owned_pawns.size(); ++i) {
    Pawn& pawn = *lord.owned_pawns[i];
    // RestUtility.WakeUp: a pawn laying, or on a LayDown job (Combat
    // Extended's ShellShock), stops it; the hibernation tick is a
    // mechanoid's.
    const bool laying = (static_cast<std::uint8_t>(health::posture(pawn)) & 1) != 0;
    const JobDef* def = cur_job_def(pawn);
    if (pawn.ai.cur_job.has_value() && (laying || (def != nullptr && def->def_name == "LayDown")) && !pawn.downed()) {
      end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
    }
  }
}

void TransitionAction_EndAllJobs::do_action(World& world, AiContext& ctx, Transition& transition) {
  Lord& lord = *transition.target->lord;
  for (std::size_t i = 0; i < lord.owned_pawns.size(); ++i) {
    Pawn& pawn = *lord.owned_pawns[i];
    if (pawn.ai.cur_job.has_value()) end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
  }
}

}  // namespace rwsim
