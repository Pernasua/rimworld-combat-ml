// Verse.AI.AttackTargetFinder for any searcher (attack_target_finder.hpp).

#include "rwsim/combat/attack_target_finder.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <vector>

#include "internal.hpp"
#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/combat/ce_lighting.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/comp_properties.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/dormancy.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/replay_lock.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim::combat {

namespace {

bool juvenile(const Pawn& pawn) {
  // DevelopmentalStage.Juvenile: Baby or Child.
  const LifeStageDef* stage = cur_life_stage(pawn);
  return stage != nullptr && (stage->developmental_stage & (DevelopmentalStage::Baby | DevelopmentalStage::Child)) !=
                                 DevelopmentalStage::None;
}

// VerbUtility.IsEMP through GetDamageDef: the projectile's damage for a verb
// that launches one (VerbUtility.GetProjectile), else the verb's melee damage.
bool is_emp(const detail::VerbDefinition& definition) {
  const VerbProperties& verb = *definition.properties;
  const DamageDef* damage = nullptr;
  if (verb.launches_projectile()) {
    const ThingDef* projectile = detail::verb_projectile(definition);
    if (projectile != nullptr && projectile->projectile.has_value()) damage = projectile->projectile->damage_def;
  } else {
    damage = verb.melee_damage_def;
  }
  return damage != nullptr && damage->def_name == "EMP";
}

// `verb is Verb_Shoot`: Verb_Shoot and its subclass Verb_ShootOneUse
// (Verb_AbilityShoot is an ability's, deferred).
bool is_verb_shoot(const VerbProperties& verb) {
  return verb.verb_class == "Verb_Shoot" || verb.verb_class == "Verb_ShootOneUse";
}

// IAttackTarget.TargetCurrentlyAimingAt: a spawned pawn's warmup or cooldown
// focus, a turret's current target, nothing for other targets.
LocalTarget target_currently_aiming_at(const Thing& target) {
  if (const Pawn* pawn = as_pawn(target)) {
    if (!pawn->spawned || !pawn->combat.stance.busy()) return LocalTarget::invalid();
    return pawn->combat.stance.focus;
  }
  if (const Building* building = as_building(target); building != nullptr && building->turret.has_value()) {
    return building->turret->target;
  }
  return LocalTarget::invalid();
}

// IAttackTargetSearcher.LastAttackedTarget and LastAttackTargetTick: a pawn's
// mind state, a turret's own fields.
struct LastAttack {
  LocalTarget target;
  int tick = -99999;
};
LastAttack last_attack_of(const Thing& searcher) {
  if (const Pawn* pawn = as_pawn(searcher)) {
    return {pawn->ai.mind.last_attacked_target, pawn->ai.mind.last_attack_target_tick};
  }
  if (const Building* building = as_building(searcher); building != nullptr && building->turret.has_value()) {
    return {building->turret->last_attacked_target, building->turret->last_attack_target_tick};
  }
  return {};
}

// IAttackTarget.TargetPriorityFactor: 0.4 for a Hive, 1 otherwise.
float target_priority_factor(const Thing& target) { return is_a(target, "Hive") ? 0.4f : 1.0f; }

// AttackTargetFinder.NonCombatantScore.
float non_combatant_score(const World& world, const Thing& target) {
  const Pawn* pawn = as_pawn(target);
  if (pawn == nullptr) return 0.0f;
  if (!is_combatant(world, *pawn)) return 50.0f;
  return juvenile(*pawn) ? 25.0f : 0.0f;
}

// The weight of a thing near the line or the blast in the friendly fire
// offsets: the searcher 40, a non-pawn 10, an animal 7, another pawn 18.
float friendly_fire_weight(const Thing& thing, const Thing& searcher) {
  if (&thing == &searcher) return 40.0f;
  const Pawn* pawn = as_pawn(thing);
  if (pawn == nullptr) return 10.0f;
  return race_props(*pawn).animal() ? 7.0f : 18.0f;
}

// AttackTargetFinder.FriendlyFireBlastRadiusTargetScoreOffset.
float friendly_fire_blast_radius_offset(const World& world, const Thing& target, const Thing& searcher,
                                        const VerbProperties& verb) {
  if (verb.ai_avoid_friendly_fire_radius <= 0.0f) return 0.0f;
  const Map& map = *target.map;
  const Cell position = target.position;
  const int count = gen_radial::num_cells_in_radius(verb.ai_avoid_friendly_fire_radius);
  const auto& pattern = gen_radial::radial_pattern();
  float score = 0.0f;
  for (int i = 0; i < count; ++i) {
    const Cell cell = position + pattern[static_cast<std::size_t>(i)];
    if (!cell.in_bounds(map.size())) continue;
    bool first = true;
    for (const Thing* thing : gen_grid::get_thing_list(cell, map)) {
      if (!is_attack_target(*thing) || thing == &target) continue;
      if (first) {
        if (!gen_sight::line_of_sight(position, cell, map, true)) break;
        first = false;
      }
      const float weight = friendly_fire_weight(*thing, searcher);
      score = hostile_to(world, searcher, *thing) ? score + weight * 0.6f : score - weight;
    }
  }
  return score;
}

// AttackTargetFinder.FriendlyFireConeTargetScoreOffset: 0 for a searcher that
// is not a tool-using, non-mechanoid pawn or a verb that is not a Verb_Shoot
// with a projectile that flies low.
float friendly_fire_cone_offset(World& world, const Thing& target, const Thing& searcher,
                                const detail::VerbDefinition& definition) {
  const Pawn* pawn = as_pawn(searcher);
  if (pawn == nullptr) return 0.0f;
  const RaceProperties& race = race_props(*pawn);
  if (race.intelligence < Intelligence::ToolUser || race.is_mechanoid()) return 0.0f;
  const VerbProperties& verb = *definition.properties;
  if (!is_verb_shoot(verb)) return 0.0f;
  const ThingDef* projectile = verb.default_projectile;
  if (projectile == nullptr) return 0.0f;
  if (projectile->projectile.has_value() && projectile->projectile->fly_overhead) return 0.0f;
  const Map& map = *pawn->map;
  const LocalTarget local(const_cast<Thing*>(&target));
  const ShotReport report =
      hit_report_for(world, *pawn, local, verb, definition.equipment, detail::effective_range(world, *pawn, definition),
                     detail::effective_min_range(world, *pawn, definition, local));
  const ShootLine& line = report.shoot_line;
  const float radius =
      std::max(adjusted_forced_miss_radius(forced_miss_radius(world, verb), line.dest - line.source), 1.5f);
  // The lines to every cell of the forced miss circle, each cut at the first
  // cell that cannot be seen over, in first-seen order (Enumerable.Distinct).
  std::vector<Cell> cells;
  for (const Cell dest : gen_radial::radial_cells_around(line.dest, radius, true)) {
    if (!dest.in_bounds(map.size())) continue;
    std::vector<Cell> points = ShootLine{line.source, dest}.points();
    points.push_back(dest);
    for (const Cell point : points) {
      if (!gen_grid::can_be_seen_over_fast(point, map)) break;
      if (std::ranges::find(cells, point) == cells.end()) cells.push_back(point);
    }
  }
  float score = 0.0f;
  for (const Cell cell : cells) {
    const float factor = intercept_chance_factor_from_distance(line.source.to_vector3_shifted(), cell);
    if (factor <= 0.0f) continue;
    for (const Thing* thing : gen_grid::get_thing_list(cell, map)) {
      if (!is_attack_target(*thing) || thing == &target) continue;
      float weight = friendly_fire_weight(*thing, searcher) * factor;
      weight = hostile_to(world, searcher, *thing) ? weight * 0.6f : weight * -1.0f;
      score += weight;
    }
  }
  return score;
}

// The ranged verb of a pawn target (Pawn.CurrentEffectiveVerb.verbProps.Ranged).
bool target_has_ranged_verb(World& world, Pawn& pawn) {
  const std::optional<VerbRef> ref = current_effective_verb(world, pawn);
  if (!ref) return false;
  const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, pawn, *ref);
  return definition.has_value() && !definition->properties->is_melee_attack();
}

