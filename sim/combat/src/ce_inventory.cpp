// CombatExtended.CompInventory (Comps/CompInventory.cs), the weapon classes of
// CombatExtended.DefUtility a weapon switch reads, and the containers a
// pawn's CompInventory watches: ThingOwner.TryAdd, Take and Remove on the
// inventory and Pawn_EquipmentTracker's moves of the primary, each followed by
// the update CE's Harmony patches on ThingOwner run (Harmony_ThingOwner:
// NotifyAdded, NotifyAddedAndMergedWith, Take and NotifyRemoved). Under the
// Combat Extended ruleset only (combat/ce_ammo.hpp).

#include <algorithm>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ce_internal.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_bipod.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/ce_stat_def_of.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/apparel_utility.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat::ce {

namespace {

float stat(const World& world, const Thing& thing, const StatDef& def) {
  return world.stats->stat_value(thing, def, true);
}

// CompInventory.GetEquipmentStats: the weapon's Mass and Bulk.
void equipment_stats(const World& world, const Thing& weapon, float& weight, float& bulk) {
  weight = stat(world, weapon, stats::StatDefOf::of(world.pack()).mass);
  bulk = stat(world, weapon, stats::CeStatDefOf::of(world.pack()).bulk);
}

// StatUtility.GetStatOffsetFromList: the first modifier of the stat, else 0.
float stat_offset_from_list(const std::vector<StatModifier>& modifiers, const StatDef& def) {
  for (const StatModifier& modifier : modifiers) {
    if (modifier.stat == &def) return modifier.value;
  }
  return 0.0f;
}

void require_inventory(const Pawn& pawn) {
  if (!has_inventory(pawn)) throw std::logic_error(describe(pawn) + " has no CompInventory");
}


// ThingOwner<Thing>.TryAdd(item, canMergeWithExistingStacks: true) of a
// pawn's inventory, whose container (maxStacks 999999) accepts any item: the
// stacks it can stack with take what they have room for in list order (each
// merge NotifyAddedAndMergedWith), and what is left joins the end
// (NotifyAdded).
void add_to_inventory(World& world, Pawn& pawn, Thing& item) {
  for (std::size_t i = 0; i < pawn.inventory.size(); ++i) {
    Thing& stack = *pawn.inventory[i];
    if (!can_stack_with(stack, item)) continue;
    const int room = mathf::min(item.stack_count, stack.def->stack_limit - stack.stack_count);
    if (room <= 0) continue;
    Thing& other = split_off(world, item, room);
    const int before = stack.stack_count;
    try_absorb_stack(world, stack, other, true);
    if (stack.stack_count > before) update_inventory(world, pawn);
    if (item.destroyed || item.stack_count == 0) return;
  }
  item.holder = &pawn;
  pawn.inventory.push_back(&item);
  update_inventory(world, pawn);
}

// ThingOwner.Take(thing, count) from the inventory: the whole stack leaves
// (Remove), or a new thing splits off it; CE's Take postfix updates either way.
Thing& inventory_take(World& world, Pawn& pawn, Thing& thing, int count) {
  if (thing.holder != &pawn || std::ranges::find(pawn.inventory, &thing) == pawn.inventory.end()) {
    throw std::logic_error("tried to take " + describe(thing) + " from " + describe(pawn) + " but it's not here");
  }
  Thing* taken = nullptr;
  if (count >= thing.stack_count) {
    inventory_remove(world, pawn, thing);
    taken = &thing;
  } else {
    taken = &split_off(world, thing, count);
  }
  update_inventory(world, pawn);
  return *taken;
}

// Pawn_EquipmentTracker.TryTransferEquipmentToContainer(eq, inventory):
// ThingOwner.TryTransferToContainer splits off the whole stack, which takes it
// out of the equipment (ThingOwner.Remove: Notify_EquipmentRemoved, then CE's
// update), and the inventory, which takes any item, adds it; CE's postfix then
// cancels a spawned pawn's busy stance softly.
void transfer_to_inventory(World& world, Pawn& pawn, Thing& equipment) {
  if (std::ranges::find(pawn.equipment, &equipment) == pawn.equipment.end()) {
    throw std::logic_error(describe(pawn) + " does not hold " + describe(equipment));
  }
  // The removal tells Notify_EquipmentRemoved, whose one-use verb uses up a
  // weapon whose burst was cut short (SelfConsume destroys it). The game's
  // TryAdd then puts the destroyed weapon in the inventory, where it stays
  // (nothing ticks a pawn's inventory) until a drop spawns it again with the
  // error; the sim leaves it out.
  Thing& moved = split_off(world, equipment, equipment.stack_count);
  if (!moved.destroyed) inventory_add(world, pawn, moved);
  if (pawn.spawned) cancel_busy_stance(world, pawn, BusyCancelMode::Soft);
}

// The rounds of an AmmoSetDef that make an area weapon (DefUtility.IsAOEAmmoLink).
bool is_aoe_ammo_link(const AmmoLink& link) {
  if (link.ammo != nullptr && link.ammo->ammo != nullptr && link.ammo->ammo->detonate_projectile != nullptr) {
    return true;
  }
  const ThingDef* projectile = link.projectile;
  if (projectile == nullptr) return false;
  if (projectile->thing_class == "ProjectileCE_Explosive" || projectile->thing_class == "Projectile_Explosive") {
    return true;
  }
  return has_comp_class(*projectile, "CompFragments") || has_comp_class(*projectile, "CompExplosive") ||
         has_comp_class(*projectile, "CompExplosiveCE");
}

}  // namespace

