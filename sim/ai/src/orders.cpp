#include "rwsim/ai/orders.hpp"

#include <stdexcept>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/power_net.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// PawnUtility.DutyLocation (roping is out of scope).
Cell duty_location(const Pawn& pawn) {
  const std::optional<Duty>& duty = pawn.ai.mind.duty;
  if (duty.has_value() && duty->focus.is_valid()) return duty->focus.cell_of();
  return pawn.position;
}

// RCellFinder.IsGoodDestinationFor with careAboutDanger false.
bool is_good_destination_for(const World& world, Cell cell, const Pawn& pawn) {
  const Map& map = *pawn.map;
  if (!gen_grid::standable(cell, map)) {
    // IsGoodDestination: not standable is not a good destination, whatever
    // the door test below would say.
    return false;
  }
  if (!gen_grid::walkable_by(cell, map, &pawn)) return false;
  return !cell_is_forbidden(world, cell, pawn);
}

// Pawn_EquipmentTracker.PrimaryEq.PrimaryVerb: the primary weapon's first
// verb whose properties are primary.
std::optional<combat::VerbInfo> primary_equipment_verb(World& world, Pawn& pawn, LocalTarget target) {
  const Thing* weapon = primary(pawn);
  if (weapon == nullptr) return std::nullopt;
  for (const VerbRef ref : combat::available_verbs(world, pawn)) {
    if (ref.owner != weapon->id || ref.source != VerbSource::Equipment) continue;
    std::optional<combat::VerbInfo> info = combat::verb_info(world, pawn, ref, target);
    if (info && info->properties->is_primary) return info;
  }
  throw std::logic_error(describe(*weapon) + " has no primary verb");
}

}  // namespace

bool cell_is_forbidden(const World&, Cell cell, const Pawn& pawn) {
  if (!cares_about_forbidden(pawn)) return false;
  // InAllowedArea: area restrictions are player settings, out of scope.
  if (pawn.ai.mind.max_dist_to_squad_flag > 0.0f &&
      !cell.in_hor_dist_of(duty_location(pawn), pawn.ai.mind.max_dist_to_squad_flag)) {
    return true;
  }
  return false;
}

Cell standable_cell_near(const World& world, Cell root, float radius, const std::function<bool(Cell)>& validator) {
  const Map& map = world.map();
  const int count = gen_radial::num_cells_in_radius(radius);
  const auto& pattern = gen_radial::radial_pattern();
  for (int i = 0; i < count; ++i) {
    const Cell cell = pattern[static_cast<std::size_t>(i)] + root;
    if ((!validator || validator(cell)) && gen_grid::standable(cell, map)) return cell;
  }
  return Cell::invalid();
}

Cell best_ordered_goto_dest_near(const World& world, Cell root, const Pawn& searcher,
                                 const std::function<bool(Cell)>& validator, bool reachable) {
  const Map& map = *searcher.map;
  const Faction* player = world.player_faction();
  const FactionId player_id = player != nullptr ? player->id : kNoFaction;
  const auto good_dest = [&](Cell cell) {
    if (!cell.in_bounds(map.size())) return false;
    if (!is_good_destination_for(world, cell, searcher)) return false;
    if (validator && !validator(cell)) return false;
    if (!map.pawn_destination_reservation_manager().can_reserve(cell, searcher, true)) return false;
    if (reachable && !pawn_can_reach(searcher, LocalTarget(cell), PathEndMode::OnCell, Danger::Deadly)) return false;
    for (const Thing* thing : gen_grid::get_thing_list(cell, map)) {
      const Pawn* other = as_pawn(*thing);
      if (other == nullptr || other == &searcher || !humanlike(*other)) continue;
      if ((searcher.faction == player_id && other->faction == searcher.faction) ||
          (searcher.faction != player_id && other->faction != player_id)) {
        return false;
      }
    }
    return true;
  };
  if (good_dest(root)) return root;
  const auto& pattern = gen_radial::radial_pattern();
  const int cells_in_radius = gen_radial::num_cells_in_radius(30.0f);
  Cell result;
  float best = -1000.0f;
  bool found = false;
  int index = 1;
  while (true) {
    const Cell cell = root + pattern[static_cast<std::size_t>(index)];
    if (good_dest(cell)) {
      const float score = total_surrounding_cover_score(cell, map);
      if (score > best) {
        best = score;
        result = cell;
        found = true;
      }
    }
    if (index >= 8 && found) break;
    ++index;
    if (index >= cells_in_radius) return searcher.position;
  }
  return result;
}

