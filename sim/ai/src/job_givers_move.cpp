// The moving job givers: the JobGiver_ExitMap family (ExitMapBest,
// ExitMapPanic, ExitMapRandom), the JobGiver_Wander family (WanderAnywhere,
// WanderNearDutyLocation, WanderNearFallbackLocation, RunRandom),
// FleePotentialExplosion, FleeDanger (with FleeUtility), and the burning
// pawn's ExtinguishSelf and JumpInWater.

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/cell_finders.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/mind_state.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/region_traverser.hpp"
#include "rwsim/world/vacuum_grid.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {

namespace {

using Table = std::map<std::string, ThinkNodeFactory, std::less<>>;

void take_report_text(ThinkNodeFields& fields) {
  static_cast<void>(fields.string("reportStringOverride"));
  static_cast<void>(fields.string("crawlingReportStringOverride"));
}

// PawnUtility.ResolveLocomotion with a third priority.
LocomotionUrgency resolve_locomotion(const Pawn& pawn, LocomotionUrgency second, LocomotionUrgency third) {
  LocomotionUrgency urgency = second;
  if (!pawn.dead() && pawn.ai.mind.duty.has_value() && pawn.ai.mind.duty->locomotion != LocomotionUrgency::None) {
    urgency = pawn.ai.mind.duty->locomotion;
  }
  return urgency != LocomotionUrgency::None ? urgency : third;
}

// PawnUtility.ResolveMaxDanger.
Danger resolve_max_danger(const Pawn& pawn, Danger second) {
  if (!pawn.dead() && pawn.ai.mind.duty.has_value() && pawn.ai.mind.duty->max_danger != Danger::Unspecified) {
    return pawn.ai.mind.duty->max_danger;
  }
  return second;
}

// PawnUtility.PlayerForcedJobNowOrSoon: the current job's playerForced, else
// the first queued job's (a queued null job's raises the game's
// NullReferenceException).
bool player_forced_job_now_or_soon(const Pawn& pawn) {
  if (pawn.ai.cur_job.has_value()) return pawn.ai.cur_job->player_forced;
  if (pawn.ai.job_queue.empty()) return false;
  const QueuedJob& front = pawn.ai.job_queue.front();
  if (front.null_job()) throw GameNullReference("PawnUtility.PlayerForcedJobNowOrSoon, a queued null job");
  return front.job.player_forced;
}

// RimWorld.JobGiver_FindOxygen: leave an exposed destination once the
// exposure hediff reaches its first visible stage.
class JobGiver_FindOxygen final : public ThinkNode_JobGiver {
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (pawn.map == nullptr || pawn.map->vacuum() == nullptr || pawn.drafted ||
        player_forced_job_now_or_soon(pawn)) return std::nullopt;
    const Map& map = *pawn.map;
    const VacuumGrid& vacuum = *map.vacuum();
    const auto& def = world.pack().get<HediffDef>("VacuumExposure");
    const HediffRecord* exposure = health::first_hediff_of_def(pawn, def);
    if (exposure == nullptr || def.stages.size() < 2 || exposure->severity < def.stages[1].min_severity) {
      return std::nullopt;
    }

    Cell destination = pawn.position;
    if (pawn.ai.cur_job.has_value()) {
      const Job& current = *pawn.ai.cur_job;
      for (bool thing_target : {false, true}) {
        for (const auto& target : {current.target_a, current.target_b, current.target_c}) {
          if (target.has_thing() != thing_target || !target.cell_of().in_bounds(map.size())) continue;
          destination = target.cell_of();
          break;
        }
        if (destination != pawn.position) break;
      }
    }
    if (vacuum.at(destination) < kVacuumExposureThreshold || !concerned_by_vacuum(pawn)) return std::nullopt;

    Cell retreat = Cell::invalid();
    const TraverseParms parms = TraverseParms::for_pawn(world, pawn);
    breadth_first_traverse(
        pawn.position, map, [&](const Region&, const Region& region) { return region.allows(parms, false); },
        [&](const Region& region) {
          if (region.is_doorway() || vacuum.at(region.any_cell()) >= kVacuumExposureThreshold) return false;
          for (const Cell cell : region.cells()) {
            if (!gen_grid::standable(cell, map)) continue;
            if (!retreat.is_valid() || cell.distance_to_squared(pawn.position) <
                                           retreat.distance_to_squared(pawn.position)) {
              retreat = cell;
            }
          }
          return retreat.is_valid();
        },
        9999);
    if (!retreat.is_valid()) return std::nullopt;
    return make_job(ctx, job_def(world, "GotoOxygenatedArea"), LocalTarget(retreat));
  }
};

