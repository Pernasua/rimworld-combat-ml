// The ai side of abilities: Ability.GetJob and QueueCastingJob,
// JobDriver_CastAbility and JobDriver_CastAbilityMelee,
// JobGiver_AIFightEnemy.GetAbilityJob, the ability
// givers of the Abilities_Escape and Abilities_Aggressive subtrees, and the
// listener steps of ability activation in ai.

#include "rwsim/ai/abilities.hpp"

#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/cell_finders.hpp"
#include "rwsim/ai/job_drivers.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/mental_state.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {

// ---- Ability.GetJob and QueueCastingJob --------------------------------------

Job ability_job(World& world, AiContext& ctx, const Pawn& pawn, const AbilityState& ability, LocalTarget target,
                LocalTarget destination) {
  const JobDef& def = ability.def->job_def != nullptr ? *ability.def->job_def : job_def(world, "CastAbilityOnThing");
  Job job = make_job(ctx, def);
  job.verb_to_use = combat::ability_verb_ref(pawn, ability);
  job.target_a = target;
  job.target_b = destination;
  job.ability = ability.id;
  return job;
}

combat::CastRefusal queue_casting_job(World& world, AiContext& ctx, Pawn& pawn, int ability_id, LocalTarget target,
                                      LocalTarget destination) {
  const combat::CastRefusal refusal = combat::cast_refusal(world, pawn, ability_id, target, destination);
  if (refusal != combat::CastRefusal::None) return refusal;
  const AbilityState& ability = *combat::find_ability(pawn, ability_id);
  // Command_Ability.ProcessInput casts an ability that needs no target on
  // its caster; Verb_CastAbility.OrderForceTarget passes no destination
  // unless a WithDest comp chose one.
  if (!ability.def->target_required) target = LocalTarget(&pawn);
  if (!combat::needs_destination(ability)) destination = LocalTarget::invalid();
  if (ability.def->verb().non_interrupting_self_cast) {
    throw std::logic_error("ability " + ability.def->def_name + " casts without interrupting (Anomaly), which the sim "
                           "does not model");
  }
  if (combat::jump_ability(ability)) {
    // Verb_CastAbilityJump.OrderForceTarget: JumpUtility.OrderJump, a CastJump
    // job with the ability's verb to the best valid jump target near the
    // cell, taken as an order.
    static_cast<void>(order_force_target(world, ctx, pawn, combat::ability_verb_ref(pawn, ability), target));
    return combat::CastRefusal::None;
  }
  // The confirmation dialog is the player's UI.
  try_take_ordered_job(world, ctx, pawn, ability_job(world, ctx, pawn, ability, target, destination), JobTag::Misc);
  return combat::CastRefusal::None;
}

bool ability_cast_ported(const AbilityDef& def) {
  // ManhunterPulse stays masked out of the policy ability space (keeps
  // covered_abilities and trained action-row indices unchanged).
  if (def.def_name == "ManhunterPulse") return false;
  if (!combat::effects_ported(def)) return false;
  for (const Poly<AbilityCompProperties>& comp : def.comps) {
    const auto* give = comp->as<CompProperties_AbilityGiveMentalState>();
    if (give == nullptr) continue;
    for (const MentalStateDef* state : {give->state_def, give->state_def_for_mechs}) {
      if (state != nullptr && !mental_state_class_registered(state->state_class)) return false;
    }
  }
  return true;
}

// ---- JobDriver_CastAbility ---------------------------------------------------------

void JobDriver_CastAbility::notify_starting() {
  JobDriver::notify_starting();
  if (job().ability >= 0) combat::ability_started_casting(pawn(), job().ability);
}