bool pawn_can_goto(const Pawn& pawn, Cell goto_cell) {
  // Colony mechs' command range is deferred with mechanitors.
  return pawn_can_reach(pawn, LocalTarget(goto_cell), PathEndMode::OnCell, Danger::Deadly);
}

bool pawn_goto_action(World& world, AiContext& ctx, Pawn& pawn, Cell clicked, Cell goto_cell) {
  const JobDef* current = cur_job_def(pawn);
  if (pawn.position == goto_cell) {
    if (current != nullptr && current->def_name == "Goto") end_current_job(world, ctx, pawn, JobCondition::Succeeded);
    return true;
  }
  if (current != nullptr && current->def_name == "Goto" && pawn.ai.cur_job->target_a.cell_of() == goto_cell) return true;
  Job job = make_job(ctx, job_def(world, "Goto"), LocalTarget(goto_cell));
  if (is_exit_cell(world, clicked)) job.exit_map_on_arrival = true;
  return try_take_ordered_job(world, ctx, pawn, std::move(job), JobTag::Misc);
}

bool order_goto(World& world, AiContext& ctx, Pawn& pawn, Cell clicked) {
  if (!pawn.spawned || !pawn.drafted || !is_colonist_player_controlled(world, pawn)) return false;
  const Cell standable = standable_cell_near(world, clicked, 2.9f);
  if (!standable.is_valid() || standable == pawn.position) return false;
  if (!pawn_can_goto(pawn, standable)) return false;
  return pawn_goto_action(world, ctx, pawn, clicked, best_ordered_goto_dest_near(world, standable, pawn));
}

