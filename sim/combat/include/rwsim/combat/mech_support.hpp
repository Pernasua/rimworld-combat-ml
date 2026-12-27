#pragma once

#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

struct AbilityState;
struct CompProperties_ResurrectMech;
struct Pawn;
class World;
class Rand;

namespace combat {

// CompMechCarrier: the stock can fund more mechs than one release allows.
int carrier_reserve(const Pawn& pawn);
int ready_reinforcements(const World& world, const Pawn& pawn);
std::vector<Pawn*> release_mechs(World& world, Pawn& pawn, Rand& rand);

// Corpse targets of CompAbilityEffect_ResurrectMech in a one-map fight.
bool can_be_raised_by_mech(const World& world, const Pawn& pawn);
int resurrection_cost(const World& world, const Pawn& caster, const AbilityState& ability,
                      const CompProperties_ResurrectMech& props, LocalTarget target);
void resurrect_mech(World& world, Pawn& caster, AbilityState& ability, const CompProperties_ResurrectMech& props,
                    LocalTarget target, Rand& rand);

}  // namespace combat
}  // namespace rwsim
