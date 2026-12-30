// RimWorld.AbilityComp and CompAbilityEffect. Keep target validation,
// AI targeting and application together so the UI and job paths agree.
// Caster and target state belong to the corresponding combat systems.

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "ability_internal.hpp"
#include "ce_internal.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_explosion.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/ce_trajectory.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/explosion.hpp"
#include "rwsim/combat/mech_support.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/dotnet_sort.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/health/hemogen.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/dormancy.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/thing_utility.hpp"

namespace rwsim::combat::detail {
namespace {

[[noreturn]] void unported(const AbilityCompProperties& props, std::string_view member) {
  throw std::logic_error(props.comp_class + "." + std::string(member) +
                         " is not ported yet (docs/ARCHITECTURE.md, Deferred (combat))");
}

const CompProperties_AbilityEffect& effect_props(const AbilityCompProperties& props) {
  const auto* effect = props.as<CompProperties_AbilityEffect>();
  if (effect == nullptr) {
    throw std::logic_error("ability comp " + props.comp_class + " has properties " + props.class_name +
                           ", which are no CompProperties_AbilityEffect");
  }
  return *effect;
}

template <class Props>
const Props& props_as(const AbilityCompProperties& props) {
  const Props* typed = props.as<Props>();
  if (typed == nullptr) {
    throw std::logic_error("ability comp " + props.comp_class + " has properties " + props.class_name +
                           " instead of " + std::string(Props::kClassName));
  }
  return *typed;
}

Pawn* target_pawn(LocalTarget target) { return target.thing != nullptr ? as_pawn(*target.thing) : nullptr; }

float pawn_stat(const World& world, const Pawn& pawn, const StatDef& stat) {
  if (world.stats == nullptr) throw std::logic_error("abilities require World.stats");
  return world.stats->stat_value(pawn, stat, true);
}

// Pawn.DevelopmentalStage.Baby().
bool is_baby(const Pawn& pawn) {
  const LifeStageDef* stage = cur_life_stage(pawn);
  return stage != nullptr && has_flag(stage->developmental_stage, DevelopmentalStage::Baby);
}

// CompAbilityEffect_WithDuration.GetDurationSeconds.
float duration_seconds(const World& world, const Pawn& caster, const AbilityState& ability,
                       const CompProperties_AbilityEffectWithDuration& props, const Pawn& target, Rand& rand) {
  if (!(props.duration_seconds_override == FloatRange{0.0f, 0.0f})) {
    return props.duration_seconds_override.random_in_range(rand);
  }
  float seconds = effect_duration_seconds(world, caster, *ability.def);
  if (props.duration_multiplier != nullptr) seconds *= pawn_stat(world, target, *props.duration_multiplier);
  return seconds;
}

// CompAbilityEffect.Apply: the goodwill impact on a non-hostile faction is
// diplomacy, outside a fight; the clamor; the sound and message are
// presentation.
void base_apply(World& world, Pawn& caster, const CompProperties_AbilityEffect& props, LocalTarget target) {
  if (props.clamor_type != nullptr && world.listener != nullptr) {
    world.listener->ability_clamor(world, caster, target.cell_of(), static_cast<float>(props.clamor_radius),
                                   *props.clamor_type);
  }
}

// CompAbilityEffect.Valid.
bool base_valid(const CompProperties_AbilityEffect& props, LocalTarget target) {
  if (const Pawn* pawn = target_pawn(target)) {
    if (!props.can_target_baby && is_baby(*pawn)) return false;
    if (!props.can_target_bosses && kind_def_of(*pawn).is_boss) return false;
  }
  return true;
}

// CompAbilityEffect_GiveHediff.ApplyInner and GiveHediffPsychic.TryResist.
void give_hediff_inner(World& world, Pawn& caster, const AbilityState& ability,
                       const CompProperties_AbilityGiveHediff& props, Pawn* target, Rand& rand) {
  if (target == nullptr) return;
  if (props.as<CompProperties_AbilityGiveHediffPsychic>() != nullptr &&
      rand.chance(1.0f - pawn_stat(world, *target, world.pack().get<StatDef>("PsychicSensitivity")))) return;
  if (props.hediff_def == nullptr) throw std::logic_error("CompAbilityEffect_GiveHediff without a hediffDef");
  if (props.replace_existing) {
    if (const HediffRecord* existing = health::first_hediff_of_def(*target, *props.hediff_def)) {
      health::remove_hediff(world, *target, existing->load_id);
    }
  }
  HediffRecord hediff = health::make_hediff(world, *target, *props.hediff_def,
                                            props.only_brain ? health::brain(*target) : nullptr);
  if (health::has_disappears_comp(hediff)) {
    hediff.ticks_to_disappear =
        ticks::seconds_to_ticks(duration_seconds(world, caster, ability, props, *target, rand));
  }
  if (props.severity >= 0.0f) health::hediff_severity_set(world, *target, hediff, props.severity);
  // HediffComp_Link is not modelled: make_hediff refuses a hediff with it.
  const BodyPartRecord* part = health::part_of(*target, hediff);
  health::add_hediff(world, *target, std::move(hediff), part);
}

// CompAbilityEffect_FireSpew.AffectedCells: the cells of the fire cone
// toward the target at the comp's range, each within the range and with a
// shot line from the caster, then the Bresenham line to the cone's end.
std::vector<Cell> fire_spew_affected_cells(World& world, Pawn& caster, const AbilityState& ability,
                                           const CompProperties_AbilityFireSpew& props, LocalTarget target) {
  std::vector<Cell> cells;
  const Map& map = world.map();
  const Vector3 origin = caster.position.to_vector3_shifted().y_to_0();
  Cell end = target.cell_of().clamp_inside_map(map.size());
  if (caster.position == end) return cells;
  const float length = (end - caster.position).length_horizontal();
  const float dir_x = static_cast<float>(end.x - caster.position.x) / length;
  const float dir_z = static_cast<float>(end.z - caster.position.z) / length;
  end.x = mathf::round_to_int(static_cast<float>(caster.position.x) + dir_x * props.range);
  end.z = mathf::round_to_int(static_cast<float>(caster.position.z) + dir_z * props.range);
  const Vector3 right{1.0f, 0.0f, 0.0f};
  const Vector3 up{0.0f, 1.0f, 0.0f};
  const float end_angle = vector3_signed_angle(end.to_vector3_shifted().y_to_0() - origin, right, up);
  const float half_width = props.line_width_end / 2.0f;
  const float hypotenuse = mathf::sqrt(mathf::pow((end - caster.position).length_horizontal(), 2.0f) +
                                       mathf::pow(half_width, 2.0f));
  const float half_angle = 57.29578f * mathf::asin(half_width / hypotenuse);
  const VerbDefinition definition = ability_verb_definition(caster, ability);
  const auto can_use_cell = [&](Cell c) {
    if (!c.in_bounds(map.size())) return false;
    if (c == caster.position) return false;
    if (!props.can_hit_filled_cells && gen_grid::filled(c, map)) return false;
    if (!c.in_hor_dist_of(caster.position, props.range)) return false;
    ShootLine line;
    return try_find_shoot_line(world, caster, definition, caster.position, LocalTarget(c), line);
  };
  const int count = gen_radial::num_cells_in_radius(props.range);
  const auto& pattern = gen_radial::radial_pattern();
  for (int i = 0; i < count; ++i) {
    const Cell c = caster.position + pattern[static_cast<std::size_t>(i)];
    if (!can_use_cell(c)) continue;
    const float angle = vector3_signed_angle(c.to_vector3_shifted().y_to_0() - origin, right, up);
    if (mathf::abs(mathf::delta_angle(angle, end_angle)) <= half_angle) cells.push_back(c);
  }
  // GenSight.BresenhamCellsBetween(caster, end).
  int x0 = caster.position.x;
  int z0 = caster.position.z;
  const int dx = mathf::abs(end.x - x0);
  const int sx = x0 < end.x ? 1 : -1;
  const int dz = -mathf::abs(end.z - z0);
  const int sz = z0 < end.z ? 1 : -1;
  int error = dx + dz;
  for (int guard = 1000; guard > 0; --guard) {
    const Cell c(x0, z0);
    if (std::ranges::find(cells, c) == cells.end() && can_use_cell(c)) cells.push_back(c);
    if (x0 == end.x && z0 == end.z) break;
    const int doubled = 2 * error;
    if (doubled >= dz) {
      error += dz;
      x0 += sx;
    }
    if (doubled <= dx) {
      error += dx;
      z0 += sz;
    }
  }
  return cells;
}

// CompAbilityEffect_Wallraise.AffectedCells: the pattern's cells around the
// target that lie on the map, in the pattern's order.
std::vector<Cell> wallraise_cells(const Map& map, const CompProperties_AbilityWallraise& props, LocalTarget target) {
  std::vector<Cell> cells;
  for (const IntVec2 offset : props.pattern) {
    const Cell c = target.cell_of() + Cell(offset.x, offset.z);
    if (c.in_bounds(map.size())) cells.push_back(c);
  }
  return cells;
}

// CompAbilityEffect_Wallraise.Valid.
bool wallraise_valid(World& world, const CompProperties_AbilityWallraise& props, LocalTarget target) {
  const Map& map = world.map();
  const std::vector<Cell> cells = wallraise_cells(map, props, target);
  if (std::ranges::any_of(cells, [&](Cell c) { return gen_grid::filled(c, map); })) return false;
  if (std::ranges::any_of(cells, [&](Cell c) { return !gen_grid::standable(c, map); })) return false;
  for (const Cell c : cells) {
    for (const Thing* thing : map.thing_grid().things_list_at(c)) {
      if (!thing->def->destroyable) return false;
    }
  }
  return true;
}

// CompAbilityEffect_Teleport.CanSkipTarget.
bool can_skip_target(const World& world, const CompProperties_AbilityTeleport& props, LocalTarget target) {
  if (const Pawn* pawn = target_pawn(target)) {
    if (body_size(*pawn) > props.max_body_size) return false;
    if (kind_def_of(*pawn).skip_resistant) return false;
  }
  static_cast<void>(world);
  return true;
}

// CompAbilityEffect_WithDest.CanTeleportThingTo.
bool can_teleport_thing_to(const Map& map, Cell cell) {
  if (!cell.in_bounds(map.size())) return false;
  if (const Building* edifice = gen_grid::get_edifice(cell, map)) {
    const bool item_or_eat_surface =
        edifice->def->surface_type == SurfaceType::Item || edifice->def->surface_type == SurfaceType::Eat;
    const bool open_door = edifice->door.has_value() && edifice->door->open;
    if (!item_or_eat_surface && !open_door) return false;
  }
  for (const Thing* thing : map.thing_grid().things_list_at(cell)) {
    if (thing->def->category == ThingCategory::Item) return false;
  }
  return true;
}

// CompAbilityEffect_WithDest.CanPlaceSelectedTargetAt.
bool can_place_selected_target_at(World& world, const Pawn& caster, LocalTarget selected, LocalTarget destination) {
  const Map& map = world.map();
  const Cell cell = destination.cell_of();
  if (const Pawn* pawn = target_pawn(selected)) {
    if (const Building* door = gen_grid::get_door(cell, map); door != nullptr && !can_physically_pass(world, *door, *pawn)) {
      return false;
    }
    if (pawn->spawned && !gen_grid::impassable(cell, map)) return gen_grid::walkable_by(cell, map, pawn);
    return false;
  }
  static_cast<void>(caster);
  return can_teleport_thing_to(map, cell);
}

// CompAbilityEffect_WithDest.GetDestination: the caster's interaction cell
// (Caster), a random cell around the target (RandomInRange: the radial cells
// out to randomRange.max, those nearer than randomRange.min left out, each
// standable and, when the comp requires it, in line of sight from the
// target's cell; no cell is fogged in the sim), or the target itself
// (Selected). Invalid when no random cell qualifies (the game's message is
// presentation).
LocalTarget get_destination(World& world, Pawn& caster, const CompProperties_EffectWithDest& props, LocalTarget target,
                            Rand& rand) {
  const Map& map = world.map();
  switch (props.destination) {
    case AbilityEffectDestination::Caster:
      return LocalTarget(interaction_cell(caster));
    case AbilityEffectDestination::RandomInRange: {
      std::vector<Cell> cells;
      const Cell center = target.cell_of();
      const int count = gen_radial::num_cells_in_radius(props.random_range.max);
      const auto& pattern = gen_radial::radial_pattern();
      for (int i = 0; i < count; ++i) {
        const Cell offset = pattern[static_cast<std::size_t>(i)];
        if (offset.length_horizontal() < props.random_range.min) continue;
        const Cell c = center + offset;
        if (!gen_grid::standable(c, map)) continue;
        if (props.requires_line_of_sight && !gen_sight::line_of_sight(center, c, map)) continue;
        cells.push_back(c);
      }
      if (cells.empty()) return LocalTarget::invalid();
      // GenCollection.RandomElement.
      return LocalTarget(cells[static_cast<std::size_t>(rand.range(0, static_cast<int>(cells.size())))]);
    }
    case AbilityEffectDestination::Selected:
      return target;
  }
  throw std::logic_error("unknown AbilityEffectDestination");
}

// CompAbilityEffect_Teleport.Apply. The skip effecters and the flecks of the
// pre-cast action are drawing; their sprayers' draws are left out
// (docs/ARCHITECTURE.md, Approximations (combat)). Fog, the skip used signal
// (quests) and the battle log are outside a fight.
void teleport_apply(World& world, Pawn& caster, const CompProperties_AbilityTeleport& props, LocalTarget target,
                    LocalTarget dest, Rand& rand) {
  if (!target.has_thing()) return;
  base_apply(world, caster, props, target);
  const LocalTarget destination = get_destination(world, caster, props, dest.is_valid() ? dest : target, rand);
  if (!destination.is_valid()) return;
  Thing& thing = *target.thing;
  // CompCanBeDormant.WakeUp does nothing for an awake thing; a dormant one
  // (a mechanoid cluster's) would notify its lord, which the sim does not
  // model.
  if (thing.def->comp_properties<CompProperties_CanBeDormant>() != nullptr && !comp_can_be_dormant_awake(world, thing)) {
    throw std::logic_error("skipping dormant " + describe(thing) + " wakes it (CompCanBeDormant.WakeUp), which is deferred");
  }
  set_position(thing, destination.cell_of());
  if (Pawn* pawn = as_pawn(thing)) {
    combat::stun_for(*pawn, props.stun_ticks.random_in_range(rand));
    notify_teleported(world, *pawn);
  }
  if (props.dest_clamor_type != nullptr && world.listener != nullptr) {
    world.listener->ability_clamor(world, caster, target.cell_of(), static_cast<float>(props.dest_clamor_radius),
                                   *props.dest_clamor_type);
  }
}

// CompAbilityEffect_Wallraise.Apply: the items on the cells are lifted off,
// a RaisedRocks spawns on each cell (GenSpawn.Spawn: a pawn there moves to
// the nearest cell it can stand on and loses its job, Pawn_PathFollower.
// TryRecoverFromUnwalkablePosition), then each item returns to the first of
// the nine radial cells around its old cell that is walkable and empty, or,
// with none, goes through GenPlace.TryPlaceThing(Near) from its old cell; an
// item no spot takes stays off the map, as in the game. The
// thick dust puff on each cell is drawing, and its draws (the comp's scale,
// FleckMaker.ThrowDustPuffThick's rotation, angle and speed, the fleck's
// setup) are the last of the activation's stream, so they are left out; the
// skip used signal is a quest's.
void wallraise_apply(World& world, Pawn& caster, const CompProperties_AbilityWallraise& props, LocalTarget target) {
  base_apply(world, caster, props, target);
  Map& map = world.map();
  const std::vector<Cell> cells = wallraise_cells(map, props, target);
  std::vector<Thing*> items;
  for (const Cell c : cells) {
    for (Thing* thing : map.thing_grid().things_list_at(c)) {
      if (thing->def->category == ThingCategory::Item) items.push_back(thing);
    }
  }
  for (Thing* item : items) despawn(world, *item);
  const ThingDef& rocks = world.pack().get<ThingDef>("RaisedRocks");
  for (const Cell c : cells) spawn(world, make_thing(world, &rocks), c);
  const auto& pattern = gen_radial::radial_pattern();
  for (Thing* item : items) {
    Cell free = Cell::invalid();
    for (int i = 0; i < 9; ++i) {
      const Cell c = item->position + pattern[static_cast<std::size_t>(i)];
      if (c.in_bounds(map.size()) && gen_grid::walkable(c, map) && map.thing_grid().things_list_at(c).empty()) {
        free = c;
        break;
      }
    }
    if (free.is_valid()) {
      spawn(world, *item, free);
    } else {
      try_place_thing(world, *item, item->position, ThingPlaceMode::Near);
    }
  }
}

// float.Epsilon, the smallest positive float.
constexpr float kFloatEpsilon = std::numeric_limits<float>::denorm_min();

// Ability.HemogenCost: the hemogenCost of the ability's first
// CompAbilityEffect_HemogenCost, else 0.
float ability_hemogen_cost(const AbilityDef& def) {
  for (const Poly<AbilityCompProperties>& comp : def.comps) {
    if (comp->comp == AbilityCompClass::HemogenCost) return props_as<CompProperties_AbilityHemogenCost>(*comp).hemogen_cost;
  }
  return 0.0f;
}

// CompAbilityEffect_HemogenCost.TotalHemogenCostOfQueuedAbilities: the
// hemogen cost of the ability whose verb the current job uses, then of each
// queued job's (every ability verb is a Verb_CastAbility).
float total_hemogen_cost_of_queued_abilities(const World& world, const Pawn& caster) {
  const auto cost_of = [&](const Job& job) {
    const AbilityState* ability = ability_of_verb(caster, job.verb_to_use);
    return ability != nullptr ? ability_hemogen_cost(*ability->def) : 0.0f;
  };
  float total = caster.ai.cur_job ? cost_of(*caster.ai.cur_job) : 0.0f;
  for (const QueuedJob& queued : caster.ai.job_queue) {
    // A queued null job's read raises the game's NullReferenceException outside observer queries.
    if (queued.null_job()) {
      if (world.observer_reads()) return std::numeric_limits<float>::infinity();
      throw GameNullReference("CompAbilityEffect_HemogenCost.TotalHemogenCostOfQueuedAbilities, a queued null job");
    }
    total += cost_of(queued.job);
  }
  return total;
}

// CompAbilityEffect_HemogenCost.HasEnoughHemogen.
bool has_enough_hemogen(const Pawn& caster, const CompProperties_AbilityHemogenCost& props) {
  const GeneRecord* hemogen = health::hemogen_gene(caster);
  return hemogen != nullptr && !(hemogen->resource_cur < props.hemogen_cost);
}

// CompAbilityEffect_SprayLiquid.AffectedCells: the target's cell first, then,
// for more than one cell, its 8 neighbours (GenAdj.AdjacentCells; from 10
// cells on, the first numCellsToHit + 5 of the radial pattern), sorted by how
// well each lines up with the spray (the dot product of the directions to it
// from the caster and from the target, highest first, with .NET's unstable
// List.Sort); of the first numCellsToHit, those on the map, not filled (an
// open door excepted), that the ability's verb has a shot line to from the
// caster's cell, whatever the range.
std::vector<Cell> spray_liquid_affected_cells(World& world, Pawn& caster, const AbilityState& ability,
                                              const CompProperties_AbilitySprayLiquid& props, LocalTarget target) {
  struct CellDot {
    Cell cell;
    float dot = 0.0f;
  };
  const Cell target_cell = target.cell_of();
  std::vector<CellDot> cell_dots{{target_cell, 999.0f}};
  if (props.num_cells_to_hit > 1) {
    const Vector3 from_caster = caster.position.to_vector3_shifted().y_to_0();
    const Vector3 from_target = target_cell.to_vector3_shifted().y_to_0();
    const bool adjacent = props.num_cells_to_hit < 10;
    const int count = adjacent ? 8 : props.num_cells_to_hit + 5;
    for (int i = 0; i < count; ++i) {
      const Cell offset = adjacent ? gen_adj::kAdjacentCells[static_cast<std::size_t>(i)]
                                   : gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
      const Cell c = target_cell + offset;
      const Vector3 v = c.to_vector3_shifted().y_to_0();
      cell_dots.push_back({c, dot((v - from_caster).normalized(), (v - from_target).normalized())});
    }
    dotnet::sort(cell_dots, [](const CellDot& a, const CellDot& b) { return dotnet::compare_to(0.0f - a.dot, 0.0f - b.dot); });
  }
  const Map& map = world.map();
  const VerbDefinition definition = ability_verb_definition(caster, ability);
  std::vector<Cell> cells;
  const int take = std::min(static_cast<int>(cell_dots.size()), props.num_cells_to_hit);
  for (int i = 0; i < take; ++i) {
    const Cell c = cell_dots[static_cast<std::size_t>(i)].cell;
    if (!c.in_bounds(map.size())) continue;
    if (gen_grid::filled(c, map)) {
      const Building* door = gen_grid::get_door(c, map);
      if (door == nullptr || !door->door->open) continue;
    }
    const LocalTarget cell_target(c);
    if (find_shoot_line_from_to(world, caster, caster.position, cell_target, *definition.properties,
                                effective_range(world, caster, definition),
                                effective_min_range(world, caster, definition, cell_target), true)) {
      cells.push_back(c);
    }
  }
  return cells;
}

// The launch of an ability's projectile (CompAbilityEffect_LaunchProjectile
// and CompAbilityEffect_SprayLiquid): GenSpawn.Spawn at the caster's cell,
// then Projectile.Launch from the caster's draw position at the target with
// only IntendedTarget hits and the ability verb's preventFriendlyFire.
void launch_ability_projectile(World& world, Pawn& caster, const AbilityState& ability, const ThingDef& projectile_def,
                               LocalTarget target, Rand& rand) {
  Projectile* projectile = as_projectile(make_thing(world, &projectile_def));
  if (projectile == nullptr) throw std::logic_error(projectile_def.def_name + " is not a Projectile");
  spawn(world, *projectile, caster.position);
  LaunchParams params;
  params.launcher = &caster;
  params.origin = draw_pos(world, caster);
  params.used_target = target;
  params.intended_target = target;
  params.hit_flags = ProjectileHitFlags::IntendedTarget;
  params.prevent_friendly_fire = ability.verb.prevent_friendly_fire;
  launch(world, *projectile, params, rand);
}

// Harmony_CompAbilityEffect_LaunchProjectile.Prefix: an ability projectile of
// a ProjectileCE class whose properties are ProjectilePropertiesCE (the
// Combat Extended pack's piercing spine) launches as Combat Extended's;
// every other keeps CompAbilityEffect_LaunchProjectile.LaunchProjectile.
bool launches_ce_projectile(const ThingDef& projectile_def) {
  return is_a(projectile_def.thing_class, "ProjectileCE") && projectile_def.projectile.has_value() &&
         projectile_def.projectile->ce != nullptr;
}

// GenThing.TrueCenter: a pawn's DrawPos, another thing's footprint centre.
Vector3 true_center_of(const World& world, const Thing& thing) {
  if (as_pawn(thing) != nullptr) return draw_pos(world, thing);
  return true_center(thing.position, thing.rotation, thing.def->size, thing.def->altitude());
}

// The prefix's launch, then CE_Utility.LaunchProjectileCE: from the caster's
// TrueCenter at its CollisionVertical shot height toward the target's
// TrueCenter (a cell's centre) at the target's shot height (none for a cell),
// at the trajectory worker's ShotAngle and ShotRotation and the projectile's
// speed. The projectile spawns on the caster's cell; its ExactPosition takes
// the origin as Unity converts a Vector2, (x, z, 0), which moves it to that
// cell of row 0 until the launch sets it again; it cannot hit the caster,
// collides from a cell away, aims at the target with no mount and an
// AccuracyFactor of 1, and flies with the caster as its launcher and its
// equipment (so the RangedWeapon multipliers of its damage and penetration
// are the caster's). The launch's draws continue the ability's stream.
void launch_ability_projectile_ce(World& world, Pawn& caster, const ThingDef& projectile_def, LocalTarget target,
                                  Rand& rand) {
  const ProjectileProperties& props = *projectile_def.projectile;
  Vector3 source = true_center_of(world, caster);
  source.y = ce::collision_vertical(world, &caster).shot_height;
  Vector3 aim = target.thing != nullptr ? true_center_of(world, *target.thing) : target.cell.to_vector3_shifted();
  aim.y = ce::collision_vertical(world, target.thing).shot_height;
  const float shot_angle = ce::shot_angle(props, source, aim, std::nullopt);
  const float shot_rotation = ce::shot_rotation(source, aim);
  Thing& projectile = make_thing(world, &projectile_def);
  spawn(world, projectile, caster.position);
  const Vector2 origin(source.x, source.z);
  ce::set_exact_position(projectile, Vector3{origin.x, origin.y, 0.0f});
  ProjectileCeState& state = ce::state_of(projectile);
  state.can_target_self = false;
  state.min_collision_distance = 1.0f;
  state.intended_target = target;
  state.mount = nullptr;
  state.accuracy_factor = 1.0f;
  ce::CeLaunchParams params;
  params.launcher = &caster;
  params.origin = origin;
  params.shot_angle = shot_angle;
  params.shot_rotation = shot_rotation;
  params.shot_height = source.y;
  params.shot_speed = props.speed;
  params.equipment = &caster;
  ce::launch(world, projectile, params, rand);
}

// CompAbilityEffect_Burner's pre-cast action, five ticks before the cast: an
// IncineratorSpray spawns at the caster's cell (taking a thing id), and each
// of numStreams flame streams in a cone toward the target, drawn as a mote,
// adds a motion to it when the stream's end (the last cell seen over from the
// caster's cell toward the stream's reach) lies ahead: its lifespan is five
// ticks per unit of distance to the end, give or take lifespanNoise. The
// spray is destroyed once its motions complete. The motes, their scales and
// the effecters are drawing (the scales' draws are kept, in their place).
void burner_pre_cast(World& world, Pawn& caster, const CompProperties_AbilityBurner& props, LocalTarget target) {
  const Map& map = world.map();
  const Vector3 drawn = draw_pos(world, caster);
  const Cell origin = drawn.y_to_0().to_cell();
  Thing& spray = make_thing(world, &world.pack().get<ThingDef>("IncineratorSpray"));
  spray.incinerator_spray.emplace();
  spawn(world, spray, origin);
  const Vector3 toward = (center_vector3(world, target) - drawn).normalized();
  Rand rand = open_stream(world, caster, rng::kAbility);
  for (int i = 0; i < props.num_streams; ++i) {
    const float angle = rand.range(-props.cone_size_degrees, props.cone_size_degrees);
    const Vector3 stream = rotated_by(toward, angle);
    const Vector3 reach = drawn + stream * (props.range + rand.value() * props.range_noise);
    Cell end = gen_sight::last_point_on_line_of_sight(
        origin, reach.to_cell(), [&](Cell c) { return gen_grid::can_be_seen_over_fast(c, map); }, true);
    if (!end.is_valid()) end = reach.to_cell();
    const float distance = (end.to_vector3() - drawn).magnitude();
    if (dot((end.to_vector3() - drawn).normalized(), stream) <= 0.5f) continue;
    // IncineratorProjectileMotion.startScale and endScale.
    static_cast<void>(rand.range(0.8f, 1.2f));
    static_cast<void>(rand.range(0.1f, 0.4f));
    const int lifespan = mathf::floor_to_int(distance * 5.0f) + rand.range(-props.lifespan_noise, props.lifespan_noise);
    spray.incinerator_spray->motions.push_back({0, lifespan});
  }
}

// AbilityUtility.ValidateHasTendableWound (showMessages off): an injury or a
// missing part that is tendable now.
bool has_tendable_wound(const Pawn& pawn) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if ((health::is_injury(hediff) || health::is_missing_part(hediff)) && health::tendable_now(pawn, hediff)) {
      return true;
    }
  }
  return false;
}

