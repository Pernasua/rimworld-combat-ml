#include "rwsim/combat/apparel_verbs.hpp"

#include <stdexcept>
#include <string>

#include "internal.hpp"
#include "rwsim/combat/ce_explosion.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/explosion.hpp"
#include "rwsim/combat/explosive.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/gas_grid.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/region_traverser.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat {

namespace {

using detail::VerbDefinition;

// GenRadial.NumCellsInRadius(4): Verb_DeployBroadshield's search for a cell.
constexpr float kBroadshieldDeployRadius = 4.0f;
// Bullet.NotifyImpact: the impact cell and its eight neighbours.
constexpr int kBulletImpactNotifyCells = 9;
// CompFirefoamPack: the cells around the wearer it looks at for fire, and the
// chance a fire beside the wearer (not on its cell) gives.
constexpr float kFirefoamFireSearchRadius = 1.9f;
constexpr float kFirefoamChanceWithNearbyFire = 0.2f;

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("apparel verbs require World.stats");
  return *world.stats;
}

// CompApparelVerbOwner.Wearer: the pawn whose worn apparel holds the thing.
Pawn* wearer_of(const Thing& apparel) {
  if (apparel.holder == nullptr) return nullptr;
  Pawn* pawn = as_pawn(*apparel.holder);
  if (pawn == nullptr) return nullptr;
  for (const Thing* worn : pawn->apparel) {
    if (worn == &apparel) return pawn;
  }
  return nullptr;
}

// The verb class names the game resolves case-insensitively
// (GenTypes.GetTypeInAnyAssembly): the smokepop pack's XML says Verb_Smokepop
// for RimWorld.Verb_SmokePop.
bool is_smoke_pop(const VerbProperties& props) {
  return props.verb_class == "Verb_SmokePop" || props.verb_class == "Verb_Smokepop";
}

// The turret a launch verb's Projectile_SpawnsThing capsule spawns, null
// for any other launch.
const ThingDef* spawned_turret_def(const VerbProperties& props) {
  const ThingDef* projectile = props.default_projectile;
  // Projectile_SpawnsThing, or Combat Extended's ProjectileCE_SpawnsThing.
  if (projectile == nullptr || !projectile->projectile.has_value() ||
      (!is_a(projectile->thing_class, "Projectile_SpawnsThing") &&
       !is_a(projectile->thing_class, "ProjectileCE_SpawnsThing"))) {
    return nullptr;
  }
  const ThingDef* spawned = projectile->projectile->spawns_thing_def;
  if (spawned == nullptr) return nullptr;
  const bool turret =
      is_a(spawned->thing_class, "Building_TurretGun") || is_a(spawned->thing_class, "Building_TurretGunCE");
  return turret ? spawned : nullptr;
}

// The hunter drone PawnKindDef a launch verb's Projectile_SpawnsPawn* spawns.
const PawnKindDef* spawned_drone_kind(const VerbProperties& props) {
  const ThingDef* projectile = props.default_projectile;
  if (projectile == nullptr || !projectile->projectile.has_value() ||
      (!is_a(projectile->thing_class, "Projectile_SpawnsPawnZeroAge") &&
       !is_a(projectile->thing_class, "Projectile_SpawnsPawn"))) {
    return nullptr;
  }
  const PawnKindDef* kind = projectile->projectile->spawns_pawn_kind;
  if (kind == nullptr || kind->race == nullptr) return nullptr;
  return kind->race->comp_properties<CompProperties_HunterDrone>() != nullptr ? kind : nullptr;
}

// The disruptor flare ThingDef a launch verb's Projectile_SpawnsThing* spawns.
const ThingDef* spawned_disruptor_flare_def(const VerbProperties& props) {
  const ThingDef* projectile = props.default_projectile;
  if (projectile == nullptr || !projectile->projectile.has_value() ||
      (!is_a(projectile->thing_class, "Projectile_SpawnsThing") &&
       !is_a(projectile->thing_class, "ProjectileCE_SpawnsThing"))) {
    return nullptr;
  }
  const ThingDef* spawned = projectile->projectile->spawns_thing_def;
  if (spawned == nullptr) return nullptr;
  return spawned->comp_properties<CompProperties_DisruptorFlare>() != nullptr ? spawned : nullptr;
}

// Combat Extended's apparel launch verbs (Verb_LaunchProjectileStaticCE and
// Verb_ShootCEOneUseStatic), which the CE pack alone names.
bool is_ce_static_launch(const VerbProperties& props) {
  return props.verb_class == "Verb_LaunchProjectileStaticCE" || props.verb_class == "Verb_ShootCEOneUseStatic";
}

