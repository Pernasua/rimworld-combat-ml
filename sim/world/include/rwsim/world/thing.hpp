#pragma once

// Verse.Thing state and Verse.Building with the door, power, fuel and manning
// state that pathing, threat checks and lights read, and the Projectile,
// Explosion and Fire things whose state the combat area owns. The World owns
// every Thing (world.hpp) in creation order and never frees one, so areas hold
// raw pointers.

#include <cstdint>
#include <climits>
#include <optional>
#include <string>
#include <vector>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/core/color.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/ids.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class Map;
struct Building;
struct CompProperties_Power;
struct ThingClass;

// The C# class family of ThingDef.thingClass that the simulator distinguishes
// (thing_class.hpp maps each class to its family).
enum class ThingKind : std::uint8_t { Item, Pawn, Building, Projectile, Fire, Corpse, Plant, Explosion };

// RimWorld.CompMechPowerCell.powerTicksLeft and depleted.
struct MechPowerCellState {
  int power_ticks_left = 0;
  bool depleted = false;
};

struct Thing {
  ThingKind kind = ThingKind::Item;
  // Thing.thingIDNumber, set by World::make.
  ThingId id = kNoThing;
  const ThingDef* def = nullptr;
  // The def's thingClass in world's class table (thing_class.hpp), resolved
  // by make_thing; null for a thing made any other way, whose class
  // thing_class.hpp then looks up by name.
  const ThingClass* thing_class = nullptr;
  // Thing.stuffInt.
  const ThingDef* stuff = nullptr;
  // Thing.positionInt and Thing.rotationInt.
  Cell position = Cell::invalid();
  Rot4 rotation = Rot4::north();
  // Thing.stackCount.
  int stack_count = 1;
  // Thing.factionInt as an id; kNoFaction is a null faction.
  FactionId faction = kNoFaction;
  // Thing.hitPointsInt: -1 until the def's MaxHitPoints is applied at creation.
  int hit_points = -1;
  // The thing whose ThingOwner holds this one (a pawn for its equipment,
  // apparel, inventory and carried thing); null on the map or nowhere.
  Thing* holder = nullptr;
  // Thing.Spawned and Thing.Destroyed.
  bool spawned = false;
  bool destroyed = false;
  // Thing.spawnedTick and Thing.despawnedTick.
  int spawned_tick = -1;
  int despawned_tick = -1;
  // CompCanBeDormant.wokeUpTick and CompInitiatable's runtime delay override.
  // The dormant tick is intMin until the comp wakes.
  int dormant_woke_up_tick = INT_MIN;
  int initiation_delay_ticks_override = 0;
  // Thing.tickDelta: ticks since the last TickInterval.
  int tick_delta = 0;
  // CompQuality.qualityInt, present when the def has the comp.
  std::optional<QualityCategory> quality;
  // CompArt.Active: the comp's taleRef is set, which CompQuality.SetQuality
  // with an ArtGenerationContext does for a quality CompArt.CanShowArt takes
  // (set_quality); a made thing has none.
  bool art_active = false;
  // CompForbiddable.forbiddenInt of a thing whose def has the comp
  // (world/forbiddable.hpp sets it); false for any other.
  bool forbidden = false;
  // Verb.caster of the thing's CompEquippable verbs: the pawn
  // Pawn_EquipmentTracker.Notify_EquipmentAdded last gave them to (combat's
  // notify_equipment_added), which nothing clears, so a weapon put away or
  // dropped keeps it; a turret for its gun (Building_TurretGun.UpdateGunVerbs);
  // for apparel with CompApparelVerbOwner_Charged the pawn
  // Pawn_ApparelTracker.Notify_ApparelAdded last gave its verbs to (combat's
  // notify_apparel_added), kept once the apparel is gone; null for a thing
  // never equipped or worn. CompAmmoUser.Wielder reads it.
  Thing* verb_caster = nullptr;
  // CompBiocodable.codedPawn of a biocoded thing (CompBiocodable.biocoded):
  // the pawn PawnWeaponGenerator or PawnApparelGenerator coded the generated
  // gear for on the request's or kind's biocode chance; null for a thing that
  // is not biocoded. A bladelink weapon's bond (CompBladelinkWeapon, coded on
  // equip) is not kept.
  const Thing* biocoded_for = nullptr;
  // Verse.CompLifespan.age, present when the def has the comp (-1 when made,
  // the field's initializer); world/lifespan.hpp ages it.
  std::optional<int> lifespan_age;
  // RimWorld.CompExplosive's state (combat/combat_state.hpp), present when the
  // def has CompProperties_Explosive; combat writes it.
  std::optional<ExplosiveState> explosive;
  // RimWorld.IncineratorSpray's state (combat/combat_state.hpp), present for a
  // thing of that class, which combat makes and writes.
  std::optional<IncineratorSprayState> incinerator_spray;
  // RimWorld.CompProjectileInterceptor's state (combat/combat_state.hpp),
  // present when the def has CompProperties_ProjectileInterceptor: make_thing
  // makes it (PostPostMake) and combat writes it.
  std::optional<ProjectileInterceptorState> interceptor;
  // RimWorld.CompDestroyAfterDelay.spawnTick, present when the def has the
  // comp: spawning sets it (PostSpawnSetup), world/destroy_after_delay.hpp
  // reads it.
  std::optional<int> destroy_after_delay_spawn_tick;
  // RimWorld.CompApparelVerbOwner_Charged's charges (combat/combat_state.hpp),
  // present when the def has CompProperties_ApparelVerbOwnerCharged:
  // make_thing makes it full (PostPostMake) and combat writes it.
  std::optional<ApparelChargesState> apparel_charges;
  // The Ability of RimWorld.CompEquippableAbility (combat/combat_state.hpp),
  // present when the def has CompProperties_EquippableAbility with an
  // abilityDef: make_thing makes it with its charges (CompEquippableAbilityReloadable.PostPostMake),
  // combat's notify_equipped gives it to the holder and combat writes it.
  std::optional<AbilityState> equippable_ability;
  // RimWorld.PawnFlyer's state (combat/combat_state.hpp), present for a thing
  // of that class, which combat makes and writes; the flyer holds its flying
  // pawn (the pawn's holder).
  std::optional<PawnFlyerState> pawn_flyer;
  // RimWorld.CompMechPowerCell's state (world/mech_power_cell.hpp), present
  // when the def has the comp: make_thing makes it, spawning fills it
  // (PostSpawnSetup).
  std::optional<MechPowerCellState> mech_power_cell;
  // RimWorld.CompHunterDrone's fuse state (combat/combat_state.hpp), present
  // when the def has CompProperties_HunterDrone.
  std::optional<HunterDroneState> hunter_drone;
  // RimWorld.CompReleaseGas's gas release state (combat/combat_state.hpp),
  // present when the def has CompProperties_ReleaseGas.
  std::optional<ReleaseGasState> release_gas;
  // CombatExtended.CompArmorDurability's state (combat/combat_state.hpp),
  // present when the def has CompProperties_ArmorDurability: make_thing makes
  // it full (PostPostMake) and combat writes it.
  std::optional<ArmorDurabilityState> armor_durability;
  // CombatExtended.ProjectileCE's state (combat/combat_state.hpp), present for
  // a thing of that class (a ThingWithComps, not a Verse.Projectile): make_thing
  // makes it, combat writes it.
  std::optional<ProjectileCeState> projectile_ce;
  // CombatExtended.CompFireModes' modes (combat/combat_state.hpp), present
  // when the def has CompProperties_FireModes: make_thing makes it
  // (world/fire_modes.hpp), combat reads it and ai sets it.
  std::optional<FireModesState> fire_modes;
  // CombatExtended.BipodComp's state (combat/combat_state.hpp), present when
  // the def has CompProperties_BipodComp under Combat Extended's ruleset:
  // make_thing makes it, combat writes it.
  std::optional<BipodState> bipod;
  // CombatExtended.CompAmmoUser's state (combat/combat_state.hpp), present
  // when the def has CompProperties_AmmoUser under Combat Extended's ruleset:
  // make_thing makes it (Initialize), combat writes it.
  std::optional<AmmoUserState> ammo_user;
  // RimWorld.Filth's fields (combat/combat_state.hpp), present for Combat
  // Extended's IncendiaryFuel, the only filth the sim makes: make_thing makes
  // it, combat writes it.
  std::optional<FilthState> filth;
  // RimWorld.Gas's and CombatExtended.Smoke's fields (combat/combat_state.hpp),
  // present for CE's black smoke, the only Gas thing the sim makes: make_thing
  // makes it, combat writes it.
  std::optional<SmokeState> smoke;
  // CombatExtended.AmmoThing's field (combat/combat_state.hpp), present for a
  // thing of that class under the Combat Extended ruleset: make_thing makes
  // it, combat writes it.
  std::optional<AmmoThingState> ammo_thing;
  // CompGlower.glowRadiusOverride and glowColorOverride, null for the def's
  // CompProperties_Glower values; in a fight only CompDisruptorFlare sets them
  // (world/glower.hpp).
  std::optional<float> glow_radius_override;
  std::optional<ColorInt> glow_color_override;
  // Thing.mapIndexOrState resolved: the map while spawned, null otherwise.
  Map* map = nullptr;
  // The combat random streams opened for this thing in the current tick
  // (combat/combat_state.hpp); combat writes it.
  CombatRngCounter combat_rng;

