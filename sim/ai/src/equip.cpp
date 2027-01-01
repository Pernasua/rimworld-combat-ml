// The player's weapon orders: FloatMenuOptionProvider_Equip, the gear tab's
// switch (ITab_Pawn_Gear's drop with the Equip order, Combat Extended's
// ITab_Inventory Equip or Simple Sidearms), and inventory pickup.

#include "rwsim/ai/equip.hpp"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_drivers.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/sidearms.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// FloatMenuMakerMap.ShouldGenerateFloatMenuForPawn (dead, downed,
// deathresting; no modelled lord job forbids the float menu),
// Pawn.CanTakeOrder's spawned rule and the provider's SelectedPawnValid (no
// mechanoid; each order here is offered drafted or not).
bool float_menu_unable(const World& world, const Pawn& pawn) {
  return pawn.dead() || pawn.downed() || !pawn.spawned || deathresting(world, pawn) ||
         race_props(pawn).is_mechanoid();
}

// ITab_Pawn_Gear.CanControl's state rules for a pawn the player can select
// (spawned): neither downed nor dead.
bool gear_tab_unable(const Pawn& pawn) { return pawn.dead() || pawn.downed() || !pawn.spawned; }

bool capable_of_manipulation(const World& world, const Pawn& pawn) {
  return health::capable_of(world, pawn, world.pack().get<PawnCapacityDef>("Manipulation"));
}

bool carries(const Pawn& pawn, const Thing& thing) {
  return std::ranges::find(pawn.inventory, &thing) != pawn.inventory.end();
}

// FloatMenuOptionProvider_Equip.GetSingleOptionFor's checks after the
// CompEquippable test, for a weapon at the cell (where it lies, or where the
// vanilla switch's drop will put it): burning reads the cell's fire as
// FireUtility.IsBurning reads a spawned item's.
WeaponOrderRefusal equip_option_refusal(const World& world, const Pawn& pawn, const Thing& weapon, Cell cell) {
  if (weapon.def->is_weapon() && work_tag_is_disabled(pawn, WorkTags::Violent)) {
    return WeaponOrderRefusal::IncapableOfViolence;
  }
  if (weapon.def->is_ranged_weapon() && work_tag_is_disabled(pawn, WorkTags::Shooting)) {
    return WeaponOrderRefusal::IncapableOfShooting;
  }
  // A reachability query reads the weapon only (a 1x1 item: its cell).
  const LocalTarget target = weapon.spawned ? LocalTarget(const_cast<Thing*>(&weapon)) : LocalTarget(cell);
  if (!pawn_can_reach(pawn, target, PathEndMode::ClosestTouch, Danger::Deadly)) return WeaponOrderRefusal::NoPath;
  if (!capable_of_manipulation(world, pawn)) return WeaponOrderRefusal::IncapableOfManipulation;
  if (combat::contains_static_fire(world.map(), cell)) return WeaponOrderRefusal::Burning;
  // Pawn.IsQuestLodger: no pawn of a fight is a quest lodger.
  // EquipmentUtility.CanEquip(checkBonded: false).
  if (!combat::can_equip(weapon, pawn)) return WeaponOrderRefusal::BiocodedForOther;
  return WeaponOrderRefusal::None;
}

// The vanilla switch: the gear tab's drop (CanControl, a carried thing that
// is not destroyed on drop, a spot GenPlace finds near the pawn), then the
// Equip order's checks at that spot.
WeaponOrderRefusal vanilla_switch_refusal(const World& world, const Pawn& pawn, const Thing& weapon, Cell& spot) {
  if (float_menu_unable(world, pawn)) return WeaponOrderRefusal::CasterUnable;
  if (pawn.in_mental_state()) return WeaponOrderRefusal::MentalState;
  if (!carries(pawn, weapon)) return WeaponOrderRefusal::InvalidTarget;
  if (!combat::has_comp_equippable(*weapon.def)) return WeaponOrderRefusal::NotEquippable;
  if (weapon.def->destroy_on_drop) return WeaponOrderRefusal::NotOffered;
  if (!find_place_spot_near(world, weapon, pawn.position, spot)) return WeaponOrderRefusal::NoDropSpot;
  return equip_option_refusal(world, pawn, weapon, spot);
}

