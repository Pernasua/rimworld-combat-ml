#include "rwsim/world/thing_lifecycle.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/glower.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/rng_purposes.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/fire_modes.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/outfit_stand.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

bool erase_one(std::vector<Thing*>& list, const Thing* thing) {
  const auto it = std::ranges::find(list, thing);
  if (it == list.end()) return false;
  list.erase(it);
  return true;
}

// ThingOwner.Remove on the tracker that holds the thing. A pawn's equipment,
// apparel, inventory and carry trackers and a PawnFlyer's innerContainer are
// the holders the sim has. ThingOwner.NotifyRemoved of the equipment tracker
// runs Pawn_EquipmentTracker.Notify_EquipmentRemoved (the listener's
// equipment_removed); the apparel tracker's Notify_ApparelRemoved is
// deferred but for Combat Extended's postfix. Under the Combat Extended
// ruleset a pawn's ThingOwner.NotifyRemoved runs CE's CompInventory update
// (WorldListener::ce_pawn_holdings_changed) last. by_spawn: GenSpawn.Spawn
// removes the thing, which it goes on to spawn.
void remove_from_holder(World& world, Thing& thing, bool by_spawn) {
  if (thing.holder->pawn_flyer.has_value()) {
    PawnFlyerState& flyer = *thing.holder->pawn_flyer;
    if (flyer.flying_thing != &thing) {
      throw std::logic_error(describe(*thing.holder) + " does not hold its " + describe(thing));
    }
    flyer.flying_thing = nullptr;
    thing.holder = nullptr;
    return;
  }
  if (Building* stand = as_building(*thing.holder); stand != nullptr && stand->outfit_stand.has_value()) {
    // Building_OutfitStand's innerContainer; its Notify_ItemRemoved refreshes
    // caches, graphics and listers outside a fight.
    stand_remove(*stand, thing);
    return;
  }
  Pawn* pawn = as_pawn(*thing.holder);
  if (pawn == nullptr) {
    throw std::logic_error(describe(thing) + " is held by " + describe(*thing.holder) + ", not a pawn");
  }
  if (pawn->combat.digestion && pawn->combat.digestion->victim == &thing) {
    pawn->combat.digestion.reset();
    thing.holder = nullptr;
    return;
  }
  const bool was_apparel = std::ranges::find(pawn->apparel, &thing) != pawn->apparel.end();
  const bool was_equipment = erase_one(pawn->equipment, &thing);
  bool removed = was_equipment || erase_one(pawn->apparel, &thing) || erase_one(pawn->inventory, &thing);
  if (!removed && pawn->carried == &thing) {
    pawn->carried = nullptr;
    removed = true;
  }
  if (!removed) throw std::logic_error(describe(*pawn) + " does not hold its " + describe(thing));
  thing.holder = nullptr;
  if (was_apparel && pawn->combat.shield && pawn->combat.shield->apparel == thing.id) {
    pawn->combat.shield.reset();
  }
  if (was_equipment && world.listener != nullptr) world.listener->equipment_removed(world, *pawn, thing, by_spawn);
  if (world.ruleset() == Ruleset::CombatExtended && world.listener != nullptr) {
    // ThingOwner.NotifyRemoved: the apparel tracker's Notify_ApparelRemoved,
    // then CE's CompInventory update (Harmony_ThingOwner's postfix).
    if (was_apparel) world.listener->ce_apparel_removed(world, *pawn, thing);
    world.listener->ce_pawn_holdings_changed(world, *pawn);
  }
}

// ThingOwnerUtility.ShouldAutoRemoveDestroyedThings: a corpse keeps its
// destroyed inner pawn (caravans are world objects the sim has not).
bool should_auto_remove_destroyed_things(const Thing& holder) { return holder.kind != ThingKind::Corpse; }

// The comps whose AllowStackWith reads state the sim does not keep, by their
// properties class and their comp class: CompTemperatureRuinable (Ruined),
// CompHatcher (TemperatureDamaged), and CompHasPawnSources (the source pawns).
// CompIngredients is excluded because every meal created in the sim has an
// empty ingredient list (FoodKind.Any, matching PawnInventoryGenerator), so
// CompIngredients.AllowStackWith always allows stacking two same-def meals.
struct UnmodelledStackingComp {
  std::string_view props_class;
  std::string_view comp_class;
};
constexpr UnmodelledStackingComp kUnmodelledStackingComps[] = {
    {"CompProperties_TemperatureRuinable", "CompTemperatureRuinable"},
    {"CompProperties_Hatcher", "CompHatcher"},
    {"CompProperties_HasPawnSources", "CompHasPawnSources"},
};

bool unmodelled_stacking_comp(const CompProperties& comp) {
  return std::ranges::any_of(kUnmodelledStackingComps, [&](const UnmodelledStackingComp& entry) {
    return comp.class_name == entry.props_class || comp.comp_class == entry.comp_class;
  });
}

// GenSpawn.WipeExistingThings with DestroyMode.Vanish: each occupied cell's
// things, copied before any is destroyed.
void wipe_existing_things(World& world, Map& map, Cell loc, Rot4 rot, const ThingDef& def) {
  for (const Cell c : gen_adj::cells_occupied_by(loc, rot, def.size)) {
    const std::vector<Thing*> things = map.thing_grid().things_at(c);
    for (Thing* old : things) {
      if (spawning_wipes(def, *old->def)) destroy(world, *old, DestroyMode::Vanish);
    }
  }
}

