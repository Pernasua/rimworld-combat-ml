// CombatExtended.CompAmmoUser (Comps/CompAmmoUser.cs) and the ammunition
// choice of Command_Reload (Gizmos/Command_Reload.cs), under the Combat
// Extended ruleset (combat/ce_ammo.hpp).

#include "rwsim/combat/ce_ammo.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

#include "ce_internal.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/stats/ce_stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/things_tracker.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat::ce {

namespace {

const CompProperties_AmmoUser& props_of(const Thing& weapon) {
  const CompProperties_AmmoUser* props = ammo_user_props(weapon);
  if (props == nullptr || !weapon.ammo_user.has_value()) {
    throw std::logic_error(describe(weapon) + " has no CompAmmoUser");
  }
  return *props;
}

AmmoUserState& ammo_state_of(Thing& weapon) {
  static_cast<void>(props_of(weapon));
  return *weapon.ammo_user;
}
const AmmoUserState& ammo_state_of(const Thing& weapon) {
  static_cast<void>(props_of(weapon));
  return *weapon.ammo_user;
}

// The pawn whose inventory (Pawn_InventoryTracker) holds the thing.
Pawn* inventory_pawn(const Thing& thing) {
  Pawn* pawn = thing.holder != nullptr ? as_pawn(*thing.holder) : nullptr;
  if (pawn == nullptr) return nullptr;
  for (const Thing* item : pawn->inventory) {
    if (item == &thing) return pawn;
  }
  return nullptr;
}

// CompAmmoUser.CompInventory: the holder's, when its race has the comp.
Pawn* comp_inventory(const Thing& weapon) {
  Pawn* pawn = holder(weapon);
  return pawn != nullptr && has_inventory(*pawn) ? pawn : nullptr;
}

// AmmoDef.ammoCount of a round, CurAmmoCount for the loaded one.
int ammo_count_of(const ThingDef& round) {
  if (round.ammo == nullptr) throw std::logic_error(round.def_name + " is no AmmoDef");
  return round.ammo->ammo_count;
}

const ThingDef* projectile_for(const Thing& weapon, const ThingDef* round) {
  const CompProperties_AmmoUser& props = props_of(weapon);
  if (props.ammo_set != nullptr) {
    for (const AmmoLink& link : props.ammo_set->ammo_types) {
      if (link.ammo == round) return link.projectile;
    }
  }
  // parent.def.Verbs.FirstOrDefault()?.defaultProjectile.
  return weapon.def->verbs.empty() ? nullptr : weapon.def->verbs.front().default_projectile;
}



// CompAmmoUser.Position: the wielder's, the turret's, the holder's, else the
// thing's own.
Cell position_of(const Thing& weapon) {
  if (const Pawn* user = wielder(weapon)) return user->position;
  if (const Thing* turret = ammo_state_of(weapon).turret) return turret->position;
  if (const Pawn* pawn = holder(weapon)) return pawn->position;
  return weapon.position;
}

// CompAmmoUser.DoOutOfAmmoAction: unless the weapon is tagged NoSwitch, a
// wielder with CompInventory that is not hunting equips a carried viable
// weapon (an EquipFromInventory job) or, unless it is a colonist holding an
// area weapon, picks rounds up; failing both, CompInventory switches to the
// next viable weapon or puts the gun away. A turret's linked autoloaders
// (Building_AutoloaderCE) are not in the class table, so none can reload it.
void do_out_of_ammo_action(World& world, Thing& weapon);

void do_out_of_ammo_action(World& world, Thing& weapon) {
  if (no_switch(*weapon.def)) return;
  // The "out of ammo" mote is drawing.
  Pawn* user = wielder(weapon);
  Pawn* inventory = comp_inventory(weapon);
  if (user != nullptr && inventory != nullptr) {
    const JobDef* job = cur_job_def(*user);
    if (job == nullptr || job != &CeAmmoDefOf::of(world.pack()).hunt) {
      Pawn& who = *holder(weapon);
      if (Thing* other = try_find_viable_weapon(world, *inventory, !is_colonist(world, who))) {
        if (world.listener != nullptr) world.listener->ce_start_equip_from_inventory_job(world, who, *other);
        return;
      }
      if (!is_colonist(world, who) || !is_aoe_weapon(*weapon.def)) {
        if (try_pickup_ammo(world, weapon)) return;
      }
    }
  }
  if (inventory != nullptr) {
    switch_to_next_viable_weapon(world, *inventory, !no_switch(*weapon.def),
                                 !is_colonist(world, *holder(weapon)), false);
  }
}

}  // namespace

