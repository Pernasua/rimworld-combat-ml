#include "rwsim/combat/combat.hpp"
#include "internal.hpp"
#include "rwsim/combat/apparel_verbs.hpp"

#include <stdexcept>

#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/replay_lock.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat {
namespace {

using detail::VerbDefinition;

// VerbProperties.GetForceMissFactorFor(equipment, crew): a mortar's crew
// scales the radius by MortarMissRadiusFactor.
float force_miss_factor_for(const World& world, const Thing* equipment, const Pawn& crew) {
  if (equipment == nullptr) {
    throw std::logic_error("VerbProperties.GetForceMissFactorFor needs the equipment of a forced-miss verb");
  }
  if (equipment->def->building.has_value() && is_mortar(*equipment->def)) {
    return world.stats->stat_value(crew, world.pack().get<StatDef>("MortarMissRadiusFactor"), true);
  }
  return 1.0f;
}

// Verb_LaunchProjectile.GetForcedMissTarget without even dispersal
// (require_supported_cast rejects it): a random cell of the radial pattern
// within the radius around the target.
Cell forced_miss_target(LocalTarget target, float radius, Rand& rand) {
  const int max_exclusive = gen_radial::num_cells_in_radius(radius);
  const int index = rand.range(0, max_exclusive);
  return target.cell_of() + gen_radial::radial_pattern()[static_cast<std::size_t>(index)];
}

}  // namespace

