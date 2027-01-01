// Verse.Pawn_EquipmentTracker and Pawn_InventoryTracker's moves of a pawn's
// gear, their ThingOwners' notifications, and Combat Extended's patches on the
// same path (combat/equipment.hpp).

#include "rwsim/combat/equipment.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_bipod.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/sidearms.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/apparel_utility.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat {

namespace {

using detail::VerbDefinition;

// CE_Utility.TryUpdateInventory after a pawn's ThingOwner changed
// (Harmony_ThingOwner's postfixes), under the Combat Extended ruleset.
void ce_update_inventory(World& world, Pawn& pawn) {
  if (world.ruleset() == Ruleset::CombatExtended && ce::has_inventory(pawn)) ce::update_inventory(world, pawn);
}

// Verb.Notify_EquipmentLost: for a pawn caster on the map, a warmup of the
// verb is cancelled softly and an AttackStatic job ends (ai's, through the
// listener).
void base_equipment_lost(World& world, Pawn* caster, VerbRef verb) {
  if (caster == nullptr || !caster->spawned) return;
  if (caster->combat.stance.kind == StanceKind::Warmup && caster->combat.stance.verb == verb) {
    cancel_busy_stance(world, *caster, BusyCancelMode::Soft);
  }
  if (!caster->combat.drawing_ranged_sidearm && world.listener != nullptr) {
    world.listener->equipment_verb_lost(world, *caster);
  }
}

// CompEquippable.Notify_Unequipped: Verb.Notify_EquipmentLost of each verb of
// the equipment's VerbTracker, by the verb's class. A weapon its own spawn
// removes keeps itself (notify_equipment_removed).
void equippable_unequipped(World& world, Thing& equipment, bool by_spawn) {
  // Verb.caster: the pawn Notify_EquipmentAdded gave the verbs to; a verb
  // without a pawn caster does nothing (CasterIsPawn).
  Pawn* caster = equipment.verb_caster != nullptr ? as_pawn(*equipment.verb_caster) : nullptr;
  for (const VerbDefinition& definition : detail::equipment_definitions(world, equipment)) {
    const VerbProperties& properties = *definition.properties;
    const VerbInstance* verb = caster != nullptr ? detail::find_verb_instance(*caster, definition.ref) : nullptr;
    // A burst cut short: Bursting with fewer shots left than the burst has
    // (Verb.BurstShotCount, verbProps.burstShotCount without weapon traits).
    const bool cut_short =
        verb != nullptr && verb->state == VerbState::Bursting && verb->burst_shots_left < properties.burst_shot_count;
    const std::string& verb_class = properties.verb_class;
    if (verb_class == "Verb_ShootCEOneUse" || verb_class == "Verb_ShootCEOneUseStatic") {
      // CombatExtended.Verb_ShootCEOneUse.Notify_EquipmentLost overrides
      // without the base.
      if (cut_short) ce::self_consume(world, *caster, definition, !by_spawn);
      continue;
    }
    base_equipment_lost(world, caster, definition.ref);
    if ((verb_class == "Verb_ShootOneUse" || verb_class == "Verb_LaunchProjectileStaticOneUse") && cut_short &&
        !by_spawn) {
      // A burst launcher also calls SelfConsume from Notify_EquipmentLost
      // while its last shot destroys it. Simple Sidearms sees both calls.
      if (!equipment.destroyed) {
        destroy(world, equipment);
      } else if (world.simple_sidearms && caster && verb_class == "Verb_ShootOneUse") {
        replace_spent_sidearm(world, *caster, equipment);
      }
    }
  }
}

}  // namespace

void notify_equipment_added(World&, Pawn& pawn, Thing& equipment) {
  // Verb.Notify_PickedUp (Verb.Reset) of each verb the pawn holds an instance
  // of: a weapon it held before, put away or dropped, starts Idle.
  for (VerbInstance& verb : pawn.combat.verbs) {
    if (verb.ref.owner == equipment.id && verb.ref.source == VerbSource::Equipment) detail::reset_verb(verb);
  }
  // The verbs' caster, then ThingWithComps.Notify_Equipped's comps
  // (CompEquippableAbility's ability).
  notify_equipped(pawn, equipment);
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
    const int room = std::min(item.stack_count, stack.def->stack_limit - stack.stack_count);
    if (room <= 0) continue;
    Thing& other = split_off(world, item, room);
    const int before = stack.stack_count;
    try_absorb_stack(world, stack, other, true);
    if (stack.stack_count > before) ce_update_inventory(world, pawn);
    if (item.destroyed || item.stack_count == 0) return;
  }
  item.holder = &pawn;
  pawn.inventory.push_back(&item);
  ce_update_inventory(world, pawn);
}

