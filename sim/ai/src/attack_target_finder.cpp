#include "rwsim/ai/attack_target_finder.hpp"

#include <algorithm>
#include <deque>
#include <optional>
#include <stdexcept>
#include <vector>

#include "rwsim/ai/cell_finders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/world/attack_target_reservation_manager.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/region_traverser.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// GenClosest.RegionwiseBFSWorker with RegionProcessorClosestThingReachable
// for the attack targets (minRegions 0, no priority): the regions in
// breadth-first order up to max_regions that are not doorways, entered when
// they allow the traversal (and lie within the distance below 5000), each
// attack target of a region's lister (ReachabilityWithinRegion.
// ThingFromRegionListerReachable: Touch reaches every thing a region lists)
// tried by distance and validator in lister order; the search stops after the
// first region that produced one. Returns the regions seen.
int regionwise_closest_attack_target(const Map& map, Cell root, const TraverseParms& parms, float max_distance,
                                     const std::function<bool(Thing&)>& validator, int max_regions, Thing*& closest) {
  closest = nullptr;
  Region* region = region_at(root, map);
  if (region == nullptr) return 0;
  const float max_squared = max_distance * max_distance;
  float closest_squared = 9999999.0f;
  int regions_seen = 0;
  breadth_first_traverse(
      *region,
      [&](const Region&, const Region& to) {
        if (!to.allows(parms, false)) return false;
        return max_distance > 5000.0f || to.extents_close.closest_dist_squared_to(root) < max_squared;
      },
      [&](Region& reg) {
        if (should_count_region(reg)) ++regions_seen;
        if (!reg.is_doorway() && !reg.allows(parms, true)) return false;
        for (Thing* thing : reg.lister_things().things_in_group(ThingRequestGroup::AttackTarget)) {
          const float squared = static_cast<float>((thing->position_held() - root).length_horizontal_squared());
          if (squared < closest_squared && squared < max_squared && validator(*thing)) {
            closest = thing;
            closest_squared = squared;
          }
        }
        return closest != nullptr;
      },
      max_regions);
  return regions_seen;
}

// GenClosest.ClosestThingReachable for ThingRequestGroup.AttackTarget.
Thing* closest_attack_target_reachable(const Map& map, Cell root, const TraverseParms& parms, float max_distance,
                                       const std::function<bool(Thing&)>& validator, int search_regions_max) {
  const bool global_allowed = search_regions_max < 0;
  // GenClosest.EarlyOutSearch: no attack target on the map.
  const std::vector<Thing*>& targets = map.lister_things().things_in_group(ThingRequestGroup::AttackTarget);
  if (targets.empty()) return nullptr;
  const int max_regions = search_regions_max > 0 ? search_regions_max : 30;
  Thing* found = nullptr;
  const int regions_seen = regionwise_closest_attack_target(map, root, parms, max_distance, validator, max_regions, found);
  const bool exhausted = found == nullptr && regions_seen < max_regions;
  if (found == nullptr && global_allowed && !exhausted) {
    // GenClosest.ClosestThing_Global with the reachability validator.
    float closest = 2.1474836e9f;
    const float max_squared = max_distance * max_distance;
    for (Thing* thing : targets) {
      if (!thing->spawned) continue;
      const float squared = static_cast<float>((root - thing->position_held()).length_horizontal_squared());
      if (squared > max_squared || !(squared < closest)) continue;
      if (!map.reachability().can_reach(root, LocalTarget(thing), PathEndMode::Touch, parms) || !validator(*thing)) {
        continue;
      }
      found = thing;
      closest = squared;
    }
  }
  return found;
}

