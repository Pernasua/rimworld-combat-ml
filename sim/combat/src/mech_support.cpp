#include "rwsim/combat/mech_support.hpp"

#include <algorithm>
#include <stdexcept>

#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/resurrection.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat {

int carrier_reserve(const Pawn& pawn) {
  if (!pawn.combat.carrier) return 0;
  return pawn.combat.carrier->stock / pawn.def->comp_properties<CompProperties_MechCarrier>()->cost_per_pawn;
}

int ready_reinforcements(const World& world, const Pawn& pawn) {
  if (!pawn.combat.carrier || pawn.combat.carrier->cooldown > 0 || !pawn.spawned ||
      pawn.dead() || pawn.downed() || !awake(world, pawn)) return 0;
  return std::min(carrier_reserve(pawn), pawn.def->comp_properties<CompProperties_MechCarrier>()->max_pawns_to_spawn);
}

std::vector<Pawn*> release_mechs(World& world, Pawn& pawn, Rand& rand) {
  const int count = ready_reinforcements(world, pawn);
  if (count <= 0) return {};
  if (!world.generate_reinforcement) throw std::logic_error("Mech carrier needs the scenario pawn generator");
  auto& carrier = *pawn.combat.carrier;
  const auto& props = *pawn.def->comp_properties<CompProperties_MechCarrier>();
  std::vector<Pawn*> released;
  for (int i = 0; i < count; ++i) {
    Pawn& child = world.generate_reinforcement(world, *props.spawn_pawn_kind, pawn.faction, SpawnAge::Newborn, rand);
    spawn(world, child, pawn.position);
    carrier.stock -= props.cost_per_pawn;
    carrier.released.push_back(&child);
    released.push_back(&child);
  }
  carrier.cooldown = props.cooldown_ticks;
  return released;
}

namespace {

bool can_raise_mechs(const Pawn& pawn) {
  for (const auto& ability : pawn.combat.abilities.abilities) {
    if (ability.resurrection_charges > 0) return true;
  }
  return false;
}

}  // namespace

bool can_be_raised_by_mech(const World& world, const Pawn& pawn) {
  if (!race_props(pawn).is_mechanoid()) return false;
  return std::ranges::any_of(world.pawns(), [&](const Pawn* other) {
    return !other->dead() && other->faction == pawn.faction && can_raise_mechs(*other);
  });
}

// CompAbilityEffect_ResurrectMech.CanResurrect. The Light, Medium and
// Heavy entries in the ability's costs omit the non-resurrectable UltraHeavy class.
int resurrection_cost(const World& world, const Pawn& caster, const AbilityState& ability,
                      const CompProperties_ResurrectMech& props, LocalTarget target) {
  if (!target.thing || target.thing->kind != ThingKind::Corpse || !target.thing->spawned) return 0;
  const auto& corpse = static_cast<const Corpse&>(*target.thing);
  const Pawn* mech = corpse.inner_pawn;
  if (!mech || !mech->dead() || mech->faction != caster.faction || !race_props(*mech).is_mechanoid()) return 0;
  if (world.tick() - corpse.spawned_tick > props.max_corpse_age_ticks) return 0;
  if (std::ranges::find(mech->kind_def->abilities, ability.def) != mech->kind_def->abilities.end()) return 0;
  for (const auto& entry : props.costs) {
    if (entry.weight_class == race_props(*mech).mech_weight_class && entry.cost <= ability.resurrection_charges) {
      return entry.cost;
    }
  }
  return 0;
}

// Ability.Apply processes every affected corpse separately. The first mechs
// to rise can use up the remaining charges before the outer cells are reached.
void resurrect_mech(World& world, Pawn& caster, AbilityState& ability, const CompProperties_ResurrectMech& props,
                    LocalTarget target, Rand& rand) {
  const int cost = resurrection_cost(world, caster, ability, props, target);
  if (cost == 0) return;
  auto& corpse = static_cast<Corpse&>(*target.thing);
  Pawn& mech = *corpse.inner_pawn;
  ability.resurrection_charges -= cost;
  resurrect(world, corpse);
  if (!mech.kind_def->weapon_tags.empty()) {
    if (!world.replace_mech_weapon) throw std::logic_error("Mech resurrection needs the scenario weapon generator");
    world.replace_mech_weapon(world, mech, rand);
  }
  stagger_for(world, mech, 60);
}

}  // namespace rwsim::combat