CeAmmoDefOf::CeAmmoDefOf(const DataPack& pack)
    : reload_weapon(pack.get<JobDef>("ReloadWeapon")),
      reload_turret(pack.get<JobDef>("ReloadTurret")),
      equip_from_inventory(pack.get<JobDef>("EquipFromInventory")),
      opportunistic_attack(pack.get<JobDef>("OpportunisticAttack")),
      hunt(pack.get<JobDef>("Hunt")),
      attack_static(pack.get<JobDef>("AttackStatic")) {}

const CeAmmoDefOf& CeAmmoDefOf::of(const DataPack& pack) { return pack.derived<CeAmmoDefOf>(); }

// ---- CompAmmoUser -------------------------------------------------------------------

const CompProperties_AmmoUser* ammo_user_props(const Thing& weapon) {
  return weapon.ammo_user.has_value() ? weapon.def->comp_properties<CompProperties_AmmoUser>() : nullptr;
}

bool has_ammo_user(const Thing& weapon) { return weapon.ammo_user.has_value(); }

bool use_ammo(const Thing& weapon) { return props_of(weapon).ammo_set != nullptr; }

int mag_size(const World& world, const Thing& weapon) {
  static_cast<void>(props_of(weapon));
  return static_cast<int>(world.stats->stat_value(weapon, stats::CeStatDefOf::of(world.pack()).magazine_capacity, true));
}

bool has_magazine(const World& world, const Thing& weapon) { return mag_size(world, weapon) > 0; }

int cur_mag_count(const Thing& weapon) { return ammo_state_of(weapon).cur_mag_count; }

const ThingDef* current_ammo(const Thing& weapon) { return use_ammo(weapon) ? ammo_state_of(weapon).current_ammo : nullptr; }

const ThingDef* selected_ammo(const Thing& weapon) { return ammo_state_of(weapon).selected_ammo; }

const ThingDef* cur_ammo_projectile(const Thing& weapon) { return projectile_for(weapon, current_ammo(weapon)); }

const ThingDef* selected_ammo_projectile(const Thing& weapon) { return projectile_for(weapon, selected_ammo(weapon)); }

float reload_time(const Thing& weapon) {
  float multiplier = 1.0f;
  const ThingDef* projectile = selected_ammo_projectile(weapon);
  if (projectile != nullptr && projectile->projectile.has_value() && projectile->projectile->ce != nullptr) {
    multiplier = projectile->projectile->ce->reload_time_multiplier;
  }
  return mathf::max(0.01f, props_of(weapon).reload_time * multiplier);
}

Pawn* wielder(const Thing& weapon) {
  static_cast<void>(props_of(weapon));
  Thing* caster = weapon.verb_caster;
  Pawn* pawn = caster != nullptr ? as_pawn(*caster) : nullptr;
  if (pawn == nullptr) return nullptr;
  // Another pawn's inventory: (ParentHolder as Pawn_InventoryTracker).pawn
  // differs from the verbs' caster.
  const Pawn* inventory = inventory_pawn(weapon);
  if (inventory != nullptr && inventory != pawn) return nullptr;
  return pawn;
}

Pawn* holder(const Thing& weapon) {
  if (Pawn* user = wielder(weapon)) return user;
  return inventory_pawn(weapon);
}

bool has_ammo(const World& world, const Thing& weapon) {
  static_cast<void>(world);
  const Pawn* inventory = comp_inventory(weapon);
  if (inventory == nullptr) return false;
  const AmmoSetDef* set = props_of(weapon).ammo_set;
  for (const Thing* thing : ammo_list(*inventory)) {
    if (set == nullptr) {
      throw std::logic_error("CompAmmoUser.HasAmmo of " + describe(weapon) +
                             " reads an ammo set it has not (the game throws NullReferenceException)");
    }
    for (const AmmoLink& link : set->ammo_types) {
      if (link.ammo == thing->def) return true;
    }
  }
  return false;
}