// Fire.RecalcPathsOnAndAroundMe: the fire's cell and its neighbours, whose
// path costs read the fire.
void recalc_paths_on_and_around_fire(Map& map, const Thing& fire) {
  for (const Cell offset : gen_adj::kAdjacentCellsAndInside) {
    const Cell c = fire.position + offset;
    if (c.in_bounds(map.size())) map.pathing().recalculate_perceived_path_cost_at(c);
  }
}

// Building.SpawnSetup, ThingWithComps.SpawnSetup, Thing.SpawnSetup,
// Fire.SpawnSetup and Pawn.SpawnSetup, in the order the overrides call their
// bases.
void spawn_setup(World& world, Map& map, Thing& thing) {
  Building* building = as_building(thing);
  Pawn* pawn = as_pawn(thing);
  // Building.SpawnSetup before its base.
  if (building != nullptr && thing.def->is_edifice()) map.edifice_grid().register_thing(*building);

  // Thing.SpawnSetup.
  thing.map = &map;
  thing.spawned = true;
  register_in_regions(thing, map);
  map.lister_things().add(thing);
  map.thing_grid().register_thing(thing);
  map.gas_grid().notify_thing_spawned(thing);
  world.tick_manager().register_all_tickability_for(thing);
  if (thing.def->affects_regions()) map.region_dirtyer().notify_thing_affecting_regions_spawned(thing);
  map.pathing().recalculate_perceived_path_cost_under_thing(thing);
  if (thing.def->affects_reachability()) map.reachability().clear_cache();
  map.cover_grid().register_thing(thing);
  map.attack_targets_cache().notify_thing_spawned(thing);
  thing.spawned_tick = world.tick();
  thing.despawned_tick = -1;
  if (world.listener != nullptr) world.listener->thing_spawned(world, thing);
  // Combat Extended's Harmony_Thing_SpawnSetup, a postfix of Thing.SpawnSetup.
  if (ThingsTracker* tracker = map.things_tracker()) tracker->notify_spawned(thing, world.tick());

  // ThingWithComps.SpawnSetup after its base, the comps' PostSpawnSetup:
  // CompGlower's, and CompDestroyAfterDelay's spawn tick.
  if (building != nullptr && building->power) map.power_grid().building_spawned(*building);
  if (has_glower(thing)) glower_update_lit(map, thing);
  if (thing.destroy_after_delay_spawn_tick.has_value()) thing.destroy_after_delay_spawn_tick = world.tick();
  // CompMechPowerCell.PostSpawnSetup: a full cell.
  if (thing.mech_power_cell.has_value()) {
    thing.mech_power_cell->power_ticks_left = thing.def->comp_properties<CompProperties_MechPowerCell>()->total_power_ticks;
  }
  if (world.listener != nullptr) world.listener->thing_post_spawn_setup(world, thing);
  if (world.ruleset() == Ruleset::CombatExtended && world.listener != nullptr) {
    world.listener->ce_thing_spawn_setup(world, thing);
  }

  // Fire.SpawnSetup after its base.
  if (thing.kind == ThingKind::Fire) recalc_paths_on_and_around_fire(map, thing);

  // Building.SpawnSetup after its base, ending with MapEvents.Notify_BuildingSpawned,
  // of whose subscribers the avoid grid's is ported.
  if (building != nullptr) {
    map.lister_buildings().add(*building);
    if (thing.def->block_light) {
      for (Cell c : gen_adj::occupied_rect(thing)) map.glow_grid().light_blocker_added(c);
    }
    map.avoid_grid().notify_building_spawned(*building);
  }

  // Building_Door.SpawnSetup after its base.
  if (building != nullptr && building->door.has_value()) door_spawn_setup(world, *building);

  // Pawn.SpawnSetup after its base.
  if (pawn != nullptr) {
    reset_path_to_current_position(world, *pawn);
    map.map_pawns().register_pawn(*pawn);
    if (world.listener != nullptr) world.listener->pawn_spawned(world, *pawn);
  }
}

}  // namespace

void clear_and_destroy_contents(World& world, const std::vector<Thing*>& contents, DestroyMode mode) {
  // Each destroy takes the thing out of the pawn's list, so the copy is walked.
  const std::vector<Thing*> things = contents;
  for (auto it = things.rbegin(); it != things.rend(); ++it) destroy(world, **it, mode);
}