// Combat Extended's ITab_Inventory and Simple Sidearms both equip from the inventory.
WeaponOrderRefusal inventory_switch_refusal(const World& world, const Pawn& pawn, const Thing& weapon) {
  if (gear_tab_unable(pawn)) return WeaponOrderRefusal::CasterUnable;
  if (pawn.in_mental_state()) return WeaponOrderRefusal::MentalState;
  if (!carries(pawn, weapon)) return WeaponOrderRefusal::InvalidTarget;
  if (!combat::has_comp_equippable(*weapon.def)) return WeaponOrderRefusal::NotEquippable;
  // EquipmentUtility.CanEquip with checkBonded (no bond is kept).
  if (!combat::can_equip(weapon, pawn)) return WeaponOrderRefusal::BiocodedForOther;
  // CompInventory.TrySwitchToWeapon stops the job even when drawing another
  // grenade from the same stack. Separate guns can also pass CanStackWith.
  const Thing* current = primary(pawn);
  if (current && weapon.def->stack_limit > 1 && can_stack_with(*current, weapon)) {
    return WeaponOrderRefusal::NotOffered;
  }
  if (!capable_of_manipulation(world, pawn)) return WeaponOrderRefusal::IncapableOfManipulation;
  // The option's action is null for a pawn whose Violent work is disabled.
  if (work_tag_is_disabled(pawn, WorkTags::Violent)) return WeaponOrderRefusal::IncapableOfViolence;
  if (world.ruleset() == Ruleset::CombatExtended && combat::ce::would_stow_empty_weapon(world, weapon)) {
    return WeaponOrderRefusal::NoAmmunition;
  }
  return WeaponOrderRefusal::None;
}

constexpr float kHumanCapacity = 35.0f;

}  // namespace

SidearmCapacity::SidearmCapacity(const World& world, const Pawn& pawn) : world_(world) {
  // MassUtility.Capacity, including CE's CarryWeight override.
  const bool baby = (developmental_stage(pawn) & DevelopmentalStage::Baby) != DevelopmentalStage::None;
  if (baby || is_subhuman(pawn)) return;
  capacity_ = world.ruleset() == Ruleset::CombatExtended ? combat::ce::capacity_weight(world, pawn)
                                                        : body_size(pawn) * kHumanCapacity;
  const auto& mass = stats::StatDefOf::of(world.pack()).mass;
  free_ = capacity_ - stats::gear_and_inventory_mass(*world.stats, mass, pawn);

  // GetCarriedWeapons includes the equipped weapon and counts stacks once.
  const auto count = [&](const Thing& item) {
    if (!item.def->is_weapon() || !combat::has_comp_equippable(*item.def)) return;
    if (item.def->is_melee_weapon()) ++melee_;
    else ++ranged_;
  };
  if (const Thing* held = primary(pawn)) count(*held);
  for (const Thing* item : pawn.inventory) count(*item);
}

WeaponOrderRefusal SidearmCapacity::check(const ThingDef& weapon, const ThingDef* stuff) const {
  // StatCalculator.CanPickupSidearmType. Both mass limits are exclusive.
  const auto& mass = stats::StatDefOf::of(world_.pack()).mass;
  const float weight = world_.stats->stat_value_abstract(weapon, mass, stuff);
  if (weight >= free_) return WeaponOrderRefusal::InventoryFull;
  if (melee_ + ranged_ >= 3) return WeaponOrderRefusal::SidearmSlotsFull;
  const bool melee = weapon.is_melee_weapon();
  const float fraction = (melee ? 1.9f : 2.7f) / kHumanCapacity;
  if (weight >= fraction * capacity_) return WeaponOrderRefusal::SidearmTooHeavy;
  if ((melee ? melee_ : ranged_) >= 2) return WeaponOrderRefusal::SidearmSlotsFull;
  return WeaponOrderRefusal::None;
}