std::optional<Job> force_target_job(World& world, AiContext& ctx, Pawn& pawn, VerbRef verb, LocalTarget target) {
  if (target.has_thing() && is_untargetable_power_infrastructure(*target.thing->def)) return std::nullopt;
  const std::optional<combat::VerbInfo> info = combat::verb_info(world, pawn, verb, target);
  if (!info) throw std::invalid_argument("Verb.OrderForceTarget with a verb the pawn does not have");
  const VerbProperties& props = *info->properties;
  if (props.verb_class == "Verb_Jump" || props.verb_class == "Verb_CastAbilityJump") {
    // Verb_Jump.OrderForceTarget and Verb_CastAbilityJump.OrderForceTarget,
    // JumpUtility.OrderJump: CastJump to the best ordered destination near the
    // target's cell among the valid jump targets in range and sight of the
    // pawn's cell, reachable or not. The job names the verb, not the ability.
    const float range = info->effective_range;
    const Cell dest = best_ordered_goto_dest_near(
        world, target.cell_of(), pawn,
        [&](Cell c) {
          return combat::valid_jump_target(world, &pawn, c) &&
                 combat::jump_can_hit_target_from(world, pawn, pawn.position, LocalTarget(c), range);
        },
        false);
    Job job = make_job(ctx, job_def(world, "CastJump"), LocalTarget(dest));
    job.verb_to_use = verb;
    return job;
  }
  if (props.verb_class == "Verb_LaunchProjectileStatic" || props.verb_class == "Verb_LaunchProjectileStaticOneUse" ||
      props.verb_class == "Verb_LaunchProjectileStaticPsychic" ||
      props.verb_class == "Verb_LaunchProjectileStaticCE" || props.verb_class == "Verb_ShootCEOneUseStatic") {
    // Verb_LaunchProjectileStatic.OrderForceTarget (UseVerbOnThingStatic) and
    // the OneUse override (UseVerbOnThingStaticReserve), as Combat Extended's
    // Verb_LaunchProjectileStaticCE and Verb_ShootCEOneUseStatic override it.
    const bool one_use =
        props.verb_class == "Verb_LaunchProjectileStaticOneUse" || props.verb_class == "Verb_ShootCEOneUseStatic";
    Job job = make_job(ctx, job_def(world, one_use ? "UseVerbOnThingStaticReserve" : "UseVerbOnThingStatic"), target);
    job.verb_to_use = verb;
    return job;
  }
  if (props.is_melee_attack()) {
    Job job = make_job(ctx, job_def(world, "AttackMelee"), target);
    job.player_forced = true;
    if (target.thing != nullptr) {
      if (const Pawn* victim = as_pawn(*target.thing)) job.kill_incapped_target = victim->downed();
    }
    return job;
  }
  const float min_range = info->effective_min_range;
  if (static_cast<float>(pawn.position.distance_to_squared(target.cell_of())) < min_range * min_range &&
      pawn.position.adjacent_to_8way_or_inside(target.cell_of())) {
    // MessageCantShootInMelee.
    return std::nullopt;
  }
  if (!props.ai_is_weapon) {
    throw std::invalid_argument("Verb.OrderForceTarget with a verb that is not a weapon (UseVerbOnThing) is deferred");
  }
  Job job = make_job(ctx, job_def(world, "AttackStatic"), target);
  job.verb_to_use = verb;
  job.end_if_cant_shoot_in_melee = true;
  return job;
}

bool order_force_target(World& world, AiContext& ctx, Pawn& pawn, VerbRef verb, LocalTarget target) {
  std::optional<Job> job = force_target_job(world, ctx, pawn, verb, target);
  if (!job) return false;
  return try_take_ordered_job(world, ctx, pawn, std::move(*job), JobTag::Misc);
}

bool order_attack(World& world, AiContext& ctx, Pawn& pawn, Thing& target) {
  if (is_untargetable_power_infrastructure(*target.def)) return false;
  const LocalTarget local(&target);
  const std::optional<combat::VerbInfo> primary_verb = primary_equipment_verb(world, pawn, local);
  const bool ranged = primary_verb.has_value() && !primary_verb->properties->is_melee_attack();
  if (!pawn.drafted) return false;
  if (!is_colonist_player_controlled(world, pawn)) return false;
  if (ranged) {
    // FloatMenuUtility.GetRangedAttackAction.
    if (!combat::can_hit_target(world, pawn, primary_verb->ref, local)) return false;
    if (work_tag_is_disabled(pawn, WorkTags::Violent)) return false;
    if (&pawn == &target) return false;
    // InSameExtraFaction (the home and mini factions of slaves and quest
    // lodgers) and the ideoligion's animal rules are outside a fight.
    Job job = make_job(ctx, job_def(world, "AttackStatic"), local);
    return try_take_ordered_job(world, ctx, pawn, std::move(job), JobTag::Misc);
  }
  // FloatMenuUtility.GetMeleeAttackAction.
  if (!pawn_can_reach(pawn, local, PathEndMode::Touch, Danger::Deadly)) return false;
  if (work_tag_is_disabled(pawn, WorkTags::Violent)) return false;
  if (!combat::try_get_melee_verb(world, pawn, &target)) return false;
  if (&pawn == &target) return false;
  Job job = make_job(ctx, job_def(world, "AttackMelee"), local);
  if (const Pawn* victim = as_pawn(target)) job.kill_incapped_target = victim->downed();
  return try_take_ordered_job(world, ctx, pawn, std::move(job), JobTag::Misc);
}

}  // namespace rwsim
