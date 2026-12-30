#pragma once

#include "rwsim/core/types.hpp"

namespace rwsim {

class World;
struct Corpse;
struct Pawn;

namespace combat {

// The combat simulation needs physical remains only when a pawn can return.
void leave_revivable_corpse(World& world, Pawn& pawn, Cell cell, bool near = false);
void resurrect(World& world, Corpse& corpse);
void corpse_tick_rare(World& world, Corpse& corpse);
bool revival_pending(const Pawn& pawn);
int death_refusal_uses(const Pawn& pawn);

}  // namespace combat
}  // namespace rwsim