// CE_Utility.DistanceToSegment: the horizontal distance from the point to
// the segment, the projection clamped to its ends.
float distance_to_segment(Vector3 point, Vector3 line_start, Vector3 line_end) {
  float dx = line_end.x - line_start.x;
  float dz = line_end.z - line_start.z;
  if (dx == 0.0f && dz == 0.0f) {
    dx = point.x - line_start.x;
    dz = point.z - line_start.z;
    return mathf::sqrt(dx * dx + dz * dz);
  }
  const float t = ((point.x - line_start.x) * dx + (point.z - line_start.z) * dz) / (dx * dx + dz * dz);
  if (t < 0.0f) {
    dx = point.x - line_start.x;
    dz = point.z - line_start.z;
  } else if (t > 1.0f) {
    dx = point.x - line_end.x;
    dz = point.z - line_end.z;
  } else {
    dx = point.x - (line_start.x + t * dx);
    dz = point.z - (line_start.z + t * dz);
  }
  return mathf::sqrt(dx * dx + dz * dz);
}

// Combat Extended's Harmony_AttackTargetFinder_GetShootingTargetScore
// postfix, added to the score: a moving pawn closing on a pawn target
// (AI_Utility.EdgingCloser) scores (range - distance) / (range + 1) * 20
// more; a target aiming at a pawn whose faction is hostile to the searcher's
// scores 10 more when that pawn is suppressed, 25 when it hunkers and 10 when
// it needs tending; the target's combat glow (LightingTracker.CombatGlowAt)
// adds 5 times itself; each active projectile shield adds 30 when it covers
// both, and takes 30 off when it covers the target alone or, covering
// neither, lies on the line between them (closer to it than its radius).
float ce_shooting_target_score_offset(World& world, Thing& target, const Thing& searcher,
                                      const detail::VerbDefinition& definition) {
  float offset = 0.0f;
  const float distance = target.position.distance_to(searcher.position);
  const Pawn* other = as_pawn(target);
  if (const Pawn* pawn = as_pawn(searcher); other != nullptr && pawn != nullptr) {
    if (pawn->pather.moving && ce::edging_closer(*pawn, *other)) {
      const float range = detail::effective_range(world, searcher, definition);
      offset += (range - distance) / (range + 1.0f) * 20.0f;
    }
  }
  const LocalTarget aiming = target_currently_aiming_at(target);
  if (aiming.is_valid() && aiming.thing != nullptr) {
    if (Pawn* ally = as_pawn(*aiming.thing)) {
      const Faction* ally_faction = world.find_faction(ally->faction);
      const Faction* searcher_faction = world.find_faction(searcher.faction);
      if (ally_faction != nullptr && hostile_to(ally_faction, searcher_faction)) {
        if (ce::suppressable(*ally)) {
          if (ce::suppressable_state(*ally).is_suppressed) offset += 10.0f;
          if (ce::is_hunkering(world, *ally)) offset += 25.0f;
        }
        if (health::has_hediffs_needing_tend(*ally)) offset += 10.0f;
      }
    }
  }
  offset += ce::combat_glow_at(world, target.position) * 5.0f;
  const Vector3 source = searcher.position.to_vector3();
  const Vector3 dest = target.position.to_vector3();
  for (Thing* thing : searcher.map->lister_things().things_in_group(ThingRequestGroup::ProjectileInterceptor)) {
    if (!thing->interceptor.has_value() || !interceptor_active(world, *thing)) continue;
    const float radius = interceptor_props(*thing).radius;
    if (thing->position.distance_to(target.position) < radius) {
      offset += thing->position.distance_to(searcher.position) < radius ? 30.0f : -30.0f;
    } else if (thing->position.distance_to(searcher.position) > radius &&
               distance_to_segment(thing->position.to_vector3(), source, dest) < radius) {
      offset -= 30.0f;
    }
  }
  return offset;
}