std::string_view weapon_order_refusal_name(WeaponOrderRefusal refusal) {
  switch (refusal) {
    case WeaponOrderRefusal::None: return "none";
    case WeaponOrderRefusal::CasterUnable: return "caster_unable";
    case WeaponOrderRefusal::MentalState: return "mental_state";
    case WeaponOrderRefusal::InvalidTarget: return "invalid_target";
    case WeaponOrderRefusal::NotEquippable: return "not_equippable";
    case WeaponOrderRefusal::NotOffered: return "not_offered";
    case WeaponOrderRefusal::NoDropSpot: return "no_drop_spot";
    case WeaponOrderRefusal::IncapableOfViolence: return "incapable_of_violence";
    case WeaponOrderRefusal::IncapableOfShooting: return "incapable_of_shooting";
    case WeaponOrderRefusal::NoPath: return "no_path";
    case WeaponOrderRefusal::IncapableOfManipulation: return "incapable_of_manipulation";
    case WeaponOrderRefusal::Burning: return "burning";
    case WeaponOrderRefusal::BiocodedForOther: return "biocoded_for_other";
    case WeaponOrderRefusal::InventoryFull: return "inventory_full";
    case WeaponOrderRefusal::NoAmmunition: return "no_ammunition";
    case WeaponOrderRefusal::SidearmTooHeavy: return "sidearm_too_heavy";
    case WeaponOrderRefusal::SidearmSlotsFull: return "sidearm_slots_full";
  }
  return "unknown";
}

WeaponOrderRefusal equip_user_refusal(const World& world, const Pawn& pawn) {
  if (float_menu_unable(world, pawn)) return WeaponOrderRefusal::CasterUnable;
  if (pawn.in_mental_state()) return WeaponOrderRefusal::MentalState;
  return WeaponOrderRefusal::None;
}

WeaponOrderRefusal pick_up_user_refusal(const World& world, const Pawn& pawn) {
  if (const WeaponOrderRefusal refusal = equip_user_refusal(world, pawn); refusal != WeaponOrderRefusal::None) {
    return refusal;
  }
  if (world.ruleset() != Ruleset::CombatExtended) {
    return combat::uses_sidearms(world, pawn) ? WeaponOrderRefusal::None : WeaponOrderRefusal::NotOffered;
  }
  if (!combat::ce::has_inventory(pawn)) return WeaponOrderRefusal::NotOffered;
  return WeaponOrderRefusal::None;
}

WeaponOrderRefusal equip_refusal(const World& world, const Pawn& pawn, const Thing& weapon) {
  if (const WeaponOrderRefusal refusal = equip_user_refusal(world, pawn); refusal != WeaponOrderRefusal::None) {
    return refusal;
  }
  // FloatMenuOptionProvider.TargetThingValid: a spawned thing.
  if (!weapon.spawned || weapon.destroyed) return WeaponOrderRefusal::InvalidTarget;
  if (!combat::has_comp_equippable(*weapon.def)) return WeaponOrderRefusal::NotEquippable;
  return equip_option_refusal(world, pawn, weapon, weapon.position);
}

WeaponOrderRefusal order_equip(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon) {
  const WeaponOrderRefusal refusal = equip_refusal(world, pawn, weapon);
  if (refusal != WeaponOrderRefusal::None) return refusal;
  // The option's Equip: the weapon unforbidden, then the job (the persona
  // weapon dialog is a bladelink's, whose bond is not kept).
  set_forbidden(weapon, false);
  try_take_ordered_job(world, ctx, pawn, make_job(ctx, job_def(world, "Equip"), LocalTarget(&weapon)), JobTag::Misc);
  return WeaponOrderRefusal::None;
}

WeaponOrderRefusal switch_weapon_refusal(const World& world, const Pawn& pawn, const Thing& weapon) {
  if (world.ruleset() == Ruleset::CombatExtended || combat::uses_sidearms(world, pawn)) {
    return inventory_switch_refusal(world, pawn, weapon);
  }
  Cell spot;
  return vanilla_switch_refusal(world, pawn, weapon, spot);
}

