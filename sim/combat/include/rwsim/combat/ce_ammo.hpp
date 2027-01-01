#pragma once

// Combat Extended's ammunition (CE 1.6.7.4.0) under its ruleset:
//
// - CompAmmoUser on a gun or a turret's gun (Comps/CompAmmoUser.cs): the
//   magazine, the loaded and the selected round, the shot's consumption,
//   reloading and unloading, and what a gun does when its rounds run out;
// - CompInventory on a pawn (Comps/CompInventory.cs): the weight and bulk it
//   carries (UpdateInventory), which the load stats read (CePawnState), the
//   rounds and weapons in its inventory, whether a thing fits, and the switch
//   to another carried weapon;
// - the ammunition choice of the reload command (Gizmos/Command_Reload.cs),
//   which a controller uses to switch rounds.
//
// A round is an AmmoDef: a ThingDef with the ammo part (data/ce_defs.hpp). The
// rounds a pawn carries are AmmoDef things in Pawn::inventory; the comp's state
// is Thing::ammo_user (combat_state.hpp). The rules that start a job (a reload,
// a weapon switch) reach ai through the WorldListener's CE job hooks, as the
// comps call Pawn_JobTracker in the game. Each function throws
// std::logic_error for a thing without the comp it reads.

#include <functional>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
class DataPack;
struct AmmoSetDef;
struct CompProperties_AmmoUser;
}