// ---- JobGiver_ExitMap -----------------------------------------------------------

// Verse.AI.JobGiver_ExitMap: a Goto to an exit spot that leaves the map on
// arrival. Flying out (canLeaveMapFlying) is an animal's; digging out
// (DigUtility.PassBlockerJob) is deferred and throws when a flag asks for it.
// The fight's map is not a pocket map, so it can always be left.
class JobGiver_ExitMap : public ThinkNode_JobGiver {
 public:
  LocomotionUrgency default_locomotion = LocomotionUrgency::None;
  int job_max_duration = 999999;
  bool can_bash = false;
  bool force_can_dig = false;
  bool force_can_dig_if_any_hostile_active_threat = false;
  bool force_can_dig_if_cant_reach_map_edge = false;

  void bind_fields(ThinkNodeFields& f, bool can_bash_default) {
    take_report_text(f);
    default_locomotion = f.enumeration("defaultLocomotion", LocomotionUrgency::None);
    job_max_duration = f.integer("jobMaxDuration", 999999);
    can_bash = f.boolean("canBash", can_bash_default);
    force_can_dig = f.boolean("forceCanDig", false);
    force_can_dig_if_any_hostile_active_threat = f.boolean("forceCanDigIfAnyHostileActiveThreat", false);
    force_can_dig_if_cant_reach_map_edge = f.boolean("forceCanDigIfCantReachMapEdge", false);
    // failIfCantJoinOrCreateCaravan is a caravan's; canFlyOutOfMap reaches
    // only pawns that can leave flying.
    static_cast<void>(f.boolean("failIfCantJoinOrCreateCaravan", false));
    static_cast<void>(f.boolean("canFlyOutOfMap", true));
  }

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (pawn.downed() && !health::crawling(world, pawn)) return std::nullopt;
    if (force_can_dig || force_can_dig_if_any_hostile_active_threat || force_can_dig_if_cant_reach_map_edge) {
      throw std::logic_error("JobGiver_ExitMap: digging out (DigUtility) is deferred");
    }
    if (pawn.ai.mind.duty.has_value() && pawn.ai.mind.duty->can_dig) {
      throw std::logic_error("JobGiver_ExitMap with a digging duty is deferred with DigUtility");
    }
    Cell dest;
    if (!try_find_good_exit_dest(world, ctx, pawn, dest)) return std::nullopt;
    Job job = make_job(ctx, job_def(world, "Goto"), LocalTarget(dest));
    job.exit_map_on_arrival = true;
    job.locomotion_urgency = resolve_locomotion(pawn, default_locomotion, LocomotionUrgency::Jog);
    job.expiry_interval = job_max_duration;
    job.can_bash_doors = can_bash;
    return job;
  }

 protected:
  virtual bool try_find_good_exit_dest(World& world, AiContext& ctx, Pawn& pawn, Cell& dest) const = 0;
};

// Verse.AI.JobGiver_ExitMapBest: RCellFinder.TryFindBestExitSpot.
class JobGiver_ExitMapBest : public JobGiver_ExitMap {
 protected:
  bool try_find_good_exit_dest(World& world, AiContext& ctx, Pawn& pawn, Cell& dest) const override {
    return try_find_best_exit_spot(world, ctx, pawn, dest, TraverseMode::ByPawn, can_bash);
  }
};

// Verse.AI.JobGiver_ExitMapRandom: RCellFinder.TryFindRandomExitSpot.
class JobGiver_ExitMapRandom final : public JobGiver_ExitMap {
 protected:
  bool try_find_good_exit_dest(World& world, AiContext& ctx, Pawn& pawn, Cell& dest) const override {
    return try_find_random_exit_spot(world, ctx, pawn, dest, TraverseMode::ByPawn);
  }
};

// ---- JobGiver_Wander ----------------------------------------------------------------

// Verse.AI.JobGiver_Wander: alternate a Wait_Wander of ticksBetweenWandersRange
// with a GotoWander to RCellFinder.RandomWanderDestFor around the root.
class JobGiver_Wander : public ThinkNode_JobGiver {
 public:
  float wander_radius = 0.0f;
  IntRange ticks_between_wanders_range{20, 100};
  LocomotionUrgency locomotion_urgency = LocomotionUrgency::Walk;
  std::optional<LocomotionUrgency> locomotion_urgency_outside_radius;
  Danger max_danger = Danger::None;
  int expiry_interval = -1;
  bool can_bash_doors = false;
  bool expire_on_nearby_enemy = false;