  Thing() = default;
  Thing(const Thing&) = delete;
  Thing& operator=(const Thing&) = delete;
  virtual ~Thing() = default;

  // Thing.PositionHeld: the position of the outermost holder.
  Cell position_held() const { return holder != nullptr ? holder->position_held() : position; }
  // Thing.SpawnedOrAnyParentSpawned: the thing or one of its holders is
  // spawned, so Thing.MapHeld is not null.
  bool spawned_or_any_parent_spawned() const {
    return spawned || (holder != nullptr && holder->spawned_or_any_parent_spawned());
  }
};

struct Corpse : Thing {
  Pawn* inner_pawn = nullptr;
  int refusal_due_tick = -1;
  int spent_refusal_id = -1;
};

// RimWorld.Building_Door state (door.hpp holds the rules). ticksOpen is left
// out: only ContainmentBreached reads it, for the Anomaly containment strength
// of a room (StatWorker_ContainmentStrength).
struct DoorState {
  // Building_Door.openInt and holdOpenInt.
  bool open = false;
  bool hold_open = false;
  int last_friendly_touch_tick = -9999;
  int ticks_until_close = 0;
  // Building_Door.approachingPawn, which only FogGrid.Notify_PawnEnteringDoor reads.
  ThingId approaching_pawn = kNoThing;
  int ticks_since_open = 0;
  // Building_Door.freePassageWhenClearedReachabilityCache: FreePassage when
  // the door last cleared the reachability cache.
  bool free_passage_when_cleared_reachability_cache = false;
};