// AttackTargetFinder.GetShootingTargetScore.
float shooting_target_score(World& world, Thing& target, const Thing& searcher,
                            const detail::VerbDefinition& definition) {
  const VerbProperties& verb = *definition.properties;
  float score = 60.0f;
  score -= mathf::min((target.position - searcher.position).length_horizontal(), 40.0f);
  if (detail::same_target(target_currently_aiming_at(target), LocalTarget(const_cast<Thing*>(&searcher)))) {
    score += 10.0f;
  }
  const LastAttack last = last_attack_of(searcher);
  if (detail::same_target(last.target, LocalTarget(&target)) && world.tick() - last.tick <= 300) score += 40.0f;
  score -= calculate_overall_block_chance(LocalTarget(target.position), searcher.position, *searcher.map) * 10.0f;
  if (Pawn* pawn = as_pawn(target)) {
    score -= non_combatant_score(world, *pawn);
    if (verb.ai_target_has_ranged_attack_score_offset != 0.0f && target_has_ranged_verb(world, *pawn)) {
      score += verb.ai_target_has_ranged_attack_score_offset;
    }
    if (pawn->downed()) score -= 50.0f;
  }
  score += friendly_fire_blast_radius_offset(world, target, searcher, verb);
  score += friendly_fire_cone_offset(world, target, searcher, definition);
  score *= target_priority_factor(target);
  if (world.ruleset() == Ruleset::CombatExtended) {
    score += ce_shooting_target_score_offset(world, target, searcher, definition);
  }
  return score;
}