// CompAbilityEffect_Coagulate.Apply: the base, then for a target pawn each
// injury and missing part tendable now, from the last hediff to the first,
// tended with a quality drawn in tendQualityRange (FloatRange.RandomInRange,
// on the caster's ability stream) and the range's TrueMax as the cap
// (Hediff.Tended, batch position 1: health's tended, which draws the tend's
// own variance on the patient's stream). The count mote and the fleck are
// presentation.
void coagulate_apply(World& world, Pawn& caster, const CompProperties_AbilityCoagulate& props, LocalTarget target,
                     Rand& rand) {
  base_apply(world, caster, props, target);
  Pawn* pawn = target_pawn(target);
  if (pawn == nullptr) return;
  const float max_quality = std::max(props.tend_quality_range.min, props.tend_quality_range.max);
  // The live list read by index from its end, as the game's loop reads it.
  for (std::size_t i = pawn->health.hediffs.size(); i-- > 0;) {
    const HediffRecord& hediff = pawn->health.hediffs.at(i);
    if (!(health::is_injury(hediff) || health::is_missing_part(hediff)) || !health::tendable_now(*pawn, hediff)) {
      continue;
    }
    const int load_id = hediff.load_id;
    const float quality = props.tend_quality_range.random_in_range(rand);
    health::tended(world, *pawn, load_id, quality, max_quality);
  }
}

}  // namespace