bool try_pickup_ammo(World& world, Thing& weapon) {
  Pawn* holder_pawn = holder(weapon);
  if (holder_pawn == nullptr) {
    throw std::logic_error("CompAmmoUser.TryPickupAmmo of " + describe(weapon) +
                           ", which no pawn holds (the game's NullReferenceException)");
  }
  Pawn& who = *holder_pawn;
  if (!humanlike(who) || who.in_mental_state()) return false;
  const AmmoSetDef* set = props_of(weapon).ammo_set;
  if (set == nullptr) {
    throw std::logic_error("CompAmmoUser.TryPickupAmmo of " + describe(weapon) +
                           " reads an ammo set it has not (the game throws NullReferenceException)");
  }
  const Map& map = world.map();
  const ThingsTracker* tracker = map.things_tracker();
  if (tracker == nullptr) throw std::logic_error("Combat Extended's ammunition needs the map's ThingsTracker");
  const bool colonist = is_colonist(world, who);
  for (Thing* thing : tracker->ammo_in_range_of(who.position, 6.0f)) {
    if (!is_a(*thing, "AmmoThing")) continue;
    if (std::ranges::none_of(set->ammo_types, [thing](const AmmoLink& link) { return link.ammo == thing->def; })) {
      continue;
    }
    if (colonist && (thing_is_forbidden(world, *thing, who) || !thing->position.adjacent_to_8way_or_inside(who.position))) {
      continue;
    }
    // ReachabilityUtility.CanReach(InteractionCell, Danger.Unspecified).
    const TraverseParms parms = TraverseParms::for_pawn(world, who, Danger::Unspecified, TraverseMode::ByPawn, false);
    if (!who.spawned ||
        !map.reachability().can_reach(who.position, LocalTarget(thing), PathEndMode::InteractionCell, parms)) {
      continue;
    }
    int count = can_fit_in_inventory(world, who, *thing);
    if (count <= 0) continue;
    const int override_size = mag_size_override(world, weapon);
    const int max_ammo_to_pickup = override_size > 0 ? override_size * 4 : mag_size(world, weapon) * 4;
    if (count > max_ammo_to_pickup) count = max_ammo_to_pickup;
    Thing* fetch = nullptr;
    if (!thing->position.adjacent_to_8way_or_inside(who.position)) {
      fetch = thing;
    } else {
      Thing& ammo = split_off(world, *thing, count);
      inventory_add(world, who, ammo);
    }
    if (world.listener != nullptr) world.listener->ce_pickup_ammo_jobs(world, who, fetch, count, weapon);
    return true;
  }
  return false;
}

int mags_left(World& world, const Thing& weapon) {
  Pawn* inventory = comp_inventory(weapon);
  if (inventory == nullptr) return 0;
  update_inventory(world, *inventory);
  if (props_of(weapon).ammo_set == nullptr) {
    throw std::logic_error("CompAmmoUser.MagsLeft of " + describe(weapon) +
                           " reads an ammo set it has not (the game throws NullReferenceException)");
  }
  return carried_rounds(weapon);
}

int carried_rounds(const Thing& weapon) {
  const Pawn* inventory = comp_inventory(weapon);
  const AmmoSetDef* set = props_of(weapon).ammo_set;
  if (inventory == nullptr || set == nullptr) return 0;
  int count = 0;
  for (const AmmoLink& link : set->ammo_types) count += ammo_count_of_def(*inventory, *link.ammo);
  return count;
}

bool has_ammo_or_magazine(const World& world, const Thing& weapon) {
  return (has_magazine(world, weapon) && cur_mag_count(weapon) > 0) || has_ammo(world, weapon);
}

bool has_and_uses_ammo_or_magazine(const World& world, const Thing& weapon) {
  return !use_ammo(weapon) || has_ammo_or_magazine(world, weapon);
}

bool can_be_fired_now(const World& world, const Thing& weapon) {
  const bool magazine = has_magazine(world, weapon);
  return (magazine && cur_mag_count(weapon) > 0) || (!magazine && (has_ammo(world, weapon) || !use_ammo(weapon)));
}

bool empty_magazine(const World& world, const Thing& weapon) {
  return has_magazine(world, weapon) && cur_mag_count(weapon) == 0;
}

bool full_magazine(const World& world, const Thing& weapon) {
  if (use_ammo(weapon)) {
    return has_magazine(world, weapon) && selected_ammo(weapon) == current_ammo(weapon) &&
           cur_mag_count(weapon) >= mag_size(world, weapon);
  }
  return cur_mag_count(weapon) >= mag_size(world, weapon);
}