Thing& make_thing(World& world, const ThingDef* def, const ThingDef* stuff, ThingId recorded_id) {
  if (def == nullptr) throw std::invalid_argument("ThingMaker.MakeThing needs a def");
  if (stuff != nullptr && !stuff->is_stuff()) {
    throw std::logic_error("MakeThing error: tried to make " + def->def_name + " from " + stuff->def_name +
                           ", which is not a stuff");
  }
  if (def->made_from_stuff() && stuff == nullptr) {
    throw std::logic_error("MakeThing error: " + def->def_name + " is madeFromStuff but stuff is null");
  }
  if (!def->made_from_stuff() && stuff != nullptr) {
    throw std::logic_error("MakeThing error: " + def->def_name + " is not madeFromStuff but stuff is " +
                           stuff->def_name);
  }
  if (def->use_hit_points && (world.stats == nullptr || world.defs().max_hit_points == nullptr)) {
    throw std::logic_error("MakeThing of " + def->def_name + " needs the MaxHitPoints stat and a StatSource");
  }

  // Activator.CreateInstance(def.thingClass): the class family decides the C++ type.
  const ThingKind kind = thing_kind_of(def->thing_class);
  Thing* made = nullptr;
  if (kind == ThingKind::Pawn) {
    made = &world.make<Pawn>(recorded_id);
  } else if (kind == ThingKind::Corpse) {
    made = &world.make<Corpse>(recorded_id);
    made->kind = kind;
  } else if (kind == ThingKind::Building) {
    made = &world.make<Building>(recorded_id);
  } else if (kind == ThingKind::Projectile) {
    made = &world.make<Projectile>(recorded_id);
  } else if (kind == ThingKind::Explosion) {
    made = &world.make<Explosion>(recorded_id);
  } else if (kind == ThingKind::Fire) {
    made = &world.make<Fire>(recorded_id);
  } else {
    made = &world.make<Thing>(recorded_id);
    made->kind = kind;
  }
  Thing& thing = *made;
  thing.def = def;
  thing.thing_class = &thing_class(def->thing_class);
  thing.stuff = stuff;
  if (Pawn* pawn = as_pawn(thing)) pawn->health.ruleset = world.ruleset();
  if (Building* building = as_building(thing); building != nullptr && is_a(def->thing_class, "Building_Door")) {
    building->door.emplace();
  }
  // Building_OutfitStand's constructor makes its innerContainer.
  if (Building* building = as_building(thing); building != nullptr && is_a(def->thing_class, "Building_OutfitStand")) {
    building->outfit_stand.emplace();
  }

  // Thing.PostMake, before ThingWithComps.InitializeComps: the hit points see
  // no CompQuality.
  if (def->use_hit_points) {
    const int max_hit_points = mathf::round_to_int(world.stats->stat_value(thing, *world.defs().max_hit_points, true));
    Rand rand = world.rand(rng_purpose::kWorldStartingHitPoints, thing.id);
    thing.hit_points = mathf::round_to_int(static_cast<float>(max_hit_points) *
                                           mathf::clamp01(def->starting_hp_range.random_in_range(rand)));
  }
  // ThingWithComps.InitializeComps: CompQuality.qualityInt starts at Normal, a
  // CompRefuelable at fuelCapacity * initialFuelPercent
  // (CompRefuelable.Initialize), a CompMannable unmanned and a CompExplosive
  // with no wick. A live power grid starts producers at spawn. Loads wait
  // for PowerNet.PowerNetTick, unless a saved state was supplied.
  if (is_a(def->thing_class, "ThingWithComps")) {
    if (has_comp_class(*def, "CompQuality")) thing.quality = QualityCategory::Normal;
    // CompLifespan.age starts at its initializer, -1.
    if (def->comp_properties<CompProperties_Lifespan>() != nullptr) thing.lifespan_age = -1;
    if (def->comp_properties<CompProperties_Explosive>() != nullptr) thing.explosive.emplace();
    if (Building* building = as_building(thing)) {
      if (const auto* power = def->comp_properties<CompProperties_Power>()) {
        building->power.emplace().properties = power;
        if (has_power_trader(*def)) {
          building->power_on = wants_to_be_on(*building) &&
                               (!world.simulate_power_nets || power->is_producer());
        }
      }
      if (const auto* refuelable = def->comp_properties<CompProperties_Refuelable>()) {
        building->fuel = refuelable->fuel_capacity * refuelable->initial_fuel_percent;
      }
      if (has_comp_class(*def, "CompMannable")) building->mannable.emplace();
      // CompStunnable.Initialize makes its StunHandler.
      if (def->comp_properties<CompProperties_Stunnable>() != nullptr) building->stunner.emplace();
    }
    if (def->comp_properties<CompProperties_DestroyAfterDelay>() != nullptr) thing.destroy_after_delay_spawn_tick = 0;
    if (def->comp_properties<CompProperties_MechPowerCell>() != nullptr) thing.mech_power_cell.emplace();
    if (def->comp_properties<CompProperties_HunterDrone>() != nullptr) thing.hunter_drone.emplace();
    if (const auto* release_gas = def->comp_properties<CompProperties_ReleaseGas>()) {
      thing.release_gas = ReleaseGasState{mathf::ceil_to_int(release_gas->cells_to_fill * 255.0f), false};
    }
  }
  // CompProjectileInterceptor.PostPostMake: a charge cycle starts at a random
  // tick within the interval, a shield with hit points starts full (or empty
  // when startWithMaxHitPoints is off), and the comp makes its StunHandler.
  if (const auto* interceptor = def->comp_properties<CompProperties_ProjectileInterceptor>()) {
    ProjectileInterceptorState& state = thing.interceptor.emplace();
    if (interceptor->charge_interval_ticks > 0) {
      Rand rand = world.rand(rng_purpose::kWorldInterceptorChargeStart, thing.id);
      state.started_charging_tick = world.tick() + rand.range(0, interceptor->charge_interval_ticks);
    }
    if (interceptor->hit_points > 0) {
      state.current_hit_points = interceptor->start_with_max_hit_points ? interceptor->hit_points : 0;
    }
  }
  // CombatExtended.CompArmorDurability.PostPostMake: the durability starts
  // at its maximum. Only Combat Extended's defs carry the comp.
  if (world.ruleset() == Ruleset::CombatExtended) {
    if (const auto* durability = def->comp_properties<CompProperties_ArmorDurability>()) {
      thing.armor_durability = ArmorDurabilityState{durability->durability, 0};
    }
    // CombatExtended.CompSuppressable's fields at their initializers.
    if (Pawn* pawn = as_pawn(thing); pawn != nullptr && def->comp_properties<CompProperties_Suppressable>() != nullptr) {
      pawn->combat.ce.suppressable.emplace();
    }
    // CombatExtended.BipodComp's fields at their initializers; its verb
    // properties stay the def's until the weapon spawns (PostSpawnSetup) or a
    // drafted holder moves (SetUpStart's SetUpInvert).
    if (def->comp_properties<CompProperties_BipodComp>() != nullptr) thing.bipod.emplace();
    // CombatExtended.CompTacticalManager and its tactics comps (ai's
    // CeTacticsState) at their initializers; CE's patch gives every BasePawn
    // the comp.
    if (Pawn* pawn = as_pawn(thing);
        pawn != nullptr && def->comp_properties<CompProperties_TacticalManager>() != nullptr) {
      pawn->ai.ce_tactics.emplace();
    }
    // CombatExtended.CompAmmoUser.Initialize: with an ammo set (UseAmmo, the
    // ammo system being on by Settings.enableAmmoSystem) the loaded and the
    // selected round start as the set's first; the magazine starts empty, and
    // ResetAmmoCount fills it where CE does (pawn generation, a turret's spawn).
    if (const auto* ammo_user = def->comp_properties<CompProperties_AmmoUser>()) {
      AmmoUserState& state = thing.ammo_user.emplace();
      if (ammo_user->ammo_set != nullptr) {
        // The game logs an error for a set without rounds; the sim throws.
        if (ammo_user->ammo_set->ammo_types.empty()) {
          throw std::logic_error(def->def_name + " has no available ammo types");
        }
        state.current_ammo = ammo_user->ammo_set->ammo_types.front().ammo;
        state.selected_ammo = state.current_ammo;
      }
    }
  }
  // CompApparelVerbOwner_Charged.PostPostMake: the charges start full.
  if (const auto* charged = def->comp_properties<CompProperties_ApparelVerbOwnerCharged>()) {
    thing.apparel_charges = ApparelChargesState{charged->max_charges, -1};
  }
  // AbilityUtility.MakeAbility for a CompEquippableAbility (Ability.Initialize:
  // the def's charges), then CompEquippableAbilityReloadable.PostPostMake's
  // Notify_PropsChanged: maxCharges from the comp, the charges full. The
  // ability joins a pawn when the weapon is equipped (combat's notify_equipped).
  if (const auto* equippable = def->comp_properties<CompProperties_EquippableAbility>();
      equippable != nullptr && equippable->ability_def != nullptr) {
    AbilityState& ability = thing.equippable_ability.emplace();
    ability.def = equippable->ability_def;
    if (equippable->ability_def->charges > 0) {
      ability.max_charges = equippable->ability_def->charges;
      ability.charges = ability.max_charges;
    }
    if (const auto* reloadable = def->comp_properties<CompProperties_EquippableAbilityReloadable>()) {
      ability.max_charges = reloadable->max_charges;
      ability.charges = reloadable->max_charges;
    }
  }
  // CombatExtended.CompFireModes.Initialize: InitAvailableFireModes runs at
  // once outside a long event (LongEventHandler.ExecuteWhenFinished), and a
  // new comp resets its modes.
  if (def->comp_properties<CompProperties_FireModes>() != nullptr) thing.fire_modes = make_fire_modes_state(*def);
  // CombatExtended.ProjectileCE's and ExplosionCE's fields.
  if (is_a(def->thing_class, "ProjectileCE")) thing.projectile_ce.emplace();
  if (Explosion* explosion = as_explosion(thing); explosion != nullptr && is_a(def->thing_class, "ExplosionCE")) {
    explosion->explosion.ce.emplace();
  }
  // RimWorld.Filth's fields, for Combat Extended's IncendiaryFuel (the only
  // filth the sim makes).
  if (def->category == ThingCategory::Filth && is_a(def->thing_class, "IncendiaryFuel")) thing.filth.emplace();
  // RimWorld.Gas's and CombatExtended.Smoke's fields.
  if (def->category == ThingCategory::Gas && is_a(def->thing_class, "Smoke")) thing.smoke.emplace();
  // CombatExtended.AmmoThing's cook-off count.
  if (world.ruleset() == Ruleset::CombatExtended && is_a(def->thing_class, "AmmoThing")) thing.ammo_thing.emplace();
  if (const CompProperties_CanBeDormant* dormant = def->comp_properties<CompProperties_CanBeDormant>();
      dormant != nullptr && !dormant->starts_dormant) {
    // CompCanBeDormant.PostPostMake calls WakeUp unless startsDormant is set.
    thing.dormant_woke_up_tick = world.tick();
  }
  if (Pawn* pawn = as_pawn(thing); pawn != nullptr) {
    if (def->comp_properties<CompProperties_Shield>() != nullptr) pawn->combat.shield = ShieldState{pawn->id};
    if (const auto* carrier = def->comp_properties<CompProperties_MechCarrier>()) {
      if (carrier->cost_per_pawn <= 0 || !carrier->spawn_pawn_kind) {
        throw std::logic_error(def->def_name + " needs a mech kind and a positive ingredient cost");
      }
      pawn->combat.carrier.emplace().stock = carrier->starting_ingredient_count;
    }
    const auto* turret = def->comp_properties<CompProperties_TurretGun>();
    if (turret != nullptr && turret->turret_def != nullptr) {
      Thing& gun = make_thing(world, turret->turret_def);
      pawn->combat.mounted_turret.emplace().gun = &gun;
      gun.verb_caster = pawn;
    }
  }
  // Building_TurretGun.PostMake after its base: the burst cooldown starts at
  // turretInitialCooldownTime, then MakeGun makes the gun from turretGunDef,
  // which takes the next id. CombatExtended.Building_TurretGunCE makes its gun
  // the same way (PostMake, MakeGun) and sets the same cooldown at its first
  // SpawnSetup, before it ever ticks.
  if (Building* building = as_building(thing);
      building != nullptr &&
      (is_a(def->thing_class, "Building_TurretGun") || is_a(def->thing_class, "Building_TurretGunCE"))) {
    if (!def->building.has_value() || def->building->turret_gun_def == nullptr) {
      throw std::logic_error(def->def_name + " is a Building_TurretGun without a turretGunDef");
    }
    building->turret.emplace();
    building->turret->burst_cooldown_ticks_left = ticks::seconds_to_ticks(def->building->turret_initial_cooldown_time);
    Thing& gun = make_thing(world, def->building->turret_gun_def);
    building->turret->gun = &gun;
    // Building_TurretGun.UpdateGunVerbs: the gun's verbs take the turret as
    // their caster. Building_TurretGunCE.InitGun also tells the gun's
    // CompAmmoUser its turret (CompAmmoUser.turret).
    gun.verb_caster = building;
    if (gun.ammo_user.has_value()) gun.ammo_user->turret = building;
  }
  return thing;
}

