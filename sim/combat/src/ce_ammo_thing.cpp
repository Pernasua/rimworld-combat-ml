// Combat Extended's AmmoThing cook-off (combat/ce_ammo_thing.hpp).

#include "rwsim/combat/ce_ammo_thing.hpp"

#include <optional>
#include <stdexcept>
#include <vector>

#include "internal.hpp"
#include "rwsim/combat/ce_explosion.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat::ce {

namespace {

// AmmoUtility.ExplosiveArmorPenetrationMultiplier.
constexpr float kExplosiveArmorPenetrationMultiplier = 0.4f;

AmmoThingState& state_of(Thing& ammo) {
  if (!ammo.ammo_thing.has_value()) throw std::logic_error(describe(ammo) + " is not Combat Extended's AmmoThing");
  return *ammo.ammo_thing;
}

const AmmoDef* ammo_def(const Thing& ammo) { return ammo.def->ammo.get(); }

// Thing.MaxHitPoints.
int max_hit_points(const World& world, const Thing& thing) {
  if (world.stats == nullptr || world.defs().max_hit_points == nullptr) {
    throw std::logic_error("AmmoThing's cook-off needs the stat source and MaxHitPoints");
  }
  return mathf::round_to_int(world.stats->stat_value(thing, *world.defs().max_hit_points, true));
}

// AmmoThing.TryLaunchCookOffProjectile: a round with a cookOffProjectile on a
// map cooks off. Settings.realisticCookOff is on, so no projectile is
// launched; the flash and the sounds are effects.
bool try_launch_cook_off_projectile(const Thing& ammo) {
  const AmmoDef* def = ammo_def(ammo);
  return def != nullptr && def->cook_off_projectile != nullptr && ammo.spawned;
}

// AmmoThing.TryDetonate(stackCountScale): on a map, a round with a
// CompExplosiveCE or a detonateProjectile detonates on its chance and is
// spent either way; false for any other.
bool try_detonate(World& world, Thing& ammo, float stack_count_scale, Rand& rand) {
  if (!ammo.spawned) return false;
  const auto* comp = ammo.def->comp_properties<CompProperties_ExplosiveCE>();
  const AmmoDef* def = ammo_def(ammo);
  const ThingDef* detonate = def != nullptr ? def->detonate_projectile : nullptr;
  const ProjectileProperties* det_props =
      detonate != nullptr && detonate->projectile.has_value() ? &*detonate->projectile : nullptr;
  if (comp == nullptr && det_props == nullptr) return false;
  // HitPoints / MaxHitPoints divides ints: 1 at full hit points, else 0.
  const int ratio = ammo.hit_points / max_hit_points(world, ammo);
  if (rand.chance(mathf::clamp01(0.75f - mathf::pow(static_cast<float>(ratio), 2.0f)))) {
    const Vector3 pos = ammo.position.to_vector3_shifted();
    const float scale = mathf::pow(stack_count_scale, 0.333f);
    if (comp != nullptr) {
      explode(world, ammo, &ammo, pos, rand, scale, std::nullopt, {&ammo});
    } else if (const auto* fragments = ammo.def->comp_properties<CompProperties_Fragments>()) {
      throw_fragments(world, ammo, *fragments, pos, &ammo);
    }
    if (det_props != nullptr) {
      // GenExplosionCE.DoExplosion with the round as the instigator and its
      // def as the projectile, GetDamageAmount(1) and 0.4 MPa a point of
      // damageAmountBase, no weapon, target or direction, the round ignored,
      // height 0.
      CeExplosionParams params;
      params.center = ammo.position;
      params.radius = det_props->explosion_radius;
      params.dam_type = det_props->damage_def;
      params.instigator = &ammo;
      params.dam_amount = projectile_damage_amount(world, *detonate, nullptr);
      params.armor_penetration = static_cast<float>(det_props->damage_amount_base) * kExplosiveArmorPenetrationMultiplier;
      params.projectile = ammo.def;
      params.post_explosion_spawn_thing_def = det_props->post_explosion_spawn_thing_def;
      params.post_explosion_spawn_chance = det_props->post_explosion_spawn_chance;
      params.post_explosion_spawn_thing_count = det_props->post_explosion_spawn_thing_count;
      params.post_explosion_gas_type = det_props->post_explosion_gas_type;
      params.apply_damage_to_explosion_cells_neighbors = det_props->apply_damage_to_explosion_cells_neighbors;
      params.pre_explosion_spawn_thing_def = det_props->pre_explosion_spawn_thing_def;
      params.pre_explosion_spawn_chance = det_props->pre_explosion_spawn_chance;
      params.pre_explosion_spawn_thing_count = det_props->pre_explosion_spawn_thing_count;
      params.chance_to_start_fire = det_props->explosion_chance_to_start_fire;
      params.damage_falloff = det_props->explosion_damage_falloff;
      params.ignored_things = {&ammo};
      params.post_explosion_spawn_thing_def_water = det_props->post_explosion_spawn_thing_def_water;
      params.post_explosion_spawn_single_thing_def = det_props->post_explosion_spawn_single_thing_def;
      params.pre_explosion_spawn_single_thing_def = det_props->pre_explosion_spawn_single_thing_def;
      params.height = 0.0f;
      params.scale_factor = scale;
      do_explosion(world, params);
    }
  }
  return true;
}

}  // namespace

