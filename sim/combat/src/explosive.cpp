// RimWorld.CompExplosive.

#include "rwsim/combat/explosive.hpp"

#include <algorithm>
#include <stdexcept>

#include "internal.hpp"
#include "rwsim/combat/ce_explosion.hpp"
#include "rwsim/combat/explosion.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/mech_power_cell.hpp"
#include "rwsim/world/refuelable.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat {
namespace {

const CompProperties_Explosive& props_of(const Thing& thing) {
  const CompProperties_Explosive* props = thing.def->comp_properties<CompProperties_Explosive>();
  if (props == nullptr || !thing.explosive.has_value()) {
    throw std::logic_error(describe(thing) + " has no CompExplosive");
  }
  return *props;
}

ExplosiveState& state_of(Thing& thing) {
  props_of(thing);
  return *thing.explosive;
}

// CompExplosive.CanExplodeFromDamageType.
bool can_explode_from_damage_type(const CompProperties_Explosive& props, const DamageDef& def) {
  return props.required_damage_type_to_explode == nullptr || props.required_damage_type_to_explode == &def;
}

bool contains(const std::vector<const DamageDef*>& defs, const DamageDef* def) {
  return std::ranges::find(defs, def) != defs.end();
}

// CompExplosive.StartWickThreshold: RoundToInt(startWickHitPointsPercent * Thing.MaxHitPoints).
int start_wick_threshold(const World& world, const Thing& thing, const CompProperties_Explosive& props) {
  if (world.stats == nullptr || world.defs().max_hit_points == nullptr) {
    throw std::logic_error("CompExplosive.StartWickThreshold needs the MaxHitPoints stat and a StatSource");
  }
  const int max_hit_points = mathf::round_to_int(world.stats->stat_value(thing, *world.defs().max_hit_points, true));
  return mathf::round_to_int(props.start_wick_hit_points_percent * static_cast<float>(max_hit_points));
}

}  // namespace

const DamageDef& explosive_damage_type(const World& world, const Thing& thing) {
  const CompProperties_Explosive& props = props_of(thing);
  return props.explosive_damage_type != nullptr ? *props.explosive_damage_type : world.pack().get<DamageDef>("Bomb");
}

float explosive_radius(const Thing& thing) {
  const CompProperties_Explosive& props = props_of(thing);
  float radius = props.explosive_radius;
  if (thing.stack_count > 1 && props.explosive_expand_per_stackcount > 0.0f) {
    radius += mathf::sqrt(static_cast<float>(thing.stack_count - 1) * props.explosive_expand_per_stackcount);
  }
  const Building* building = as_building(thing);
  if (props.explosive_expand_per_fuel > 0.0f && building != nullptr && building->fuel.has_value()) {
    radius += mathf::sqrt(*building->fuel * props.explosive_expand_per_fuel);
  }
  return radius;
}

bool can_ever_explode_from_damage(const Thing& thing) {
  const CompProperties_Explosive& props = props_of(thing);
  // CompExplosivePowered.CanEverExplodeFromDamage: never with a depleted
  // CompMechPowerCell (the tactical turret's battery).
  if (props.comp == ThingCompClass::ExplosivePowered && mech_power_cell_depleted(thing)) return false;
  if (props.chance_never_explode_from_damage < 1e-05f) return true;
  // Rand.Seed = thingIDNumber.GetHashCode() (the id itself), then Rand.Value.
  return rand_value_seeded(static_cast<std::int32_t>(thing.id)) > props.chance_never_explode_from_damage;
}

void start_wick(World& world, Thing& thing, Thing* instigator) {
  const CompProperties_Explosive& props = props_of(thing);
  ExplosiveState& state = state_of(thing);
  if (state.wick_started || explosive_radius(thing) <= 0.0f) return;
  state.instigator = instigator;
  state.wick_started = true;
  Rand rand = detail::open_stream(world, thing, rng::kExplosive);
  state.wick_ticks_left = props.wick_ticks.random_in_range(rand);
  // The wick sound and overlay are visual.
  notify_nearby_pawns_of_dangerous_explosive(world, thing, explosive_damage_type(world, thing), nullptr, instigator);
}

void stop_wick(Thing& thing) {
  ExplosiveState& state = state_of(thing);
  state.wick_started = false;
  state.instigator = nullptr;
}