void transfer_equipment_to_inventory(World& world, Pawn& pawn, Thing& equipment) {
  require_inventory(pawn);
  transfer_to_inventory(world, pawn, equipment);
}

void inventory_add(World& world, Pawn& pawn, Thing& item) {
  if (item.holder != nullptr) {
    throw std::logic_error("tried to add " + describe(item) + " to " + describe(pawn) +
                           "'s inventory while it is held elsewhere");
  }
  require_inventory(pawn);
  add_to_inventory(world, pawn, item);
}

int inventory_try_add(World& world, Pawn& pawn, Thing& item, int count) {
  // ThingOwner<Thing>.TryAdd(item, count): the split-off part (the item
  // itself for its whole stack) goes in; the inventory always accepts it.
  if (count <= 0) return 0;
  if (item.holder != nullptr) {
    throw std::logic_error("tried to add " + describe(item) + " to " + describe(pawn) +
                           "'s inventory while it is held elsewhere");
  }
  const int taken = mathf::min(item.stack_count, count);
  add_to_inventory(world, pawn, split_off(world, item, taken));
  return taken;
}

void inventory_remove(World& world, Pawn& pawn, Thing& item) {
  const auto at = std::ranges::find(pawn.inventory, &item);
  if (at == pawn.inventory.end()) throw std::logic_error(describe(pawn) + " does not carry " + describe(item));
  pawn.inventory.erase(at);
  item.holder = nullptr;
  update_inventory(world, pawn);
}

bool has_weapon_tag(const ThingDef& def, std::string_view tag) {
  return std::ranges::find(def.weapon_tags, tag) != def.weapon_tags.end();
}

bool no_switch(const ThingDef& def) {
  // The pack binds CompProperties_UnderBarrel as the CompProperties base,
  // which keeps its class name.
  return has_weapon_tag(def, "NoSwitch") || std::ranges::any_of(def.comps, [](const Poly<CompProperties>& comp) {
           return comp != nullptr && comp->class_name == "CompProperties_UnderBarrel";
         });
}

bool has_inventory(const Pawn& pawn) { return pawn.def->comp_properties<CompProperties_Inventory>() != nullptr; }

