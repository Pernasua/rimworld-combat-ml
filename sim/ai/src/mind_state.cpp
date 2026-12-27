#include "rwsim/ai/mind_state.hpp"

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/mental_state.hpp"
#include "rwsim/ai/needs.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_request.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

void mind_state_tick_interval(World& world, AiContext& ctx, Pawn& pawn, int delta) {
  MindState& mind = pawn.ai.mind;
  // CompSentryDrone.CompTickInterval checks for visible intruders once a second.
  if (pawn.def->def_name == "Drone_Sentry" && pawn.spawned &&
      gen::is_hash_interval_tick(world.tick(), pawn.id, 60, delta)) {
    const bool attacking = world.tick() - mind.sentry_last_sensed_tick < 3600;
    if (attacking && mind.any_close_hostiles_recently) mind.sentry_last_sensed_tick = world.tick();
    if (!attacking) {
      for (const Pawn* other : pawn.map->map_pawns().all_pawns_spawned()) {
        if (pawn.position.in_hor_dist_of(other->position, 20.0f) && hostile_to(world, *other, pawn) &&
            gen_sight::line_of_sight(pawn.position, other->position, *pawn.map)) {
          mind.sentry_last_sensed_tick = world.tick();
          end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
          break;
        }
      }
    }
  }
  // wantsToTradeWithColony: trading is out of scope.
  if (mind.melee_threat != nullptr && !combat::melee_threat_still_threat(world, pawn)) mind.melee_threat = nullptr;
  mental_state_handler_tick_interval(world, ctx, pawn, delta);
  // MentalBreaker, MentalFitGenerator and InspirationHandler ticks are
  // deferred. A pawn not laying forgets applyBedThoughtsTick (only a LayDown
  // job sets it, so a vanilla fight never has one to clear).
  if (mind.apply_bed_thoughts_tick != 0 && (static_cast<int>(health::posture(pawn)) & 1) == 0) {
    mind.apply_bed_thoughts_tick = 0;
  }
  if (gen::is_hash_interval_tick(world.tick(), pawn.id, 100, delta)) {
    if (pawn.spawned) {
      const int regions_to_scan = mind.any_close_hostiles_recently ? 24 : 18;
      mind.any_close_hostiles_recently = enemies_are_nearby(world, pawn, regions_to_scan, true);
    } else {
      mind.any_close_hostiles_recently = false;
    }
  }
  // WillJoinColonyIfRescued and the wild man's reach outside are out of
  // scope. Then the terrain's thought (the weather's and the rot stink's
  // have no source in a fight; ai's mood), and the daily interaction count
  // (out of scope).
  mind_state_thoughts_interval(world, pawn, delta);
  if (mind.dropped_weapon != nullptr && !mind.dropped_weapon->spawned) mind.dropped_weapon = nullptr;
  const JobDef* job = cur_job_def(pawn);
  if ((is_fighting(pawn) && job->def_name != "Wait_Combat") || primary(pawn) != nullptr) {
    mind.last_combatant_tick = world.tick();
  }
  if (mind.enemy_target != nullptr) {
    if (Pawn* target = as_pawn(*mind.enemy_target)) target->ai.mind.last_combatant_tick = world.tick();
  }
}

void mind_state_reset(World& world, Pawn& pawn, bool clear_mental_state) {
  MindState& mind = pawn.ai.mind;
  if (clear_mental_state) clear_mental_state_direct(world, pawn);
  mind.active = true;
  mind.last_job_tag = JobTag::Misc;
  mind.can_flee_individual = true;
  mind.exit_map_after_tick = -99999;
  mind.last_disturbance_tick = -99999;
  mind.forced_goto_position = Cell::invalid();
  mind.known_exploder = nullptr;
  mind.melee_threat = nullptr;
  mind.last_melee_threat_harm_tick = -99999;
  mind.last_engage_target_tick = -99999;
  mind.last_attack_target_tick = -99999;
  mind.last_attacked_target = LocalTarget::invalid();
  mind.enemy_target = nullptr;
  mind.duty.reset();
  mind.think_data.clear();
  mind.next_move_order_is_wait = true;
  mind.last_take_combat_enhancing_drug_tick = -99999;
  mind.last_harm_tick = -99999;
  mind.last_ranged_harm_tick = -99999;
  mind.any_close_hostiles_recently = false;
}

void clear_mind(World& world, AiContext& ctx, Pawn& pawn, bool if_laying_keep_laying, bool clear_mental_state) {
  stop_path(world, pawn);
  mind_state_reset(world, pawn, clear_mental_state);
  stop_all(world, ctx, pawn, if_laying_keep_laying);
  // Pawn.VerifyReservations checks the reservation managers' consistency and
  // logs; the sim's reservations are released where they are made.
}