namespace detail {

bool try_cast_shot_launch_projectile(World& world, Thing& caster, VerbRef ref) {
  const VerbDefinition definition = require_verb(world, caster, ref);
  const VerbProperties& properties = *definition.properties;
  const VerbInstance& state = verb_instance(world, caster, ref);
  const LocalTarget target = state.current_target;
  const bool can_hit_non_target_pawns = state.can_hit_non_target_pawns_now;
  const bool prevent_friendly_fire = state.prevent_friendly_fire;
  if (target.has_thing() && target.thing->map != caster.map) return false;
  const ThingDef* projectile_def = verb_projectile(definition);
  if (projectile_def == nullptr) return false;
  ShootLine line;
  const bool has_line = try_find_shoot_line(world, caster, definition, caster.position, target, line);
  if (properties.stop_burst_without_los && !has_line) return false;
  if (definition.equipment != nullptr && definition.equipment->apparel_charges.has_value()) {
    apparel_used_once(world, *definition.equipment);
  }
  verb_instance(world, caster, ref).last_shot_tick = world.tick();
  // The caster launches with the verb's EquipmentSource (a pawn's weapon, a
  // turret's gun); a manned caster (CompMannable.ManningPawn) launches as its
  // crew, with itself as the equipment.
  Thing* launcher = &caster;
  Thing* equipment = definition.equipment;
  if (const Building* building = as_building(caster);
      building != nullptr && building->mannable.has_value() && manned_now(world, *building)) {
    launcher = world.find(building->mannable->last_man_pawn);
    equipment = &caster;
  }
  if (Building* building = as_building(caster); building != nullptr && building->turret.has_value()) {
    building->turret->loaded_shell = nullptr;
  }
  const Vector3 origin = draw_pos(world, caster);
  Projectile* projectile = as_projectile(make_thing(world, projectile_def));
  if (projectile == nullptr) throw std::logic_error(projectile_def->def_name + " is not a Projectile");
  spawn(world, *projectile, line.source);

  Rand rand = open_stream(world, caster, rng::kProjectileShot);
  LaunchParams params;
  params.launcher = launcher;
  params.origin = origin;
  params.intended_target = target;
  params.prevent_friendly_fire = prevent_friendly_fire;
  params.equipment = equipment;

  const float forced_miss = forced_miss_radius(world, properties);
  if (forced_miss > 0.5f) {
    float radius = forced_miss;
    if (const Pawn* crew = as_pawn(*launcher)) radius *= force_miss_factor_for(world, equipment, *crew);
    const float adjusted = adjusted_forced_miss_radius(radius, target.cell_of() - caster.position);
    if (adjusted > 0.5f) {
      if (world.replay_lock != nullptr) {
        if (const auto locked = world.replay_lock->on_projectile_launch(
                world.tick(), caster, launcher, *projectile_def, target, std::nullopt, std::nullopt)) {
          if (locked->origin) params.origin = {locked->origin->x, origin.y, locked->origin->z};
          params.used_target = locked->used_target;
          params.hit_flags = locked->hit_flags;
          params.locked_live_id = locked->live_projectile_id;
          params.locked_destination = locked->destination;
          params.locked_ticks_to_impact = locked->ticks_to_impact;
          launch(world, *projectile, params, rand);
          return true;
        }
      }
      const Cell miss = forced_miss_target(target, adjusted, rand);
      if (miss != target.cell_of()) {
        ProjectileHitFlags flags = ProjectileHitFlags::NonTargetWorld;
        if (rand.chance(0.5f)) flags = ProjectileHitFlags::All;
        if (!can_hit_non_target_pawns) flags = flags & ~ProjectileHitFlags::NonTargetPawns;
        params.used_target = LocalTarget(miss);
        params.hit_flags = flags;
        launch(world, *projectile, params, rand);
        return true;
      }
    }
  }

  // ShotReport.HitReportFor reads the verb's EquipmentSource, not the crew's equipment.
  const ShotReport report = hit_report_for(world, caster, target, properties, definition.equipment,
                                           effective_range(world, caster, definition),
                                           effective_min_range(world, caster, definition, target));
  Thing* cover = report.random_cover_to_miss_into(rand);
  params.target_cover_def = cover != nullptr ? cover->def : nullptr;
  if (world.replay_lock != nullptr) {
    if (const auto locked = world.replay_lock->on_projectile_launch(
            world.tick(), caster, launcher, *projectile_def, target,
            report.aim_on_target_chance_ignoring_posture, report.pass_cover_chance)) {
      if (locked->origin) params.origin = {locked->origin->x, origin.y, locked->origin->z};
      params.used_target = locked->used_target;
      params.hit_flags = locked->hit_flags;
      params.locked_live_id = locked->live_projectile_id;
      params.locked_destination = locked->destination;
      params.locked_ticks_to_impact = locked->ticks_to_impact;
      launch(world, *projectile, params, rand);
      return true;
    }
  }
  if (properties.can_go_wild && !rand.chance(report.aim_on_target_chance_ignoring_posture)) {
    const bool fly_overhead = projectile_def->projectile && projectile_def->projectile->fly_overhead;
    line.dest = change_dest_to_miss_wild(line.source, line.dest, report.aim_on_target_chance_standard, fly_overhead,
                                         world.map(), rand);
    ProjectileHitFlags flags = ProjectileHitFlags::NonTargetWorld;
    if (rand.chance(0.5f) && can_hit_non_target_pawns) flags = flags | ProjectileHitFlags::NonTargetPawns;
    params.used_target = LocalTarget(line.dest);
    params.hit_flags = flags;
    launch(world, *projectile, params, rand);
    return true;
  }
  if (target.thing != nullptr && target.thing->def->can_benefit_from_cover() &&
      !rand.chance(report.pass_cover_chance)) {
    ProjectileHitFlags flags = ProjectileHitFlags::NonTargetWorld;
    if (can_hit_non_target_pawns) flags = flags | ProjectileHitFlags::NonTargetPawns;
    params.used_target = LocalTarget(cover);
    params.hit_flags = flags;
    launch(world, *projectile, params, rand);
    return true;
  }
  ProjectileHitFlags flags = ProjectileHitFlags::IntendedTarget;
  if (can_hit_non_target_pawns) flags = flags | ProjectileHitFlags::NonTargetPawns;
  if (!target.has_thing() || target.thing->def->fillage() == FillCategory::Full) {
    flags = flags | ProjectileHitFlags::NonTargetWorld;
  }
  params.used_target = target.thing != nullptr ? target : LocalTarget(line.dest);
  params.hit_flags = flags;
  launch(world, *projectile, params, rand);
  return true;
}

}  // namespace detail
}  // namespace rwsim::combat