void update_inventory(World& world, Pawn& pawn) {
  require_inventory(pawn);
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const stats::CeStatDefOf& ce = stats::CeStatDefOf::of(world.pack());
  float bulk = 0.0f;
  float weight = 0.0f;
  if (const Thing* weapon = primary(pawn)) equipment_stats(world, *weapon, weight, bulk);
  for (const Thing* apparel : pawn.apparel) {
    bulk += stat(world, *apparel, ce.worn_bulk);
    weight += stat(world, *apparel, defs.mass);
  }
  for (const Thing* thing : pawn.inventory) {
    if (has_comp_equippable(*thing->def)) {
      float thing_weight = 0.0f;
      float thing_bulk = 0.0f;
      equipment_stats(world, *thing, thing_weight, thing_bulk);
      weight += thing_weight * static_cast<float>(thing->stack_count);
      bulk += thing_bulk * static_cast<float>(thing->stack_count);
    } else {
      bulk += stat(world, *thing, ce.bulk) * static_cast<float>(thing->stack_count);
      weight += stat(world, *thing, defs.mass) * static_cast<float>(thing->stack_count);
    }
    // The player's HoldTracker records (LoadoutManager.GetHoldRecords) are
    // the loadout manager's, which the sim does not have.
  }
  pawn.combat.ce.inventory_bulk = bulk;
  pawn.combat.ce.inventory_weight = weight;
}

float capacity_weight(const World& world, const Pawn& pawn) {
  return stat(world, pawn, stats::CeStatDefOf::of(world.pack()).carry_weight);
}

float capacity_bulk(const World& world, const Pawn& pawn) {
  return stat(world, pawn, stats::CeStatDefOf::of(world.pack()).carry_bulk);
}

std::vector<Thing*> ammo_list(const Pawn& pawn) {
  std::vector<Thing*> result;
  for (Thing* thing : pawn.inventory) {
    if (thing->def->ammo != nullptr) result.push_back(thing);
  }
  return result;
}

std::vector<Thing*> ranged_weapon_list(const Pawn& pawn) {
  std::vector<Thing*> result;
  for (Thing* thing : pawn.inventory) {
    if (has_comp_equippable(*thing->def) && thing->def->is_ranged_weapon()) result.push_back(thing);
  }
  return result;
}

std::vector<Thing*> melee_weapon_list(const Pawn& pawn) {
  std::vector<Thing*> result;
  for (Thing* thing : pawn.inventory) {
    if (has_comp_equippable(*thing->def) && !thing->def->is_ranged_weapon()) result.push_back(thing);
  }
  return result;
}

int ammo_count_of_def(const Pawn& pawn, const ThingDef& ammo) {
  int count = 0;
  for (const Thing* thing : ammo_list(pawn)) {
    if (thing->def == &ammo) count += thing->stack_count;
  }
  return count;
}

namespace {

// CompInventory.CanFitInInventory over a weight and bulk per unit and the
// units at most (the stack, or 1 for a def).
int fit_count(const World& world, const Pawn& pawn, float thing_weight, float thing_bulk, float units,
              bool ignore_equipment) {
  float eq_bulk = 0.0f;
  float eq_weight = 0.0f;
  if (ignore_equipment) {
    if (const Thing* weapon = primary(pawn)) equipment_stats(world, *weapon, eq_weight, eq_bulk);
  }
  // availableWeight and availableBulk read the cached load.
  const float available_weight = capacity_weight(world, pawn) - pawn.combat.ce.inventory_weight;
  const float available_bulk = capacity_bulk(world, pawn) - pawn.combat.ce.inventory_bulk;
  const float by_weight = thing_weight <= 0.0f ? units : (available_weight + eq_weight) / thing_weight;
  const float by_bulk = thing_bulk <= 0.0f ? units : (available_bulk + eq_bulk) / thing_bulk;
  // Mathf.Min(params float[]) keeps the first of equal values; its NaN rules
  // follow the comparisons in order.
  float least = by_bulk;
  if (by_weight < least) least = by_weight;
  if (units < least) least = units;
  return mathf::floor_to_int(least);
}

}  // namespace