int missing_to_full_magazine(const World& world, const Thing& weapon) {
  if (!has_magazine(world, weapon)) return 0;
  if (selected_ammo(weapon) == current_ammo(weapon)) return mag_size(world, weapon) - cur_mag_count(weapon);
  return mag_size(world, weapon);
}

void set_cur_mag_count(World& world, Thing& weapon, int value) {
  AmmoUserState& state = ammo_state_of(weapon);
  if (state.cur_mag_count == value || value < 0) return;
  state.cur_mag_count = value;
  // After the count changes: the weapon's mass, which StatPart_LoadedAmmo
  // reads, is part of the load.
  if (Pawn* inventory = comp_inventory(weapon)) update_inventory(world, *inventory);
}

void set_selected_ammo(World& world, Thing& weapon, const ThingDef* ammo) {
  AmmoUserState& state = ammo_state_of(weapon);
  state.selected_ammo = ammo;
  if (!has_magazine(world, weapon) && current_ammo(weapon) != ammo) state.current_ammo = ammo;
}

void notify_shot_fired(World& world, Thing& weapon, int ammo_consumed_per_shot) {
  ammo_consumed_per_shot = ammo_consumed_per_shot > 0 ? ammo_consumed_per_shot : 1;
  AmmoUserState& state = ammo_state_of(weapon);
  // The game logs an error for both defects; the sim throws.
  if (wielder(weapon) == nullptr && state.turret == nullptr) {
    throw std::logic_error(describe(weapon) + " tried reducing its ammo count without a wielder");
  }
  // A weapon without a magazine feeds from the inventory: the round
  // TryPrepareShot took is used up.
  if (!has_magazine(world, weapon)) {
    if (state.ammo_to_be_deleted != nullptr) {
      Thing& round = *std::exchange(state.ammo_to_be_deleted, nullptr);
      destroy(world, round);
      // TryPrepareShot took the round from CompInventory, which the C#
      // updates without a null check.
      Pawn* inventory = comp_inventory(weapon);
      if (inventory == nullptr) throw std::logic_error(describe(weapon) + " lost the inventory its round came from");
      update_inventory(world, *inventory);
    }
    return;
  }
  if (state.cur_mag_count <= 0) {
    throw std::logic_error(describe(weapon) + " tried reducing its ammo count when already empty");
  }
  set_cur_mag_count(world, weapon,
                    state.cur_mag_count - ammo_consumed_per_shot < 0 ? 0 : state.cur_mag_count - ammo_consumed_per_shot);
}

bool notify_post_shot_fired(World& world, Thing& weapon) {
  if (!has_ammo_or_magazine(world, weapon)) {
    do_out_of_ammo_action(world, weapon);
    return false;
  }
  return true;
}

bool try_prepare_shot(World& world, Thing& weapon) {
  AmmoUserState& state = ammo_state_of(weapon);
  if (has_magazine(world, weapon)) {
    if (state.cur_mag_count <= 0) {
      set_cur_mag_count(world, weapon, 0);
      return false;
    }
    return true;
  }
  if (use_ammo(weapon)) {
    Thing* round = try_find_ammo_in_inventory(world, weapon);
    state.ammo_to_be_deleted = round;
    if (round == nullptr) return false;
    if (round->def != current_ammo(weapon)) state.current_ammo = round->def;
    if (round->stack_count > 1) state.ammo_to_be_deleted = &split_off(world, *round, 1);
  }
  return true;
}

bool can_make_reload_job(const World& world, const Thing& weapon) {
  return has_magazine(world, weapon) && (holder(weapon) != nullptr || ammo_state_of(weapon).turret != nullptr);
}