void move_item_aside_for(World& world, Cell loc, const CellRect& footprint, const Thing* spawning) {
  const Map& map = world.map();
  if (gen_grid::get_item_count(loc, map) < gen_grid::get_max_items_allowed_in_cell(loc, map)) return;
  const std::vector<Thing*> things = map.thing_grid().things_list_at(loc);
  for (Thing* item : things) {
    if (item == spawning || item->def->category != ThingCategory::Item) continue;
    despawn(world, *item);
    const auto off_new_thing = [footprint](Cell c) { return !footprint.contains(c); };
    if (!try_place_thing(world, *item, loc, ThingPlaceMode::Near, off_new_thing)) destroy(world, *item);
    return;
  }
}

void spawn(World& world, Thing& thing, Cell loc, Rot4 rot, WipeMode wipe_mode) {
  if (thing.def == nullptr) throw std::invalid_argument("Tried to spawn " + describe(thing) + " without a def");
  Map& map = world.map();
  if (!loc.in_bounds(map.size())) {
    throw std::out_of_range("Tried to spawn " + describe(thing) + " out of bounds at " + to_string(loc));
  }
  if (thing.spawned) throw std::logic_error("Tried to spawn " + describe(thing) + " but it is already spawned");
  // The defect checks of Thing.SpawnSetup, Pawn.SpawnSetup and the zero stack
  // check after it, made before anything changes.
  if (thing.destroyed) throw std::logic_error("Spawning destroyed " + describe(thing));
  if (thing.stack_count > thing.def->stack_limit) {
    throw std::logic_error("Spawned " + describe(thing) + " with stackCount " + std::to_string(thing.stack_count) +
                           " but stackLimit is " + std::to_string(thing.def->stack_limit));
  }
  if (thing.stack_count == 0) throw std::logic_error("Spawned " + describe(thing) + " with 0 stackCount");
  if (const Pawn* pawn = as_pawn(thing)) {
    if (pawn->dead()) throw std::logic_error("Tried to spawn dead pawn " + describe(thing));
    if (pawn->kind_def == nullptr) {
      throw std::logic_error("Tried to spawn pawn " + describe(thing) + " without kindDef");
    }
  }
  // WipeMode.FullRefund refunds what it wipes (GenSpawn.Refund and
  // GenLeaving.DoLeavingsFor, deferred); VanishOrMoveAside moves items off a
  // new building (GenSpawn.CheckMoveItemsAside). No fight spawns with either.
  if (wipe_mode != WipeMode::Vanish) {
    throw std::logic_error("Spawning " + describe(thing) + " with WipeMode." + enum_name(wipe_mode) +
                           " is deferred: no fight spawns with it");
  }
  // CompGlower.PostSpawnSetup in SpawnSetup asks whether the light is lit.
  if (has_glower(thing)) require_supported_glower(thing);
  // Building_JammedDoor and Building_HackableDoor are locked by comps the sim does not model.
  if (const Building* building = as_building(thing); building != nullptr && building->door.has_value()) {
    require_supported_door(*building);
  }

  // Rot4.Random.
  if (thing.def->randomize_rotation_on_spawn) {
    Rand rand = world.rand(rng_purpose::kWorldSpawnRotation, thing.id);
    rot = Rot4(rand.range_inclusive(0, 3));
  }
  const CellRect occupied = gen_adj::occupied_rect(loc, rot, thing.def->size);
  if (!occupied.in_bounds(map.size())) {
    throw std::out_of_range("Tried to spawn " + describe(thing) + " out of bounds at " + to_string(loc) +
                            " (out of bounds because of its size)");
  }

  wipe_existing_things(world, map, loc, rot, *thing.def);
  // The game does this only while ProgramState is Playing, which the sim
  // always is.
  if (thing.def->category == ThingCategory::Item) move_item_aside_for(world, loc, occupied, &thing);

  thing.rotation = rot;
  thing.position = loc;
  if (thing.holder != nullptr) remove_from_holder(world, thing, true);
  spawn_setup(world, map, thing);

  // The other pawns under an impassable thing move off it
  // (Pawn_PathFollower.TryRecoverFromUnwalkablePosition(error: false)), each
  // cell's thing list copied first.
  if (thing.def->passability == Traversability::Impassable) {
    for (const Cell c : occupied) {
      const std::vector<Thing*> things = map.thing_grid().things_list_at(c);
      for (Thing* other : things) {
        if (other == &thing) continue;
        if (Pawn* pawn = as_pawn(*other)) try_recover_from_unwalkable_position(world, *pawn);
      }
    }
  }
}