bool can_cook_off_or_detonate(const Thing& ammo) {
  const AmmoDef* def = ammo_def(ammo);
  return def != nullptr && (def->cook_off_projectile != nullptr || def->detonate_projectile != nullptr);
}

bool is_cooking_off(const Thing& ammo) {
  return ammo.ammo_thing.has_value() && ammo.ammo_thing->num_to_cook_off > 0 && can_cook_off_or_detonate(ammo);
}

void ammo_thing_pre_apply_damage(World& world, Thing& ammo, const DamageInfo& dinfo, bool absorbed) {
  if (absorbed || !ammo.spawned || !can_cook_off_or_detonate(ammo) || !health::external_violence_for(*dinfo.def, ammo)) {
    return;
  }
  Rand rand = detail::open_stream(world, ammo, rng::kCeCookOff);
  if (static_cast<float>(ammo.hit_points) - dinfo.amount > 0.0f) {
    const float volume = ammo.def->small_volume ? rand.range(1.0f, 2.0f) : rand.range(0.0f, 1.0f);
    state_of(ammo).num_to_cook_off += mathf::round_to_int(
        static_cast<float>(ammo.def->stack_limit) * (dinfo.amount / static_cast<float>(ammo.hit_points)) * volume);
    return;
  }
  // A CompExplosive that explodes on being killed detonates the stack itself.
  const auto* explosive = ammo.def->comp_properties<CompProperties_Explosive>();
  if (explosive == nullptr || !explosive->explode_on_killed) {
    static_cast<void>(try_detonate(world, ammo, static_cast<float>(ammo.stack_count), rand));
  }
}

void ammo_thing_tick_interval(World& world, Thing& ammo, int delta) {
  AmmoThingState& state = state_of(ammo);
  std::optional<Rand> rand;
  for (int i = 0; i < delta; ++i) {
    if (state.num_to_cook_off <= 0) continue;
    if (!rand.has_value()) rand.emplace(detail::open_stream(world, ammo, rng::kCeCookOff));
    if (!rand->chance(static_cast<float>(state.num_to_cook_off) / static_cast<float>(ammo.def->stack_limit))) continue;
    if (!try_launch_cook_off_projectile(ammo) && !try_detonate(world, ammo, 1.0f, *rand)) continue;
    if (ammo.stack_count > 1) {
      --state.num_to_cook_off;
      --ammo.stack_count;
    } else {
      state.num_to_cook_off = 0;
      destroy(world, ammo, DestroyMode::KillFinalize);
    }
  }
}

}  // namespace rwsim::combat::ce
