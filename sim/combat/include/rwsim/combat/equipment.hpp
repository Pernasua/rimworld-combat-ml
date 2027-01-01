#pragma once

// A pawn's gear trackers as Verse.Pawn_EquipmentTracker and
// Pawn_InventoryTracker move it, with the notifications their ThingOwners
// send (ThingOwner.NotifyAdded and NotifyRemoved) and Combat Extended's
// patches on the same path under its ruleset (Harmony_Pawn_EquipmentTracker's
// TryDropEquipment postfix, Harmony_ThingOwner's CompInventory updates).
// ThingOwner.Remove is world's (the holder removal in spawn, destroy and
// split_off), which tells the equipment's removal through the listener's
// equipment_removed; game forwards it to notify_equipment_removed. The
// ai-side steps reach ai through the listener: Verb.Notify_EquipmentLost's
// AttackStatic end (equipment_verb_lost) and AddEquipment's droppedWeapon
// (primary_equipped). Each function throws std::logic_error where the game
// logs an error (a thing the tracker does not hold, a second primary).

#include <functional>

#include "rwsim/core/types.hpp"
#include "rwsim/world/gen_place.hpp"

namespace rwsim {
class World;
struct Pawn;
struct Thing;
struct ThingDef;
}  // namespace rwsim

namespace rwsim::combat {

// ThingOwner.TryAdd of an unheld item. Merge compatible stacks and
// notify the inventory tracker after each change.
void add_to_inventory(World& world, Pawn& pawn, Thing& item);

// Pawn_EquipmentTracker.TryTransferEquipmentToContainer into the inventory.
void stow_equipment(World& world, Pawn& pawn, Thing& equipment);

// ThingWithComps.TryGetComp<CompEquippable> is not null: the def has
// CompEquippable or a subclass (CompEquippableAbility and its reloadable).
bool has_comp_equippable(const ThingDef& def);

// Pawn_EquipmentTracker.Notify_EquipmentAdded: every verb of the
// equipment's CompEquippable takes the pawn as its caster
// (Thing::verb_caster) and is reset (Verb.Notify_PickedUp: the pawn's
// instance of a verb it held before goes back to Idle; another pawn's verbs
// start fresh); then ThingWithComps.Notify_Equipped (CompEquippableAbility
// gives its ability to the pawn: notify_equipped). A bladelink bond is not
// kept (CompBladelinkWeapon.Notify_WieldedOtherWeapon).
void notify_equipment_added(World& world, Pawn& pawn, Thing& equipment);
// Pawn_EquipmentTracker.Notify_EquipmentRemoved: ThingWithComps.Notify_Unequipped
// runs the comps in the def's order. CompEquippable.Notify_Unequipped tells
// each verb Verb.Notify_EquipmentLost: for a spawned pawn caster a warmup of
// that verb is cancelled softly (Pawn_StanceTracker.CancelBusyStanceSoft)
// and an AttackStatic job ends Incompletable (the listener's
// equipment_verb_lost); Verb_ShootOneUse and Verb_LaunchProjectileStaticOneUse
// then use the weapon up when a burst was cut short (SelfConsume), and
// Combat Extended's Verb_ShootCEOneUse does only that (its SelfConsume, with
// the switch to the next weapon). A weapon a drop takes off the pawn
// (by_spawn: GenSpawn.Spawn removed it) is not used up: the game's
// SelfConsume destroys it in the middle of the spawn, whose
// Thing.SpawnSetup then logs that it spawns a destroyed thing and spawns it
// again (Correcting) with the stack count of 0 Destroy left, so the sim
// spawns it whole without the error and CE's switch to the next weapon
// still runs. CompEquippableAbility.Notify_Unequipped
// overrides without the base, so the verbs of a weapon with an ability are
// not told (the ability leaves the pawn with the primary:
// all_abilities_for_reading). CE's BipodComp.Notify_Unequipped folds the
// bipod. CompBladelinkWeapon and CompUniqueWeapon's Notify_EquipmentLost
// (bonds and weapon traits) are not modelled.
void notify_equipment_removed(World& world, Pawn& pawn, Thing& equipment, bool by_spawn = false);

// Pawn_EquipmentTracker.AddEquipment: a second primary throws (the game's
// error); the weapon, held by nothing, joins the equipment
// (ThingOwner.TryAdd: NotifyAdded's Notify_EquipmentAdded, then CE's
// CompInventory update), and a primary clears Pawn_MindState.droppedWeapon
// (the listener's primary_equipped).
void add_equipment(World& world, Pawn& pawn, Thing& weapon);
// Pawn_EquipmentTracker.TryDropEquipment(eq, out resultingEq, pos, forbid):
// ThingOwner.TryDrop places the equipment near pos (GenDrop.TryDropSpawn,
// Near; its spawn takes it out of the equipment) and the resulting thing's
// forbidden flag becomes forbid; Combat Extended's postfix cancels a spawned
// pawn's busy stance softly. Returns whether it dropped (false: no cell took
// it and it stays equipped); resulting receives the resulting thing (null
// for a def that vanishes on drop). The near place validator is the sim's
// own: the game's listener refuses the cell of the corpse a death makes,
// which the sim does not make.
bool try_drop_equipment(World& world, Pawn& pawn, Thing& equipment, Cell pos, Thing** resulting = nullptr,
                        bool forbid = true, const std::function<bool(Cell)>& near_place_validator = {});
// Pawn_EquipmentTracker.DropAllEquipment(pos, forbid): each equipment from
// the last, TryDropEquipment. Returns the resulting thing of the primary
// (what rememberPrimary stores in Pawn_MindState.droppedWeapon), null when
// it had none or did not drop it.
Thing* drop_all_equipment(World& world, Pawn& pawn, Cell pos, bool forbid = true,
                          const std::function<bool(Cell)>& near_place_validator = {});
// Pawn_EquipmentTracker.MakeRoomFor(eq): for a primary while the pawn holds
// one, TryDropEquipment of the held primary at the pawn's position, then the
// dropped weapon is unforbidden; a drop no cell takes throws (the game's
// error).
void make_room_for(World& world, Pawn& pawn, const Thing& equipment);

// ---- Pawn_ApparelTracker ------------------------------------------------------

// ApparelUtility.HasPartsToWear: one of the pawn's parts that is not missing
// is in a group the apparel covers.
bool has_parts_to_wear(const Pawn& pawn, const ThingDef& apparel);
// Apparel.PawnCanWear(pawn, ignoreGender): the apparel's gender (none, or the
// pawn's unless ignored) and its developmental stage filter.
bool pawn_can_wear(const Pawn& pawn, const ThingDef& apparel, bool ignore_gender = false);
// Pawn_ApparelTracker.Wear's refusals (each a warning in the game): the pawn
// lacks the parts, the apparel is biocoded for another pawn, or
// PawnCanWear(ignoreGender) refuses it.
bool can_wear(const Pawn& pawn, const Thing& apparel);
// Pawn_ApparelTracker.Remove(ap): ThingOwner.Remove of worn apparel, with
// Combat Extended's Notify_ApparelRemoved postfix and CompInventory update
// under its ruleset; apparel the pawn does not wear throws.
void remove_apparel(World& world, Pawn& pawn, Thing& apparel);
// Pawn_ApparelTracker.TryDrop(ap, out resultingAp, pos, forbid): the worn
// apparel placed near pos (GenDrop.TryDropSpawn; the spawn takes it off the
// pawn) and the resulting thing's forbidden flag set to forbid; false leaves
// it worn.
bool try_drop_apparel(World& world, Pawn& pawn, Thing& apparel, Cell pos, bool forbid, Thing** resulting = nullptr);
// Pawn_ApparelTracker.Wear(newApparel) with dropReplacedApparel: the apparel,
// taken off the map, must be held by nothing and pass can_wear (the callers
// check first: the game warns and leaves a refused apparel held by no one,
// which the sim never makes). Each worn apparel it cannot be worn with
// (ApparelUtility.CanWearTogether), last first, drops near the pawn
// (TryDrop, forbidden for a pawn of a faction hostile to the player's; a drop
// no cell takes throws, the game's error), then the apparel is worn last (the
// sim leaves out SortWornApparelIntoDrawOrder): Notify_ApparelAdded (the
// verb owner's caster), with Combat Extended's postfix and CompInventory
// update under its ruleset.
void wear(World& world, Pawn& pawn, Thing& apparel);

// Pawn_InventoryTracker.innerContainer.TryDrop(thing, pos, map, mode, out
// result, placedAction, nearPlaceValidator): GenDrop.TryDropSpawn of a thing
// the inventory holds; its spawn or merge takes it out of the inventory.
// Returns whether it was dropped; result receives the resulting thing.
bool inventory_try_drop(World& world, Pawn& pawn, Thing& item, Cell pos, ThingPlaceMode mode,
                        Thing** result = nullptr, const PlacedAction& placed_action = {},
                        const std::function<bool(Cell)>& near_place_validator = {});
// Pawn_InventoryTracker.DropAllNearPawn(pos, forbid, unforbid): each thing of
// a copy of the inventory dropped near pos, each placed piece forbidden
// (ForbidUtility.SetForbiddenIfOutsideHomeArea: a sim map has no home area)
// or unforbidden. A pawn on no map throws (the game's error); the drug
// lesson and the caravan bookkeeping are outside a fight.
void drop_all_near_pawn(World& world, Pawn& pawn, Cell pos, bool forbid = false, bool unforbid = false,
                        const std::function<bool(Cell)>& near_place_validator = {});

// PawnWeaponGenerator.IsDerpWeapon: a melee weapon of a stuff whose damage
// multiplier for the weapon's primary melee damage (ThingUtility.PrimaryMeleeWeaponDamageType:
// the strongest tool's first maneuver's) is below 0.7.
bool is_derp_weapon(const World& world, const ThingDef& thing, const ThingDef* stuff);
// SlaveRebellionUtility.WeaponUsableInRebellion: a weapon that deals damage
// (its primary verb's projectile does, and harms health), is not a wood log,
// and is not a derp weapon.
bool weapon_usable_in_rebellion(const World& world, const Thing* weapon);
// EquipmentUtility.CanEquip(weapon, pawn) for a weapon: false when it is
// biocoded for another pawn (CompBiocodable.IsBiocoded without
// IsBiocodedFor: Thing::biocoded_for). A bladelink weapon's bond
// (CompBladelinkWeapon.CodedPawn, AlreadyBondedToWeapon) is not kept and
// ideoligion roles (RolePreventsFromUsing) are out of scope.
bool can_equip(const Thing& weapon, const Pawn& pawn);

}  // namespace rwsim::combat