// SmokepopBelt.Notify_BulletImpactNearby.
void smokepop_belt_bullet_impact_nearby(World& world, Thing& apparel, const ThingDef& bullet, Thing* launcher) {
  Pawn* wearer = wearer_of(apparel);
  const DamageDef* damage = bullet.projectile->damage_def;
  if (wearer == nullptr || wearer->dead() || damage == nullptr || damage->is_explosive) return;
  if (launcher == nullptr || as_building(*launcher) == nullptr || !is_a(*launcher, "Building_Turret")) return;
  if (!hostile_to(world, *launcher, *wearer) || is_colonist(world, *wearer) || !wearer->spawned) return;
  if (world.map().gas_grid().any_gas(wearer->position, GasType::BlindSmoke)) return;
  smoke_pop(world, apparel);
}

// BroadshieldPack.NearbyActiveBroadshield: GenRadial.RadialDistinctThingsAround
// the pack's held position, centre included, within the projector's radius.
bool nearby_active_broadshield(const World& world, const Thing& apparel, const ThingDef& projector, float radius) {
  const Map& map = world.map();
  const Cell center = apparel.position_held();
  const int count = gen_radial::num_cells_in_radius(radius);
  for (int i = 0; i < count; ++i) {
    const Cell c = center + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (!c.in_bounds(map.size())) continue;
    for (const Thing* thing : gen_grid::get_thing_list(c, map)) {
      if (thing->def == &projector && thing->interceptor.has_value() && interceptor_active(world, *thing)) return true;
    }
  }
  return false;
}

// BroadshieldPack.Notify_BulletImpactNearby.
void broadshield_pack_bullet_impact_nearby(World& world, Thing& apparel, const ThingDef& bullet, Thing* launcher) {
  Pawn* wearer = wearer_of(apparel);
  const DamageDef* damage = bullet.projectile->damage_def;
  if (wearer == nullptr || wearer->dead() || damage == nullptr || damage->is_explosive) return;
  const ThingDef& projector = world.pack().get<ThingDef>("BroadshieldProjector");
  const auto* props = projector.comp_properties<CompProperties_ProjectileInterceptor>();
  if (props == nullptr) throw std::logic_error("BroadshieldProjector has no CompProperties_ProjectileInterceptor");
  if (!intercepts_projectile(*props, bullet)) return;
  if (launcher == nullptr || !hostile_to(world, *launcher, *wearer)) return;
  if (is_colonist(world, *wearer) || !wearer->spawned) return;
  if (nearby_active_broadshield(world, apparel, projector, props->radius)) return;
  static_cast<void>(deploy_broadshield(world, apparel));
}

// Thing.Notify_BulletImpactNearby with Pawn's override: a pawn's worn apparel,
// in order (an index walk over the live list, as Pawn_ApparelTracker's: a pack
// destroyed by its last charge shifts the next one into its slot, which is
// then skipped).
void notify_bullet_impact_nearby(World& world, Thing& thing, const ThingDef& bullet, Thing* launcher) {
  Pawn* pawn = as_pawn(thing);
  if (pawn == nullptr) return;
  for (std::size_t i = 0; i < pawn->apparel.size(); ++i) {
    Thing& apparel = *pawn->apparel[i];
    if (is_a(apparel, "SmokepopBelt")) {
      smokepop_belt_bullet_impact_nearby(world, apparel, bullet, launcher);
    } else if (is_a(apparel, "BroadshieldPack")) {
      broadshield_pack_bullet_impact_nearby(world, apparel, bullet, launcher);
    }
  }
}

// CompFirefoamPack.ChanceToUse: 1 for a burning wearer or a fire (or a
// burning thing) on its cell, 0.2 for one beside it, else 0.
float firefoam_chance_to_use(const World& world, const Pawn& wearer) {
  if (attached_fire(wearer) != nullptr) return 1.0f;
  const Map& map = world.map();
  const int count = gen_radial::num_cells_in_radius(kFirefoamFireSearchRadius);
  for (int i = 0; i < count; ++i) {
    const Cell c = wearer.position + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (!c.in_bounds(map.size())) continue;
    for (const Thing* thing : gen_grid::get_thing_list(c, map)) {
      if (thing->kind == ThingKind::Fire || attached_fire(*thing) != nullptr) {
        return i == 0 ? 1.0f : kFirefoamChanceWithNearbyFire;
      }
    }
  }
  return 0.0f;
}