  void bind_fields(ThinkNodeFields& f) {
    take_report_text(f);
    wander_radius = f.number("wanderRadius", wander_radius);
    ticks_between_wanders_range = f.int_range("ticksBetweenWandersRange", ticks_between_wanders_range);
    locomotion_urgency = f.enumeration("locomotionUrgency", locomotion_urgency);
    const LocomotionUrgency outside = f.enumeration("locomotionUrgencyOutsideRadius", LocomotionUrgency::None);
    if (outside != LocomotionUrgency::None) locomotion_urgency_outside_radius = outside;
    max_danger = f.enumeration("maxDanger", max_danger);
    expiry_interval = f.integer("expiryInterval", expiry_interval);
    can_bash_doors = f.boolean("canBashDoors", can_bash_doors);
    expire_on_nearby_enemy = f.boolean("expireOnNearbyEnemy", expire_on_nearby_enemy);
    // canEatMealsFromInventory decorates the wait jobs of wanderers that eat,
    // a need outside a fight.
    static_cast<void>(f.boolean("canEatMealsFromInventory", false));
  }

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const JobDef* current = cur_job_def(pawn);
    const bool wandering = current != nullptr && current->def_name == "GotoWander";
    // Pawn.Flying: flight is deferred, no pawn flies.
    const bool wait_first = pawn.ai.mind.next_move_order_is_wait;
    if (!wandering) pawn.ai.mind.next_move_order_is_wait = !pawn.ai.mind.next_move_order_is_wait;
    if (wait_first && !wandering) return wait_job(world, ctx, pawn);
    const Cell dest = exact_wander_dest(world, ctx, pawn);
    if (dest == pawn.position && !wandering) return wait_job(world, ctx, pawn);
    if (!dest.is_valid()) {
      pawn.ai.mind.next_move_order_is_wait = false;
      return std::nullopt;
    }
    LocomotionUrgency urgency = locomotion_urgency;
    if (locomotion_urgency_outside_radius.has_value() &&
        !pawn.position.in_hor_dist_of(wander_root(world, pawn), wander_radius)) {
      urgency = *locomotion_urgency_outside_radius;
    }
    Job job = make_job(ctx, job_def(world, "GotoWander"), LocalTarget(dest));
    job.locomotion_urgency = urgency;
    job.expiry_interval = expiry_interval;
    job.check_override_on_expire = true;
    job.can_bash_doors = can_bash_doors;
    if (expire_on_nearby_enemy) {
      job.expiry_interval = 30;
      job.check_override_on_expire = true;
    }
    return job;
  }

 protected:
  virtual Cell wander_root(World& world, Pawn& pawn) const = 0;

 private:
  Job wait_job(World& world, AiContext& ctx, Pawn& pawn) const {
    Job job = make_job(ctx, job_def(world, "Wait_Wander"));
    job.expiry_interval = ticks_between_wanders_range.random_in_range(pawn_rand(world, pawn));
    if (expire_on_nearby_enemy) {
      job.expiry_interval = 30;
      job.check_override_on_expire = true;
    }
    return job;
  }

  // JobGiver_Wander.GetExactWanderDest.
  Cell exact_wander_dest(World& world, AiContext& ctx, Pawn& pawn) const {
    const Cell root = wander_root(world, pawn);
    if (!root.is_valid()) return Cell::invalid();
    float radius = wander_radius;
    const std::optional<Duty>& duty = pawn.ai.mind.duty;
    if (duty.has_value() && duty->wander_radius.has_value()) radius = *duty->wander_radius;
    return random_wander_dest_for(world, ctx, pawn, root, radius, {}, resolve_max_danger(pawn, max_danger),
                                  can_bash_doors);
  }
};

class JobGiver_ShamblerWander final : public JobGiver_Wander {
 public:
  JobGiver_ShamblerWander() {
    locomotion_urgency = LocomotionUrgency::Amble;
    ticks_between_wanders_range = IntRange(480, 900);
  }

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    pawn.ai.mind.next_move_order_is_wait = !pawn_rand(world, pawn).chance(0.2f);
    return JobGiver_Wander::try_give_job(world, ctx, pawn);
  }

 protected:
  Cell wander_root(World&, Pawn& pawn) const override { return pawn.position; }
};