int can_fit_in_inventory(const World& world, const Pawn& pawn, const Thing& thing, bool ignore_equipment,
                         bool use_apparel_calculations) {
  require_inventory(pawn);
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const stats::CeStatDefOf& ce = stats::CeStatDefOf::of(world.pack());
  float thing_weight = 0.0f;
  float thing_bulk = 0.0f;
  if (use_apparel_calculations) {
    thing_weight = stat(world, thing, defs.mass);
    thing_bulk = stat(world, thing, ce.worn_bulk);
    if (thing_weight <= 0.0f && thing_bulk <= 0.0f) return 1;
    thing_weight -= stat_offset_from_list(thing.def->equipped_stat_offsets, ce.carry_weight);
    thing_bulk -= stat_offset_from_list(thing.def->equipped_stat_offsets, ce.carry_bulk);
  } else {
    thing_weight = stat(world, thing, defs.mass);
    thing_bulk = stat(world, thing, ce.bulk);
  }
  return fit_count(world, pawn, thing_weight, thing_bulk, static_cast<float>(thing.stack_count), ignore_equipment);
}

int can_fit_in_inventory(const World& world, const Pawn& pawn, const ThingDef& def, bool ignore_equipment,
                         bool use_apparel_calculations) {
  require_inventory(pawn);
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const stats::CeStatDefOf& ce = stats::CeStatDefOf::of(world.pack());
  float thing_weight = world.stats->stat_value_abstract(def, defs.mass, nullptr);
  float thing_bulk = world.stats->stat_value_abstract(def, use_apparel_calculations ? ce.worn_bulk : ce.bulk, nullptr);
  if (use_apparel_calculations) {
    if (thing_weight <= 0.0f && thing_bulk <= 0.0f) return 1;
    thing_weight -= stat_offset_from_list(def.equipped_stat_offsets, ce.carry_weight);
    thing_bulk -= stat_offset_from_list(def.equipped_stat_offsets, ce.carry_bulk);
  }
  return fit_count(world, pawn, thing_weight, thing_bulk, 1.0f, ignore_equipment);
}

Thing* try_find_viable_weapon(const World& world, const Pawn& pawn, bool use_aoe) {
  require_inventory(pawn);
  const Thing* current = primary(pawn);
  for (Thing* gun : ranged_weapon_list(pawn)) {
    if (gun == current) continue;
    if ((!use_aoe && is_aoe_weapon(*gun->def)) || is_illumination_device(*gun->def)) continue;
    if (!can_equip(*gun, pawn)) continue;
    // With no predicate: a gun without CompAmmoUser, or one that has rounds
    // or needs none.
    if (!has_ammo_user(*gun) || has_and_uses_ammo_or_magazine(world, *gun)) return gun;
  }
  for (Thing* melee : melee_weapon_list(pawn)) {
    if (can_equip(*melee, pawn)) return melee;
  }
  return nullptr;
}

bool switch_to_next_viable_weapon(World& world, Pawn& pawn, bool use_fists, bool use_aoe, bool stop_job) {
  if (const Thing* weapon = primary(pawn); weapon != nullptr && no_switch(*weapon->def)) {
    return false;
  }
  if (stop_job && world.listener != nullptr) world.listener->jobs_stop_all(world, pawn);
  if (Thing* next = try_find_viable_weapon(world, pawn, use_aoe)) {
    if (!stop_job) {
      if (world.listener != nullptr) world.listener->ce_start_equip_from_inventory_job(world, pawn, *next);
    } else {
      try_switch_to_weapon(world, pawn, *next, stop_job);
    }
    return true;
  }
  if (!use_fists) return false;
  if (pawn.ai.cur_job.has_value() && world.listener != nullptr) world.listener->ce_suspend_current_job(world, pawn);
  // The primary goes into the inventory, whose container takes any item (the
  // C#'s drop and destroy branches for a container that refuses it are not
  // reached).
  if (Thing* weapon = primary(pawn)) transfer_to_inventory(world, pawn, *weapon);
  return true;
}

bool would_stow_empty_weapon(const World& world, const Thing& weapon) {
  return has_ammo_user(weapon) && !has_and_uses_ammo_or_magazine(world, weapon) && !no_switch(*weapon.def);
}