// CompToxPack.ChanceToUse: sum of BodySize of visible hostile pawns susceptible
// to tox gas within 1.9 cells of the wearer, capped once >= 1.
float tox_chance_to_use(const World& world, const Pawn& wearer) {
  const Map& map = world.map();
  const int count = gen_radial::num_cells_in_radius(kFirefoamFireSearchRadius);
  float total = 0.0f;
  for (int i = 0; i < count; ++i) {
    const Cell c = wearer.position + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (!c.in_bounds(map.size())) continue;
    for (const Thing* thing : gen_grid::get_thing_list(c, map)) {
      const Pawn* other = as_pawn(*thing);
      if (other == nullptr || other == &wearer || !hostile_to(world, *other, wearer)) continue;
      if (!health::is_affected_by_gas_exposure(*other) || is_psychologically_invisible(world, *other)) continue;
      total += body_size(*other);
      if (total >= 1.0f) break;
    }
  }
  return total;
}

// PawnUtility.EnemiesAreNearby(pawn, regionsToScan=9, passDoors=true, maxDistance=1.5f).
bool enemies_are_nearby(const World& world, const Pawn& pawn, int regions_to_scan, bool pass_doors,
                        float max_distance) {
  const Map& map = *pawn.map;
  const TraverseParms tp =
      pass_doors ? TraverseParms::for_mode(TraverseMode::PassDoors) : TraverseParms::for_pawn(world, pawn);
  int found = 0;
  breadth_first_traverse(
      pawn.position, map, [&](const Region&, const Region& to) { return to.allows(tp, false); },
      [&](const Region& region) {
        const std::vector<Thing*>& list = region.lister_things().things_in_group(ThingRequestGroup::AttackTarget);
        for (const Thing* thing : list) {
          if (max_distance > 0.0f && !thing->position.in_hor_dist_of(pawn.position, max_distance)) continue;
          if (!hostile_to(world, *thing, pawn)) continue;
          if (const Pawn* other = as_pawn(*thing); other != nullptr && is_psychologically_invisible(world, *other)) {
            continue;
          }
          ++found;
        }
        return found >= 1;
      },
      regions_to_scan);
  return found >= 1;
}

}  // namespace

// ---- CompApparelVerbOwner -----------------------------------------------------

std::vector<VerbRef> apparel_verbs(const World& world, const Pawn& pawn) {
  std::vector<VerbRef> result;
  for (const VerbDefinition& definition : detail::definitions_for_pawn(world, pawn)) {
    if (definition.ref.source == VerbSource::Apparel) result.push_back(definition.ref);
  }
  return result;
}

std::optional<VerbRef> first_apparel_verb(const World& world, const Pawn& pawn) {
  const std::vector<VerbRef> verbs = apparel_verbs(world, pawn);
  if (verbs.empty()) return std::nullopt;
  // The verbs of the first apparel that has any come first, its first verb first.
  return verbs.front();
}

Thing* apparel_of_verb(const Pawn& pawn, VerbRef verb) {
  if (verb.source != VerbSource::Apparel) return nullptr;
  for (Thing* apparel : pawn.apparel) {
    if (apparel->id == verb.owner) return apparel;
  }
  return nullptr;
}

void notify_apparel_added(Pawn& pawn, Thing& apparel) {
  if (apparel.def->comp_properties<CompProperties_ApparelVerbOwnerCharged>() == nullptr) return;
  apparel.verb_caster = &pawn;
  for (VerbInstance& verb : pawn.combat.verbs) {
    if (verb.ref.owner == apparel.id && verb.ref.source == VerbSource::Apparel) detail::reset_verb(verb);
  }
}

int remaining_charges(const Thing& apparel) {
  return apparel.apparel_charges.has_value() ? apparel.apparel_charges->remaining_charges : 0;
}

int max_charges(const Thing& apparel) {
  const auto* charged = apparel.def->comp_properties<CompProperties_ApparelVerbOwnerCharged>();
  return charged != nullptr ? charged->max_charges : 0;
}

bool apparel_can_be_used(const Thing& apparel) {
  if (apparel.def->comp_properties<CompProperties_ApparelReloadable>() != nullptr && remaining_charges(apparel) <= 0) {
    return false;
  }
  // Thing.MapHeld is not null.
  return apparel.spawned_or_any_parent_spawned();
}

void apparel_used_once(World& world, Thing& apparel) {
  // CompApparelVerbOwner.UsedOnce does nothing; the charged comps count.
  const auto* charged = apparel.def->comp_properties<CompProperties_ApparelVerbOwnerCharged>();
  if (charged == nullptr) return;
  ApparelChargesState& state = *apparel.apparel_charges;
  if (state.remaining_charges > 0) --state.remaining_charges;
  if (charged->destroy_on_empty && state.remaining_charges == 0 && !apparel.destroyed) destroy(world, apparel);
  const auto* reloadable = charged->as<CompProperties_ApparelReloadable>();
  if (reloadable != nullptr && reloadable->replenish_after_cooldown && state.remaining_charges == 0) {
    state.replenish_in_ticks = reloadable->base_reload_ticks;
  }
}

