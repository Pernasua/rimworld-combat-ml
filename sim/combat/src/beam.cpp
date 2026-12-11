// Verse.Verb_ShootBeam with Verse.Verb_ArcSprayIncinerator and the
// RimWorld.IncineratorSpray thing its warmup spawns. A beam's burst sweeps a
// path of ShotsPerBurst + 1 points across the target (CalculatePath, drawn
// once at the warmup's end); each shot hits the last cell of sight on the
// way to the path point under the sweep, and with beamHitsNeighborCells its
// cardinal neighbours once per burst. The motes, flecks, effecters and
// sounds the beam and the spray maintain are drawing. The caster's map is the
// world's one map, which stays when a hit kills the caster mid-shot.

#include "rwsim/combat/combat.hpp"
#include "internal.hpp"

#include <algorithm>
#include <stdexcept>

#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat {
namespace {

using detail::VerbDefinition;

// Verb_ArcSprayIncinerator.DistanceToLifetimeScalar and BarrelOffset, tweak
// values at their defaults.
constexpr float kDistanceToLifetimeScalar = 5.0f;
constexpr float kBarrelOffset = 5.0f;

bool contains(const std::vector<Cell>& cells, Cell c) { return std::ranges::find(cells, c) != cells.end(); }

void add(std::vector<Cell>& cells, Cell c) {
  if (!contains(cells, c)) cells.push_back(c);
}

// Unity's Vector3.Lerp (t clamped to [0, 1]).
Vector3 lerp(Vector3 a, Vector3 b, float t) {
  return {mathf::lerp(a.x, b.x, t), mathf::lerp(a.y, b.y, t), mathf::lerp(a.z, b.z, t)};
}

// Verb_ShootBeam.InterpolatedPosition: between the path points of the shots
// left and the one before, by ShotProgress (ticksToNextPathStep over
// TicksBetweenBurstShots), moved by how far the target moved since the warmup.
Vector3 interpolated_position(const World& world, const VerbInstance& verb, const VerbProperties& properties) {
  const float progress =
      static_cast<float>(verb.ticks_to_next_path_step) / static_cast<float>(properties.ticks_between_burst_shots);
  const Vector3 moved = detail::center_vector3(world, verb.current_target) - verb.beam_initial_target_position;
  const std::vector<Vector3>& path = verb.beam_path;
  const int from = verb.burst_shots_left;
  const int to = std::min(from + 1, static_cast<int>(path.size()) - 1);
  return lerp(path[static_cast<std::size_t>(from)], path[static_cast<std::size_t>(to)], progress) + moved;
}

// The validator Verb_ShootBeam hands GenSight.LastPointOnLineOfSight: an
// in-bounds cell that can be seen over.
Cell last_point_seen_over(const Map& map, Cell source, Cell target) {
  return gen_sight::last_point_on_line_of_sight(
      source, target, [&map](Cell c) { return c.in_bounds(map.size()) && gen_grid::can_be_seen_over_fast(c, map); },
      true);
}

// Verb_ShootBeam.CalculatePath with addRandomOffset: from the target's left
// side (seen from the caster) to its right across beamWidth, the width shrunk
// below beamFullWidthRange, each point pushed along the line of fire by
// Rand.Value * beamMaxDeviation (and the curvature term).
void calculate_path(const Thing& caster, const VerbProperties& properties, int shots, Vector3 target,
                    VerbInstance& verb, Rand& rand) {
  std::vector<Vector3>& path = verb.beam_path;
  path.clear();
  const Vector3 line = (target - caster.position.to_vector3_shifted()).y_to_0();
  const float magnitude = line.magnitude();
  const Vector3 normalized = line.normalized();
  const Vector3 side = rotated_by(normalized, -90.0f);
  const float width_factor =
      properties.beam_full_width_range > 0.0f ? mathf::min(magnitude / properties.beam_full_width_range, 1.0f) : 1.0f;
  const float step = (properties.beam_width + 1.0f) * width_factor / static_cast<float>(shots);
  Vector3 point = target.y_to_0() - side * properties.beam_width / 2.0f * width_factor;
  path.push_back(point);
  for (int i = 0; i < shots; ++i) {
    const Vector3 deviation = normalized * (rand.value() * properties.beam_max_deviation) - normalized / 2.0f;
    const float wave =
        mathf::sin((static_cast<float>(i) / static_cast<float>(shots) + 0.5f) * mathf::kPi * 57.29578f) *
        properties.beam_curvature;
    const Vector3 curve = wave * -normalized - normalized * properties.beam_max_deviation / 2.0f;
    path.push_back(point + (deviation + curve) * width_factor);
    point = point + side * step;
  }
  verb.beam_path_cells.clear();
  for (const Vector3 p : path) add(verb.beam_path_cells, p.to_cell());
}

// Verb_ShootBeam.TryGetHitCell: the last cell of sight from the source toward
// the cell (the first one that cannot be seen over, else the cell), refused
// inside the minimum range with beamCantHitWithinMinRange.
bool try_get_hit_cell(const Map& map, const VerbProperties& properties, Cell source, Cell target, Cell& hit) {
  const Cell last = last_point_seen_over(map, source, target);
  if (properties.beam_cant_hit_within_min_range && last.distance_to(source) < properties.min_range) {
    hit = Cell(0, 0);
    return false;
  }
  hit = last.is_valid() ? last : target;
  return last.is_valid();
}

// Verb_ShootBeam.ApplyDamage: the beam's damage (beamTotalDamage spread over
// the path's cells, else the damage def's default) to the thing, then a fire
// attached to it on the flammability curve's chance, or for a thing that
// cannot carry one a fire started at the beam's end cell on
// beamChanceToStartFire.
void apply_damage(World& world, Thing& caster, const VerbDefinition& definition, Thing* thing, Cell source,
                  float damage_factor, Rand& rand) {
  const VerbProperties& properties = *definition.properties;
  const VerbInstance& verb = detail::verb_instance(world, caster, definition.ref);
  Cell end = interpolated_position(world, verb, properties).y_to_0().to_cell();
  const Cell last = last_point_seen_over(world.map(), source, end);
  if (last.is_valid()) end = last;
  if (thing == nullptr || properties.beam_damage_def == nullptr) return;
  const DamageDef& damage_def = *properties.beam_damage_def;
  DamageInfo dinfo;
  dinfo.def = &damage_def;
  dinfo.amount = properties.beam_total_damage > 0.0f
                     ? properties.beam_total_damage / static_cast<float>(verb.beam_path_cells.size()) * damage_factor
                     : static_cast<float>(damage_def.default_damage) * damage_factor;
  dinfo.armor_penetration = damage_def.default_armor_penetration;
  dinfo.angle = (verb.current_target.cell_of() - caster.position).angle_flat();
  dinfo.instigator = &caster;
  dinfo.weapon = definition.equipment->def;
  dinfo.intended_target = verb.current_target.thing;
  const SimpleCurve* curve =
      properties.flammability_attach_fire_chance_curve.empty() ? nullptr : &properties.flammability_attach_fire_chance_curve;
  take_damage(world, *thing, dinfo);
  if (can_ever_attach_fire(world, *thing)) {
    const float chance =
        curve != nullptr
            ? curve->evaluate(world.stats->stat_value(*thing, stats::StatDefOf::of(world.pack()).flammability, true))
            : properties.beam_chance_to_attach_fire;
    if (rand.chance(chance)) {
      try_attach_fire(world, *thing, rand.range(properties.beam_fire_size_range.min, properties.beam_fire_size_range.max),
                      &caster);
    }
  } else if (rand.chance(properties.beam_chance_to_start_fire)) {
    try_start_fire_in(world, end,
                      rand.range(properties.beam_fire_size_range.min, properties.beam_fire_size_range.max), &caster,
                      curve);
  }
}

// Verb_ShootBeam.HitCell: one of the cell's buildings, pawns, items and plants
// that is spawned and not covered (VerbUtility.ThingsToHit,
// RandomElementWithFallback) takes the damage, then the ground catches a fire
// of 1 on beamChanceToStartFire.
void hit_cell(World& world, Thing& caster, const VerbDefinition& definition, Cell cell, Cell source,
              float damage_factor, Rand& rand) {
  const Map& map = world.map();
  if (!cell.in_bounds(map.size())) return;
  std::vector<Thing*> things;
  for (Thing* thing : gen_grid::get_thing_list(cell, map)) {
    const ThingCategory category = thing->def->category;
    if ((category == ThingCategory::Building || category == ThingCategory::Pawn || category == ThingCategory::Item ||
         category == ThingCategory::Plant) &&
        thing->spawned && !thing_covered(*thing, map)) {
      things.push_back(thing);
    }
  }
  Thing* thing = things.empty() ? nullptr : things[static_cast<std::size_t>(rand.range(0, static_cast<int>(things.size())))];
  apply_damage(world, caster, definition, thing, source, damage_factor, rand);
  const VerbProperties& properties = *definition.properties;
  if (properties.beam_sets_ground_on_fire && rand.chance(properties.beam_chance_to_start_fire)) {
    try_start_fire_in(world, cell, 1.0f, &caster);
  }
}

// Verb_ArcSprayIncinerator.TryCastShot after its base: one more spray motion,
// whose end scale is drawn and whose lifespan is five ticks per unit of the
// distance from the barrel (five units out of the caster's draw position) to
// the beam's point.
void add_spray_motion(World& world, Thing& caster, const VerbDefinition& definition, Rand& rand) {
  VerbInstance& verb = detail::verb_instance(world, caster, definition.ref);
  const Vector3 point = interpolated_position(world, verb, *definition.properties).y_to_0();
  Vector3 barrel = draw_pos(world, caster);
  barrel = barrel + (point - barrel).normalized() * kBarrelOffset;
  const float distance = (point - barrel).magnitude();
  if (verb.sprayer == nullptr) return;
  // IncineratorProjectileMotion.endScale: (1 + Rand.Range(0.1, 0.4)) times the
  // short-distance factor, which only scales the mote.
  static_cast<void>(rand.range(0.1f, 0.4f));
  verb.sprayer->incinerator_spray->motions.push_back(
      {0, mathf::floor_to_int(distance * kDistanceToLifetimeScalar)});
}

// IncineratorProjectileMotion.Alpha.
float spray_alpha(const IncineratorSprayMotion& motion) {
  return mathf::clamp01(static_cast<float>(motion.ticks) / static_cast<float>(motion.lifespan_ticks));
}

}  // namespace