void try_switch_to_weapon(World& world, Pawn& pawn, Thing& weapon, bool stop_job) {
  if (std::ranges::find(pawn.inventory, &weapon) == pawn.inventory.end()) return;
  if (stop_job && world.listener != nullptr) world.listener->jobs_stop_all(world, pawn);
  if (Thing* current = primary(pawn)) {
    if (can_fit_in_inventory(world, pawn, *current, true) > 0) {
      transfer_to_inventory(world, pawn, *current);
    } else {
      // Pawn_EquipmentTracker.MakeRoomFor: a primary drops at the pawn's cell,
      // unforbidden.
      make_room_for(world, pawn, weapon);
    }
  }
  // StopAll can end a JobDriver_AttackOpportunistic whose finish action
  // equips this weapon again from the inventory; when it then does not fit
  // back, MakeRoomFor has just dropped it. ThingOwner.Take of a thing it does
  // not hold logs an error and returns null, and
  // Pawn_EquipmentTracker.AddEquipment(null) raises a NullReferenceException.
  if (std::ranges::find(pawn.inventory, &weapon) == pawn.inventory.end()) {
    throw GameNullReference("Pawn_EquipmentTracker.AddEquipment of " + describe(weapon) +
                            ", which CompInventory.TrySwitchToWeapon's take no longer found");
  }
  add_equipment(world, pawn, inventory_take(world, pawn, weapon, 1));
  // The def's soundInteract is sound.
}

Thing* try_find_random_aoe_weapon(const World& world, const Pawn& pawn, Rand& rand, bool check_ammo,
                                  const std::function<bool(const Thing&)>& predicate) {
  require_inventory(pawn);
  // GenCollection.InRandomOrder over rangedWeaponListCached: a working copy,
  // then for each element looked at one Rand.Range(0, unchosen), the chosen
  // element swapped to the end of the unchosen part.
  std::vector<Thing*> working = ranged_weapon_list(pawn);
  const Thing* current = primary(pawn);
  for (int unchosen = static_cast<int>(working.size()); unchosen > 0; --unchosen) {
    const int pick = rand.range(0, unchosen);
    Thing* gun = working[static_cast<std::size_t>(pick)];
    std::swap(working[static_cast<std::size_t>(pick)], working[static_cast<std::size_t>(unchosen - 1)]);
    if (check_ammo && has_ammo_user(*gun) && !has_ammo_or_magazine(world, *gun)) continue;
    if (gun == current || !can_equip(*gun, pawn)) continue;
    if (is_aoe_weapon(*gun->def) && predicate(*gun)) return gun;
  }
  return nullptr;
}

Thing* try_find_flare(const World& world, const Pawn& pawn, bool check_ammo) {
  require_inventory(pawn);
  for (Thing* gun : ranged_weapon_list(pawn)) {
    if (check_ammo && has_ammo_user(*gun) && !has_ammo_or_magazine(world, *gun)) continue;
    if (!can_equip(*gun, pawn) || !is_illumination_device(*gun->def)) continue;
    if (!has_ammo_user(*gun) || has_ammo_or_magazine(world, *gun)) return gun;
  }
  return nullptr;
}

Thing* try_find_smoke_weapon(const World& world, const Pawn& pawn) {
  require_inventory(pawn);
  // The first thing of the container tagged GrenadeSmoke (FirstOrFallback),
  // if the pawn can equip it.
  for (Thing* thing : pawn.inventory) {
    if (!has_weapon_tag(*thing->def, "GrenadeSmoke")) continue;
    if (!can_equip(*thing, pawn)) return nullptr;
    if (has_ammo_user(*thing)) {
      const ThingDef* projectile = cur_ammo_projectile(*thing);
      const bool smokes = projectile != nullptr && projectile->projectile.has_value() &&
                          projectile->projectile->damage_def == &world.pack().get<DamageDef>("Smoke") &&
                          projectile->projectile->post_explosion_gas_type == GasType::BlindSmoke;
      return smokes ? thing : nullptr;
    }
    return thing;
  }
  return nullptr;
}