void mind_notify_damage_taken(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo) {
  mental_state_notify_damage_taken(world, ctx, pawn, dinfo);
  if (dinfo.def == nullptr || !health::external_violence_for(*dinfo.def, pawn)) return;
  pawn.ai.mind.last_harm_tick = world.tick();
  if (pawn.def->def_name == "Drone_Sentry") pawn.ai.mind.sentry_last_sensed_tick = world.tick();
  if (pawn.ai.mind.revenant_state == MindState::RevenantState::Sleep) {
    pawn.ai.mind.revenant_state = MindState::RevenantState::Escape;
    end_current_job(world, ctx, pawn, JobCondition::InterruptForced);
  }
  if (dinfo.def->is_ranged) pawn.ai.mind.last_ranged_harm_tick = world.tick();
  // The manhunter and flee reactions of an animal or wild man without a
  // faction are deferred with animals and wild men.
  if (health::posture(pawn) != PawnPosture::Standing) pawn.ai.mind.last_disturbance_tick = world.tick();
}

void mind_notify_engaged_target(const World& world, Pawn& pawn) { pawn.ai.mind.last_engage_target_tick = world.tick(); }

void mind_notify_attacked_target(const World& world, Pawn& pawn, LocalTarget target) {
  pawn.ai.mind.last_attack_target_tick = world.tick();
  pawn.ai.mind.last_attacked_target = target;
}

void mind_notify_dangerous_exploder_about_to_explode(World& world, AiContext& ctx, Pawn& pawn, Thing& exploder) {
  if (race_props(pawn).intelligence >= Intelligence::Humanlike && !pawn.drafted) {
    pawn.ai.mind.known_exploder = &exploder;
    check_for_job_override(world, ctx, pawn);
  }
}

bool mind_is_idle(const Pawn& pawn) {
  if (pawn.downed() || !pawn.spawned) return false;
  return pawn.ai.mind.last_job_tag == JobTag::Idle;
}

bool enemies_are_nearby(const World& world, const Pawn& pawn, int regions_to_scan, bool pass_doors,
                        float max_distance, int max_count) {
  if (!pawn.spawned) return false;
  const Map& map = *pawn.map;
  const TraverseParms parms =
      pass_doors ? TraverseParms::for_mode(TraverseMode::PassDoors) : TraverseParms::for_pawn(world, pawn);
  int count = 0;
  breadth_first_traverse(
      pawn.position, map, [&](const Region&, const Region& to) { return to.allows(parms, false); },
      [&](Region& region) {
        for (Thing* thing : region.lister_things().things_in_group(ThingRequestGroup::AttackTarget)) {
          const Pawn* other = as_pawn(*thing);
          if ((max_distance <= 0.0f || thing->position.in_hor_dist_of(pawn.position, max_distance)) &&
              hostile_to(world, *thing, pawn) && (other == nullptr || !is_psychologically_invisible(world, *other))) {
            ++count;
          }
        }
        return count >= max_count;
      },
      regions_to_scan);
  return count >= max_count;
}

bool should_flee_from(const World& world, const Thing& thing, const Pawn& pawn, bool check_distance, bool check_los) {
  if (&thing == &pawn || (check_distance && !thing.position.in_hor_dist_of(pawn.position, 8.0f))) return false;
  if (thing.def->always_flee) return true;
  if (!hostile_to(world, thing, pawn)) return false;
  if (!is_attack_target(thing) || threat_disabled(world, thing, &pawn) || !is_attack_target_searcher(thing) ||
      (check_los && !gen_sight::line_of_sight(pawn.position, thing.position, *pawn.map))) {
    return false;
  }
  return true;
}

bool should_start_fleeing(const World& world, const Pawn& pawn) {
  const Map& map = *pawn.map;
  for (const Thing* thing : map.lister_things().things_in_group(ThingRequestGroup::AlwaysFlee)) {
    if (should_flee_from(world, *thing, pawn, true, false)) return true;
  }
  Region* region = get_region(pawn);
  if (region == nullptr) return false;
  bool found = false;
  breadth_first_traverse(
      *region, [](const Region&, const Region& to) { return to.door == nullptr || to.door->door->open; },
      [&](Region& reg) {
        for (const Thing* thing : reg.lister_things().things_in_group(ThingRequestGroup::AttackTarget)) {
          if (should_flee_from(world, *thing, pawn, true, true)) {
            found = true;
            break;
          }
        }
        return found;
      },
      9);
  return found;
}

}  // namespace rwsim