// AttackTargetFinder.CanShootAtFromCurrentPosition.
bool can_shoot_at_from_current_position(World& world, const Thing& target, const Thing& searcher, VerbRef verb) {
  return can_hit_target_from(world, searcher, verb, searcher.position, LocalTarget(const_cast<Thing*>(&target)));
}

// AttackTargetFinder.GetRandomShootingTargetByScore over
// GetAvailableShootingTargetsByScore: every shootable target within 30 of the
// best score, weighted by InverseLerp(best - 30, best, score), or the best
// alone when its score is below 1.
Thing* random_shooting_target_by_score(World& world, const std::vector<Thing*>& targets, const Thing& searcher,
                                       const detail::VerbDefinition& definition, Rand& rand) {
  struct Scored {
    Thing* target;
    float weight;
  };
  if (targets.empty()) return nullptr;
  std::vector<float> scores(targets.size(), std::numeric_limits<float>::lowest());
  std::vector<bool> can_shoot(targets.size(), false);
  float best = 0.0f;
  Thing* best_target = nullptr;
  for (std::size_t i = 0; i < targets.size(); ++i) {
    if (targets[i] == &searcher) continue;
    can_shoot[i] = can_shoot_at_from_current_position(world, *targets[i], searcher, definition.ref);
    if (!can_shoot[i]) continue;
    scores[i] = shooting_target_score(world, *targets[i], searcher, definition);
    if (best_target == nullptr || scores[i] > best) {
      best_target = targets[i];
      best = scores[i];
    }
  }
  std::vector<Scored> available;
  if (best < 1.0f) {
    if (best_target != nullptr) available.push_back({best_target, 1.0f});
  } else {
    for (std::size_t i = 0; i < targets.size(); ++i) {
      if (targets[i] == &searcher || !can_shoot[i] || scores[i] < best - 30.0f) continue;
      available.push_back({targets[i], mathf::inverse_lerp(best - 30.0f, best, scores[i])});
    }
  }
  Scored* picked = rand.try_random_element_by_weight(available, [](const Scored& s) { return s.weight; });
  return picked == nullptr ? nullptr : picked->target;
}

// GenClosest.ClosestThing_Global over the attack targets: the nearest spawned
// one within the distance that passes the validator, the first on a tie.
Thing* closest_thing_global(Cell center, const std::vector<Thing*>& search_set, float max_distance,
                            const std::function<bool(Thing&)>& validator) {
  float closest = 2.1474836e9f;
  Thing* chosen = nullptr;
  const float max_squared = max_distance * max_distance;
  for (Thing* thing : search_set) {
    if (!thing->spawned) continue;
    const float distance = static_cast<float>((center - thing->position_held()).length_horizontal_squared());
    if (distance > max_squared || !(distance < closest)) continue;
    if (validator && !validator(*thing)) continue;
    chosen = thing;
    closest = distance;
  }
  return chosen;
}

}  // namespace