void equipment_try_add_or_transfer(World& world, Pawn& pawn, Thing& weapon) {
  if (weapon.holder == &pawn && std::ranges::find(pawn.inventory, &weapon) != pawn.inventory.end()) {
    inventory_remove(world, pawn, weapon);
  } else if (weapon.holder != nullptr) {
    throw std::logic_error("tried to equip " + describe(weapon) + " on " + describe(pawn) + " from another holder");
  } else if (weapon.spawned) {
    // A weapon on the map: JobDriver_AttackOpportunistic's finish action
    // re-equips the old weapon after a downing dropped it from the
    // inventory. ThingOwner.TryAdd adds it while it stays spawned, a state
    // the sim's holders cannot hold (the game's next drop of it logs that
    // it is already spawned); the sim takes it off the map first.
    despawn(world, weapon);
  }
  // ThingOwner.TryAdd to the equipment's owner, which takes the weapon
  // whatever the primary (Pawn_EquipmentTracker's AddEquipment check is not
  // on this path): NotifyAdded's Notify_EquipmentAdded, then CE's update.
  pawn.equipment.push_back(&weapon);
  weapon.holder = &pawn;
  notify_equipment_added(world, pawn, weapon);
  update_inventory(world, pawn);
}

bool on_tactical_job(const Pawn& pawn) {
  const JobDef* def = cur_job_def(pawn);
  return def != nullptr && def->driver_class == "JobDriver_AttackOpportunistic";
}

void notify_apparel_added(World& world, Pawn& pawn, const Thing& apparel) {
  const ApparelHediffExtension* ext = apparel.def->mod_extension<ApparelHediffExtension>();
  if (ext == nullptr || ext->hediff == nullptr) return;
  static_cast<void>(health::add_hediff(world, pawn, *ext->hediff));
}

void notify_apparel_removed(World& world, Pawn& pawn, const Thing& apparel) {
  const ApparelHediffExtension* ext = apparel.def->mod_extension<ApparelHediffExtension>();
  if (ext == nullptr || ext->hediff == nullptr) return;
  if (const HediffRecord* hediff = health::first_hediff_of_def(pawn, *ext->hediff)) {
    health::remove_hediff(world, pawn, hediff->load_id);
  }
}

void wear_from_inventory(World& world, Pawn& pawn, Thing& apparel) {
  inventory_remove(world, pawn, apparel);
  // The game warns and leaves a refused apparel held by no one.
  if (!can_wear(pawn, apparel)) {
    throw std::logic_error(describe(pawn) + " cannot wear " + describe(apparel) +
                           " (Pawn_ApparelTracker.Wear warns and leaves it held by no one)");
  }
  wear(world, pawn, apparel);
}

void take_off_to_inventory(World& world, Pawn& pawn, Thing& apparel) {
  remove_apparel(world, pawn, apparel);
  inventory_add(world, pawn, apparel);
}

// ---- Weapon classes ------------------------------------------------------------------

bool is_aoe_weapon(const ThingDef& def) {
  // DefUtility.ProcessWeapons fills isAOEArray for the defs with a CE launch
  // verb; every other def reads false.
  if (std::ranges::none_of(def.verbs, [](const VerbProperties& verb) { return verb.is_ce_launch_verb(); })) {
    return false;
  }
  // ProcessAmmo's flag of the ammo user's set (CompProperties_AmmoUser
  // whose compClass is CompAmmoUser).
  if (const auto* ammo_user = def.comp_properties<CompProperties_AmmoUser>();
      ammo_user != nullptr && ammo_user->comp_class == "CompAmmoUser" && ammo_user->ammo_set != nullptr) {
    const AmmoSetDef& set = *ammo_user->ammo_set;
    if (set.is_mortar_ammo_set || std::ranges::any_of(set.ammo_types, is_aoe_ammo_link)) return true;
  }
  if (has_weapon_tag(def, "CE_AI_AOE")) return true;
  for (const VerbProperties& verb : def.verbs) {
    if (verb.default_projectile != nullptr && verb.default_projectile->thing_class == "ProjectileCE_Explosive") {
      return true;
    }
    if (verb.verb_class == "Verb_ShootCEOneUse") return true;
  }
  return has_comp_class(def, "CompExplosive") || has_comp_class(def, "CompExplosiveCE");
}

bool is_illumination_device(const ThingDef& def) {
  return std::ranges::any_of(def.verbs,
                             [](const VerbProperties& verb) { return verb.verb_class == "Verb_ShootFlareCE"; });
}

}  // namespace rwsim::combat::ce