void set_position(Thing& thing, Cell value) {
  if (value == thing.position) return;
  Map* map = thing.spawned ? thing.map : nullptr;
  if (map != nullptr) {
    // A thing that affects regions does not move in the game (it warns).
    deregister_in_regions(thing, *map);
    map->thing_grid().deregister(thing);
    map->cover_grid().deregister(thing);
  }
  thing.position = value;
  // Combat Extended's Harmony_Thing_Position, after positionInt is set.
  if (map != nullptr) {
    if (ThingsTracker* tracker = map->things_tracker()) tracker->notify_position_changed(thing, map->world().tick());
  }
  if (map != nullptr) {
    map->thing_grid().register_thing(thing);
    map->cover_grid().register_thing(thing);
    if (const Building* building = as_building(thing); building != nullptr && building->power) {
      map->power_grid().topology_changed();
    }
    map->gas_grid().notify_thing_spawned(thing);
    register_in_regions(thing, *map);
    if (thing.def->affects_reachability()) map->reachability().clear_cache();
  }
}

void despawn(World& world, Thing& thing, DestroyMode mode) {
  if (thing.destroyed) throw std::logic_error("Tried to despawn " + describe(thing) + " which is already destroyed");
  if (!thing.spawned) throw std::logic_error("Tried to despawn " + describe(thing) + " which is not spawned");
  Map& map = *thing.map;
  Building* building = as_building(thing);
  Pawn* pawn = as_pawn(thing);

  // Building_OutfitStand.DeSpawn before its base: unless it vanishes or is
  // replaced, it drops what it holds near its cell.
  if (building != nullptr && building->outfit_stand.has_value() && mode != DestroyMode::Vanish &&
      mode != DestroyMode::WillReplace) {
    stand_drop_all(world, *building, thing.position);
  }

  // Pawn.DeSpawn before its base.
  if (pawn != nullptr && world.listener != nullptr) world.listener->pawn_despawning(world, *pawn);

  // Thing.DeSpawn, after Combat Extended's Harmony_Thing_DeSpawn prefix.
  if (ThingsTracker* tracker = map.things_tracker()) tracker->notify_despawned(thing);
  deregister_in_regions(thing, map);
  map.lister_things().remove(thing);
  map.thing_grid().deregister(thing);
  map.cover_grid().deregister(thing);
  if (thing.def->affects_regions()) map.region_dirtyer().notify_thing_affecting_regions_despawned(thing);
  map.pathing().recalculate_perceived_path_cost_under_thing(thing);
  if (thing.def->affects_reachability()) map.reachability().clear_cache();
  world.tick_manager().deregister_all_tickability_for(thing);
  thing.map = nullptr;
  thing.spawned = false;
  if (building != nullptr && building->power) map.power_grid().building_despawned(*building);
  map.attack_targets_cache().notify_thing_despawned(thing);
  map.attack_target_reservation_manager().release_all_for_target(thing);
  thing.spawned_tick = -1;
  thing.despawned_tick = world.tick();
  if (world.listener != nullptr) world.listener->thing_despawned(world, thing);

  // ThingWithComps.DeSpawn after its base: CompGlower.PostDeSpawn on the map
  // the thing left, then the other comps' PostDeSpawn (combat's).
  if (has_glower(thing)) glower_update_lit(map, thing);
  if (is_a(thing, "ThingWithComps") && world.listener != nullptr) {
    world.listener->thing_comps_post_despawn(world, thing, mode);
  }

  // Fire.DeSpawn after its base, on the map the fire left.
  if (thing.kind == ThingKind::Fire) recalc_paths_on_and_around_fire(map, thing);

  // Building.DeSpawn after its base, with MapEvents.Notify_BuildingDespawned
  // (the avoid grid's subscriber) after the listers.
  if (building != nullptr) {
    if (thing.def->is_edifice()) map.edifice_grid().deregister(*building);
    if (thing.def->block_light) {
      for (Cell c : gen_adj::occupied_rect(thing)) map.glow_grid().light_blocker_removed(c);
    }
    map.lister_buildings().remove(*building);
    map.avoid_grid().notify_building_despawned(*building);
  }

  // Building_Door.DeSpawn after its base.
  if (building != nullptr && building->door.has_value()) door_despawn(world, *building, map);

  // Pawn.DeSpawn after its base.
  if (pawn != nullptr) {
    stop_path(world, *pawn);
    map.attack_target_reservation_manager().release_all_claimed_by(*pawn);
    if (world.listener != nullptr) world.listener->pawn_despawned(world, *pawn);
    map.map_pawns().deregister_pawn(*pawn);
  }
}