std::vector<std::unique_ptr<Toil>> JobDriver_CastAbility::make_new_toils() {
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  // FailOn: the ability can no longer cast and is not casting.
  add_fail_condition([this] {
    const AbilityState* ability = combat::find_ability(pawn(), job().ability);
    if (ability == nullptr) throw std::logic_error(describe(pawn()) + " casts an ability it lacks");
    return !combat::can_cast(world(), pawn(), *ability) && !combat::casting(pawn(), *ability);
  });
  // The finish action of a job def that is ability casting starts the
  // cooldown again.
  add_finish_action([this](JobCondition) {
    if (!pawn().ai.cur_job || !pawn().ai.cur_job->def->ability_casting) return;
    AbilityState* ability = combat::find_ability(pawn(), job().ability);
    if (ability == nullptr) return;
    combat::start_cooldown(world(), *ability,
                           ability->def->cooldown_ticks_range.random_in_range(pawn_rand(world(), pawn())));
  });
  std::vector<std::unique_ptr<Toil>> toils;
  auto stop = std::make_unique<Toil>("MakeNewToils");
  stop->init_action = [this] { stop_path(world(), pawn()); };
  stop->default_complete_mode = ToilCompleteMode::Instant;
  toils.push_back(std::move(stop));
  // The progress bar is drawing.
  toils.push_back(toils::cast_verb(*this, TargetIndex::A, TargetIndex::B, false));
  return toils;
}

// ---- JobDriver_CastAbilityMelee ----------------------------------------------------

void JobDriver_CastAbilityMelee::notify_starting() {
  // JobDriver_CastAbility.Notify_Starting (the base, then the ability's
  // Notify_StartedCasting), then Notify_StartedCasting once more.
  JobDriver::notify_starting();
  if (job().ability < 0) return;
  combat::ability_started_casting(pawn(), job().ability);
  combat::ability_started_casting(pawn(), job().ability);
}

std::vector<std::unique_ptr<Toil>> JobDriver_CastAbilityMelee::make_new_toils() {
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  // FailOn: the ability can no longer cast and is not casting.
  add_fail_condition([this] {
    const AbilityState* ability = combat::find_ability(pawn(), job().ability);
    if (ability == nullptr) throw std::logic_error(describe(pawn()) + " casts an ability it lacks");
    return !combat::can_cast(world(), pawn(), *ability) && !combat::casting(pawn(), *ability);
  });
  std::vector<std::unique_ptr<Toil>> toils;
  // The walk to touch target A fails once the verb's ability
  // (Verb_CastAbility.ability, the job's) can no longer apply on it.
  auto go = toils::goto_thing(*this, TargetIndex::A, PathEndMode::Touch);
  go->add_fail_condition([this] {
    const AbilityState* ability = combat::find_ability(pawn(), job().ability);
    if (ability == nullptr) throw std::logic_error(describe(pawn()) + " casts an ability it lacks");
    return !combat::can_apply_on(world(), pawn(), *ability, job().target_a);
  });
  toils.push_back(std::move(go));
  toils.push_back(toils::cast_verb(*this, TargetIndex::A, TargetIndex::B, false));
  return toils;
}

// ---- JobGiver_AIFightEnemy.GetAbilityJob -------------------------------------------

std::optional<Job> get_ability_job(World& world, AiContext& ctx, Pawn& pawn, Thing& enemy_target) {
  // Pawn.abilities exists for every humanlike the sim generates.
  const std::vector<AbilityState*> castable =
      combat::ai_castable_abilities(world, pawn, LocalTarget(&enemy_target), true);
  if (castable.empty()) return std::nullopt;
  const Map& map = *pawn.map;
  if (!gen_grid::walkable_by(pawn.position, map, &pawn) ||
      !map.pawn_destination_reservation_manager().can_reserve(pawn.position, pawn, pawn.drafted)) {
    return std::nullopt;
  }
  for (AbilityState* ability : castable) {
    if (combat::can_hit_target(world, pawn, combat::ability_verb_ref(pawn, *ability), LocalTarget(&enemy_target))) {
      return ability_job(world, ctx, pawn, *ability, LocalTarget(&enemy_target), LocalTarget(&enemy_target));
    }
  }
  for (AbilityState* ability : castable) {
    const LocalTarget target = combat::ai_get_aoe_target(world, pawn, *ability);
    if (target.is_valid()) return ability_job(world, ctx, pawn, *ability, target, target);
  }
  for (AbilityState* ability : castable) {
    if (ability->def->verb().target_params.can_target_self) {
      return ability_job(world, ctx, pawn, *ability, LocalTarget(&pawn), LocalTarget(&pawn));
    }
  }
  return std::nullopt;
}

// ---- The ability givers ------------------------------------------------------------