// RimWorld.CompMannable state (mannable.hpp reads and writes it).
struct MannableState {
  // CompMannable.lastManTick and lastManPawn.
  int last_man_tick = -1;
  ThingId last_man_pawn = kNoThing;
};

// RimWorld.Building_OutfitStand's innerContainer and the part of its
// StorageSettings a fight can differ in (outfit_stand.hpp holds the rules).
struct OutfitStandState {
  // Building_OutfitStand.innerContainer in ThingOwner order; each thing's
  // Thing::holder is the stand.
  std::vector<Thing*> held;
  // ThingCategoryDef names the player allowed on the stand's own filter
  // (ThingFilter.SetAllow) over the def's defaultStorageSettings, as a demo
  // map's stand allows ApparelUtility and Weapons.
  std::vector<std::string> allowed_categories;
};

// Verse.Building. door is set when the def's thingClass is a Building_Door.
struct BuildingPowerState {
  const CompProperties_Power* properties = nullptr;
  Building* connection = nullptr;
  int net_index = -1;
  float stored_energy = 0.0f;
  float wind_watts = 0.0f;
  float wind_cached_watts = 0.0f;
  int wind_ticks = 0;
  int battery_wick_ticks = 0;
  bool switch_on = true;
  bool broken_down = false;
};

struct Building : Thing {
  Building() { kind = ThingKind::Building; }