void destroy(World& world, Thing& thing, DestroyMode mode) {
  Pawn* pawn = as_pawn(thing);
  if (pawn != nullptr && mode != DestroyMode::Vanish && mode != DestroyMode::KillFinalize) {
    throw std::logic_error("Destroyed pawn " + describe(thing) + " with unsupported mode " + enum_name(mode));
  }
  if (!thing.def->destroyable) throw std::logic_error("Tried to destroy non-destroyable " + describe(thing));
  if (thing.destroyed) throw std::logic_error("Tried to destroy already-destroyed " + describe(thing));

  // Thing.Destroy.
  if (thing.spawned) despawn(world, thing, mode);
  thing.destroyed = true;
  if (thing.holder != nullptr && should_auto_remove_destroyed_things(*thing.holder)) {
    remove_from_holder(world, thing, false);
  }
  if (pawn == nullptr) thing.stack_count = 0;

  // ThingWithComps.Destroy after Thing.Destroy: the comps' PostDestroy, then
  // AttachableThing.Destroy's detachment (combat's).
  if (is_a(thing, "ThingWithComps") && world.listener != nullptr) {
    world.listener->thing_comps_post_destroy(world, thing, mode);
  }

  // Pawn.Destroy after its base: a pawn that does not die loses its gear.
  if (pawn != nullptr && mode != DestroyMode::KillFinalize) {
    clear_and_destroy_contents(world, pawn->equipment);
    clear_and_destroy_contents(world, pawn->inventory);
    clear_and_destroy_contents(world, pawn->apparel);
  }
}