namespace {

// Combat Extended's Harmony_AttackTargetFinder_BestAttackTarget replaces the
// ranged branch with FindAttackTargetForRangedAttack: the potential targets
// within the distance that pass the validator, in the cache's order (no
// non-combatant is set aside and NeedReachable adds no reach test there);
// the random target by score from them when one can be shot from where the
// searcher stands; a turret or a pawn manning one keeps that, any other
// searcher takes the closest of them (reachable when the flags ask for
// reach).
Thing* ce_find_attack_target_for_ranged_attack(World& world, Thing& searcher, const detail::VerbDefinition& definition,
                                               const AttackTargetValidator& valid, const AttackTargetSearch& search,
                                               Rand& rand) {
  std::vector<Thing*> valid_targets;
  for (Thing* target : searcher.map->attack_targets_cache().get_potential_targets_for(searcher)) {
    if (target->position.in_hor_dist_of(searcher.position, search.max_dist) && valid(*target)) {
      valid_targets.push_back(target);
    }
  }
  if (valid_targets.empty()) return nullptr;
  Thing* target_to_hit = random_shooting_target_by_score(world, valid_targets, searcher, definition, rand);
  const Pawn* pawn = as_pawn(searcher);
  const JobDef* job = pawn != nullptr ? cur_job_def(*pawn) : nullptr;
  if (target_to_hit != nullptr || is_a(searcher, "Building_Turret") ||
      (job != nullptr && job->def_name == "ManTurret")) {
    return target_to_hit;
  }
  if (any_flag(search.flags, TargetScanFlags::NeedReachableIfCantHitFromMyPos) ||
      any_flag(search.flags, TargetScanFlags::NeedReachable)) {
    return closest_thing_global(searcher.position, valid_targets, search.max_dist, [&](Thing& thing) {
      return attack_target_reachable(world, searcher, thing, search.can_bash_doors, search.can_bash_fences);
    });
  }
  return closest_thing_global(searcher.position, valid_targets, search.max_dist, {});
}

}  // namespace

// ---- Combatants, sight and auto targets ----------------------------------------

bool combatant_recently(const World& world, const Pawn& pawn) {
  const int last = pawn.ai.mind.last_combatant_tick;
  return last >= 0 && world.tick() <= last + 3600;
}

bool is_combatant(const World& world, const Pawn& pawn) {
  // PawnUtility.IsPermanentCombatant: a faction animal or a juvenile is not.
  const bool permanent = !((race_props(pawn).animal() && pawn.faction != kNoFaction) || juvenile(pawn));
  return permanent || combatant_recently(world, pawn);
}

bool can_see(const World&, const Thing& seer, const Thing& target, const std::function<bool(Cell)>& validator) {
  const Map& map = *seer.map;
  const std::vector<Cell> dests = shoot_lean::shootable_cells_of(target, seer.position);
  for (const Cell dest : dests) {
    if (gen_sight::line_of_sight(seer.position, dest, map, true, validator)) return true;
  }
  for (const Cell source : shoot_lean::sources_from_to(seer.position, target.position, map)) {
    if (!gen_grid::can_be_seen_over(source, map)) continue;
    for (const Cell dest : dests) {
      if (gen_sight::line_of_sight(source, dest, map, true, validator)) return true;
    }
  }
  return false;
}

bool is_auto_targetable(const World& world, const Thing& target) {
  if (!comp_can_be_dormant_awake(world, target)) return false;
  if (!comp_initiatable_initiated(world, target)) return false;
  if (const Pawn* pawn = as_pawn(target)) {
    if (race_props(*pawn).is_mechanoid() && !awake(world, *pawn)) return false;
  }
  return true;
}

bool should_ignore_noncombatant(const World& world, const Thing& searcher, const Thing& target, TargetScanFlags flags) {
  const Pawn* pawn = as_pawn(target);
  if (pawn == nullptr || is_combatant(world, *pawn)) return false;
  if (any_flag(flags, TargetScanFlags::IgnoreNonCombatants)) return true;
  return !gen_sight::line_of_sight_to_thing(searcher.position, *pawn, *searcher.map);
}