void try_start_reload(World& world, Thing& weapon) {
  const CompProperties_AmmoUser& props = props_of(weapon);
  AmmoUserState& state = ammo_state_of(weapon);
  // The god mode skip is the player's. A wielder on a tactical job
  // (JobDriver_AttackOpportunistic, an IJobDriver_Tactical) reloads through
  // that job's own toil.
  if (const Pawn* user = wielder(weapon); user != nullptr && on_tactical_job(*user)) return;
  if (!has_magazine(world, weapon)) {
    if (!can_be_fired_now(world, weapon)) do_out_of_ammo_action(world, weapon);
    return;
  }
  if (wielder(weapon) == nullptr && state.turret == nullptr) return;
  if (state.turret != nullptr) {
    turret_try_order_reload(world, *as_building(*state.turret), false);
    return;
  }
  // RunAndGun's stance (rgStance) belongs to a mod that is not loaded.
  if (use_ammo(weapon)) {
    try_unload(world, weapon);
    if (wielder(weapon) != nullptr && !has_ammo(world, weapon)) {
      do_out_of_ammo_action(world, weapon);
      return;
    }
  }
  // A weapon reloading one round at a time keeps a full magazine.
  if (props.reload_one_at_a_time && use_ammo(weapon) && state.selected_ammo == current_ammo(weapon) &&
      state.cur_mag_count == mag_size(world, weapon)) {
    return;
  }
  Pawn* user = wielder(weapon);
  if (user == nullptr || state.last_reload_job_tick == world.tick() ||
      cur_job_def(*user) == &CeAmmoDefOf::of(world.pack()).reload_weapon) {
    return;
  }
  // TryMakeReloadJob: a ReloadWeapon job (Holder, the weapon).
  if (!can_make_reload_job(world, weapon)) return;
  state.last_reload_job_tick = world.tick();
  if (world.listener != nullptr) world.listener->ce_start_reload_job(world, *user, weapon);
}

bool reload_job_would_start(const World& world, const Thing& weapon) {
  const CompProperties_AmmoUser& props = props_of(weapon);
  const AmmoUserState& state = ammo_state_of(weapon);
  const Pawn* user = wielder(weapon);
  if (!has_magazine(world, weapon) || user == nullptr || state.turret != nullptr) return false;
  // A wielder on a tactical job reloads through that job's own toil.
  if (on_tactical_job(*user)) return false;
  if (use_ammo(weapon)) {
    // try_unload keeps the magazine of a gun loading one round at a time
    // unless it switches rounds, and puts the rest into the inventory (every
    // AmmoDef of the pack is one round a unit).
    const bool keeps_rounds = props.reload_one_at_a_time && state.selected_ammo == current_ammo(weapon);
    if (!has_ammo(world, weapon) && (state.cur_mag_count == 0 || keeps_rounds)) return false;
    if (keeps_rounds && state.cur_mag_count == mag_size(world, weapon)) return false;
  }
  if (state.last_reload_job_tick == world.tick() ||
      cur_job_def(*user) == &CeAmmoDefOf::of(world.pack()).reload_weapon) {
    return false;
  }
  return can_make_reload_job(world, weapon);
}

bool try_unload(World& world, Thing& weapon, bool force_unload) {
  const CompProperties_AmmoUser& props = props_of(weapon);
  AmmoUserState& state = ammo_state_of(weapon);
  if (!has_magazine(world, weapon) || (holder(weapon) == nullptr && state.turret == nullptr)) return false;
  if (!use_ammo(weapon) || state.cur_mag_count == 0) return true;
  // One round at a time: unloaded only when told to or switching rounds
  // (a turret's always).
  if (props.reload_one_at_a_time && !force_unload && state.selected_ammo == current_ammo(weapon) &&
      state.turret == nullptr) {
    return true;
  }
  const ThingDef& loaded = *state.current_ammo;
  const int per_round = ammo_count_of(loaded);
  Thing& ammo_thing = make_thing(world, &loaded);
  ammo_thing.stack_count = state.cur_mag_count / per_round;
  Thing* remainder_thing = nullptr;
  const int remainder = state.cur_mag_count % per_round;
  if (remainder > 0) {
    if (loaded.comp_properties<CompProperties_ApparelReloadable>() != nullptr) {
      throw std::logic_error(loaded.def_name + ": a round with CompApparelReloadable is not ported");
    }
    if (loaded.ammo->partial_unload_ammo_def != nullptr) {
      remainder_thing = &make_thing(world, loaded.ammo->partial_unload_ammo_def);
      remainder_thing->stack_count = remainder;
    }
  }
  bool drop = false;
  if (Pawn* inventory = comp_inventory(weapon)) {
    const int unloaded = state.cur_mag_count / per_round;
    drop = unloaded != inventory_try_add(world, *inventory, ammo_thing, ammo_thing.stack_count);
    if (remainder_thing != nullptr) inventory_try_add(world, *inventory, *remainder_thing, remainder);
  } else {
    drop = true;
  }
  if (drop) {
    // The drop forbids the rounds unless the turret is the player's, which
    // the game reads from the null turret of a pawn's gun without
    // CompInventory (its NullReferenceException).
    if (state.turret == nullptr) {
      throw std::logic_error(describe(weapon) + " unloads with no CompInventory to take its rounds");
    }
    const Faction* player = world.player_faction();
    const bool forbid = player == nullptr || state.turret->faction != player->id;
    // GenThing.TryDropAndSetForbidden near the comp's position; a stack no
    // cell takes stays unplaced, as the game warns and goes on.
    const Cell at = position_of(weapon);
    const auto drop_and_forbid = [&](Thing& rounds) {
      Thing* dropped = nullptr;
      if (try_drop_spawn(world, rounds, at, ThingPlaceMode::Near, &dropped) && dropped != nullptr) {
        set_forbidden(*dropped, forbid);
      }
    };
    drop_and_forbid(ammo_thing);
    if (remainder_thing != nullptr) drop_and_forbid(*remainder_thing);
  }
  set_cur_mag_count(world, weapon, 0);
  return true;
}