void kill(World& world, Thing& thing) {
  if (thing.kind == ThingKind::Pawn) {
    throw std::logic_error("kill handles non-pawns; Pawn.Kill is in the health area: " + describe(thing));
  }
  destroy(world, thing, DestroyMode::KillFinalize);
}

void set_faction(World& world, Thing& thing, FactionId faction) {
  if (!thing.def->can_have_faction()) {
    throw std::logic_error("Tried to SetFaction on " + describe(thing) + " which cannot have a faction");
  }
  if (thing.kind == ThingKind::Pawn) throw std::logic_error("Pawn.SetFaction is deferred: " + describe(thing));
  Building* building = as_building(thing);
  Map* map = thing.spawned ? thing.map : nullptr;
  if (building != nullptr && map != nullptr) map->lister_buildings().remove(*building);
  thing.faction = faction;
  if (map != nullptr && implements(thing, ThingInterface::kAttackTarget)) map->attack_targets_cache().update_target(thing);
  // MapEvents.Notify_ThingFactionChanged has no subscriber in the game.
  if (building != nullptr && map != nullptr) map->lister_buildings().add(*building);
}

bool spawning_wipes(const ThingDef& new_def, const ThingDef& old_def, bool ignore_destroyable) {
  const ThingCategory category = new_def.category;
  const ThingCategory old_category = old_def.category;
  if (category == ThingCategory::Attachment || category == ThingCategory::Mote || category == ThingCategory::Filth ||
      category == ThingCategory::Projectile) {
    return false;
  }
  if (!ignore_destroyable && !old_def.destroyable) return false;
  if (category == ThingCategory::Plant) return false;
  if (category == ThingCategory::PsychicEmitter) return old_category == ThingCategory::PsychicEmitter;
  if (old_category == ThingCategory::Filth && new_def.passability != Traversability::Standable) return true;
  if (old_category == ThingCategory::Item && new_def.passability == Traversability::Impassable &&
      new_def.surface_type == SurfaceType::None) {
    return true;
  }
  // GenSpawn.SpawningWipes replaces an underlaid conduit when a transmitting
  // building takes its cell, including when changing a conduit type.
  if (new_def.ever_transmits_power() && old_def.building && old_def.building->is_power_conduit) return true;
  // The remaining frame, blueprint and ActiveDropPod rules use defs the sim
  // does not make.
  if (new_def.wipes_plants && category == ThingCategory::Building && old_category == ThingCategory::Plant) return true;
  if (new_def.blocks_planting() && old_category == ThingCategory::Plant) return true;
  if (new_def.is_edifice()) {
    if (old_category == ThingCategory::PsychicEmitter) return true;
    if (old_def.is_edifice()) return true;
  }
  const auto blocks = [](const ThingDef& blocker, const ThingDef& other) {
    return std::ranges::find(blocker.blocks_altitudes, other.altitude_layer) != blocker.blocks_altitudes.end();
  };
  return blocks(new_def, old_def) || blocks(old_def, new_def);
}