bool has_ranged_attack(const World& world, const Thing& searcher, VerbRef verb) {
  const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, searcher, verb);
  return definition.has_value() && !definition->properties->is_melee_attack();
}

bool attack_target_reachable(const World& world, const Thing& searcher, const Thing& target, bool can_bash_doors,
                             bool can_bash_fences) {
  const LocalTarget dest(const_cast<Thing*>(&target));
  if (const Pawn* pawn = as_pawn(searcher)) {
    if (!pawn->spawned) return false;
    const TraverseParms parms =
        TraverseParms::for_pawn(world, *pawn, Danger::Some, TraverseMode::ByPawn, can_bash_doors, false, can_bash_fences);
    return pawn->map->reachability().can_reach(pawn->position, dest, PathEndMode::Touch, parms);
  }
  const TraverseMode mode = can_bash_doors ? TraverseMode::PassDoors : TraverseMode::NoPassClosedDoors;
  return searcher.map->reachability().can_reach(searcher.position, dest, PathEndMode::Touch,
                                               TraverseParms::for_mode(mode));
}

// ---- BestAttackTarget ----------------------------------------------------------------

AttackTargetValidator::AttackTargetValidator(World& world, Thing& searcher, VerbRef verb,
                                             const AttackTargetSearch& search)
    : world_(world), searcher_(searcher), verb_(verb), search_(search) {
  const detail::VerbDefinition definition = detail::require_verb(world, searcher, verb);
  // Combat Extended's Harmony_AttackTargetFinder_BestAttackTarget replaces
  // VerbUtility.IsEMP with false: an EMP verb targets flesh too.
  only_target_machines_ = world.ruleset() != Ruleset::CombatExtended && is_emp(definition);
  min_dist_squared_ = search.min_dist * search.min_dist;
  const float locus_radius = search.max_travel_radius_from_locus + detail::effective_range(world, searcher, definition);
  max_locus_dist_squared_ = locus_radius * locus_radius;
}

bool AttackTargetValidator::operator()(Thing& thing) const {
  const AttackTargetSearch& s = search_;
  if (&thing == &searcher_) return false;
  const float distance_squared = static_cast<float>((searcher_.position - thing.position).length_horizontal_squared());
  if (min_dist_squared_ > 0.0f && distance_squared < min_dist_squared_) return false;
  if (!s.can_take_targets_closer_than_effective_min_range) {
    const detail::VerbDefinition definition = detail::require_verb(world_, searcher_, verb_);
    const float min_range = detail::effective_min_range(world_, searcher_, definition, LocalTarget(&thing));
    if (min_range > 0.0f && distance_squared < min_range * min_range) return false;
  }
  if (s.max_travel_radius_from_locus < 9999.0f &&
      static_cast<float>((thing.position - s.locus).length_horizontal_squared()) > max_locus_dist_squared_) {
    return false;
  }
  if (!hostile_to(world_, searcher_, thing)) return false;
  if (s.validator && !s.validator(thing)) return false;
  // LordJob.ValidateAttackTarget refuses nothing in the modelled lord jobs.
  if (any_flag(s.flags, TargetScanFlags::NeedNotUnderThickRoof)) {
    const RoofDef* roof = gen_grid::get_roof(thing.position, *thing.map);
    if (roof != nullptr && roof->is_thick_roof) return false;
  }
  if (any_flag(s.flags, TargetScanFlags::NeedLOSToAll)) {
    // The losValidator of LOSBlockableByGas: no blind smoke in a cell. No
    // weapon carries CompUniqueWeapon traits, so none ignores accuracy maluses.
    std::function<bool(Cell)> los_validator;
    if (any_flag(s.flags, TargetScanFlags::LOSBlockableByGas)) {
      const GasGrid& gas = searcher_.map->gas_grid();
      los_validator = [&gas](Cell c) { return !gas.any_gas(c, GasType::BlindSmoke); };
      if (!los_validator(searcher_.position) || !los_validator(thing.position)) return false;
    }
    if (!can_see(world_, searcher_, thing, los_validator)) {
      if (as_pawn(thing) != nullptr) {
        if (any_flag(s.flags, TargetScanFlags::NeedLOSToPawns)) return false;
      } else if (any_flag(s.flags, TargetScanFlags::NeedLOSToNonPawns)) {
        return false;
      }
    }
  }
  if ((any_flag(s.flags, TargetScanFlags::NeedThreat) || any_flag(s.flags, TargetScanFlags::NeedAutoTargetable)) &&
      threat_disabled(world_, thing, as_pawn(searcher_))) {
    return false;
  }
  if (any_flag(s.flags, TargetScanFlags::NeedAutoTargetable) && !is_auto_targetable(world_, thing)) return false;
  if (any_flag(s.flags, TargetScanFlags::NeedActiveThreat)) {
    const Faction* faction = world_.find_faction(searcher_.faction);
    if (faction == nullptr || !is_active_threat_to(world_, thing, *faction)) return false;
  }
  const Pawn* pawn = as_pawn(thing);
  if (only_target_machines_ && pawn != nullptr && race_props(*pawn).is_flesh()) return false;
  if (any_flag(s.flags, TargetScanFlags::NeedNonBurning) && is_burning(thing)) return false;
  // A humanlike searcher leaves a CompExplosive whose wick burns alone.
  if (searcher_.def->race.has_value() && searcher_.def->race->intelligence >= Intelligence::Humanlike &&
      thing.explosive.has_value() && thing.explosive->wick_started) {
    return false;
  }
  // The colonist fog test passes: the map has no fog (World, Deferred).
  return true;
}