void require_modelled_comp(const AbilityDef& def, const AbilityCompProperties& props) {
  if (props.comp == AbilityCompClass::Other) {
    throw std::logic_error("ability " + def.def_name + " has comp " +
                           (props.comp_class.empty() ? props.class_name : props.comp_class) +
                           ", which is outside the sim's abilities");
  }
}

bool comp_can_cast(const AbilityState& ability, const AbilityCompProperties& props) {
  return props.comp != AbilityCompClass::ResurrectMech || ability.resurrection_charges > 0;
}

bool comp_gizmo_disabled(const World& world, const Pawn& caster, const AbilityCompProperties& props) {
  // CompAbilityEffect_HemogenCost.GizmoDisabled: no hemogen gene, less
  // hemogen than the cost, or less than the cost with the queued abilities'.
  // Outside the suite, MustBeCapableOf, StartRitual and
  // TransferEntropy override it too. The other vanilla comps keep
  // AbilityComp's false.
  if (props.comp == AbilityCompClass::HemogenCost) {
    const float cost = props_as<CompProperties_AbilityHemogenCost>(props).hemogen_cost;
    const GeneRecord* hemogen = health::hemogen_gene(caster);
    if (hemogen == nullptr || hemogen->resource_cur < cost) return true;
    const float total = cost + total_hemogen_cost_of_queued_abilities(world, caster);
    return !std::isfinite(total) || (cost > kFloatEpsilon && total > hemogen->resource_cur);
  }
  if (props.comp == AbilityCompClass::RequiresCapacity) {
    // CompAbility_RequiresCapacity.GizmoDisabled: the caster is not capable
    // of the capacity (PawnCapacitiesHandler.CapableOf).
    const PawnCapacityDef* capacity = props_as<CompProperties_AbilityRequiresCapacity>(props).capacity;
    if (capacity == nullptr) throw std::logic_error("CompAbility_RequiresCapacity without a capacity");
    return !health::capable_of(world, caster, *capacity);
  }
  if (props.comp == AbilityCompClass::Other) {
    for (const std::string_view overriding : {"CompAbilityEffect_MustBeCapableOf",
                                              "CompAbilityEffect_StartRitual", "CompAbilityEffect_TransferEntropy"}) {
      if (props.comp_class == overriding) unported(props, "GizmoDisabled");
    }
  }
  return false;
}