// Verse.AI.JobGiver_WanderAnywhere: radius 7 around the pawn, waits of 125 to 200.
class JobGiver_WanderAnywhere final : public JobGiver_Wander {
 public:
  JobGiver_WanderAnywhere() {
    wander_radius = 7.0f;
    locomotion_urgency = LocomotionUrgency::Walk;
    ticks_between_wanders_range = IntRange(125, 200);
  }

 protected:
  Cell wander_root(World&, Pawn& pawn) const override { return pawn.position; }
};

// Verse.AI.JobGiver_RunRandom: sprint within 7 of the pawn, waits of 5 to 10.
class JobGiver_RunRandom final : public JobGiver_Wander {
 public:
  JobGiver_RunRandom() {
    wander_radius = 7.0f;
    ticks_between_wanders_range = IntRange(5, 10);
    locomotion_urgency = LocomotionUrgency::Sprint;
  }

 protected:
  Cell wander_root(World&, Pawn& pawn) const override { return pawn.position; }
};

// Verse.AI.JobGiver_WanderNearDutyLocation: around the best close wander
// root of the duty's focus.
class JobGiver_WanderNearDutyLocation final : public JobGiver_Wander {
 public:
  JobGiver_WanderNearDutyLocation() {
    wander_radius = 7.0f;
    ticks_between_wanders_range = IntRange(125, 200);
  }

 protected:
  Cell wander_root(World& world, Pawn& pawn) const override {
    return best_close_wander_root(world, pawn.ai.mind.duty->focus.cell_of(), pawn);
  }
};

// Verse.AI.JobGiver_WanderNearFallbackLocation: around the duty's second focus.
class JobGiver_WanderNearFallbackLocation final : public JobGiver_Wander {
 public:
  JobGiver_WanderNearFallbackLocation() {
    wander_radius = 7.0f;
    ticks_between_wanders_range = IntRange(125, 200);
  }

 protected:
  Cell wander_root(World& world, Pawn& pawn) const override {
    return best_close_wander_root(world, pawn.ai.mind.duty->focus_second.cell_of(), pawn);
  }
};

// ---- Flight from danger ------------------------------------------------------------

// RimWorld.JobGiver_FleePotentialExplosion: a humanlike warned of an exploder
// within 9 cells sprints to a direct flee destination 9 cells away.
class JobGiver_FleePotentialExplosion final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (race_props(pawn).intelligence < Intelligence::Humanlike) return std::nullopt;
    Thing* exploder = pawn.ai.mind.known_exploder;
    if (exploder == nullptr) return std::nullopt;
    if (!exploder->spawned) {
      pawn.ai.mind.known_exploder = nullptr;
      return std::nullopt;
    }
    if (pawn.downed() && !health::can_crawl(world, pawn)) return std::nullopt;
    if (player_forced_job_now_or_soon(pawn)) return std::nullopt;
    if (static_cast<float>((pawn.position - exploder->position).length_horizontal_squared()) > 81.0f) {
      return std::nullopt;
    }
    Cell dest;
    if (!try_find_direct_flee_destination(world, exploder->position, 9.0f, pawn, dest)) return std::nullopt;
    Job job = make_job(ctx, job_def(world, "Goto"), LocalTarget(dest));
    job.locomotion_urgency = LocomotionUrgency::Sprint;
    return job;
  }
};

// FleeUtility.FleeJob: a Flee to the flee destination from the danger (or the
// current flight's), none when that is the pawn's cell.
std::optional<Job> flee_job(World& world, AiContext& ctx, Pawn& pawn, Thing& danger, int flee_distance) {
  Cell dest;
  if (const JobDef* job = cur_job_def(pawn); job != nullptr && job->def_name == "Flee") {
    dest = pawn.ai.cur_job->target_a.cell_of();
  } else {
    Thing* threats[] = {&danger};
    dest = get_flee_dest(world, pawn, threats, static_cast<float>(flee_distance));
  }
  if (dest == pawn.position) return std::nullopt;
  return make_job(ctx, job_def(world, "Flee"), LocalTarget(dest), LocalTarget(&danger));
}