void load_ammo(World& world, Thing& weapon, Thing* ammo, bool empty_mag) {
  const CompProperties_AmmoUser& props = props_of(weapon);
  AmmoUserState& state = ammo_state_of(weapon);
  // Building_AutoloaderCE is not in the class table.
  if (holder(weapon) == nullptr && state.turret == nullptr) {
    throw std::logic_error(describe(weapon) + " tried loading ammo with no owner");
  }
  int new_mag_count = 0;
  if (use_ammo(weapon)) {
    Thing* ammo_thing = ammo;
    bool from_inventory = false;
    if (ammo_thing == nullptr) {
      ammo_thing = try_find_ammo_in_inventory(world, weapon);
      if (ammo_thing == nullptr) {
        do_out_of_ammo_action(world, weapon);
        return;
      }
      from_inventory = true;
    }
    state.current_ammo = ammo_thing->def;
    if (ammo_thing->def->comp_properties<CompProperties_ApparelReloadable>() != nullptr) {
      throw std::logic_error(ammo_thing->def->def_name + ": a round with CompApparelReloadable is not ported");
    }
    const int per_round = ammo_count_of(*state.current_ammo);
    const int mag_ammo_count = mag_size(world, weapon) / per_round;
    if ((props.reload_one_at_a_time ? 1 : mag_ammo_count) < ammo_thing->stack_count) {
      // The stack holds more than the load: it shrinks in place.
      if (props.reload_one_at_a_time) {
        new_mag_count = state.cur_mag_count + per_round;
        --ammo_thing->stack_count;
      } else {
        new_mag_count = mag_size(world, weapon);
        ammo_thing->stack_count -= mag_ammo_count;
      }
    } else {
      // The whole stack goes in (a turret keeps the rounds it had when the
      // kind is the same: empty_mag is false).
      int new_ammo_count = ammo_thing->stack_count;
      if (!empty_mag) new_ammo_count += state.cur_mag_count;
      new_mag_count = props.reload_one_at_a_time ? state.cur_mag_count + per_round : new_ammo_count;
      if (from_inventory) {
        // CompInventory.container.Remove: the stack leaves the inventory and
        // is not destroyed.
        inventory_remove(world, *comp_inventory(weapon), *ammo_thing);
      } else if (!ammo_thing->destroyed) {
        destroy(world, *ammo_thing);
      }
    }
  } else {
    new_mag_count = props.reload_one_at_a_time ? state.cur_mag_count + 1 : mag_size(world, weapon);
  }
  set_cur_mag_count(world, weapon, new_mag_count);
  if (state.turret != nullptr) turret_state_of(*as_building(*state.turret)).is_reloading = false;
  // The def's soundInteract is sound.
}

void reset_ammo_count(World& world, Thing& weapon, const ThingDef* new_ammo) {
  AmmoUserState& state = ammo_state_of(weapon);
  if (new_ammo != nullptr) {
    state.current_ammo = new_ammo;
    state.selected_ammo = new_ammo;
  }
  set_cur_mag_count(world, weapon, mag_size(world, weapon));
}

int mag_size_override(const World& world, const Thing& weapon) {
  const CompProperties_AmmoUser& props = props_of(weapon);
  // CE_Utility.GetPrimaryVerbPropsCE: the gun's first primary verb (its own
  // verbs come before its tools'), when it is a CE one.
  for (const VerbProperties& verb : weapon.def->verbs) {
    if (!verb.is_primary) continue;
    if (verb.ce != nullptr && verb.ce->use_equipment_stat_values) {
      return static_cast<int>(
          world.stats->stat_value(weapon, stats::CeStatDefOf::of(world.pack()).ammo_gen_per_mag_override, true));
    }
    break;
  }
  return props.ammo_gen_per_mag_override;
}