namespace rwsim::combat::ce {

// ---- CompAmmoUser ---------------------------------------------------------------

// The thing's CompProperties_AmmoUser, null for a thing without CompAmmoUser
// (every thing of a vanilla pack).
const CompProperties_AmmoUser* ammo_user_props(const Thing& weapon);
// Whether the thing has CompAmmoUser (ThingWithComps.TryGetComp<CompAmmoUser>).
bool has_ammo_user(const Thing& weapon);

// CompAmmoUser.UseAmmo: an ammo set, while the ammo system is on
// (Settings.enableAmmoSystem, on by default).
bool use_ammo(const Thing& weapon);
// CompAmmoUser.MagSize: the MagazineCapacity stat truncated to an int, and
// HasMagazine: above 0.
int mag_size(const World& world, const Thing& weapon);
bool has_magazine(const World& world, const Thing& weapon);
// CompAmmoUser.CurMagCount.
int cur_mag_count(const Thing& weapon);
// CompAmmoUser.CurrentAmmo (the loaded round while UseAmmo, else null) and
// SelectedAmmo.
const ThingDef* current_ammo(const Thing& weapon);
const ThingDef* selected_ammo(const Thing& weapon);
// CompAmmoUser.CurAmmoProjectile and SelectedAmmoProjectile: the ammo set's
// projectile for the round, else the def's first verb's defaultProjectile.
const ThingDef* cur_ammo_projectile(const Thing& weapon);
const ThingDef* selected_ammo_projectile(const Thing& weapon);
// CompAmmoUser.ReloadTime: reloadTime times the selected round's
// ProjectilePropertiesCE.reloadTimeMultiplier, at least 0.01 seconds.
float reload_time(const Thing& weapon);
// CompAmmoUser.Wielder: the pawn whose equipment verbs last had it
// (Thing::verb_caster: Pawn_EquipmentTracker.Notify_EquipmentAdded sets
// Verb.caster and nothing clears it) unless another pawn's inventory holds
// it, so a gun put away or dropped keeps its wielder; null for a turret's
// gun or a weapon never equipped. Holder: the wielder, else the pawn whose
// inventory holds it.
Pawn* wielder(const Thing& weapon);
Pawn* holder(const Thing& weapon);
// CompAmmoUser.HasAmmo (the holder's inventory holds a round of the set),
// HasAmmoOrMagazine, HasAndUsesAmmoOrMagazine and CanBeFiredNow.
bool has_ammo(const World& world, const Thing& weapon);
// CompAmmoUser.TryPickupAmmo for the gun's holder (a humanlike in no mental
// state): the first round of the gun's set GenClosest.AmmoInRange finds
// within 6 cells (CE's ThingsTracker ammunition model; for a colonist only
// one beside it and not forbidden to it) that the holder can reach and fit
// any of into its
// inventory, at most four magazines (MagSizeOverride or MagSize) of it: a
// stack beside the holder goes into the inventory at once, another is
// fetched by a TakeInventory job (StartJob, InterruptForced); then the gun's
// reload job (TryMakeReloadJob) goes first in the job queue and a drafted
// holder's current job ends InterruptForced, both through the listener's
// ce_pickup_ammo_jobs. The reservation test is left out with the physical
// reservations.
bool try_pickup_ammo(World& world, Thing& weapon);
// CompAmmoUser.MagsLeft: the holder's CompInventory updated
// (UpdateInventory), then the rounds of the gun's set it carries (a count of
// rounds, not of magazines); 0 without the comp.
int mags_left(World& world, const Thing& weapon);
// MagsLeft's count without its update, which reads the inventory itself, not
// the comp's cache (an observer's read); 0 without CompInventory or an ammo
// set.
int carried_rounds(const Thing& weapon);
bool has_ammo_or_magazine(const World& world, const Thing& weapon);
bool has_and_uses_ammo_or_magazine(const World& world, const Thing& weapon);
bool can_be_fired_now(const World& world, const Thing& weapon);
// CompAmmoUser.EmptyMagazine, FullMagazine and MissingToFullMagazine.
bool empty_magazine(const World& world, const Thing& weapon);
bool full_magazine(const World& world, const Thing& weapon);
int missing_to_full_magazine(const World& world, const Thing& weapon);

// Whether the pawn's current driver is a CombatExtended.AI.IJobDriver_Tactical:
// its job's def names JobDriver_AttackOpportunistic, the only one (ai's,
// ai/job_drivers.hpp). Such a pawn skips CompTacticalManager's cast checks,
// TryStartReload and the help requests.
bool on_tactical_job(const Pawn& pawn);

// The CompAmmoUser.CurMagCount setter: a new count of at least 0 updates the
// holder's CompInventory.
void set_cur_mag_count(World& world, Thing& weapon, int value);
// The CompAmmoUser.SelectedAmmo setter: a weapon without a magazine loads the
// selected round at once.
void set_selected_ammo(World& world, Thing& weapon, const ThingDef* ammo);
// CompAmmoUser.Notify_ShotFired: the magazine loses the shot's rounds; a
// weapon without a magazine destroys the round TryPrepareShot took.
void notify_shot_fired(World& world, Thing& weapon, int ammo_consumed_per_shot);
// CompAmmoUser.Notify_PostShotFired: false (after DoOutOfAmmoAction) once
// neither the magazine nor the inventory has a round.
bool notify_post_shot_fired(World& world, Thing& weapon);
// CompAmmoUser.TryPrepareShot: a magazine with rounds; a weapon without a
// magazine takes one round of the selected kind (else another of its set)
// from the inventory.
bool try_prepare_shot(World& world, Thing& weapon);
// CompAmmoUser.TryStartReload: a turret's gun orders its turret's reload; a
// wielded gun unloads and starts a reload job (ReloadWeapon) when its holder
// carries a round, else runs out of ammunition (DoOutOfAmmoAction).
void try_start_reload(World& world, Thing& weapon);
// Whether try_start_reload would start the ReloadWeapon job now, read without
// its unload: a wielded gun with a magazine whose wielder is on no tactical
// job (IJobDriver_Tactical) and has a round to load
// once the magazine is unloaded (one it carries of the set, or the
// magazine's own going back to its inventory; a gun loading one round at a
// time unloads only to switch rounds), not a full magazine of the selected
// round for such a gun, no reload job running or started this tick, and a
// job TryMakeReloadJob can make. The env's Reload asks it.
bool reload_job_would_start(const World& world, const Thing& weapon);
// CompAmmoUser.TryUnload: the loaded rounds back into the holder's
// inventory (dropped beside it when they do not fit); false without a
// magazine or a holder.
bool try_unload(World& world, Thing& weapon, bool force_unload = false);
// CompAmmoUser.LoadAmmo: the magazine takes rounds from ammo (a thing the
// caller hands over: a turret's reload) or from the holder's inventory.
void load_ammo(World& world, Thing& weapon, Thing* ammo = nullptr, bool empty_mag = false);
// CompAmmoUser.ResetAmmoCount: a full magazine of new_ammo (also selected),
// else of the selected round; generation and an enemy turret's spawn call it.
void reset_ammo_count(World& world, Thing& weapon, const ThingDef* new_ammo = nullptr);
// CompAmmoUser.MagSizeOverride: the AmmoGenPerMagOverride stat when the
// gun's primary verb uses equipment stat values, else the comp property;
// ammunition generation counts magazines of it when above 0.
int mag_size_override(const World& world, const Thing& weapon);
// CompAmmoUser.TryFindAmmoInInventory: the holder's first stack of the
// selected round, else (unless a weapon reloading one round at a time holds
// rounds) of the set's first round it carries, which becomes the selected
// one; null without one.
Thing* try_find_ammo_in_inventory(World& world, Thing& weapon);
// CompAmmoUser.TryMakeReloadJob's precondition: a magazine and a holder or a
// turret.
bool can_make_reload_job(const World& world, const Thing& weapon);

// ---- CompInventory ---------------------------------------------------------------

// Whether the pawn's race has CompProperties_Inventory.
bool has_inventory(const Pawn& pawn);
// CompInventory.UpdateInventory: the weight and bulk of the primary weapon
// (Mass and Bulk), the worn apparel (Mass and WornBulk) and the inventory
// (a weapon's Mass and Bulk, an item's, times its stack), kept in CePawnState.
void update_inventory(World& world, Pawn& pawn);
// ThingOwner<Thing>.TryAdd(item) into the pawn's inventory
// (CompInventory.container, maxStacks 999999, which takes any item held by
// nothing; throws for a held one): the stacks it can stack with take what
// they have room for in list order, the rest joins the end, each step
// running CE's CompInventory update (Harmony_ThingOwner). inventory_try_add is
// ThingOwner.TryAdd(item, count): the count split off the item (the item
// itself for its whole stack) goes in; it returns the count added.
void inventory_add(World& world, Pawn& pawn, Thing& item);
int inventory_try_add(World& world, Pawn& pawn, Thing& item, int count);
// CompInventory.capacityWeight and capacityBulk (CarryWeight, CarryBulk).
float capacity_weight(const World& world, const Pawn& pawn);
float capacity_bulk(const World& world, const Pawn& pawn);
// CompInventory.ammoList, rangedWeaponList and meleeWeaponList: the
// inventory's rounds, ranged weapons and melee weapons in its order.
std::vector<Thing*> ammo_list(const Pawn& pawn);
std::vector<Thing*> ranged_weapon_list(const Pawn& pawn);
std::vector<Thing*> melee_weapon_list(const Pawn& pawn);
// CompInventory.AmmoCountOfDef: the carried rounds of the def.
int ammo_count_of_def(const Pawn& pawn, const ThingDef& ammo);
// CompInventory.CanFitInInventory: how many of the thing (of the def, at most
// one) fit in the weight and bulk left; ignore_equipment counts the primary
// weapon's out, use_apparel_calculations reads WornBulk less the thing's
// equipped CarryWeight and CarryBulk offsets.
int can_fit_in_inventory(const World& world, const Pawn& pawn, const Thing& thing, bool ignore_equipment = false,
                         bool use_apparel_calculations = false);
int can_fit_in_inventory(const World& world, const Pawn& pawn, const ThingDef& def, bool ignore_equipment = false,
                         bool use_apparel_calculations = false);
// CompInventory.TryFindViableWeapon: the first carried ranged weapon (no area
// weapon unless use_aoe, no illumination device) that has or needs no
// rounds, else the first carried melee weapon; null without one.
Thing* try_find_viable_weapon(const World& world, const Pawn& pawn, bool use_aoe);
// CompInventory.SwitchToNextViableWeapon: equip the next viable weapon
// (stop_job: at once, after Pawn_JobTracker.StopAll; else through an
// EquipFromInventory job), or with use_fists put the primary away; false when
// it did neither.
bool switch_to_next_viable_weapon(World& world, Pawn& pawn, bool use_fists, bool use_aoe, bool stop_job = true);

// CompAmmoUser.DoOutOfAmmoAction would replace or stow this weapon on use.
bool would_stow_empty_weapon(const World& world, const Thing& weapon);

// CompInventory.TrySwitchToWeapon: the carried weapon becomes the primary,
// the old primary going to the inventory when it fits, else dropped
// unforbidden (Pawn_EquipmentTracker.MakeRoomFor). When
// the stopped job's finish action (JobDriver_AttackOpportunistic's) equipped
// the weapon again and it did not fit back, it lies dropped and the take
// throws GameNullReference, the game's NullReferenceException (a think tree
// running TakeAndEquip catches it).
void try_switch_to_weapon(World& world, Pawn& pawn, Thing& weapon, bool stop_job = true);
// CompInventory.TryFindRandomAOEWeapon: the carried ranged weapons in random
// order (GenCollection.InRandomOrder: one Rand.Range(0, unchosen) on the
// stream for each weapon looked at), the first that is not the primary, an
// area weapon, and passes the predicate; with check_ammo none whose
// CompAmmoUser has neither rounds nor a loaded magazine. Null without one.
Thing* try_find_random_aoe_weapon(const World& world, const Pawn& pawn, Rand& rand, bool check_ammo,
                                  const std::function<bool(const Thing&)>& predicate);
// CompInventory.TryFindFlare: the first carried illumination device whose
// CompAmmoUser (if any) has rounds or a loaded magazine; null without one.
// check_ammo also skips, first, one without them.
Thing* try_find_flare(const World& world, const Pawn& pawn, bool check_ammo);
// CompInventory.TryFindSmokeWeapon: the first carried thing tagged
// GrenadeSmoke whose CompAmmoUser, if it has one, has a loaded round of Smoke
// damage leaving BlindSmoke; null otherwise.
Thing* try_find_smoke_weapon(const World& world, const Pawn& pawn);
// Pawn_EquipmentTracker.TryTransferEquipmentToContainer(eq, inventory): the
// equipment goes into the pawn's inventory (its removal tells
// Notify_EquipmentRemoved, combat/equipment.hpp), and CE's postfix cancels a
// spawned pawn's busy stance softly. A one-use weapon the removal used up
// stays out (docs/ARCHITECTURE.md, Gear: the game's error paths).
void transfer_equipment_to_inventory(World& world, Pawn& pawn, Thing& equipment);
// Pawn_EquipmentTracker.equipment.TryAddOrTransfer(weapon): a weapon the
// pawn carries leaves its inventory for its equipment; a weapon held by no
// one (one split off a stack) joins it (Notify_EquipmentAdded). A weapon on
// the map (one a downing dropped, which JobDriver_AttackOpportunistic's
// finish action re-equips) is taken off it first: the game's TryAdd leaves
// it spawned in the equipment, which the sim's holders cannot hold.
void equipment_try_add_or_transfer(World& world, Pawn& pawn, Thing& weapon);

// CE's Harmony_ApparelTracker postfixes on Pawn_ApparelTracker.Notify_ApparelAdded
// and Notify_ApparelRemoved: the wearer gains the hediff of the apparel's
// ApparelHediffExtension (a gas mask's WearingGasMask), and loses its first
// hediff of that def when the apparel comes off (none found: CE's warning).
// A radio pack's artillery marker refresh is left out with the marker verb.
void notify_apparel_added(World& world, Pawn& pawn, const Thing& apparel);
void notify_apparel_removed(World& world, Pawn& pawn, const Thing& apparel);
// Pawn_ApparelTracker.Wear(apparel) of an apparel the pawn carries, after the
// inventory's Remove (CompGasMask.WearMask): combat::wear (equipment.hpp); an
// apparel it refuses throws, where the game leaves it held by no one.
void wear_from_inventory(World& world, Pawn& pawn, Thing& apparel);
// Pawn_ApparelTracker.Remove(apparel), then the inventory's
// TryAddOrTransfer (CompGasMask.RemoveMask).
void take_off_to_inventory(World& world, Pawn& pawn, Thing& apparel);

// ---- Weapon and round classes ------------------------------------------------------

// DefUtility.IsAOEWeapon (the isAOEArray ProcessWeapons fills): a weapon with
// a CE launch verb whose ammo set has an area round, or tagged CE_AI_AOE,
// with a ProjectileCE_Explosive default projectile, a Verb_ShootCEOneUse verb
// or an explosive comp.
bool is_aoe_weapon(const ThingDef& def);
// DefUtility.IsIlluminationDevice: a verb of class Verb_ShootFlareCE.
bool is_illumination_device(const ThingDef& def);
// AmmoDef.AmmoSetDefs: the distinct ammo sets, in CE_Utility.allWeaponDefs'
// order (AmmoInjector.Inject: the pack's weapons with generateAllowChance
// above 0, a tradeability traders sell, the TurretGun tag or a
// CompUniqueWeapon), of the weapons whose CompProperties_AmmoUser set holds
// the round (AmmoDef.Users).
std::vector<const AmmoSetDef*> ammo_set_defs(const DataPack& pack, const ThingDef& ammo);

// ---- Building_TurretGunCE's magazine ---------------------------------------------

// TurretRegistry.GetAmmo of a turret: the gun of a Building_TurretGunCE when
// it has CompAmmoUser, else null.
Thing* turret_ammo_gun(const Building& turret);
// TurretRegistry.GetReloading and SetReloading (Building_TurretGunCE.isReloading).
bool turret_reloading(const Building& turret);
void set_turret_reloading(Building& turret, bool reloading);
// TurretRegistry.ShouldReload: a magazine at or below the threshold's share
// of its size, or with ensure_ammo_type a loaded round that is not the
// selected one; false without CompAmmoUser.
bool turret_should_reload(const World& world, const Building& turret, float threshold, bool ensure_ammo_type = true);
// Building_TurretGunCE.SpawnSetup's ammunition steps after its base (the
// TurretTracker registration, an enemy turret's full magazine at its first
// spawn, a mannable turret's reload delay) and DeSpawn's unregistration; game
// calls them for every spawned or despawned Building_TurretGunCE.
void turret_spawn_setup(World& world, Building& turret);
void turret_despawn(World& world, Building& turret);
// Whether the building is a Building_TurretGunCE.
bool is_ce_ammo_turret(const Building& turret);
// TurretTracker.Turrets in its enumeration order (dotnet::HashSet slots).
std::vector<Building*> ce_turrets(const World& world);

// ---- Switching rounds (Command_Reload) --------------------------------------------

// The rounds Command_Reload's menu offers for the pawn's primary weapon: the
// set's rounds it carries, in the set's order.
std::vector<const ThingDef*> ammo_options(const Pawn& pawn);
// Command_Reload's choice of a round for the primary weapon: a round not yet
// selected becomes the selected one, then with Settings.autoReloadOnChangeAmmo
// (on) the reload starts (CompAmmoUser.TryStartReload), as it does for the
// selected round of a magazine that is not full. False when the pawn has no
// such primary or the round is not on offer.
bool switch_ammo(World& world, Pawn& pawn, const ThingDef& ammo);

}  // namespace rwsim::combat::ce