// FleeUtility.FleeLargeFireJob: among the 18 regions a traversal reaches, the
// fires within 20 cells; when enough are and the closest is near, flee it.
std::optional<Job> flee_large_fire_job(World& world, AiContext& ctx, Pawn& pawn, int min_fires_nearby_to_flee,
                                       int dist_to_fire_to_flee, int flee_distance) {
  const Map& map = *pawn.map;
  const std::vector<Thing*>& fires = map.lister_things().things_in_group(ThingRequestGroup::Fire);
  if (static_cast<int>(fires.size()) < min_fires_nearby_to_flee) return std::nullopt;
  const TraverseParms parms = TraverseParms::for_pawn(world, pawn);
  Thing* closest = nullptr;
  float closest_squared = -1.0f;
  int count = 0;
  const float near_squared = static_cast<float>(dist_to_fire_to_flee * dist_to_fire_to_flee);
  breadth_first_traverse(
      pawn.position, map, [&](const Region&, const Region& to) { return to.allows(parms, false); },
      [&](Region& region) {
        for (Thing* fire : region.lister_things().things_in_group(ThingRequestGroup::Fire)) {
          const float squared = static_cast<float>(pawn.position.distance_to_squared(fire->position));
          if (squared > 400.0f) continue;
          if (closest == nullptr || squared < closest_squared) {
            closest_squared = squared;
            closest = fire;
          }
          ++count;
        }
        return closest_squared <= near_squared && count >= min_fires_nearby_to_flee;
      },
      18);
  if (closest_squared <= near_squared && count >= min_fires_nearby_to_flee) {
    return flee_job(world, ctx, pawn, *closest, flee_distance);
  }
  return std::nullopt;
}

// JobGiver_FleeTerror always flees the pawn that triggered the state.
class JobGiver_FleeTerror final : public ThinkNode_JobGiver {
 public:
  FloatRange flee_distance{50.0f, 75.0f};

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const auto& state = pawn.ai.mind.mental_state;
    if (!state || !state->caused_by_pawn) return std::nullopt;
    const float distance = flee_distance.random_in_range(pawn_rand(world, pawn));
    return flee_job(world, ctx, pawn, *state->caused_by_pawn, static_cast<int>(mathf::ceil(distance)));
  }
};

// JobGiver_FleeForDistance and GenAI.EnemyIsNear (melee only, requiring sight).
// A gorehulk fights back at point blank range, and runs only in the band outside it.
class JobGiver_FleeForDistance final : public ThinkNode_JobGiver {
 public:
  FloatRange enemy_distance{2.9f, 7.9f};
  FloatRange flee_distance{13.5f, 20.0f};

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (!pawn.spawned) return std::nullopt;
    Thing* threat = nullptr;
    for (Thing* thing : pawn.map->attack_targets_cache().get_potential_targets_for(pawn)) {
      if (!pawn.position.in_hor_dist_of(thing->position, enemy_distance.max) || threat_disabled(world, *thing, &pawn)) continue;
      if (const Pawn* enemy = as_pawn(*thing)) {
        const Thing* weapon = primary(*enemy);
        if (weapon != nullptr && weapon->def->is_ranged_weapon()) continue;
      }
      if (!gen_sight::line_of_sight_to_thing(pawn.position, *thing, *pawn.map)) continue;
      if (pawn.position.in_hor_dist_of(thing->position, enemy_distance.min)) return std::nullopt;
      if (threat == nullptr) threat = thing;
    }
    if (threat == nullptr) return std::nullopt;
    const float distance = flee_distance.random_in_range(pawn_rand(world, pawn));
    return flee_job(world, ctx, pawn, *threat, static_cast<int>(mathf::ceil(distance)));
  }
};

// RimWorld.JobGiver_FleeDanger: a pawn up (or crawling) flees a large fire
// within 4 cells, then a threat within 4 it should flee from.
class JobGiver_FleeDanger final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (pawn.downed() && !health::can_crawl(world, pawn)) return std::nullopt;
    if (std::optional<Job> job = flee_large_fire_job(world, ctx, pawn, 1, 4, 10)) return job;
    for (Thing* thing : pawn.map->attack_targets_cache().get_potential_targets_for(pawn)) {
      if (!pawn.position.in_hor_dist_of(thing->position, 4.0f) || !should_flee_from(world, *thing, pawn, false, true)) {
        continue;
      }
      // Pawn.AnimalOrWildMan without a faction is not fled from here.
      if (const Pawn* other = as_pawn(*thing);
          other != nullptr && (race_props(*other).animal() || is_wild_man(*other)) && other->faction == kNoFaction) {
        continue;
      }
      if (std::optional<Job> job = flee_job(world, ctx, pawn, *thing, 10)) return job;
    }
    return std::nullopt;
  }
};