bool in_effect_comps(const AbilityCompProperties& props) {
  return props.as<CompProperties_AbilityEffect>() != nullptr;
}

bool effect_can_apply_on(World& world, Pawn& caster, const AbilityState& ability, const AbilityCompProperties& props,
                         LocalTarget target, LocalTarget dest) {
  require_modelled_comp(*ability.def, props);
  if (!in_effect_comps(props)) return true;
  if (props.comp == AbilityCompClass::ResurrectMech) {
    return resurrection_cost(world, caster, ability, props_as<CompProperties_ResurrectMech>(props), target) > 0;
  }
  // CompAbilityEffect_Wallraise.CanApplyOn: Valid with messages.
  if (props.comp == AbilityCompClass::Wallraise) {
    return wallraise_valid(world, props_as<CompProperties_AbilityWallraise>(props), target);
  }
  // CompAbilityEffect.CanApplyOn: a comp unavailable on wounded targets
  // refuses a bleeding target pawn or one needing tending (a target with no
  // pawn would throw in the game).
  const CompProperties_AbilityEffect& effect = effect_props(props);
  if (!effect.available_when_target_is_wounded) {
    const Pawn* pawn = target_pawn(target);
    if (pawn == nullptr) throw std::logic_error("CompAbilityEffect.CanApplyOn reads the target pawn's health");
    if (health::bleed_rate_total(*pawn) > 0.0f || health::has_hediffs_needing_tend(*pawn)) return false;
  }
  static_cast<void>(caster);
  static_cast<void>(dest);
  return true;
}