void stow_equipment(World& world, Pawn& pawn, Thing& equipment) {
  if (std::ranges::find(pawn.equipment, &equipment) == pawn.equipment.end()) {
    throw std::logic_error(describe(pawn) + " does not hold " + describe(equipment));
  }
  // Notify_EquipmentRemoved can consume a one-use weapon mid-burst.
  // Leave a destroyed item out of the bag (ARCHITECTURE.md, Gear).
  Thing& moved = split_off(world, equipment, equipment.stack_count);
  if (!moved.destroyed) add_to_inventory(world, pawn, moved);
  if (world.ruleset() == Ruleset::CombatExtended && pawn.spawned) {
    cancel_busy_stance(world, pawn, BusyCancelMode::Soft);
  }
}

void notify_equipment_removed(World& world, Pawn& pawn, Thing& equipment, bool by_spawn) {
  // ThingWithComps.Notify_Unequipped: the comps in the def's order.
  for (const Poly<CompProperties>& comp : equipment.def->comps) {
    if (comp == nullptr) continue;
    if (comp->as<CompProperties_EquippableAbility>() != nullptr) {
      // CompEquippableAbility.Notify_Unequipped overrides CompEquippable's
      // without calling it: Pawn_AbilityTracker.Notify_TemporaryAbilitiesChanged
      // only, and the ability left with the primary
      // (all_abilities_for_reading reads the equipment). Cancel any warmup or
      // burst still referencing the removed ability so stance/verb ticks do not
      // resolve a missing VerbSource::Ability after the weapon is dropped.
      if (equipment.equippable_ability.has_value()) {
        const VerbRef ability_verb = ability_verb_ref(pawn, *equipment.equippable_ability);
        if (pawn.combat.stance.kind == StanceKind::Warmup && pawn.combat.stance.verb == ability_verb) {
          cancel_busy_stance(world, pawn, BusyCancelMode::Soft);
        }
        if (equipment.equippable_ability->verb.state == VerbState::Bursting) {
          detail::reset_verb(equipment.equippable_ability->verb);
        }
      }
      continue;
    }
    if (comp->comp_class == "CompEquippable") {
      equippable_unequipped(world, equipment, by_spawn);
    } else if (comp->as<CompProperties_BipodComp>() != nullptr && equipment.bipod.has_value()) {
      ce::bipod_notify_unequipped(equipment);
    }
  }
}

void add_equipment(World& world, Pawn& pawn, Thing& weapon) {
  const bool is_primary = weapon.def->equipment_type == EquipmentType::Primary;
  if (is_primary && primary(pawn) != nullptr) {
    throw std::logic_error(describe(pawn) + " got primary equipment " + describe(weapon) +
                           " while already having primary equipment " + describe(*primary(pawn)));
  }
  // ThingOwner.TryAdd refuses a thing another container holds (its warning).
  if (weapon.holder != nullptr) {
    throw std::logic_error("Tried to add " + describe(weapon) + " to " + describe(pawn) +
                           "'s equipment but this thing is already in another container");
  }
  pawn.equipment.push_back(&weapon);
  weapon.holder = &pawn;
  // ThingOwner.NotifyAdded, then CE's postfix.
  notify_equipment_added(world, pawn, weapon);
  ce_update_inventory(world, pawn);
  if (is_primary && world.listener != nullptr) world.listener->primary_equipped(world, pawn);
}

bool try_drop_equipment(World& world, Pawn& pawn, Thing& equipment, Cell pos, Thing** resulting, bool forbid,
                        const std::function<bool(Cell)>& near_place_validator) {
  if (resulting != nullptr) *resulting = nullptr;
  if (!pos.is_valid()) throw std::logic_error(describe(pawn) + " tried to drop " + describe(equipment) + " at invalid cell");
  // ThingOwner.TryDrop: a thing the tracker does not hold is the game's error.
  if (std::ranges::find(pawn.equipment, &equipment) == pawn.equipment.end()) {
    throw std::logic_error(describe(pawn) + "'s equipment tried to drop " + describe(equipment) +
                           " which it didn't contain");
  }
  Thing* result = nullptr;
  const bool dropped =
      try_drop_spawn(world, equipment, pos, ThingPlaceMode::Near, &result, {}, near_place_validator);
  if (dropped && result != nullptr) set_forbidden(*result, forbid);
  // Harmony_Pawn_EquipmentTracker's TryDropEquipment postfix.
  if (world.ruleset() == Ruleset::CombatExtended && pawn.spawned) {
    cancel_busy_stance(world, pawn, BusyCancelMode::Soft);
  }
  if (resulting != nullptr) *resulting = result;
  return dropped;
}