Thing* try_find_ammo_in_inventory(World& world, Thing& weapon) {
  const CompProperties_AmmoUser& props = props_of(weapon);
  AmmoUserState& state = ammo_state_of(weapon);
  const Pawn* inventory = comp_inventory(weapon);
  if (inventory == nullptr) return nullptr;
  const std::vector<Thing*> rounds = ammo_list(*inventory);
  for (Thing* thing : rounds) {
    if (thing->def == state.selected_ammo) return thing;
  }
  // The magazine of a weapon reloading one round at a time keeps its kind:
  // another round would turn the loaded ones into it.
  if (props.reload_one_at_a_time && state.cur_mag_count > 0) return nullptr;
  const bool loaded = has_magazine(world, weapon) && state.cur_mag_count > 0;
  for (const AmmoLink& link : props.ammo_set->ammo_types) {
    if (loaded && state.selected_ammo != link.ammo) continue;
    for (Thing* thing : rounds) {
      if (thing->def == link.ammo) {
        state.selected_ammo = link.ammo;
        return thing;
      }
    }
  }
  return nullptr;
}

std::vector<const AmmoSetDef*> ammo_set_defs(const DataPack& pack, const ThingDef& ammo) {
  std::vector<const AmmoSetDef*> sets;
  for (const ThingDef& def : pack.defs<ThingDef>()) {
    if (!def.is_weapon()) continue;
    // TradeabilityUtility.TraderCanSell: All or Buyable.
    const bool listed = def.generate_allow_chance > 0.0f || def.tradeability == Tradeability::All ||
                        def.tradeability == Tradeability::Buyable || has_weapon_tag(def, "TurretGun") ||
                        has_comp_class(def, "CompUniqueWeapon");
    if (!listed) continue;
    const auto* props = def.comp_properties<CompProperties_AmmoUser>();
    if (props == nullptr || props->ammo_set == nullptr) continue;
    const bool holds = std::ranges::any_of(props->ammo_set->ammo_types,
                                           [&](const AmmoLink& link) { return link.ammo == &ammo; });
    if (holds && std::ranges::find(sets, props->ammo_set) == sets.end()) sets.push_back(props->ammo_set);
  }
  return sets;
}

// ---- Switching rounds (Command_Reload) --------------------------------------------

std::vector<const ThingDef*> ammo_options(const Pawn& pawn) {
  std::vector<const ThingDef*> options;
  const Thing* weapon = primary(pawn);
  if (weapon == nullptr || !has_ammo_user(*weapon) || !use_ammo(*weapon)) return options;
  // A user without an inventory (a manned turret) is offered every round;
  // a pawn's is offered the rounds it carries.
  const std::vector<Thing*> rounds = has_inventory(pawn) ? ammo_list(pawn) : std::vector<Thing*>{};
  for (const AmmoLink& link : props_of(*weapon).ammo_set->ammo_types) {
    bool carried = !has_inventory(pawn);
    for (const Thing* round : rounds) carried = carried || round->def == link.ammo;
    if (carried) options.push_back(link.ammo);
  }
  return options;
}

bool switch_ammo(World& world, Pawn& pawn, const ThingDef& ammo) {
  Thing* weapon = primary(pawn);
  if (weapon == nullptr || !has_ammo_user(*weapon)) return false;
  const std::vector<const ThingDef*> options = ammo_options(pawn);
  if (std::ranges::find(options, &ammo) == options.end()) return false;
  // The option's delegate: SetAmmoType for another round, then with
  // Settings.autoReloadOnChangeAmmo (on) and no manned turret the command's
  // action, which for an equipped gun is CompAmmoUser.TryStartReload; the
  // selected round reloads only into a magazine that is not full.
  if (selected_ammo(*weapon) == &ammo) {
    if (cur_mag_count(*weapon) < mag_size(world, *weapon)) try_start_reload(world, *weapon);
    return true;
  }
  set_selected_ammo(world, *weapon, &ammo);
  try_start_reload(world, *weapon);
  return true;
}

}  // namespace rwsim::combat::ce