namespace {

using Table = std::map<std::string, ThinkNodeFactory, std::less<>>;

// RimWorld.JobGiver_AICastAbility: unless the current job casts the
// ability, a castable ability of the def cast at GetTarget's pick.
class JobGiver_AICastAbility : public ThinkNode_JobGiver {
 public:
  const AbilityDef* ability = nullptr;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (pawn.ai.cur_job && pawn.ai.cur_job->ability >= 0) {
      const AbilityState* current = combat::find_ability(pawn, pawn.ai.cur_job->ability);
      if (current != nullptr && current->def == ability) return std::nullopt;
    }
    const AbilityState* own = combat::get_ability(pawn, *ability);
    if (own == nullptr || !combat::can_cast(world, pawn, *own)) return std::nullopt;
    const LocalTarget target = get_target(world, pawn, *own);
    if (!target.is_valid()) return std::nullopt;
    return ability_job(world, ctx, pawn, *own, target, target);
  }

 protected:
  virtual LocalTarget get_target(World& world, Pawn& caster, const AbilityState& ability) const = 0;
};

class JobGiver_AICastAbilityOnSelf final : public JobGiver_AICastAbility {
 protected:
  LocalTarget get_target(World& world, Pawn& caster, const AbilityState& ability) const override {
    const LocalTarget self(&caster);
    return !ability.def->target_required || combat::can_apply_on(world, caster, ability, self) ? self
                                                                                             : LocalTarget::invalid();
  }
};

// RimWorld.JobGiver_AICastAnimalWarcall.GetTarget: with a hostile target
// on the map, a wild animal within 30 cells the ability can apply on,
// weighted by its squared distance to the nearest spawned hostile (1 at 100,
// 0.1 at 400, 0 from 625).
class JobGiver_AICastAnimalWarcall final : public JobGiver_AICastAbility {
 protected:
  LocalTarget get_target(World& world, Pawn& caster, const AbilityState& ability) const override {
    const Map& map = *caster.map;
    const std::vector<Thing*> hostiles = map.attack_targets_cache().get_potential_targets_for(caster);
    if (hostiles.empty()) return LocalTarget::invalid();
    std::vector<Pawn*> candidates;
    for (Pawn* animal : map.map_pawns().all_pawns_spawned()) {
      // Mutants are Anomaly's; no pawn is one.
      if (!race_props(*animal).animal() || animal->faction != kNoFaction) continue;
      const MentalStateDef* state = animal->mental_state_def();
      if (state != nullptr && state->def_name == "BerserkWarcall") continue;
      if (!animal->position.in_hor_dist_of(caster.position, 30.0f)) continue;
      if (!combat::can_apply_on(world, caster, ability, LocalTarget(animal))) continue;
      candidates.push_back(animal);
    }
    static const SimpleCurve kWeightBySquaredDistance(
        std::vector<CurvePoint>{{100.0f, 1.0f}, {400.0f, 0.1f}, {625.0f, 0.0f}});
    Pawn** pick = pawn_rand(world, caster).try_random_element_by_weight(candidates, [&](Pawn* animal) {
      float nearest = 625.0f;
      for (const Thing* hostile : hostiles) {
        if (!hostile->spawned) continue;
        const auto squared = static_cast<float>(hostile->position.distance_to_squared(animal->position));
        if (squared < nearest) nearest = squared;
      }
      return kWeightBySquaredDistance.evaluate(nearest);
    });
    return pick != nullptr ? LocalTarget(*pick) : LocalTarget::invalid();
  }
};