// ---- The packs' casts -----------------------------------------------------------

void smoke_pop(World& world, Thing& apparel) {
  if (!apparel_can_be_used(apparel)) return;
  Pawn* wearer = wearer_of(apparel);
  if (wearer == nullptr) throw std::logic_error("Verb_SmokePop.Pop of " + describe(apparel) + " without a wearer");
  ExplosionParams params;
  params.center = wearer->position;
  params.radius = require_stats(world).stat_value(apparel, world.pack().get<StatDef>("PackRadius"), true);
  params.dam_type = &world.pack().get<DamageDef>("Smoke");
  params.post_explosion_gas_type = GasType::BlindSmoke;
  do_explosion(world, params);
  apparel_used_once(world, apparel);
}

bool deploy_broadshield(World& world, Thing& apparel) {
  // ModLister.CheckRoyalty: every DLC is active.
  if (!apparel_can_be_used(apparel)) return false;
  Pawn* wearer = wearer_of(apparel);
  if (wearer == nullptr) {
    throw std::logic_error("Verb_DeployBroadshield.Deploy of " + describe(apparel) + " without a wearer");
  }
  const Map& map = world.map();
  const int count = gen_radial::num_cells_in_radius(kBroadshieldDeployRadius);
  for (int i = 0; i < count; ++i) {
    const Cell c = wearer->position + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (!c.is_valid() || !c.in_bounds(map.size())) continue;
    // GenSpawn.Spawn(def, cell, map): a new thing, north, no faction. The
    // activation fleck and sound are drawing and sound.
    Thing& projector = make_thing(world, &world.pack().get<ThingDef>("BroadshieldProjector"));
    spawn(world, projector, c);
    apparel_used_once(world, apparel);
    return true;
  }
  // The "not enough free space" message is UI.
  return false;
}

bool firefoam_pop(World& world, Thing& caster, Thing& apparel) {
  if (apparel.def->comp_properties<CompProperties_ApparelReloadable>() == nullptr || !apparel.explosive.has_value() ||
      !apparel_can_be_used(apparel)) {
    return false;
  }
  start_wick(world, apparel, &caster);
  apparel_used_once(world, apparel);
  return true;
}

bool deploy_tox_pack(World& world, Thing& apparel) {
  if (apparel.def->comp_properties<CompProperties_ApparelReloadable>() == nullptr ||
      !apparel.release_gas.has_value() || !apparel_can_be_used(apparel)) {
    return false;
  }
  apparel_used_once(world, apparel);
  apparel.release_gas->started = true;
  return true;
}

void release_gas_notify_wearer_died(Thing& apparel) {
  if (!apparel.release_gas.has_value()) return;
  const auto* props = apparel.def->comp_properties<CompProperties_ReleaseGas>();
  apparel.release_gas->started = false;
  if (props != nullptr) apparel.release_gas->remaining_gas = mathf::ceil_to_int(props->cells_to_fill * 255.0f);
}

void hunter_drone_detonate(World& world, Pawn& drone) {
  if (!drone.hunter_drone.has_value() || drone.hunter_drone->detonated) return;
  const auto* props = drone.def->comp_properties<CompProperties_HunterDrone>();
  if (props == nullptr) return;
  drone.hunter_drone->detonated = true;
  drone.hunter_drone->wick_started = false;
  const Cell pos = drone.position_held();
  if (!drone.destroyed) destroy(world, drone);
  if (!world.has_map() || !pos.in_bounds(world.map().size())) return;
  ExplosionParams params;
  params.center = pos;
  params.radius = props->explosion_radius;
  params.dam_type =
      props->explosion_damage_type != nullptr ? props->explosion_damage_type : &world.pack().get<DamageDef>("Bomb");
  params.instigator = &drone;
  params.dam_amount = props->explosion_damage_amount;
  if (world.ruleset() == Ruleset::CombatExtended) {
    ce::detonate_explosion(world, drone, params, false);
    return;
  }
  do_explosion(world, params);
}

// ---- The vanilla AI's uses ---------------------------------------------------------