void detonate(World& world, Thing& thing, bool ignore_unspawned) {
  const CompProperties_Explosive& props = props_of(thing);
  ExplosiveState& state = state_of(thing);
  if (!ignore_unspawned && !thing.spawned_or_any_parent_spawned()) return;
  const float radius = explosive_radius(thing);
  if (radius <= 0.0f) return;
  // The stored instigator, unless it is hostile to the owner of a thing that
  // is not the player's: then the thing itself.
  Thing* instigator = &thing;
  if (state.instigator != nullptr) {
    const Faction* owner = world.find_faction(thing.faction);
    if (!(hostile_to(world, *state.instigator, owner) && owner != world.player_faction())) {
      instigator = state.instigator;
    }
  }
  Building* building = as_building(thing);
  if (props.explosive_expand_per_fuel > 0.0f && building != nullptr && building->fuel.has_value()) {
    consume_fuel(world, *building, *building->fuel);
  }
  if (props.destroy_thing_on_explosion_size <= radius && !thing.destroyed) {
    state.destroyed_through_detonation = true;
    if (Pawn* pawn = as_pawn(thing)) {
      health::kill(world, *pawn, nullptr);
    } else {
      kill(world, thing);
    }
  }
  // The wick sound, overlay and explosion effecter are visual.
  state.wick_started = false;
  ExplosionParams params;
  params.center = thing.position_held();
  params.radius = radius;
  params.dam_type = &explosive_damage_type(world, thing);
  params.instigator = instigator;
  params.dam_amount = props.damage_amount_base;
  params.armor_penetration = props.armor_penetration_base;
  params.post_explosion_spawn_thing_def = props.post_explosion_spawn_thing_def;
  params.post_explosion_spawn_chance = props.post_explosion_spawn_chance;
  params.post_explosion_spawn_thing_count = props.post_explosion_spawn_thing_count;
  params.post_explosion_gas_type = props.post_explosion_gas_type;
  params.post_explosion_gas_radius_override = props.post_explosion_gas_radius_override;
  params.post_explosion_gas_amount = props.post_explosion_gas_amount;
  params.apply_damage_to_explosion_cells_neighbors = props.apply_damage_to_explosion_cells_neighbors;
  params.pre_explosion_spawn_thing_def = props.pre_explosion_spawn_thing_def;
  params.pre_explosion_spawn_chance = props.pre_explosion_spawn_chance;
  params.pre_explosion_spawn_thing_count = props.pre_explosion_spawn_thing_count;
  params.chance_to_start_fire = props.chance_to_start_fire;
  params.damage_falloff = props.damage_falloff;
  params.propagation_speed = props.propagation_speed;
  params.post_explosion_spawn_single_thing_def = props.post_explosion_spawn_single_thing_def;
  params.pre_explosion_spawn_single_thing_def = props.pre_explosion_spawn_single_thing_def;
  // Harmony_CompExplosive_Detonate_Transpiler: Combat Extended's explosion,
  // then the thing's fragments.
  if (world.ruleset() == Ruleset::CombatExtended) {
    ce::detonate_explosion(world, thing, params, state.destroyed_through_detonation);
    return;
  }
  do_explosion(world, params);
}

namespace detail {

bool explosive_post_pre_apply_damage(World& world, Thing& thing, const DamageInfo& dinfo) {
  const CompProperties_Explosive& props = props_of(thing);
  ExplosiveState& state = state_of(thing);
  if (!can_ever_explode_from_damage(thing)) return false;
  if (health::external_violence_for(*dinfo.def, thing) && dinfo.amount >= static_cast<float>(thing.hit_points) &&
      can_explode_from_damage_type(props, *dinfo.def)) {
    if (thing.spawned_or_any_parent_spawned()) {
      state.instigator = dinfo.instigator;
      detonate(world, thing);
      if (thing.destroyed) return true;
    }
  } else if (!state.wick_started && contains(props.start_wick_on_damage_taken, dinfo.def)) {
    start_wick(world, thing, dinfo.instigator);
  }
  return false;
}

void explosive_post_post_apply_damage(World& world, Thing& thing, const DamageInfo& dinfo) {
  const CompProperties_Explosive& props = props_of(thing);
  ExplosiveState& state = state_of(thing);
  if (!can_ever_explode_from_damage(thing) || !can_explode_from_damage_type(props, *dinfo.def) || thing.destroyed) {
    return;
  }
  if (state.wick_started && dinfo.def->def_name == "Stun") {
    stop_wick(thing);
  } else if (!state.wick_started && thing.hit_points <= start_wick_threshold(world, thing, props) &&
             (health::external_violence_for(*dinfo.def, thing) ||
              contains(props.start_wick_on_internal_damage_taken, dinfo.def))) {
    start_wick(world, thing, dinfo.instigator);
  }
}

void explosive_comp_tick(World& world, Thing& thing) {
  const CompProperties_Explosive& props = props_of(thing);
  if (props.countdown_ticks.has_value()) {
    throw std::logic_error("CompExplosive.countdownTicks of " + thing.def->def_name +
                           " is not ported: no vanilla def sets it");
  }
  ExplosiveState& state = state_of(thing);
  if (!state.wick_started) return;
  // The wick sound and the wick messages are UI.
  --state.wick_ticks_left;
  if (state.wick_ticks_left <= 0) detonate(world, thing);
}

void explosive_post_despawn(Thing& thing) {
  // EndWickSustainer is a sound; a gravship never carries the thing.
  stop_wick(thing);
}

void explosive_post_destroy(World& world, Thing& thing, DestroyMode mode) {
  const CompProperties_Explosive& props = props_of(thing);
  const ExplosiveState& state = state_of(thing);
  if (!state.destroyed_through_detonation &&
      ((mode == DestroyMode::KillFinalize && props.explode_on_killed) || props.explode_on_destroyed)) {
    detonate(world, thing, true);
  }
}

}  // namespace detail
}  // namespace rwsim::combat