WeaponOrderRefusal order_switch_weapon(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon) {
  const bool sidearms = combat::uses_sidearms(world, pawn);
  if (world.ruleset() == Ruleset::CombatExtended || sidearms) {
    const WeaponOrderRefusal refusal = inventory_switch_refusal(world, pawn, weapon);
    if (refusal != WeaponOrderRefusal::None) return refusal;
    if (sidearms) combat::select_sidearm(world, pawn, weapon);
    else combat::ce::try_switch_to_weapon(world, pawn, weapon);
    return WeaponOrderRefusal::None;
  }
  Cell spot;
  const WeaponOrderRefusal refusal = vanilla_switch_refusal(world, pawn, weapon, spot);
  if (refusal != WeaponOrderRefusal::None) return refusal;
  // ITab_Pawn_Gear.InterfaceDrop: the inventory's TryDrop at the pawn's
  // position, Near, the spot the query found; then the Equip order on what
  // landed there.
  Thing* dropped = nullptr;
  combat::inventory_try_drop(world, pawn, weapon, pawn.position, ThingPlaceMode::Near, &dropped);
  return order_equip(world, ctx, pawn, *dropped);
}

WeaponOrderRefusal pick_up_refusal(const World& world, const Pawn& pawn, const Thing& weapon) {
  if (const auto refusal = pick_up_user_refusal(world, pawn); refusal != WeaponOrderRefusal::None) {
    return refusal;
  }
  if (!weapon.spawned || weapon.destroyed) return WeaponOrderRefusal::InvalidTarget;
  if (world.ruleset() != Ruleset::CombatExtended) {
    if (!weapon.def->is_weapon() || !combat::has_comp_equippable(*weapon.def)) return WeaponOrderRefusal::NotEquippable;
    const auto refusal = equip_option_refusal(world, pawn, weapon, weapon.position);
    if (refusal != WeaponOrderRefusal::None) return refusal;
    return SidearmCapacity(world, pawn).check(*weapon.def, weapon.stuff);
  }
  // FloatMenuOptionProvider_PickUp: the pawn's CompInventory; an always
  // haulable thing that is no corpse (the sim makes none).
  if (!weapon.def->always_haulable) return WeaponOrderRefusal::NotOffered;
  if (!pawn_can_reach(pawn, LocalTarget(const_cast<Thing*>(&weapon)), PathEndMode::Touch, Danger::Deadly)) {
    return WeaponOrderRefusal::NoPath;
  }
  if (combat::ce::can_fit_in_inventory(world, pawn, weapon) <= 0) return WeaponOrderRefusal::InventoryFull;
  return WeaponOrderRefusal::None;
}

WeaponOrderRefusal order_pick_up(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon) {
  const WeaponOrderRefusal refusal = pick_up_refusal(world, pawn, weapon);
  if (refusal != WeaponOrderRefusal::None) return refusal;
  // CE Pickup_Utility.Pickup and Simple Sidearms' EquipSecondary both
  // unforbid the weapon, walk to it and take one without equipping it.
  set_forbidden(weapon, false);
  Job job = make_job(ctx, job_def(world, "TakeInventory"), LocalTarget(&weapon));
  job.count = 1;
  try_take_ordered_job(world, ctx, pawn, std::move(job), JobTag::Misc);
  return WeaponOrderRefusal::None;
}

std::vector<std::unique_ptr<Toil>> JobDriver_TakeInventory::make_new_toils() {
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
  std::vector<std::unique_ptr<Toil>> toils;
  auto go = toils::goto_thing(*this, TargetIndex::A, PathEndMode::ClosestTouch);
  go->add_end_condition(fail_on_forbidden(*this, TargetIndex::A));
  toils.push_back(std::move(go));
  toils.push_back(toils::do_action([this] {
    Thing& thing = *job().target_a.thing;
    if (!thing.spawned || thing.stack_count == 0) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    const int count = std::min(job().count, thing.stack_count);
    if (count <= 0) {
      ready_for_next_toil();
      return;
    }
    combat::add_to_inventory(world_, pawn_, split_off(world_, thing, count));
  }));
  return toils;
}

}  // namespace rwsim