bool effect_valid(World& world, Pawn& caster, const AbilityState& ability, const AbilityCompProperties& props,
                  LocalTarget target) {
  require_modelled_comp(*ability.def, props);
  if (!in_effect_comps(props)) return true;
  const CompProperties_AbilityEffect& effect = effect_props(props);
  switch (props.comp) {
    case AbilityCompClass::AnimalRoar: {
      const Pawn* victim = target_pawn(target);
      if (victim == nullptr) return false;
      const float hearing = health::capacity_level(world, *victim, world.pack().get<PawnCapacityDef>("Hearing"));
      const auto& roar = props_as<CompProperties_AbilityAnimalRoar>(props);
      return open_stream(world, caster, rng::kAbility).chance(roar.chance_from_hearing_curve.evaluate(hearing));
    }
    case AbilityCompClass::OnlyTargetHostiles:
      return target.has_thing() && hostile_to(world, caster, *target.thing);
    case AbilityCompClass::ConsumeLeap: {
      const Pawn* victim = target_pawn(target);
      return victim != nullptr && body_size(*victim) <= props_as<CompProperties_ConsumeLeap>(props).max_body_size &&
             base_valid(effect, target);
    }
    case AbilityCompClass::Coagulate: {
      // CompAbilityEffect_Coagulate.Valid: a target pawn needs a tendable
      // wound (AbilityUtility.ValidateHasTendableWound), then the base.
      const Pawn* pawn = target_pawn(target);
      if (pawn != nullptr && !has_tendable_wound(*pawn)) return false;
      return base_valid(effect, target);
    }
    case AbilityCompClass::GiveMentalState: {
      // CompAbilityEffect_GiveMentalState.Valid.
      if (!base_valid(effect, target)) return false;
      if (const Pawn* pawn = target_pawn(target)) {
        if (pawn->in_mental_state()) return false;
        const auto& give = props_as<CompProperties_AbilityGiveMentalState>(props);
        const Faction* player = world.player_faction();
        if (give.exclude_npc_factions && pawn->faction != kNoFaction &&
            (player == nullptr || pawn->faction != player->id)) {
          return false;
        }
      }
      return true;
    }
    case AbilityCompClass::Teleport:
      // CompAbilityEffect_Teleport.Valid: CanSkipTarget, then the base.
      if (!can_skip_target(world, props_as<CompProperties_AbilityTeleport>(props), target)) return false;
      return base_valid(effect, target);
    case AbilityCompClass::Wallraise:
      return wallraise_valid(world, props_as<CompProperties_AbilityWallraise>(props), target);
    case AbilityCompClass::Spawn: {
      // CompAbilityEffect_Spawn.Valid.
      const auto& spawn = props_as<CompProperties_AbilitySpawn>(props);
      const Map& map = world.map();
      const Cell cell = target.cell_of();
      return !(gen_grid::filled(cell, map) || (!spawn.allow_on_buildings && gen_grid::get_edifice(cell, map) != nullptr));
    }
    case AbilityCompClass::Flashstorm:
      // CompAbilityEffect_Flashstorm.Valid.
      return !gen_grid::roofed(target.cell_of(), world.map());
    default:
      static_cast<void>(caster);
      return base_valid(effect, target);
  }
}

