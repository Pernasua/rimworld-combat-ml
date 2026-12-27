#pragma once

// Suiting up as a player does it, for a controller. The game's pieces:
// - the Wear order (FloatMenuOptionProvider_Wear, drafted or not) on apparel
//   lying on the map: the apparel is unforbidden and the Wear job taken as an
//   order (JobDriver_Wear: the walk to touch it, a wait of the apparel's
//   EquipDelay plus each worn apparel it replaces, those dropped near the pawn
//   as the wait reaches their own delay, then Pawn_ApparelTracker.Wear);
// - the outfit stand's Swap outfit order (Building_OutfitStand's float menu):
//   the UseOutfitStand job (JobDriver_UseOutfitStand: the walk to the stand's
//   interaction cell, a wait of the swap's EquipDelays, then the stand's
//   apparel the pawn can wear is worn, what it replaced goes onto the stand,
//   and the stand's weapon is equipped while the pawn's primary takes its
//   place).
// Each order has a legality query that changes nothing, the checks of the
// player's path in its order, plus the job's reservation (a target another
// pawn's job holds, as ReservationManager.CanReserve refuses it to a pawn that
// respects that pawn's reservations), so a mask built from the query never
// disagrees with the order. As for the weapon orders (equip.hpp), the float
// menu's player-control rules are the human player's UI: a controller's pawn
// counts as the player's. The sim keeps no locked apparel
// (Pawn_ApparelTracker.WouldReplaceLockedApparel is false) and no mutants.

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "rwsim/ai/job_driver.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Building;
struct Pawn;
struct Thing;
struct ThingDef;

// Hediff_DeathRefusal.Resurrect looks for a weapon within five cells.
void recover_weapon_after_resurrection(World& world, AiContext& ctx, Pawn& pawn);

// Why a gear order is refused, in the order its path checks.
enum class GearOrderRefusal : std::uint8_t {
  None,
  // The pawn is dead, downed, not spawned, deathresting, a mechanoid or no
  // tool user (no Pawn_ApparelTracker).
  CasterUnable,
  // Pawn.CanTakeOrder: a pawn in a mental state takes none.
  MentalState,
  // The Wear order's thing is no apparel spawned on the pawn's map; the swap's
  // is no spawned outfit stand there.
  InvalidTarget,
  // CanReach, Deadly: ClosestTouch to the apparel, the stand's interaction
  // cell.
  NoPath,
  // The apparel burns where it lies (FireUtility.IsBurning).
  Burning,
  // ApparelUtility.HasPartsToWear: the pawn lacks every part the apparel
  // covers.
  MissingBodyParts,
  // EquipmentUtility.CanEquip: biocoded for another pawn, or the wrong
  // developmental stage.
  CannotEquip,
  // The outfit stand holds nothing (OutfitStandEmpty).
  StandEmpty,
  // Another pawn's job holds the apparel or the stand
  // (TryMakePreToilReservations would fail).
  Reserved,
};
std::string_view gear_order_refusal_name(GearOrderRefusal refusal);

// The checks both orders run on the pawn alone (a controller's readiness).
GearOrderRefusal gear_user_refusal(const World& world, const Pawn& pawn);

// The worn apparel the apparel cannot be worn with (ApparelUtility.CanWearTogether
// on the pawn's body), in worn order: what wearing it takes off.
std::vector<Thing*> apparel_replaced_by(const World& world, const Pawn& pawn, const ThingDef& apparel);
// JobDriver_Wear.Notify_Starting's duration: (int)(EquipDelay * 60) of the
// apparel plus that of every worn apparel it replaces.
int wear_duration_ticks(const World& world, const Pawn& pawn, const Thing& apparel);

// The Wear order on apparel lying on the map: the query and the order (the
// apparel unforbidden, then the Wear job taken as an order, JobTag.Misc).
GearOrderRefusal wear_refusal(const World& world, const Pawn& pawn, const Thing& apparel);
GearOrderRefusal order_wear(World& world, AiContext& ctx, Pawn& pawn, Thing& apparel);

// What a swap at the stand would do, as JobDriver_UseOutfitStand.Notify_Starting
// plans it now: for each held apparel the pawn can wear (Apparel.PawnCanWear,
// HasPartsToWear, not biocoded for another) the worn apparel it cannot be worn
// with go onto the stand and it is worn, the duration summing (int)(EquipDelay *
// 60) of each replaced worn apparel once per held apparel it conflicts with
// and of each held apparel worn; and the stand's weapon, when the pawn can
// wield it (PawnCanWieldWeapon), replaces the pawn's primary.
struct OutfitSwapPlan {
  std::vector<Thing*> worn_to_stand;
  std::vector<Thing*> stand_to_pawn;
  int duration_ticks = 0;
  Thing* weapon = nullptr;
};
OutfitSwapPlan plan_outfit_swap(const World& world, const Pawn& pawn, const Building& stand);

// The outfit stand's Swap outfit order: whether the pawn may swap at this
// stocked stand (colonist with outfit tracker, own or unclaimed stand, not
// forbidden), the full legality query, and the order
// (Building_OutfitStand.SetAllowHauling(false), then the UseOutfitStand job
// taken as an order, JobTag.Misc).
bool can_swap_at_outfit_stand(const World& world, const Pawn& pawn, const Building& stand);
GearOrderRefusal use_outfit_stand_refusal(const World& world, const Pawn& pawn, const Building& stand);
GearOrderRefusal order_use_outfit_stand(World& world, AiContext& ctx, Pawn& pawn, Building& stand);

// Whether the pawn's current job is one of the gear orders' (Wear or
// UseOutfitStand).
bool on_gear_job(const Pawn& pawn);
// The ticks of the gear job's wait still ahead: the whole wait while the
// pawn walks, what remains of it while it waits, 0 after it or off a gear job.
int gear_job_ticks_left(const Pawn& pawn);

// RimWorld.JobDriver_Wear (Wear) on apparel lying on the map: target A the
// apparel. The reservation of the apparel is the query's reservation check.
// FailOnBurningImmobile(A); the walk (ClosestTouch) and the wait fail once the
// apparel is despawned or forbidden to the pawn; the wait's tick interval
// action drops each replaced worn apparel once the time spent reaches its
// own EquipDelay (TryUnequipSomething), the last such first. The wear from an
// IApparelSource (an outfit stand's apparel) is not reached: the orders here
// wear apparel on the map, and a stand's outfit goes through UseOutfitStand.
class JobDriver_Wear final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override;
  void require_supported() const override;
  void notify_starting() override;
  int duration_ticks() const { return duration_; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  void try_unequip_something();
  int duration_ = 0;
  int unequip_buffer_ = 0;
};

// RimWorld.JobDriver_UseOutfitStand (UseOutfitStand): target A the stand,
// reserved. Notify_Starting plans the swap (plan_outfit_swap); the pawn walks
// to the interaction cell (FailOnDespawnedNullOrForbidden(A),
// FailOnBurningImmobile(A)), waits the plan's duration, then DoTransfer: the
// planned worn apparel come off (Pawn_ApparelTracker.Remove), each planned
// stand apparel still on the stand is worn, the removed apparel go onto the
// stand, and the stand's weapon, when the pawn can wield it, is equipped
// (Pawn_EquipmentTracker.MakeRoomFor, AddEquipment) with the dropped primary
// put on the stand in its place.
class JobDriver_UseOutfitStand final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool error_on_failed) override;
  void notify_starting() override;
  int duration_ticks() const { return plan_.duration_ticks; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  void do_transfer();
  OutfitSwapPlan plan_;
};

}  // namespace rwsim