namespace {

// Bullet.NotifyImpact, and with tactical_managers BulletCE.NotifyImpact, which
// also tells each pawn of the cells (the hit one too) through its
// CompTacticalManager, right after the pawn's own notification.
void notify_impact(World& world, const ThingDef& bullet, Thing* launcher, Thing* hit_thing, Cell position,
                   bool tactical_managers) {
  if (hit_thing != nullptr) notify_bullet_impact_nearby(world, *hit_thing, bullet, launcher);
  const Map& map = world.map();
  for (int i = 0; i < kBulletImpactNotifyCells; ++i) {
    const Cell c = position + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (!c.in_bounds(map.size())) continue;
    // An index walk over the cell's live list, as the game's: a projector or
    // an explosion spawned by a reaction joins the list and is notified too
    // (Thing's own notification does nothing).
    const std::vector<Thing*>& things = gen_grid::get_thing_list(c, map);
    for (std::size_t j = 0; j < things.size(); ++j) {
      Thing& thing = *things[j];
      if (&thing != hit_thing) notify_bullet_impact_nearby(world, thing, bullet, launcher);
      if (!tactical_managers) continue;
      // AI_Utility.GetTacticalManager is null for a pawn without the comp.
      if (Pawn* pawn = as_pawn(thing); pawn != nullptr && pawn->ai.ce_tactics.has_value() && world.listener != nullptr) {
        world.listener->ce_bullet_impact_nearby(world, *pawn);
      }
    }
  }
}

}  // namespace

void bullet_notify_impact(World& world, const Projectile& bullet, Thing* hit_thing, Cell position) {
  notify_impact(world, *bullet.def, bullet.projectile.launcher, hit_thing, position, false);
}

void bullet_notify_impact(World& world, const ThingDef& bullet, Thing* launcher, Thing* hit_thing, Cell position) {
  notify_impact(world, bullet, launcher, hit_thing, position, true);
}