  // Building_TurretGun's state (combat/combat_state.hpp), present when the
  // def's thingClass is a Building_TurretGun; make_thing makes it with the
  // turret's gun, combat writes it.
  std::optional<TurretState> turret;
  std::optional<DoorState> door;
  // CompStunnable.StunHandler (combat/combat_state.hpp), present when the def
  // has a CompStunnable; combat writes it.
  std::optional<StunHandlerState> stunner;
  // CompPowerTrader.PowerOn. The map's power grid owns it in simulation.
  // A replay can supply this value from the game.
  std::optional<bool> power_on;
  std::optional<BuildingPowerState> power;
  // CompRefuelable.fuel, present when the def has a CompRefuelable
  // (refuelable.hpp). It starts at CompRefuelable.Initialize's level, and the
  // scenario may set it before finalize_init; during a fight it changes
  // through consume_fuel.
  std::optional<float> fuel;
  // Present when the def has a CompMannable.
  std::optional<MannableState> mannable;
  // Present when the def's thingClass is a Building_OutfitStand.
  std::optional<OutfitStandState> outfit_stand;
};

// Verse.Projectile: a thing of the Projectile class family, whose flight
// state the combat area owns.
struct Projectile : Thing {
  Projectile() { kind = ThingKind::Projectile; }

  ProjectileState projectile;
};

// Verse.Explosion: the thing GenExplosion.DoExplosion spawns at the centre,
// which affects its cells over the following ticks.
struct Explosion : Thing {
  Explosion() { kind = ThingKind::Explosion; }

  ExplosionState explosion;
};

// RimWorld.Fire: a fire on the ground, or attached to a pawn (FireState::parent).
struct Fire : Thing {
  Fire() { kind = ThingKind::Fire; }

  FireState fire;
};

// The thing as an Explosion or a Fire (C# `thing is Explosion`, `thing is
// Fire`), null for other kinds.
inline Explosion* as_explosion(Thing& thing) {
  return thing.kind == ThingKind::Explosion ? static_cast<Explosion*>(&thing) : nullptr;
}
inline const Explosion* as_explosion(const Thing& thing) {
  return thing.kind == ThingKind::Explosion ? static_cast<const Explosion*>(&thing) : nullptr;
}
inline Fire* as_fire(Thing& thing) { return thing.kind == ThingKind::Fire ? static_cast<Fire*>(&thing) : nullptr; }
inline const Fire* as_fire(const Thing& thing) {
  return thing.kind == ThingKind::Fire ? static_cast<const Fire*>(&thing) : nullptr;
}

// The thing as a Projectile (C# `thing is Projectile`), null for other kinds.
inline Projectile* as_projectile(Thing& thing) {
  return thing.kind == ThingKind::Projectile ? static_cast<Projectile*>(&thing) : nullptr;
}
inline const Projectile* as_projectile(const Thing& thing) {
  return thing.kind == ThingKind::Projectile ? static_cast<const Projectile*>(&thing) : nullptr;
}

// The thing as a Building (C# `thing is Building`), null for other kinds.
inline Building* as_building(Thing& thing) {
  return thing.kind == ThingKind::Building ? static_cast<Building*>(&thing) : nullptr;
}
inline const Building* as_building(const Thing& thing) {
  return thing.kind == ThingKind::Building ? static_cast<const Building*>(&thing) : nullptr;
}

// The thing in error messages: "thing <id> (<defName>)".
std::string describe(const Thing& thing);

}  // namespace rwsim