bool effect_ai_can_target_now(World& world, Pawn& caster, const AbilityState& ability,
                              const AbilityCompProperties& props, LocalTarget target) {
  require_modelled_comp(*ability.def, props);
  if (!in_effect_comps(props)) return true;
  const Faction* player = world.player_faction();
  const bool caster_is_player = player != nullptr && caster.faction == player->id;
  switch (props.comp) {
    case AbilityCompClass::OnlyTargetHostiles:
      return target.has_thing() && hostile_to(world, caster, *target.thing);
    case AbilityCompClass::RequiresTrainable:
      // Wild animals in combat scenarios have no learned trainables.
      return props_as<CompProperties_AbilityRequiresTrainable>(props).ai_can_cast_without_trainable;
    case AbilityCompClass::ConsumeLeap: {
      const Pawn* victim = target_pawn(target);
      return victim != nullptr && body_size(*victim) <= props_as<CompProperties_ConsumeLeap>(props).max_body_size;
    }
    case AbilityCompClass::GiveHediff:
      // CompAbilityEffect_GiveHediff.AICanTargetNow.
      if (caster_is_player) return false;
      return target_pawn(target) != nullptr;
    case AbilityCompClass::LaunchProjectile:
      // CompAbilityEffect_LaunchProjectile.AICanTargetNow.
      return target_pawn(target) != nullptr;
    case AbilityCompClass::FireSpew: {
      // CompAbilityEffect_FireSpew.AICanTargetNow: no thing of the caster's
      // faction in the affected cells.
      if (caster.faction == kNoFaction) return true;
      const auto& spew = props_as<CompProperties_AbilityFireSpew>(props);
      for (const Cell c : fire_spew_affected_cells(world, caster, ability, spew, target)) {
        for (const Thing* thing : world.map().thing_grid().things_list_at(c)) {
          if (thing->faction == caster.faction) return false;
        }
      }
      return true;
    }
    case AbilityCompClass::FireBurst: {
      // CompAbilityEffect_FireBurst.AICanTargetNow: a pawn aiming at the
      // caster (Pawn.TargetCurrentlyAimingAt: a spawned pawn's warmup or
      // cooldown stance focus).
      if (caster_is_player) return false;
      const Pawn* pawn = target_pawn(target);
      if (pawn == nullptr || !pawn->spawned || !pawn->combat.stance.busy()) return false;
      return pawn->combat.stance.focus.thing == &caster;
    }
    case AbilityCompClass::SprayLiquid: {
      // CompAbilityEffect_SprayLiquid.AICanTargetNow: no thing of the
      // caster's faction in the affected cells.
      if (caster.faction == kNoFaction) return true;
      const auto& spray = props_as<CompProperties_AbilitySprayLiquid>(props);
      for (const Cell c : spray_liquid_affected_cells(world, caster, ability, spray, target)) {
        for (const Thing* thing : world.map().thing_grid().things_list_at(c)) {
          if (thing->faction == caster.faction) return false;
        }
      }
      return true;
    }
    case AbilityCompClass::HemogenCost:
      // CompAbilityEffect_HemogenCost.AICanTargetNow: HasEnoughHemogen.
      return has_enough_hemogen(caster, props_as<CompProperties_AbilityHemogenCost>(props));
    default:
      return true;
  }
}