Thing* best_shooting_attack_target(World& world, Thing& searcher, VerbRef verb, const AttackTargetSearch& search,
                                   Rand& rand) {
  const detail::VerbDefinition definition = detail::require_verb(world, searcher, verb);
  const AttackTargetValidator valid(world, searcher, verb, search);
  if (world.ruleset() == Ruleset::CombatExtended) {
    return ce_find_attack_target_for_ranged_attack(world, searcher, definition, valid, search, rand);
  }
  std::function<bool(Thing&)> inner = [&valid](Thing& thing) { return valid(thing); };
  std::vector<Thing*> targets = searcher.map->attack_targets_cache().get_potential_targets_for(searcher);
  std::erase_if(targets, [&](Thing* t) { return should_ignore_noncombatant(world, searcher, *t, search.flags); });
  if (any_flag(search.flags, TargetScanFlags::NeedReachable)) {
    inner = [&valid, &world, &searcher, &search](Thing& thing) {
      return valid(thing) &&
             attack_target_reachable(world, searcher, thing, search.can_bash_doors, search.can_bash_fences);
    };
  }
  bool any_shootable = false;
  for (Thing* target : targets) {
    if (target->position.in_hor_dist_of(searcher.position, search.max_dist) && inner(*target) &&
        can_shoot_at_from_current_position(world, *target, searcher, verb)) {
      any_shootable = true;
      break;
    }
  }
  if (any_shootable) {
    std::erase_if(targets, [&](Thing* t) {
      return !t->position.in_hor_dist_of(searcher.position, search.max_dist) || !inner(*t);
    });
    if (world.replay_lock != nullptr) {
      if (Thing* locked = world.replay_lock->on_auto_attack_target(world.tick(), searcher)) {
        return locked;
      }
    }
    return random_shooting_target_by_score(world, targets, searcher, definition, rand);
  }
  const bool reachable_if_cant_hit = any_flag(search.flags, TargetScanFlags::NeedReachableIfCantHitFromMyPos);
  const bool need_reachable = any_flag(search.flags, TargetScanFlags::NeedReachable);
  if (!reachable_if_cant_hit || need_reachable) {
    return closest_thing_global(searcher.position, targets, search.max_dist, inner);
  }
  return closest_thing_global(searcher.position, targets, search.max_dist, [&](Thing& thing) {
    return inner(thing) &&
           (attack_target_reachable(world, searcher, thing, search.can_bash_doors, search.can_bash_fences) ||
            can_shoot_at_from_current_position(world, thing, searcher, verb));
  });
}

}  // namespace rwsim::combat
