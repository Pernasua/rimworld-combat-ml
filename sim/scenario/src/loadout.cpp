#include "rwsim/scenario/loadout.hpp"

#include <optional>
#include <stdexcept>
#include <vector>

#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_bipod.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

#include "pawn_gear.hpp"

namespace rwsim::scenario {

namespace {

const ThingDef* stuff_of(const DataPack& pack, const std::string& name) {
  return name.empty() ? nullptr : &pack.get<ThingDef>(name);
}

void apply_psycasts(World& world, Pawn& pawn, const PsycastsSpec& spec) {
  const DataPack& pack = world.pack();
  if (health::main_psylink_source(world, pawn) == nullptr) health::change_psylink_level(world, pawn, 1);
  health::set_psylink_level(world, pawn, spec.psylink_level);
  if (spec.abilities.has_value()) {
    std::vector<const AbilityDef*> held;
    for (const AbilityState& ability : pawn.combat.abilities.abilities) {
      if (ability.def->is_psycast()) held.push_back(ability.def);
    }
    for (const AbilityDef* def : held) combat::remove_ability(pawn, *def);
    for (const std::string& name : *spec.abilities) combat::gain_ability(pawn, pack.get<AbilityDef>(name));
  }
  // Pawn_PsychicEntropyTracker.currentPsyfocus, a saved value the scenario
  // sets as a save holds it (after Notify_GainedPsylink's 0.75).
  if (spec.psyfocus.has_value()) pawn.health.psychic_entropy.current_psyfocus = *spec.psyfocus;
}

// The listed count of a def as the things that hold it: stacks of the def's
// stack limit and the rest (an item's stackCount never passes stackLimit, so
// a count past it is several things, as ThingOwner holds it).
template <class Add>
void make_stacks(World& world, const ThingDef& def, int count, Add add) {
  for (int left = count; left > 0; left -= def.stack_limit) {
    Thing& item = make_thing(world, &def);
    item.stack_count = mathf::min(left, def.stack_limit);
    add(item);
  }
}

// Every carried thing the predicate picks is destroyed, then each listed
// def's stacks are made at the end of the inventory.
template <class Stack, class Picks>
void carry_stacks(World& world, Pawn& pawn, const std::vector<Stack>& stacks, Picks picks) {
  for (std::size_t i = pawn.inventory.size(); i-- > 0;) {
    Thing& item = *pawn.inventory[i];
    if (picks(*item.def)) destroy(world, item);
  }
  for (const Stack& stack : stacks) {
    make_stacks(world, world.pack().get<ThingDef>(stack.def), stack.count, [&](Thing& item) {
      pawn.inventory.push_back(&item);
      item.holder = &pawn;
    });
  }
}

void carry_ammo(World& world, Pawn& pawn, const std::vector<AmmoSpec>& ammo) {
  for (std::size_t i = pawn.inventory.size(); i-- > 0;) {
    Thing& item = *pawn.inventory[i];
    if (item.def->ammo != nullptr) destroy(world, item);
  }
  for (const AmmoSpec& round : ammo) {
    make_stacks(world, world.pack().get<ThingDef>(round.def), round.count,
                [&](Thing& item) { combat::ce::inventory_add(world, pawn, item); });
  }
}

// Every weapon the pawn carries is destroyed, then each listed weapon is made
// (ThingMaker.MakeThing: Normal quality) at the end of the inventory, through
// CompInventory under Combat Extended, where a gun with CompAmmoUser comes
// with a full magazine of its selected round (CompAmmoUser.ResetAmmoCount, as
// the loadout generator loads a sidearm).
void carry_sidearms(World& world, Pawn& pawn, const std::vector<SidearmSpec>& sidearms) {
  const DataPack& pack = world.pack();
  for (std::size_t i = pawn.inventory.size(); i-- > 0;) {
    Thing& item = *pawn.inventory[i];
    if (item.def->is_weapon()) destroy(world, item);
  }
  for (const SidearmSpec& sidearm : sidearms) {
    Thing& made = make_thing(world, &pack.get<ThingDef>(sidearm.def), stuff_of(pack, sidearm.stuff));
    if (combat::ce::has_ammo_user(made)) combat::ce::reset_ammo_count(world, made);
    if (combat::ce::has_inventory(pawn)) {
      combat::ce::inventory_add(world, pawn, made);
    } else {
      pawn.inventory.push_back(&made);
      made.holder = &pawn;
    }
  }
}

// Pawn_EquipmentTracker.DestroyEquipment of the primary, then AddEquipment
// of the scenario's weapon (ThingMaker.MakeThing: Normal quality) with its
// Notify_EquipmentAdded (a CompEquippableAbility's ability, and Verb.caster
// for CompAmmoUser.Wielder). Restore the count after CE selects the round.
void replace_primary(World& world, Pawn& pawn, const ThingDef& weapon, const ThingDef* stuff,
                     const ThingDef* loaded_ammo, std::optional<int> loaded_rounds) {
  if (Thing* current = primary(pawn)) destroy(world, *current);
  Thing& made = make_thing(world, &weapon, stuff);
  pawn.equipment.push_back(&made);
  made.holder = &pawn;
  combat::notify_equipped(pawn, made);
  if (combat::ce::has_ammo_user(made)) {
    combat::ce::reset_ammo_count(world, made, loaded_ammo);
    if (loaded_rounds) {
      // CompAmmoUser.MagSize uses the equipped weapon's MagazineCapacity stat.
      const int capacity = combat::ce::mag_size(world, made);
      if (capacity <= 0 || *loaded_rounds > capacity) {
        throw std::invalid_argument("loaded_rounds: count does not fit " + weapon.def_name + "'s magazine");
      }
      combat::ce::set_cur_mag_count(world, made, *loaded_rounds);
    }
    if (combat::ce::has_inventory(pawn)) combat::ce::update_inventory(world, pawn);
  }
}

const BodyPartRecord* resolve_implant_part(const World& world, const Pawn& pawn, const HediffDef& def,
                                           const std::string& explicit_part) {
  const BodyDef& body = health::body(pawn);
  if (!explicit_part.empty()) return find_body_part(body, explicit_part);
  const auto pick_free = [&](const BodyPartDef* part_def) -> const BodyPartRecord* {
    if (part_def == nullptr) return nullptr;
    const std::vector<const BodyPartRecord*> parts = body.parts_with_def(part_def);
    for (const BodyPartRecord* part : parts) {
      if (health::part_is_missing(pawn, *part)) continue;
      bool already = false;
      for (const HediffRecord& h : pawn.health.hediffs) {
        if (h.part_index == part->index && h.def == &def) {
          already = true;
          break;
        }
      }
      if (!already) return part;
    }
    return parts.empty() ? nullptr : parts.front();
  };
  if (def.default_install_part != nullptr) {
    if (const BodyPartRecord* p = pick_free(def.default_install_part)) return p;
  }
  for (const RecipeDef& recipe : world.pack().defs<RecipeDef>()) {
    if (recipe.adds_hediff != &def || !recipe.targets_body_part) continue;
    for (const BodyPartDef* part_def : recipe.applied_on_fixed_body_parts) {
      if (const BodyPartRecord* p = pick_free(part_def)) return p;
    }
  }
  return nullptr;
}

void apply_implants(World& world, Pawn& pawn, const std::vector<ImplantSpec>& implants) {
  const DataPack& pack = world.pack();
  for (const ImplantSpec& imp : implants) {
    const HediffDef& def = pack.get<HediffDef>(imp.def);
    const BodyPartRecord* part = resolve_implant_part(world, pawn, def, imp.part);
    if (health::hediff_class(def) == HediffClass::AddedPart && part != nullptr) {
      health::restore_part(world, pawn, *part);
    }
    health::add_hediff(world, pawn, def, part);
  }
}

}  // namespace

void force_genes(const DataPack& pack, const PawnSpec& spec, PawnGenerationRequest& request) {
  if (!spec.xenotype.empty()) request.forced_xenotype = &pack.get<XenotypeDef>(spec.xenotype);
  for (const std::string& gene : spec.genes) request.forced_xenogenes.push_back(&pack.get<GeneDef>(gene));
}

void apply_loadout(World& world, Pawn& pawn, const PawnSpec& spec) {
  const DataPack& pack = world.pack();
  if (spec.psycasts.has_value()) apply_psycasts(world, pawn, *spec.psycasts);
  if (!spec.implants.empty()) apply_implants(world, pawn, spec.implants);
  for (const ApparelSpec& apparel : spec.apparel) {
    detail::wear(world, pawn, pack.get<ThingDef>(apparel.def), stuff_of(pack, apparel.stuff));
  }
  // The inventory in PawnInventoryGenerator.GenerateInventoryFor's order: the
  // kind's inventory options (medicine), then the combat drugs.
  if (spec.medicine.has_value()) {
    carry_stacks(world, pawn, *spec.medicine, [](const ThingDef& def) { return def.is_medicine(); });
  }
  if (spec.drugs.has_value()) {
    carry_stacks(world, pawn, *spec.drugs,
                 [](const ThingDef& def) { return def.comp_properties<CompProperties_Drug>() != nullptr; });
  }
  if (spec.sidearms.has_value()) carry_sidearms(world, pawn, *spec.sidearms);

  if (spec.ammo.has_value()) carry_ammo(world, pawn, *spec.ammo);
  if (!spec.weapon.empty()) {
    const ThingDef* loaded = spec.loaded_ammo.empty() ? nullptr : &pack.get<ThingDef>(spec.loaded_ammo);
    replace_primary(world, pawn, pack.get<ThingDef>(spec.weapon), stuff_of(pack, spec.weapon_stuff), loaded,
                    spec.loaded_rounds);
  }
  // The overrides are GenerateGearFor's gear, so Combat Extended's postfix of
  // it holds after them: a pawn given a two-handed primary wears no shield,
  // which would bar its every shot (Apparel_Shield.AllowVerbCast).
  if (world.ruleset() == Ruleset::CombatExtended) detail::remove_shields_from_two_handed_pawn(world, pawn);
}

void load_colony_gear(Pawn& pawn) {
  for (Thing* weapon : pawn.equipment) {
    if (weapon->bipod.has_value()) combat::ce::bipod_post_load_init(*weapon);
  }
  for (Thing* item : pawn.inventory) {
    if (item->bipod.has_value()) combat::ce::bipod_post_load_init(*item);
  }
}

}  // namespace rwsim::scenario