// AttackTargetFinder.FindBestReachableMeleeTarget: a flood fill over the
// walkable cells within min(maxDist, 30) that no door or fence the pawn
// cannot pass blocks and no pawn stands in the way of, taking the first
// valid target next to a reached cell that the pawn touches or can reserve.
Thing* find_best_reachable_melee_target(World& world, const std::function<bool(Thing&)>& validator, Pawn& searcher,
                                        float max_target_dist, bool can_bash_doors, bool can_bash_fences) {
  max_target_dist = mathf::min(max_target_dist, 30.0f);
  const Map& map = *searcher.map;
  const auto pass_check = [&](Cell x) {
    if (!gen_grid::walkable_by(x, map, &searcher)) return false;
    if (static_cast<float>(x.distance_to_squared(searcher.position)) > max_target_dist * max_target_dist) return false;
    if (const Building* edifice = gen_grid::get_edifice(x, map)) {
      if (!can_bash_doors && edifice->door.has_value() && !can_physically_pass(world, *edifice, searcher)) return false;
      if (!can_bash_fences && edifice->def->building.has_value() && edifice->def->building->is_fence &&
          fence_blocked(searcher)) {
        return false;
      }
    }
    return pawn_blocking_path_at(world, x, searcher, true) == nullptr;
  };
  const auto best_target_on_cell = [&](Cell from, Cell cell) -> Thing* {
    for (Thing* thing : gen_grid::get_thing_list(cell, map)) {
      if (!is_attack_target(*thing) || !validator(*thing)) continue;
      if (!can_reach_immediate(from, LocalTarget(thing), map, PathEndMode::Touch, &searcher)) continue;
      if (pawn_can_reach_immediate(searcher, LocalTarget(thing), PathEndMode::Touch) ||
          map.attack_target_reservation_manager().can_reserve(searcher, *thing)) {
        return thing;
      }
    }
    return nullptr;
  };
  // FloodFiller.FloodFill: breadth first through GenAdj.CardinalDirectionsAround.
  if (!pass_check(searcher.position)) return nullptr;
  std::vector<bool> visited(static_cast<std::size_t>(map.size().x * map.size().z), false);
  const auto index = [&map](Cell c) { return static_cast<std::size_t>(c.z * map.size().x + c.x); };
  std::deque<Cell> open{searcher.position};
  visited[index(searcher.position)] = true;
  while (!open.empty()) {
    const Cell x = open.front();
    open.pop_front();
    for (const Cell offset : gen_adj::kAdjacentCells) {
      const Cell adjacent = x + offset;
      if (!adjacent.in_bounds(map.size()) ||
          !can_reach_immediate(x, LocalTarget(adjacent), map, PathEndMode::Touch, &searcher)) {
        continue;
      }
      if (Thing* target = best_target_on_cell(x, adjacent)) return target;
    }
    for (const Cell offset : gen_adj::kCardinalDirectionsAround) {
      const Cell next = x + offset;
      if (!next.in_bounds(map.size()) || visited[index(next)] || !pass_check(next)) continue;
      visited[index(next)] = true;
      open.push_back(next);
    }
  }
  return nullptr;
}

}  // namespace

Thing* best_attack_target(World& world, Pawn& searcher, const AttackTargetSearch& search) {
  const std::optional<VerbRef> verb = combat::current_effective_verb(world, searcher);
  // The game logs an error and finds nothing.
  if (!verb) throw std::logic_error("BestAttackTarget with " + describe(searcher) + ", who has no verb");
  if ((combat::has_ranged_attack(world, searcher, *verb) || search.only_ranged) && !in_aggro_mental_state(searcher)) {
    return combat::best_shooting_attack_target(world, searcher, *verb, search, pawn_rand(world, searcher));
  }
  const combat::AttackTargetValidator valid(world, searcher, *verb, search);
  const std::optional<Duty>& duty = searcher.ai.mind.duty;
  const bool within_duty_radius = duty.has_value() && duty->radius > 0.0f && !searcher.in_mental_state();
  const std::function<bool(Thing&)> inner = [&](Thing& thing) {
    if (!valid(thing)) return false;
    if (within_duty_radius && !thing.position.in_hor_dist_of(duty->focus.cell_of(), duty->radius)) return false;
    return !combat::should_ignore_noncombatant(world, searcher, thing, search.flags);
  };
  const TraverseParms parms = TraverseParms::for_pawn(world, searcher, Danger::Deadly, TraverseMode::ByPawn,
                                                      search.can_bash_doors, false, search.can_bash_fences);
  Thing* target = closest_attack_target_reachable(*searcher.map, searcher.position, parms, search.max_dist, inner,
                                                  search.max_dist > 800.0f ? -1 : 40);
  if (target != nullptr && should_collide_with_pawns(world, searcher)) {
    Thing* melee = find_best_reachable_melee_target(world, inner, searcher, search.max_dist, search.can_bash_doors,
                                                    search.can_bash_fences);
    if (melee != nullptr) {
      const float to_target = (searcher.position - target->position).length_horizontal();
      const float to_melee = (searcher.position - melee->position).length_horizontal();
      if (mathf::abs(to_target - to_melee) < 50.0f) target = melee;
    }
  }
  return target;
}

Thing* best_shoot_target_from_current_position(World& world, Pawn& searcher, TargetScanFlags flags,
                                               const std::function<bool(const Thing&)>& validator, float min_distance,
                                               float max_distance) {
  const std::optional<VerbRef> verb = combat::current_effective_verb(world, searcher);
  if (!verb) {
    throw std::logic_error("BestShootTargetFromCurrentPosition with " + describe(searcher) + ", who has no verb");
  }
  const std::optional<combat::VerbInfo> info = combat::verb_info(world, searcher, *verb, LocalTarget::invalid());
  AttackTargetSearch search;
  search.flags = flags;
  search.validator = validator;
  search.min_dist = std::max(min_distance, info->properties->min_range);
  search.max_dist = std::min(max_distance, info->effective_range);
  search.can_take_targets_closer_than_effective_min_range = false;
  return best_attack_target(world, searcher, search);
}

}  // namespace rwsim