Thing* drop_all_equipment(World& world, Pawn& pawn, Cell pos, bool forbid,
                          const std::function<bool(Cell)>& near_place_validator) {
  Thing* dropped_primary = nullptr;
  for (int i = static_cast<int>(pawn.equipment.size()) - 1; i >= 0; --i) {
    if (static_cast<std::size_t>(i) >= pawn.equipment.size()) continue;
    Thing& equipment = *pawn.equipment[static_cast<std::size_t>(i)];
    const bool is_primary = &equipment == primary(pawn);
    Thing* result = nullptr;
    if (try_drop_equipment(world, pawn, equipment, pos, &result, forbid, near_place_validator) && is_primary) {
      dropped_primary = result;
    }
  }
  return dropped_primary;
}

void make_room_for(World& world, Pawn& pawn, const Thing& equipment) {
  if (equipment.def->equipment_type != EquipmentType::Primary) return;
  Thing* current = primary(pawn);
  if (current == nullptr) return;
  Thing* dropped = nullptr;
  if (!try_drop_equipment(world, pawn, *current, pawn.position, &dropped)) {
    throw std::logic_error(describe(pawn) + " couldn't make room for equipment " + describe(equipment));
  }
  if (dropped != nullptr) set_forbidden(*dropped, false);
}

bool has_parts_to_wear(const Pawn& pawn, const ThingDef& apparel) {
  for (const BodyPartGroupDef* group : apparel.apparel->body_part_groups) {
    for (const BodyPartRecord* part : race_props(pawn).body->all_parts) {
      if (health::part_is_missing(pawn, *part)) continue;
      if (std::ranges::find(part->groups, group) != part->groups.end()) return true;
    }
  }
  return false;
}

bool pawn_can_wear(const Pawn& pawn, const ThingDef& apparel, bool ignore_gender) {
  if (!apparel.is_apparel()) return false;
  const ApparelProperties& props = *apparel.apparel;
  // CorrectGenderForWearing, then the developmental stage filter.
  if (!ignore_gender && props.gender != Gender::None && pawn.gender != Gender::None && props.gender != pawn.gender) {
    return false;
  }
  return (props.developmental_stage_filter & developmental_stage(pawn)) != DevelopmentalStage::None;
}

bool can_wear(const Pawn& pawn, const Thing& apparel) {
  if (!has_parts_to_wear(pawn, *apparel.def)) return false;
  if (apparel.biocoded_for != nullptr && apparel.biocoded_for != &pawn) return false;
  return pawn_can_wear(pawn, *apparel.def, true);
}

void remove_apparel(World& world, Pawn& pawn, Thing& apparel) {
  const auto at = std::ranges::find(pawn.apparel, &apparel);
  if (at == pawn.apparel.end()) throw std::logic_error(describe(pawn) + " does not wear " + describe(apparel));
  pawn.apparel.erase(at);
  apparel.holder = nullptr;
  if (pawn.combat.shield.has_value() && pawn.combat.shield->apparel == apparel.id) {
    pawn.combat.shield.reset();
  }
  if (world.ruleset() == Ruleset::CombatExtended) {
    ce::notify_apparel_removed(world, pawn, apparel);
    ce_update_inventory(world, pawn);
  }
}

bool try_drop_apparel(World& world, Pawn& pawn, Thing& apparel, Cell pos, bool forbid, Thing** resulting) {
  if (std::ranges::find(pawn.apparel, &apparel) == pawn.apparel.end()) {
    throw std::logic_error(describe(pawn) + " tried to drop " + describe(apparel) + " which it does not wear");
  }
  Thing* dropped = nullptr;
  if (!try_drop_spawn(world, apparel, pos, ThingPlaceMode::Near, &dropped)) return false;
  if (dropped != nullptr) set_forbidden(*dropped, forbid);
  if (resulting != nullptr) *resulting = dropped;
  return true;
}

void wear(World& world, Pawn& pawn, Thing& apparel) {
  // Thing.DeSpawnOrDeselect.
  if (apparel.spawned) despawn(world, apparel);
  if (apparel.holder != nullptr) {
    throw std::logic_error(describe(pawn) + " tried to wear " + describe(apparel) + " which " +
                           describe(*apparel.holder) + " holds");
  }
  if (!can_wear(pawn, apparel)) throw std::logic_error(describe(pawn) + " cannot wear " + describe(apparel));
  const Faction* faction = world.find_faction(pawn.faction);
  const bool forbid = faction != nullptr && hostile_to(faction, world.player_faction());
  const BodyDef& body = *race_props(pawn).body;
  for (std::size_t i = pawn.apparel.size(); i-- > 0;) {
    if (i >= pawn.apparel.size()) continue;
    Thing& worn = *pawn.apparel[i];
    if (can_wear_together(world.pack(), *apparel.def, *worn.def, body)) continue;
    if (!try_drop_apparel(world, pawn, worn, pawn.position_held(), forbid)) {
      throw std::logic_error(describe(pawn) + " could not drop " + describe(worn));
    }
  }
  pawn.apparel.push_back(&apparel);
  apparel.holder = &pawn;
  // ThingOwner.NotifyAdded: Notify_ApparelAdded, then CE's postfix and
  // CompInventory update (Harmony_ThingOwner).
  notify_apparel_added(pawn, apparel);
  if (world.ruleset() == Ruleset::CombatExtended) {
    ce::notify_apparel_added(world, pawn, apparel);
    ce_update_inventory(world, pawn);
  }
}