void effect_apply(World& world, Pawn& caster, AbilityState& ability, const AbilityCompProperties& props,
                  LocalTarget target, LocalTarget dest, Rand& rand) {
  require_modelled_comp(*ability.def, props);
  if (!in_effect_comps(props)) return;
  const CompProperties_AbilityEffect& effect = effect_props(props);
  switch (props.comp) {
    case AbilityCompClass::Stun: {
      // CompAbilityEffect_Stun.Apply: a thing target; the stun for the
      // duration (the battle log is presentation).
      if (!target.has_thing()) return;
      base_apply(world, caster, effect, target);
      if (Pawn* pawn = target_pawn(target)) {
        const auto& duration = props_as<CompProperties_AbilityEffectWithDuration>(props);
        combat::stun_for(*pawn, ticks::seconds_to_ticks(duration_seconds(world, caster, ability, duration, *pawn, rand)));
      }
      return;
    }
    case AbilityCompClass::GiveHediff: {
      // CompAbilityEffect_GiveHediff.Apply.
      base_apply(world, caster, effect, target);
      const auto& give = props_as<CompProperties_AbilityGiveHediff>(props);
      Pawn* pawn = target_pawn(target);
      if (give.ignore_self && pawn == &caster) return;
      if (!give.only_apply_to_self && give.apply_to_target) give_hediff_inner(world, caster, ability, give, pawn, rand);
      if (give.apply_to_self || give.only_apply_to_self) give_hediff_inner(world, caster, ability, give, &caster, rand);
      return;
    }
    case AbilityCompClass::GiveMentalState: {
      // CompAbilityEffect_GiveMentalState.Apply.
      base_apply(world, caster, effect, target);
      const auto& give = props_as<CompProperties_AbilityGiveMentalState>(props);
      Pawn* pawn = give.apply_to_self ? &caster : target_pawn(target);
      if (pawn == nullptr || pawn->in_mental_state()) return;
      const MentalStateDef* state = give.state_def;
      if (race_props(*pawn).is_mechanoid() && give.state_def_for_mechs != nullptr) state = give.state_def_for_mechs;
      if (state == nullptr) throw std::logic_error("CompAbilityEffect_GiveMentalState without a stateDef");
      if (world.listener != nullptr) {
        world.listener->ability_give_mental_state(world, *pawn, *state, *ability.def, give.duration_multiplier, caster,
                                                  give.forced);
      }
      return;
    }
    case AbilityCompClass::FleckOnTarget:
      // CompAbilityEffect_FleckOnTarget.Apply spawns flecks and plays a sound
      // without the base.
      return;
    case AbilityCompClass::EffecterOnTarget:
      // CompAbilityEffect_EffecterOnTarget.Apply: the base, then an effecter.
      base_apply(world, caster, effect, target);
      return;
    case AbilityCompClass::FireSpew: {
      // CompAbilityEffect_FireSpew.Apply: a Flame explosion of radius 0 over
      // the affected cells (the comp's damage, else Flame's; filth on each
      // cell, deferred with filth; fire on every cell; propagation 0.6; the
      // verb's flammability curve), then the base.
      const auto& spew = props_as<CompProperties_AbilityFireSpew>(props);
      ExplosionParams params;
      params.center = target.cell_of();
      params.radius = 0.0f;
      params.dam_type = &world.pack().get<DamageDef>("Flame");
      params.instigator = &caster;
      params.dam_amount = spew.dam_amount;
      params.armor_penetration = -1.0f;
      params.post_explosion_spawn_thing_def = spew.filth_def;
      params.post_explosion_spawn_chance = 1.0f;
      params.chance_to_start_fire = 1.0f;
      params.damage_falloff = false;
      params.propagation_speed = 0.6f;
      const SimpleCurve& curve = ability.def->verb().flammability_attach_fire_chance_curve;
      params.flammability_chance_curve = curve.empty() ? nullptr : &curve;
      params.override_cells = fire_spew_affected_cells(world, caster, ability, spew, target);
      do_explosion(world, params);
      base_apply(world, caster, effect, target);
      return;
    }
    case AbilityCompClass::Teleport:
      teleport_apply(world, caster, props_as<CompProperties_AbilityTeleport>(props), target, dest, rand);
      return;
    case AbilityCompClass::ForceJob: {
      // CompAbilityEffect_ForceJob.Apply: the base, then for a target pawn the
      // comp's job to the destination (GetDestination of the target),
      // expiring after Ability_Duration (for the caster) times the target's
      // duration multiplier stat, in ticks.
      base_apply(world, caster, effect, target);
      Pawn* pawn = target_pawn(target);
      if (pawn == nullptr) return;
      const auto& force = props_as<CompProperties_AbilityForceJob>(props);
      if (force.job_def == nullptr) throw std::logic_error("CompAbilityEffect_ForceJob without a jobDef");
      const LocalTarget destination = get_destination(world, caster, force, target, rand);
      float multiplier = 1.0f;
      if (force.duration_multiplier != nullptr) multiplier = pawn_stat(world, *pawn, *force.duration_multiplier);
      const int expiry = ticks::seconds_to_ticks(effect_duration_seconds(world, caster, *ability.def) * multiplier);
      if (world.listener != nullptr) {
        world.listener->ability_force_job(world, *pawn, *force.job_def, destination.cell_of(), expiry);
      }
      return;
    }
    case AbilityCompClass::Wallraise:
      wallraise_apply(world, caster, props_as<CompProperties_AbilityWallraise>(props), target);
      return;
    case AbilityCompClass::Smokepop: {
      // CompAbilityEffect_Smokepop.Apply: the base, then a Smoke explosion of
      // smokeRadius at the target's cell leaving blind smoke, with no
      // instigator.
      base_apply(world, caster, effect, target);
      ExplosionParams params;
      params.center = target.cell_of();
      params.radius = props_as<CompProperties_AbilitySmokepop>(props).smoke_radius;
      params.dam_type = &world.pack().get<DamageDef>("Smoke");
      params.post_explosion_gas_type = GasType::BlindSmoke;
      do_explosion(world, params);
      return;
    }
    case AbilityCompClass::Spawn: {
      // CompAbilityEffect_Spawn.Apply: the base, then the comp's thing spawned
      // at the target's cell (GenSpawn.Spawn of a new thing, no faction).
      // The skip used signal is a quest's.
      base_apply(world, caster, effect, target);
      const auto& spawn_props = props_as<CompProperties_AbilitySpawn>(props);
      if (spawn_props.thing_def == nullptr) throw std::logic_error("CompAbilityEffect_Spawn without a thingDef");
      spawn(world, make_thing(world, spawn_props.thing_def), target.cell_of());
      return;
    }
    case AbilityCompClass::AnimalRoar:  // Hearing is checked in Valid. PostApplied only plays a call.
    case AbilityCompClass::ConsumeLeap:  // The attack itself runs in OnJumpCompleted.
    case AbilityCompClass::OnlyTargetHostiles:
    case AbilityCompClass::EffecterOnCaster:
    case AbilityCompClass::RequiresTrainable:
      base_apply(world, caster, effect, target);
      return;
    case AbilityCompClass::ResurrectMech:
      base_apply(world, caster, effect, target);
      resurrect_mech(world, caster, ability, props_as<CompProperties_ResurrectMech>(props), target, rand);
      return;
    case AbilityCompClass::Explosion: {
      const auto& explosion = props_as<CompProperties_AbilityExplosion>(props);
      ExplosionParams params;
      params.center = caster.position;
      params.instigator = &caster;
      params.dam_type = explosion.damage_def;
      params.dam_amount = explosion.damage_amount;
      params.armor_penetration = explosion.armor_penetration;
      params.radius = explosion.explosion_radius;
      const auto* extended = props.as<CompProperties_AbilityExplosionCE>();
      if (extended && extended->ignore_self) params.ignored_things.push_back(&caster);
      if (world.ruleset() == Ruleset::CombatExtended) {
        ce::CeExplosionParams ce_params;
        static_cast<ExplosionParams&>(ce_params) = std::move(params);
        ce::do_explosion(world, ce_params);
      } else {
        do_explosion(world, params);
      }
      return;
    }
    case AbilityCompClass::Flashstorm:
      static_cast<void>(dest);
      unported(props, "Apply");
    case AbilityCompClass::LaunchProjectile: {
      // CompAbilityEffect_LaunchProjectile.Apply: the base, then the
      // projectile launched at the target.
      base_apply(world, caster, effect, target);
      const auto& launch_props = props_as<CompProperties_AbilityLaunchProjectile>(props);
      if (launch_props.projectile_def == nullptr) return;
      if (launches_ce_projectile(*launch_props.projectile_def)) {
        launch_ability_projectile_ce(world, caster, *launch_props.projectile_def, target, rand);
      } else {
        launch_ability_projectile(world, caster, ability, *launch_props.projectile_def, target, rand);
      }
      return;
    }
    case AbilityCompClass::SprayLiquid: {
      // CompAbilityEffect_SprayLiquid.Apply: a projectile launched at each
      // affected cell, then the base (the spray effecter is drawing).
      const auto& spray = props_as<CompProperties_AbilitySprayLiquid>(props);
      if (spray.projectile_def == nullptr) throw std::logic_error("CompAbilityEffect_SprayLiquid without a projectileDef");
      for (const Cell c : spray_liquid_affected_cells(world, caster, ability, spray, target)) {
        launch_ability_projectile(world, caster, ability, *spray.projectile_def, LocalTarget(c), rand);
      }
      base_apply(world, caster, effect, target);
      return;
    }
    case AbilityCompClass::FireBurst: {
      // CompAbilityEffect_FireBurst.Apply: a Flame explosion of the comp's
      // radius at the caster's cell (the damage def's own damage, fuel on
      // every cell, deferred with filth; fire on every cell; propagation
      // 0.6; no visual effects), then the base.
      ExplosionParams params;
      params.center = caster.position;
      params.radius = props_as<CompProperties_AbilityFireBurst>(props).radius;
      params.dam_type = &world.pack().get<DamageDef>("Flame");
      params.instigator = &caster;
      params.post_explosion_spawn_thing_def = &world.pack().get<ThingDef>("Filth_Fuel");
      params.post_explosion_spawn_chance = 1.0f;
      params.chance_to_start_fire = 1.0f;
      params.damage_falloff = false;
      params.propagation_speed = 0.6f;
      do_explosion(world, params);
      base_apply(world, caster, effect, target);
      return;
    }
    case AbilityCompClass::HemogenCost:
      // CompAbilityEffect_HemogenCost.Apply: the base, then the cost off the
      // caster's hemogen (GeneUtility.OffsetHemogen).
      base_apply(world, caster, effect, target);
      health::offset_hemogen(world, caster, 0.0f - props_as<CompProperties_AbilityHemogenCost>(props).hemogen_cost);
      return;
    case AbilityCompClass::Burner:
      // CompAbilityEffect_Burner keeps the base Apply; its flames are the
      // pre-cast action's spray.
      base_apply(world, caster, effect, target);
      return;
    case AbilityCompClass::Coagulate:
      coagulate_apply(world, caster, props_as<CompProperties_AbilityCoagulate>(props), target, rand);
      return;
    case AbilityCompClass::RequiresCapacity:
      // An AbilityComp outside Ability.EffectComps (returned above).
    case AbilityCompClass::Other:
      break;
  }
  unported(props, "Apply");
}