namespace detail {

void apparel_reloadable_comp_tick(Thing& apparel) {
  const auto* props = apparel.def->comp_properties<CompProperties_ApparelReloadable>();
  if (props == nullptr || !props->replenish_after_cooldown || remaining_charges(apparel) != 0) return;
  ApparelChargesState& state = *apparel.apparel_charges;
  if (state.replenish_in_ticks > 0) {
    --state.replenish_in_ticks;
  } else {
    state.remaining_charges = props->max_charges;
  }
}

void ai_usable_pack_comp_tick(World& world, Thing& apparel, const CompProperties_AIUSablePack& props) {
  if (props.comp == ThingCompClass::DisruptorFlarePack) {
    // CompDisruptorFlarePack.ChanceToUse always returns 0.
    return;
  }
  if (props.comp != ThingCompClass::FirefoamPack && props.comp != ThingCompClass::ToxPack) {
    throw std::logic_error(describe(apparel) + ": the AI-usable pack " + props.comp_class + " is not ported");
  }
  // CompAIUsablePack.CanOpportunisticallyUseNow.
  Pawn* wearer = wearer_of(apparel);
  if (wearer == nullptr || wearer->dead() || !wearer->spawned) return;
  if (!gen::is_hash_interval_tick(world.tick(), wearer->id, props.check_interval)) return;
  if (wearer->downed() || !awake(world, *wearer)) return;
  if (is_colonist_player_controlled(world, *wearer)) return;
  if (wearer->mental_state_def() != nullptr) return;
  const float chance = props.comp == ThingCompClass::FirefoamPack ? firefoam_chance_to_use(world, *wearer)
                                                                  : tox_chance_to_use(world, *wearer);
  Rand rand = open_stream(world, apparel, rng::kAiUsablePack);
  if (!(rand.value() < chance)) return;
  if (props.comp == ThingCompClass::FirefoamPack) {
    static_cast<void>(firefoam_pop(world, *wearer, apparel));
  } else {
    static_cast<void>(deploy_tox_pack(world, apparel));
  }
}

void release_gas_comp_tick(World& world, Thing& thing) {
  if (!thing.release_gas.has_value() || !thing.release_gas->started || !thing.spawned_or_any_parent_spawned()) return;
  const auto* props = thing.def->comp_properties<CompProperties_ReleaseGas>();
  if (props == nullptr || props->duration_seconds <= 0.0f) return;
  ReleaseGasState& state = *thing.release_gas;
  if (state.remaining_gas > 0 && gen::is_hash_interval_tick(world.tick(), thing.id, 30)) {
    const int total_gas = mathf::ceil_to_int(props->cells_to_fill * 255.0f);
    const float gas_per_tick = static_cast<float>(total_gas) / props->duration_seconds / 60.0f;
    const int amount = std::min(state.remaining_gas, mathf::round_to_int(gas_per_tick * 30.0f));
    const Cell pos = thing.position_held();
    if (world.has_map() && pos.in_bounds(world.map().size())) {
      world.map().gas_grid().add_gas(pos, props->gas_type, amount);
    }
    state.remaining_gas -= amount;
    if (state.remaining_gas <= 0) {
      state.started = false;
      state.remaining_gas = total_gas;
    }
  }
}

void hunter_drone_comp_tick_interval(World& world, Pawn& pawn, int delta) {
  if (!pawn.hunter_drone.has_value() || pawn.hunter_drone->wick_started || pawn.hunter_drone->detonated) return;
  if (!pawn.spawned || pawn.downed() || !gen::is_hash_interval_tick(world.tick(), pawn.id, 30, delta)) return;
  if (enemies_are_nearby(world, pawn, 9, true, 1.5f)) {
    pawn.hunter_drone->wick_started = true;
    pawn.hunter_drone->wick_ticks = 120;
  }
}

void hunter_drone_comp_tick(World& world, Thing& thing) {
  Pawn* drone = as_pawn(thing);
  if (drone == nullptr || !drone->hunter_drone.has_value() || !drone->hunter_drone->wick_started) return;
  if (--drone->hunter_drone->wick_ticks <= 0) hunter_drone_detonate(world, *drone);
}

std::optional<bool> try_cast_shot_apparel(World& world, Thing& caster, const VerbDefinition& definition) {
  const VerbProperties& props = *definition.properties;
  Thing* apparel = definition.equipment;
  // Verb.ReloadableCompSource: the pack when its verb owner is a CompApparelReloadable.
  Thing* reloadable =
      apparel != nullptr && apparel->def->comp_properties<CompProperties_ApparelReloadable>() != nullptr ? apparel
                                                                                                         : nullptr;
  if (is_smoke_pop(props)) {
    // Verb_SmokePop.TryCastShot: Pop(ReloadableCompSource), which does nothing without one.
    if (reloadable != nullptr) smoke_pop(world, *reloadable);
    return true;
  }
  if (props.verb_class == "Verb_DeployBroadshield") {
    return reloadable != nullptr && deploy_broadshield(world, *reloadable);
  }
  if (props.verb_class == "Verb_FirefoamPop") {
    // Verb_FirefoamPop reads its EquipmentSource's comps.
    return apparel != nullptr && firefoam_pop(world, caster, *apparel);
  }
  if (props.verb_class == "Verb_DeployToxPack") {
    return apparel != nullptr && deploy_tox_pack(world, *apparel);
  }
  if (props.verb_class == "Verb_Jump") {
    Pawn* pawn = as_pawn(caster);
    if (pawn == nullptr) throw std::logic_error("Verb_Jump needs a pawn caster, not " + describe(caster));
    return do_jump(world, *pawn, verb_instance(world, caster, definition.ref).current_target, reloadable);
  }
  return std::nullopt;
}

bool is_apparel_cast_verb(const VerbProperties& props) {
  return is_smoke_pop(props) || props.verb_class == "Verb_DeployBroadshield" ||
         props.verb_class == "Verb_FirefoamPop" || props.verb_class == "Verb_DeployToxPack" ||
         props.verb_class == "Verb_Jump";
}

}  // namespace detail

// ---- Explicit use ------------------------------------------------------------------

std::optional<PackEffect> pack_effect(const VerbProperties& props) {
  if (is_smoke_pop(props)) return PackEffect::Smoke;
  if (props.verb_class == "Verb_DeployBroadshield") return PackEffect::ShieldBubble;
  if (props.verb_class == "Verb_FirefoamPop") return PackEffect::Firefoam;
  if (props.verb_class == "Verb_DeployToxPack") return PackEffect::ToxGas;
  if (props.verb_class == "Verb_Jump") return PackEffect::Jump;
  // The vanilla launchers: turret pack, hunter drone pack, disruptor flare pack.
  if (props.verb_class == "Verb_LaunchProjectileStatic" || props.verb_class == "Verb_LaunchProjectileStaticOneUse" ||
      props.verb_class == "Verb_LaunchProjectileStaticPsychic") {
    if (spawned_turret_def(props) != nullptr) return PackEffect::SpawnTurret;
    if (spawned_drone_kind(props) != nullptr) return PackEffect::SpawnDrone;
    if (spawned_disruptor_flare_def(props) != nullptr) return PackEffect::DisruptorFlare;
    return std::nullopt;
  }
  if (is_ce_static_launch(props) && pack_refusal_reason(props).empty()) {
    if (spawned_turret_def(props) != nullptr) return PackEffect::SpawnTurret;
    if (spawned_disruptor_flare_def(props) != nullptr) return PackEffect::DisruptorFlare;
    if (props.default_projectile->projectile->damage_def != nullptr) return PackEffect::Launch;
  }
  return std::nullopt;
}