// RimWorld.JobGiver_AIJumpEscapeEnemies (a non-colonist's Longjump, the
// mechanoids' jumps): a castable jump ability cast at the cell
// TryFindRelocatePosition finds away from the hostiles, the target and the
// destination both (Ability.GetJob).
class JobGiver_AIJumpEscapeEnemies final : public ThinkNode_JobGiver {
 public:
  const AbilityDef* ability = nullptr;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const AbilityState* own = combat::get_ability(pawn, *ability);
    if (own == nullptr || !combat::can_cast(world, pawn, *own)) return std::nullopt;
    // TryFindRelocatePosition: the potential targets that are not threat
    // disabled for the pawn, then CellFinderLoose.GetFallbackDest within the
    // verb's EffectiveRange, 5 cells from the threats and the pawn, over 20
    // regions, the jump verb's ValidateTarget as the validator.
    std::vector<Thing*> threats;
    for (Thing* target : pawn.map->attack_targets_cache().get_potential_targets_for(pawn)) {
      if (!threat_disabled(world, *target, &pawn)) threats.push_back(target);
    }
    const int id = own->id;
    const Cell cell = get_fallback_dest(world, pawn, threats, combat::effective_range(world, pawn, *own), 5.0f, 5.0f,
                                        20, [&](Cell c) {
                                          return combat::jump_target_valid(world, pawn,
                                                                           *combat::find_ability(pawn, id), c);
                                        });
    if (!cell.is_valid()) return std::nullopt;
    return ability_job(world, ctx, pawn, *combat::find_ability(pawn, id), LocalTarget(cell), LocalTarget(cell));
  }
};

}  // namespace

void add_ability_job_giver_factories(Table& table) {
  table["JobGiver_AICastAbilityOnSelf"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<JobGiver_AICastAbilityOnSelf>();
    node->ability = f.def<AbilityDef>("ability");
    if (node->ability == nullptr) throw std::invalid_argument("JobGiver_AICastAbilityOnSelf needs an ability");
    return node;
  };
  table["JobGiver_AICastAnimalWarcall"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<JobGiver_AICastAnimalWarcall>();
    node->ability = f.def<AbilityDef>("ability");
    if (node->ability == nullptr) throw std::invalid_argument("JobGiver_AICastAnimalWarcall needs an ability");
    return node;
  };
  table["JobGiver_AIJumpEscapeEnemies"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<JobGiver_AIJumpEscapeEnemies>();
    node->ability = f.def<AbilityDef>("ability");
    if (node->ability == nullptr) throw std::invalid_argument("JobGiver_AIJumpEscapeEnemies needs an ability");
    return node;
  };
}

// ---- Listener steps --------------------------------------------------------------

void ai_on_ability_hostile_activated(World& world, AiContext&, Pawn& caster) {
  // Pawn.mindState is null for a dead pawn; a dead pawn casts nothing.
  caster.ai.mind.last_combatant_tick = world.tick();
}

void ai_on_ability_give_mental_state(World& world, AiContext& ctx, Pawn& target, const MentalStateDef& state,
                                     const AbilityDef& ability, const StatDef* duration_multiplier, Pawn& caster,
                                     bool forced) {
  MentalStateStart start;
  start.forced = forced;
  start.force_wake = true;
  start.other_pawn = &caster;
  start.caused_by_psycast = ability.is_psycast();
  if (!try_start_mental_state(world, ctx, target, state, start)) return;
  if (world.stats == nullptr) throw std::logic_error("ability mental states read stats through World.stats");
  float seconds = world.stats->stat_value_ability(ability, world.pack().get<StatDef>("Ability_Duration"), &caster);
  if (duration_multiplier != nullptr) seconds *= world.stats->stat_value(target, *duration_multiplier, true);
  MentalStateRecord& record = *target.ai.mind.mental_state;
  if (seconds > 0.0f) record.force_recover_after_ticks = ticks::seconds_to_ticks(seconds);
  record.source_faction = caster.faction;
}

void ai_on_ability_force_job(World& world, AiContext& ctx, Pawn& target, const JobDef& job_def, Cell destination,
                             int expiry_interval) {
  Job job = make_job(ctx, job_def, LocalTarget(destination));
  job.expiry_interval = expiry_interval;
  stop_all(world, ctx, target);
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  start_job(world, ctx, target, std::move(job), params);
}

void ai_on_melee_knockdown(World& world, AiContext& ctx, Pawn& pawn, int expiry_interval) {
  // Verb_MeleeAttackCE.ApplyMeleeDamageToTarget: JobMaker.MakeJob(WaitKnockdown)
  // with the expiry, then Pawn_JobTracker.StartJob(job, InterruptForced, null,
  // false, false).
  Job job = make_job(ctx, world.pack().get<JobDef>("WaitKnockdown"));
  job.expiry_interval = expiry_interval;
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  params.cancel_busy_stances = false;
  start_job(world, ctx, pawn, std::move(job), params);
}

}  // namespace rwsim