namespace detail {

Vector3 center_vector3(const World& world, LocalTarget target) {
  if (target.thing != nullptr) {
    if (target.thing->spawned) return draw_pos(world, *target.thing);
    if (target.thing->spawned_or_any_parent_spawned()) return target.thing->position_held().to_vector3_shifted();
    return target.thing->position.to_vector3_shifted();
  }
  if (target.cell.is_valid()) return target.cell.to_vector3_shifted();
  return {};
}

bool is_beam_verb(const VerbProperties& properties) {
  return properties.verb_class == "Verb_ShootBeam" || properties.verb_class == "Verb_ArcSprayIncinerator";
}

void beam_warmup_complete(World& world, Thing& caster, const VerbDefinition& definition) {
  const VerbProperties& properties = *definition.properties;
  // Verb_ArcSprayIncinerator.WarmupComplete spawns its spray before the base.
  Thing* sprayer = nullptr;
  if (properties.verb_class == "Verb_ArcSprayIncinerator") {
    sprayer = &make_thing(world, &world.pack().get<ThingDef>("IncineratorSpray"));
    sprayer->incinerator_spray.emplace();
    spawn(world, *sprayer, caster.position);
  }
  VerbInstance& verb = verb_instance(world, caster, definition.ref);
  if (sprayer != nullptr) verb.sprayer = sprayer;
  const int shots = shots_per_burst(properties);
  verb.burst_shots_left = shots;
  verb.state = VerbState::Bursting;
  const Vector3 target = detail::center_vector3(world, verb.current_target);
  verb.beam_initial_target_position = target;
  Rand rand = open_stream(world, caster, rng::kBeam);
  calculate_path(caster, properties, shots, target, verb, rand);
  verb.beam_hit_cells.clear();
  try_cast_next_burst_shot(world, caster, definition.ref);
  verb_instance(world, caster, definition.ref).ticks_to_next_path_step = properties.ticks_between_burst_shots;
}

bool try_cast_shot_beam(World& world, Thing& caster, const VerbDefinition& definition) {
  const VerbProperties& properties = *definition.properties;
  Rand rand = open_stream(world, caster, rng::kBeam);
  const bool cast = [&] {
    const VerbInstance& verb = verb_instance(world, caster, definition.ref);
    const LocalTarget target = verb.current_target;
    if (target.thing != nullptr && target.thing->map != caster.map) return false;
    ShootLine line;
    const bool found = try_find_shoot_line(world, caster, definition, caster.position, target, line);
    if (properties.stop_burst_without_los && !found) return false;
    // CompChangeableProjectile and CompApparelReloadable: no beam weapon has them.
    VerbInstance& shot = verb_instance(world, caster, definition.ref);
    shot.last_shot_tick = world.tick();
    shot.ticks_to_next_path_step = properties.ticks_between_burst_shots;
    const Cell target_cell = interpolated_position(world, shot, properties).y_to_0().to_cell();
    Cell hit;
    const bool hits = try_get_hit_cell(world.map(), properties, line.source, target_cell, hit);
    if (world.listener != nullptr) {
      world.listener->beam_shot(world, caster, target, line.source, hits ? hit : Cell::invalid());
    }
    if (!hits) return true;
    hit_cell(world, caster, definition, hit, line.source, 1.0f, rand);
    if (properties.beam_hits_neighbor_cells) {
      add(verb_instance(world, caster, definition.ref).beam_hit_cells, hit);
      // GetBeamHitNeighbourCells is lazy: each neighbour's sight is checked
      // after the hits before it.
      for (const Cell offset : gen_adj::kCardinalDirections) {
        const Cell neighbour = hit + offset;
        if (!neighbour.in_bounds(world.map().size())) continue;
        if (properties.beam_hits_neighbor_cells_requires_los &&
            !gen_sight::line_of_sight(line.source, neighbour, world.map())) {
          continue;
        }
        const VerbInstance& current = verb_instance(world, caster, definition.ref);
        if (contains(current.beam_hit_cells, neighbour)) continue;
        const float factor = contains(current.beam_path_cells, neighbour) ? 1.0f : 0.5f;
        hit_cell(world, caster, definition, neighbour, line.source, factor, rand);
        add(verb_instance(world, caster, definition.ref).beam_hit_cells, neighbour);
      }
    }
    return true;
  }();
  if (properties.verb_class == "Verb_ArcSprayIncinerator") add_spray_motion(world, caster, definition, rand);
  return cast;
}

}  // namespace detail

void incinerator_spray_tick(World& world, Thing& spray) {
  IncineratorSprayState& state = *spray.incinerator_spray;
  for (IncineratorSprayMotion& motion : state.motions) {
    const bool was_complete = mathf::approximately(spray_alpha(motion), 1.0f);
    ++motion.ticks;
    if (!was_complete && mathf::approximately(spray_alpha(motion), 1.0f)) ++state.num_complete;
  }
  if (state.num_complete >= static_cast<int>(state.motions.size())) destroy(world, spray);
}

}  // namespace rwsim::combat