std::string pack_refusal_reason(const VerbProperties& props) {
  if (!is_ce_static_launch(props)) return {};
  if (props.default_projectile == nullptr) return props.verb_class + " launches no projectile";
  return ce::projectile_refusal(*props.default_projectile);
}

std::vector<VerbRef> pack_verbs(World& world, const Pawn& pawn) {
  std::vector<VerbRef> result;
  for (const VerbDefinition& definition : detail::definitions_for_pawn(world, pawn)) {
    if (definition.ref.source == VerbSource::Apparel && pack_effect(*definition.properties)) {
      result.push_back(definition.ref);
    }
  }
  return result;
}

std::optional<PackInfo> pack_info(World& world, const Pawn& pawn, VerbRef verb) {
  const Thing* apparel = apparel_of_verb(pawn, verb);
  if (apparel == nullptr) return std::nullopt;
  const std::optional<VerbDefinition> definition = detail::resolve_verb(world, pawn, verb);
  if (!definition) return std::nullopt;
  const VerbProperties& props = *definition->properties;
  const std::optional<PackEffect> effect = pack_effect(props);
  if (!effect) return std::nullopt;
  PackInfo info;
  info.verb = verb;
  info.apparel = apparel->id;
  info.charges_left = remaining_charges(*apparel);
  info.max_charges = max_charges(*apparel);
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const float aiming_delay = require_stats(world).stat_value(pawn, defs.aiming_delay_factor, true);
  info.warmup_ticks = ticks::seconds_to_ticks(detail::warmup_time(world, *definition) * aiming_delay);
  info.effect = *effect;
  if (!props.targetable) {
    info.target_mode = PackTargetMode::Self;
  } else {
    info.target_mode = props.target_params.can_target_locations ? PackTargetMode::Cell : PackTargetMode::Pawn;
    info.range = detail::effective_range(world, pawn, *definition);
    info.needs_line_of_sight = props.require_line_of_sight;
  }
  switch (*effect) {
    case PackEffect::Smoke:
      // Verb_SmokePop.HighlightFieldRadiusAroundTarget.
      info.effect_radius = require_stats(world).stat_value(*apparel, world.pack().get<StatDef>("PackRadius"), true);
      break;
    case PackEffect::ShieldBubble:
      info.effect_radius = world.pack()
                               .get<ThingDef>("BroadshieldProjector")
                               .comp_properties<CompProperties_ProjectileInterceptor>()
                               ->radius;
      break;
    case PackEffect::Firefoam:
      // Verb_FirefoamPop.Radius: CompExplosive.ExplosiveRadius.
      info.effect_radius = explosive_radius(*apparel);
      break;
    case PackEffect::SpawnTurret:
      // Verb_LaunchProjectile.HighlightFieldRadiusAroundTarget: the capsule's
      // explosionRadius, which the game keeps equal to the turret gun's range.
      info.effect_radius = props.default_projectile->projectile->explosion_radius;
      break;
    case PackEffect::Launch:
      // Verb_LaunchProjectileCE.HighlightFieldRadiusAroundTarget: the round's
      // explosionRadius.
      info.effect_radius = props.default_projectile->projectile->explosion_radius;
      break;
    case PackEffect::SpawnDrone:
      if (const PawnKindDef* kind = spawned_drone_kind(props)) {
        info.effect_radius = kind->race->comp_properties<CompProperties_HunterDrone>()->explosion_radius;
      }
      break;
    case PackEffect::DisruptorFlare:
      if (const ThingDef* flare = spawned_disruptor_flare_def(props)) {
        info.effect_radius = flare->comp_properties<CompProperties_DisruptorFlare>()->radius;
      }
      break;
    case PackEffect::ToxGas:
      if (const auto* rg = apparel->def->comp_properties<CompProperties_ReleaseGas>()) {
        info.effect_radius = mathf::sqrt(rg->cells_to_fill / 3.14159265f);
      }
      break;
    case PackEffect::Jump:
      break;
  }
  return info;
}

std::string_view pack_refusal_name(PackRefusal refusal) {
  switch (refusal) {
    case PackRefusal::None: return "none";
    case PackRefusal::CasterUnable: return "caster_unable";
    case PackRefusal::IncapableOfViolence: return "incapable_of_violence";
    case PackRefusal::NoCharges: return "no_charges";
    case PackRefusal::Unavailable: return "unavailable";
    case PackRefusal::Busy: return "busy";
    case PackRefusal::InvalidTarget: return "invalid_target";
    case PackRefusal::OutOfRange: return "out_of_range";
    case PackRefusal::NoLineOfSight: return "no_line_of_sight";
    case PackRefusal::InvalidJumpTarget: return "invalid_jump_target";
    case PackRefusal::CellBlocked: return "cell_blocked";
  }
  return "unknown";
}