bool effect_ported(const AbilityCompProperties& props) {
  switch (props.comp) {
    case AbilityCompClass::GiveHediff: {
      const HediffDef* hediff = props_as<CompProperties_AbilityGiveHediff>(props).hediff_def;
      return hediff == nullptr || health::hediff_def_modelled(*hediff);
    }
    case AbilityCompClass::Stun:
    case AbilityCompClass::GiveMentalState:
    case AbilityCompClass::Teleport:
    case AbilityCompClass::ForceJob:
    case AbilityCompClass::Wallraise:
    case AbilityCompClass::Smokepop:
    case AbilityCompClass::Spawn:
    case AbilityCompClass::FleckOnTarget:
    case AbilityCompClass::EffecterOnTarget:
    case AbilityCompClass::FireSpew:
    case AbilityCompClass::FireBurst:
    case AbilityCompClass::HemogenCost:
    case AbilityCompClass::Burner:
    case AbilityCompClass::Coagulate:
    case AbilityCompClass::RequiresCapacity:
    case AbilityCompClass::ConsumeLeap:
    case AbilityCompClass::EffecterOnCaster:
    case AbilityCompClass::AnimalRoar:
    case AbilityCompClass::ResurrectMech:
    case AbilityCompClass::Explosion:
    case AbilityCompClass::OnlyTargetHostiles:
    case AbilityCompClass::RequiresTrainable:
      return true;
    case AbilityCompClass::LaunchProjectile: {
      const ThingDef* projectile = props_as<CompProperties_AbilityLaunchProjectile>(props).projectile_def;
      if (projectile == nullptr) return true;
      if (launches_ce_projectile(*projectile)) return ce::projectile_refusal(*projectile).empty();
      return projectile_supported(*projectile);
    }
    case AbilityCompClass::SprayLiquid: {
      const ThingDef* projectile = props_as<CompProperties_AbilitySprayLiquid>(props).projectile_def;
      return projectile != nullptr && projectile_supported(*projectile);
    }
    default:
      return false;
  }
}

std::optional<int> effect_pre_cast_ticks(const AbilityCompProperties& props) {
  // CompAbilityEffect_Burner.GetPreCastActions: ticksAwayFromCast 5.
  if (props.comp == AbilityCompClass::Burner) return 5;
  return std::nullopt;
}

void effect_pre_cast(World& world, Pawn& caster, const AbilityState& ability, const AbilityCompProperties& props,
                     LocalTarget target, LocalTarget dest) {
  static_cast<void>(ability);
  static_cast<void>(dest);
  if (props.comp != AbilityCompClass::Burner) throw std::logic_error(props.comp_class + " has no pre-cast action the sim runs");
  burner_pre_cast(world, caster, props_as<CompProperties_AbilityBurner>(props), target);
}

const CompProperties_EffectWithDest* selected_destination_comp(const AbilityDef& def) {
  // Ability.CompOfType<CompAbilityEffect_WithDest>(): the first comp of a
  // WithDest class.
  for (const Poly<AbilityCompProperties>& comp : def.comps) {
    if (comp->comp != AbilityCompClass::Teleport && comp->comp != AbilityCompClass::ForceJob) continue;
    const auto& dest = props_as<CompProperties_EffectWithDest>(*comp);
    return dest.destination == AbilityEffectDestination::Selected ? &dest : nullptr;
  }
  return nullptr;
}

bool destination_can_hit(World& world, Pawn& caster, const CompProperties_EffectWithDest& props, LocalTarget target,
                         LocalTarget destination) {
  if (!destination.is_valid()) return false;
  // CompAbilityEffect_Teleport.CanHitTarget: CanPlaceSelectedTargetAt first.
  if (props.comp == AbilityCompClass::Teleport && !can_place_selected_target_at(world, caster, target, destination)) {
    return false;
  }
  // CompAbilityEffect_WithDest.CanHitTarget.
  if (props.range > 0.0f && destination.cell_of().distance_to(target.cell_of()) > props.range) return false;
  if (props.requires_line_of_sight &&
      !gen_sight::line_of_sight(target.cell_of(), destination.cell_of(), world.map())) {
    return false;
  }
  return true;
}

}  // namespace rwsim::combat::detail