bool inventory_try_drop(World& world, Pawn& pawn, Thing& item, Cell pos, ThingPlaceMode mode, Thing** result,
                        const PlacedAction& placed_action, const std::function<bool(Cell)>& near_place_validator) {
  if (std::ranges::find(pawn.inventory, &item) == pawn.inventory.end()) {
    throw std::logic_error(describe(pawn) + "'s inventory tried to drop " + describe(item) +
                           " which it didn't contain");
  }
  return try_drop_spawn(world, item, pos, mode, result, placed_action, near_place_validator);
}

void drop_all_near_pawn(World& world, Pawn& pawn, Cell pos, bool forbid, bool unforbid,
                        const std::function<bool(Cell)>& near_place_validator) {
  // Pawn.MapHeld: the sim has the one map. A pawn Pawn.Kill dropped its gear
  // for lies in its corpse there in the game (the sim makes none).
  const std::vector<Thing*> items = pawn.inventory;
  const PlacedAction placed = [forbid, unforbid](Thing& thing, int) {
    if (forbid) set_forbidden_if_outside_home_area(thing);
    if (unforbid) set_forbidden(thing, false);
  };
  for (Thing* item : items) inventory_try_drop(world, pawn, *item, pos, ThingPlaceMode::Near, nullptr, placed,
                                               near_place_validator);
}

namespace {

// ThingUtility.PrimaryMeleeWeaponDamageType: the melee damage of the first
// maneuver (DefDatabase order) of the strongest tool's capacities.
const DamageDef* primary_melee_damage(const DataPack& pack, const ThingDef& thing) {
  if (thing.tools.empty()) return nullptr;
  const Tool* strongest = &thing.tools.front();
  for (const Tool& tool : thing.tools) {
    if (tool.power > strongest->power) strongest = &tool;
  }
  for (const ManeuverDef& maneuver : pack.defs<ManeuverDef>()) {
    if (std::ranges::find(strongest->capacities, maneuver.required_capacity) == strongest->capacities.end()) continue;
    return maneuver.verb.has_value() ? maneuver.verb->melee_damage_def : nullptr;
  }
  return nullptr;
}

// SlaveRebellionUtility.IsDamagelessWeapon: the primary verb's projectile
// deals no damage (ProjectileProperties.GetDamageAmount with no weapon) or
// harms no health; a weapon without one is not damageless.
bool is_damageless_weapon(const World& world, const Thing& weapon) {
  const ThingDef* projectile = nullptr;
  for (const VerbProperties& verb : weapon.def->verbs) {
    if (!verb.is_primary) continue;
    if (verb.default_projectile != nullptr && verb.default_projectile->projectile.has_value()) {
      projectile = verb.default_projectile;
    }
    break;
  }
  if (projectile == nullptr) return false;
  if (projectile_damage_amount(world, *projectile, nullptr) == 0) return true;
  const DamageDef* damage = projectile->projectile->damage_def;
  return damage != nullptr && !damage->harms_health;
}

}  // namespace

bool is_derp_weapon(const World& world, const ThingDef& thing, const ThingDef* stuff) {
  if (stuff == nullptr || !thing.is_melee_weapon() || thing.tools.empty()) return false;
  const DamageDef* damage = primary_melee_damage(world.pack(), thing);
  if (damage == nullptr || damage->armor_category == nullptr || damage->armor_category->mult_stat == nullptr) return false;
  return world.stats->stat_value_abstract(*stuff, *damage->armor_category->mult_stat, nullptr) < 0.7f;
}

bool weapon_usable_in_rebellion(const World& world, const Thing* weapon) {
  if (weapon == nullptr || is_damageless_weapon(world, *weapon) || weapon->def == &world.pack().get<ThingDef>("WoodLog")) {
    return false;
  }
  return !is_derp_weapon(world, *weapon->def, weapon->stuff);
}

bool has_comp_equippable(const ThingDef& def) {
  return has_comp_class(def, "CompEquippable") || def.comp_properties<CompProperties_EquippableAbility>() != nullptr;
}

bool can_equip(const Thing& weapon, const Pawn& pawn) {
  return weapon.biocoded_for == nullptr || weapon.biocoded_for == &pawn;
}

}  // namespace rwsim::combat