PackRefusal pack_use_refusal(World& world, Pawn& pawn, VerbRef verb, LocalTarget target) {
  if (pawn.dead() || pawn.downed() || !pawn.spawned) return PackRefusal::CasterUnable;
  Thing* apparel = apparel_of_verb(pawn, verb);
  if (apparel == nullptr) return PackRefusal::CasterUnable;
  const std::optional<VerbDefinition> definition = detail::resolve_verb(world, pawn, verb);
  if (!definition || !pack_effect(*definition->properties)) return PackRefusal::CasterUnable;
  const VerbProperties& props = *definition->properties;
  // CompApparelVerbOwner.CreateVerbTargetCommand's disabled gizmo. Its player
  // control and draft display rules gate the player's UI, which a controller
  // of either side bypasses, as the training command's Attack does.
  if (props.violent && work_tag_is_disabled(pawn, WorkTags::Violent)) return PackRefusal::IncapableOfViolence;
  if (!apparel_can_be_used(*apparel)) return PackRefusal::NoCharges;
  if (!props.targetable) {
    // Targeter.BeginTargeting of a verb that is not targetable: a
    // nonInterruptingSelfCast verb's TryStartCastOn(its caster), at once.
    if (!props.non_interrupting_self_cast) {
      throw std::logic_error(props.verb_class + " is neither targetable nor a self cast (UseVerbOnThing on the caster)");
    }
    if (target.thing != &pawn) return PackRefusal::InvalidTarget;
    const VerbInstance* instance = detail::find_verb_instance(pawn, verb);
    if (instance != nullptr && instance->state == VerbState::Bursting) return PackRefusal::Busy;
    return PackRefusal::None;
  }
  // Targeter.ConfirmStillValid: requiresAvailableVerb.
  if (!detail::available(world, pawn, *definition)) return PackRefusal::Unavailable;
  // Targeter.CurrentTargetUnderMouse: what the verb's TargetingParameters let
  // the player pick (GenUI.TargetsAtMouse): a thing CanTarget accepts, or a
  // cell within the map contracted by mapBoundsContractedBy. The jump and
  // turret packs aim at cells only (canTargetPawns and canTargetBuildings
  // off); Combat Extended's armor launchers at pawns and buildings too.
  if (!target.is_valid()) return PackRefusal::InvalidTarget;
  if (target.thing != nullptr) {
    if (!detail::can_target(world, props.target_params, target)) return PackRefusal::InvalidTarget;
  } else if (!props.target_params.can_target_locations ||
             !gen_grid::in_bounds(target.cell, world.map(), props.target_params.map_bounds_contracted_by)) {
    return PackRefusal::InvalidTarget;
  }
  const Cell cell = target.cell_of();
  // The range and line-of-fire refusal of Verb.CanHitTarget.
  const auto cannot_hit = [&] {
    const float range = detail::effective_range(world, pawn, *definition);
    const float min_range = detail::effective_min_range(world, pawn, *definition, target);
    const float distance_squared = static_cast<float>(pawn.position.distance_to_squared(cell));
    return distance_squared > range * range || distance_squared < min_range * min_range ? PackRefusal::OutOfRange
                                                                                        : PackRefusal::NoLineOfSight;
  };
  // Verb.ValidateTarget with the subclass overrides (showMessages off); the
  // queued-job charge count (ReloadableUtility.CanUseConsideringQueuedJobs
  // with shift held) is the player's multi-order, which a controller does not give.
  if (props.verb_class == "Verb_Jump") {
    if (!can_hit_target(world, pawn, verb, target)) return cannot_hit();
    if (!valid_jump_target(world, &pawn, cell)) return PackRefusal::InvalidJumpTarget;
  } else if (props.verb_class == "Verb_LaunchProjectileStaticOneUse") {
    const Map& map = world.map();
    if (gen_grid::get_first_building(cell, map) != nullptr || !gen_grid::standable(cell, map)) {
      return PackRefusal::CellBlocked;
    }
  }
  // Targeter.CurrentTargetUnderMouse(mustBeHittableNowIfNotMelee): a cell the
  // verb cannot hit is no target, and no order follows.
  if (!can_hit_target(world, pawn, verb, target)) return cannot_hit();
  return PackRefusal::None;
}

}  // namespace rwsim::combat
