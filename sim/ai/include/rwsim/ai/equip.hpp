#pragma once

// Equipping, switching and picking up weapons as a player does it, for a
// controller. The game's pieces:
// - the Equip order (FloatMenuOptionProvider_Equip, drafted or not) on a
//   weapon on the ground: the weapon is unforbidden (SetForbidden(false))
//   and the Equip job taken as an order (JobDriver_Equip, job_drivers.hpp:
//   the walk to touch it, then Pawn_EquipmentTracker.MakeRoomFor drops the
//   held primary, unforbidden, and AddEquipment equips it);
// - the switch to a weapon the pawn carries in its inventory. Under the
//   vanilla ruleset the gear tab has no equip button: the player drops the
//   weapon (ITab_Pawn_Gear.InterfaceDrop: ThingOwner.TryDrop at the pawn's
//   position, Near, at once and not forbidden) and gives the Equip order on
//   it, two inputs in one frame, so the switch is both, the order's walk
//   short or none. Under Combat Extended the gear tab's Equip
//   (ITab_Inventory: CompInventory.TrySwitchToWeapon) switches at once: the
//   pawn's jobs stop, the primary goes into the inventory when it fits
//   (CanFitInInventory with the equipment counted out), else it drops
//   unforbidden (MakeRoomFor), and the carried weapon is equipped. Simple
//   Sidearms uses a direct inventory swap on either ruleset;
// - picking a weapon up into the inventory. Combat Extended's pick-up order
//   (FloatMenuOptionProvider_PickUp's Pick up one) unforbids it and takes
//   one (TakeInventory, count 1) when CompInventory has room. The vanilla
//   order (FloatMenuOptionProvider_PickUpItem) takes no weapon on the
//   player's home map (PawnUtility.CanPickUp: only things of an ordered take
//   group, medicine and drugs), and the fight's map is the home map.
//   Simple Sidearms adds EquipSecondary, which takes one spare.
// Each order has a legality query that changes nothing, exactly the checks
// the player's path runs, in its order, as the other controller uses
// (ai/drugs.hpp, ai/packs.hpp, ai/beat_fire.hpp), so a mask built from the
// query never disagrees with the order.
//
// The float menu's and the gear tab's player-control rules (Pawn.CanTakeOrder's
// colonist test, ITab_Pawn_Gear.CanControl's faction test) are the human
// player's UI: a controller's pawn counts as the player's. The gear tab is
// the selected pawn's, and a pawn that is not spawned (carried, or in a
// flyer) cannot be selected.

#include <cstdint>
#include <string_view>

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct Thing;
struct ThingDef;

// Why an order is refused, in the order its path checks.
enum class WeaponOrderRefusal : std::uint8_t {
  None,
  // The pawn is dead, downed, not spawned, deathresting or a mechanoid
  // (FloatMenuMakerMap.ShouldGenerateFloatMenuForPawn, the provider's
  // MechanoidCanDo); for the gear tab dead, downed or not spawned
  // (ITab_Pawn_Gear.CanControl).
  CasterUnable,
  // Pawn.CanTakeOrder and CanControl: a pawn in a mental state takes none.
  MentalState,
  // The order's thing: for the Equip and pick-up orders not a spawned thing
  // (FloatMenuOptionProvider.TargetThingValid), for a switch not a thing the
  // pawn's inventory holds.
  InvalidTarget,
  // The thing has no CompEquippable: no Equip option.
  NotEquippable,
  // The order is not offered for the thing: the gear tab drops no def that
  // is destroyed on drop (ThingDef.destroyOnDrop); the vanilla pick-up takes
  // no weapon on the home map (PawnUtility.CanPickUp); Combat Extended's
  // takes only an always haulable thing (ThingDef.alwaysHaulable).
  NotOffered,
  // The vanilla switch's drop finds no cell near the pawn
  // (GenPlace.TryFindPlaceSpotNear), so the weapon stays carried.
  NoDropSpot,
  // The pawn's Violent work is disabled (WorkTagIsDisabled): it equips no
  // weapon (CE's gear tab shows the option disabled).
  IncapableOfViolence,
  // A ranged weapon for a pawn whose Shooting work is disabled (the Equip
  // order only).
  IncapableOfShooting,
  // The pawn cannot reach the weapon (CanReach, Deadly: ClosestTouch for the
  // Equip order, Touch for the pick-up).
  NoPath,
  // The pawn is not capable of Manipulation.
  IncapableOfManipulation,
  // The weapon burns where it lies (FireUtility.IsBurning).
  Burning,
  // EquipmentUtility.CanEquip: the weapon is biocoded for another pawn.
  BiocodedForOther,
  // No room under CE's CompInventory or Simple Sidearms' free mass check.
  InventoryFull,
  // CE would stow the gun on use, with no loaded or compatible spare rounds.
  NoAmmunition,
  SidearmTooHeavy,
  SidearmSlotsFull,
};
std::string_view weapon_order_refusal_name(WeaponOrderRefusal refusal);

// Simple Sidearms' Basic preset. Pickup and generation use the same limits.
// Recount after each addition. Generation shares the count across candidates.
class SidearmCapacity {
 public:
  SidearmCapacity(const World& world, const Pawn& pawn);
  WeaponOrderRefusal check(const ThingDef& weapon, const ThingDef* stuff) const;

 private:
  const World& world_;
  float capacity_ = 0.0f;
  float free_ = 0.0f;
  int melee_ = 0;
  int ranged_ = 0;
};

// The checks the Equip and pick-up orders run on the pawn alone, before any
// on the weapon (a controller's readiness of the order): the float menu's
// CasterUnable and MentalState, and for the pick-up NotOffered under the
// vanilla ruleset without Simple Sidearms and under Combat Extended for a
// pawn without CompInventory.
WeaponOrderRefusal equip_user_refusal(const World& world, const Pawn& pawn);
WeaponOrderRefusal pick_up_user_refusal(const World& world, const Pawn& pawn);

// The Equip order on a weapon on the ground: the query and the order (the
// weapon unforbidden, then the Equip job taken as an order, JobTag.Misc).
// Both rulesets.
WeaponOrderRefusal equip_refusal(const World& world, const Pawn& pawn, const Thing& weapon);
WeaponOrderRefusal order_equip(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon);

// The switch to a weapon the pawn's inventory holds: under the vanilla
// ruleset the gear tab's drop and the Equip order on the dropped weapon,
// checked where the drop will put it (the first spot GenPlace's Near
// placement finds around the pawn); under Combat Extended the gear tab's
// Equip, CompInventory.TrySwitchToWeapon with the jobs stopped. Simple
// Sidearms uses the gizmo's inventory transfer under either ruleset.
WeaponOrderRefusal switch_weapon_refusal(const World& world, const Pawn& pawn, const Thing& weapon);
WeaponOrderRefusal order_switch_weapon(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon);

// Picking a weapon on the ground up into the inventory: under Combat
// Extended the pick-up order's Pick up one (the weapon unforbidden, then
// TakeInventory of one taken as an order, JobTag.Misc); under the vanilla
// ruleset Simple Sidearms offers EquipSecondary subject to SidearmCapacity.
WeaponOrderRefusal pick_up_refusal(const World& world, const Pawn& pawn, const Thing& weapon);
WeaponOrderRefusal order_pick_up(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon);

}  // namespace rwsim
