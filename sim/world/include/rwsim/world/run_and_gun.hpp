#pragma once

// RunAndGun.CompRunAndGun.IsValid and Pawn_PathFollower.MovingNow.
// Enabling the scenario option switches the gizmo on for both sides.

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

inline bool run_and_gun_enabled(const World& world, const Pawn& pawn) {
  if (!world.run_and_gun) return false;
  const Thing* weapon = primary(pawn);
  return weapon != nullptr && weapon->def->is_ranged_weapon();
}

inline bool shooting_on_the_move(const World& world, const Pawn& pawn) {
  return pawn.combat.stance.busy() && pawn.pather.moving && !pawn.pather.cached_will_collide_next_cell &&
         run_and_gun_enabled(world, pawn);
}

}  // namespace rwsim