void set_quality_outsider(Thing& thing, QualityCategory quality, Rand& rand) {
  if (!thing.quality.has_value()) throw std::logic_error(describe(thing) + " has no CompQuality to set");
  thing.quality = quality;
  const CompProperties_Art* art = thing.def->comp_properties<CompProperties_Art>();
  // CompArt.InitializeArtInternal returns at once for art already set up
  // (its title is set). CanShowArt: mustBeFullGrave asks for a
  // Building_Grave holding a corpse, which no gear is.
  if (art == nullptr || thing.art_active) return;
  if (art->must_be_full_grave || quality < art->min_quality_for_artistic) return;
  // TaleManager.GetRandomTaleReferenceForArt(Outsider), like the branch for
  // a game not yet playing, gives TaleReference.Taleless, whose constructor
  // draws its seed (Rand.Range(0, int.MaxValue)); GenerateTitle resolves the
  // title on a stream of that seed between Rand.PushState and PopState, which
  // leaves the caller's stream where it was.
  static_cast<void>(rand.range(0, std::numeric_limits<int>::max()));
  thing.art_active = true;
}

bool can_stack_with(const Thing& thing, const Thing& other) {
  // Book.CanStackWith: never. MinifiedThing.CanStackWith: only with another
  // minified thing, then its base and the inner things.
  if (is_a(thing, "Book")) return false;
  const bool minified = is_a(thing, "MinifiedThing");
  if (minified && !is_a(other, "MinifiedThing")) return false;
  // Thing.CanStackWith.
  if (thing.destroyed || other.destroyed) return false;
  if (thing.def->category != ThingCategory::Item) return false;
  if (thing.def != other.def || thing.stuff != other.stuff) return false;
  // ThingWithComps.CanStackWith: each comp's AllowStackWith in the def's
  // order; ThingComp's own allows.
  if (is_a(thing, "ThingWithComps")) {
    for (const Poly<CompProperties>& comp : thing.def->comps) {
      if (comp == nullptr) continue;
      if (comp->comp_class == "CompQuality") {
        // CompQuality.AllowStackWith: other has a quality, and the same one.
        if (!other.quality.has_value() || other.quality != thing.quality) return false;
      } else if (comp->comp_class == "CompArt") {
        // CompArt.AllowStackWith: not while thing's own art is set up
        // (CompArt.Active), whatever other's is.
        if (thing.art_active) return false;
      } else if (unmodelled_stacking_comp(*comp)) {
        throw std::logic_error("Whether " + describe(thing) + " stacks with " + describe(other) +
                               " reads the state of " + comp->class_name + ", which the sim does not keep");
      }
    }
  }
  if (minified) {
    throw std::logic_error("MinifiedThing.CanStackWith compares the inner things of " + describe(thing) + " and " +
                           describe(other) + ", which the sim does not make");
  }
  return true;
}

bool try_absorb_stack(World& world, Thing& thing, Thing& other, bool respect_stack_limit) {
  if (!can_stack_with(thing, other)) return false;
  // ThingUtility.TryAbsorbStackNumToTake.
  const int num = respect_stack_limit ? std::min(other.stack_count, thing.def->stack_limit - thing.stack_count)
                                      : other.stack_count;
  // ThingWithComps.TryAbsorbStack runs the comps' PreAbsorbStack, which move
  // state the sim does not keep (CompRottable, CompIngredients, ...).
  if (thing.def->use_hit_points) {
    const int total = thing.hit_points * thing.stack_count + other.hit_points * num;
    thing.hit_points = mathf::ceil_to_int(static_cast<float>(total) / static_cast<float>(thing.stack_count + num));
  }
  thing.stack_count += num;
  other.stack_count -= num;
  // The map mesh, the steal debug drawer and ListerMergeables are drawing and
  // colony hauling.
  if (other.stack_count <= 0) {
    destroy(world, other);
    return true;
  }
  return false;
}

Thing& split_off(World& world, Thing& thing, int count) {
  if (count <= 0) throw std::invalid_argument("SplitOff with count <= 0");
  if (count >= thing.stack_count) {
    if (count > thing.stack_count) {
      throw std::logic_error("Tried to split off " + std::to_string(count) + " of " + describe(thing) +
                             " but there are only " + std::to_string(thing.stack_count));
    }
    // DeSpawnOrDeselect and holdingOwner.Remove.
    if (thing.spawned) despawn(world, thing);
    if (thing.holder != nullptr) remove_from_holder(world, thing, false);
    return thing;
  }
  Thing& piece = make_thing(world, thing.def, thing.stuff);
  piece.stack_count = count;
  thing.stack_count -= count;
  if (thing.def->use_hit_points) piece.hit_points = thing.hit_points;
  // ThingWithComps.SplitOff: the comps' PostSplitOff. CompQuality's copies the
  // quality and CompForbiddable's the forbidden flag; the others copy state
  // the sim does not keep (rot, ingredients, colour, ...).
  if (thing.quality.has_value()) piece.quality = thing.quality;
  set_forbidden(piece, thing.forbidden);
  return piece;
}

}  // namespace rwsim