// ---- Burning -------------------------------------------------------------------------

// RimWorld.JobGiver_ExtinguishSelf: one chance in ten to pat out the fire
// attached to the pawn.
class JobGiver_ExtinguishSelf final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (pawn_rand(world, pawn).value() < 0.1f) {
      if (Fire* fire = combat::attached_fire(pawn)) {
        return make_job(ctx, job_def(world, "ExtinguishSelf"), LocalTarget(fire));
      }
    }
    return std::nullopt;
  }
};

// RimWorld.JobGiver_JumpInWater: a burning tool user walks to terrain that
// puts out fire, searched from 5 cells out to 10 to 16.
class JobGiver_JumpInWater final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    Rand& rand = pawn_rand(world, pawn);
    // Rand.Value < ActivateChance (1): always true, but drawn.
    if (!(rand.value() < 1.0f)) return std::nullopt;
    const int max_distance = kMaxDistance.random_in_range(rand);
    const Map& map = *pawn.map;
    Cell result;
    if (!try_find_random_cell_near_with(
            map, pawn.position, [&map](Cell c) { return gen_grid::get_terrain(c, map).extinguishes_fire; }, rand,
            result, 5, max_distance)) {
      return std::nullopt;
    }
    return make_job(ctx, job_def(world, "Goto"), LocalTarget(result));
  }

  // JobGiver_JumpInWater.MaxDistance.
  static constexpr IntRange kMaxDistance{10, 16};
};

template <class Node>
std::unique_ptr<ThinkNode> exit_map(ThinkNodeFields& f, ThinkTreeBuilder&) {
  auto node = std::make_unique<Node>();
  node->bind_fields(f, false);
  return node;
}

template <class Node>
std::unique_ptr<ThinkNode> wander(ThinkNodeFields& f, ThinkTreeBuilder&) {
  auto node = std::make_unique<Node>();
  node->bind_fields(f);
  return node;
}

template <class Node>
std::unique_ptr<ThinkNode> plain(ThinkNodeFields& f, ThinkTreeBuilder&) {
  take_report_text(f);
  return std::make_unique<Node>();
}

}  // namespace

void add_move_job_giver_factories(Table& table) {
  table["JobGiver_ExitMapBest"] = &exit_map<JobGiver_ExitMapBest>;
  table["JobGiver_ExitMapRandom"] = &exit_map<JobGiver_ExitMapRandom>;
  // Verse.AI.JobGiver_ExitMapPanic: ExitMapBest that bashes doors.
  table["JobGiver_ExitMapPanic"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<JobGiver_ExitMapBest>();
    node->bind_fields(f, true);
    return node;
  };
  table["JobGiver_ShamblerWander"] = &wander<JobGiver_ShamblerWander>;
  table["JobGiver_WanderAnywhere"] = &wander<JobGiver_WanderAnywhere>;
  table["JobGiver_RunRandom"] = &wander<JobGiver_RunRandom>;
  table["JobGiver_WanderNearDutyLocation"] = &wander<JobGiver_WanderNearDutyLocation>;
  table["JobGiver_WanderNearFallbackLocation"] = &wander<JobGiver_WanderNearFallbackLocation>;
  table["JobGiver_FleePotentialExplosion"] = &plain<JobGiver_FleePotentialExplosion>;
  table["JobGiver_FindOxygen"] = &plain<JobGiver_FindOxygen>;
  table["JobGiver_FleeTerror"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<JobGiver_FleeTerror>();
    node->flee_distance = f.float_range("fleeDistRange", node->flee_distance);
    return node;
  };
  table["JobGiver_FleeForDistance"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<JobGiver_FleeForDistance>();
    take_report_text(f);
    node->enemy_distance = f.float_range("enemyDistToFleeRange", node->enemy_distance);
    node->flee_distance = f.float_range("fleeDistRange", node->flee_distance);
    return node;
  };
  table["JobGiver_FleeDanger"] = &plain<JobGiver_FleeDanger>;
  table["JobGiver_ExtinguishSelf"] = &plain<JobGiver_ExtinguishSelf>;
  table["JobGiver_JumpInWater"] = &plain<JobGiver_JumpInWater>;
}

}  // namespace rwsim
