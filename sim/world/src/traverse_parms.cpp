#include "rwsim/world/traverse_parms.hpp"

#include <stdexcept>

#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

TraverseParms TraverseParms::for_pawn(const World& world, const Pawn& pawn, Danger max_danger, TraverseMode mode,
                                      bool can_bash_doors, bool always_use_avoid_grid, bool can_bash_fences,
                                      bool avoid_persistent_danger) {
  TraverseParms parms;
  parms.pawn = &pawn;
  parms.max_danger = max_danger;
  parms.mode = mode;
  parms.can_bash_doors = can_bash_doors;
  parms.can_bash_fences = can_bash_fences;
  parms.always_use_avoid_grid = always_use_avoid_grid;
  parms.fence_blocked = should_avoid_fences(pawn);
  parms.avoid_persistent_danger = avoid_persistent_danger;
  parms.avoid_darkness_danger = affected_by_darkness(world, pawn);
  // Then pawn.CurJob.GetCachedDriver(pawn), for an IBuildableDriver's rect
  // (construction, outside a fight), which only a Combat Extended rule reads
  // and an observer's read leaves out.
  if (world.ruleset() == Ruleset::CombatExtended && !world.observer_reads() && pawn.ai.cur_job.has_value()) {
    job_get_cached_driver(world, *pawn.ai.cur_job, pawn);
  }
  return parms;
}

TraverseParms TraverseParms::for_mode(TraverseMode mode, Danger max_danger, bool can_bash_doors,
                                      bool always_use_avoid_grid, bool can_bash_fences,
                                      bool avoid_persistent_danger) {
  TraverseParms parms;
  parms.mode = mode;
  parms.max_danger = max_danger;
  parms.can_bash_doors = can_bash_doors;
  parms.can_bash_fences = can_bash_fences;
  parms.always_use_avoid_grid = always_use_avoid_grid;
  parms.avoid_persistent_danger = avoid_persistent_danger;
  return parms;
}

TraverseParms TraverseParms::from_mode(TraverseMode mode) {
  if (mode == TraverseMode::ByPawn) {
    throw std::logic_error("Cannot implicitly convert TraverseMode.ByPawn to TraverseParms");
  }
  return for_mode(mode);
}

TraverseParms TraverseParms::with_fenceblocked_of(const Pawn& other_pawn) const {
  return with_fenceblocked(should_avoid_fences(other_pawn));
}

TraverseParms TraverseParms::with_fenceblocked(bool force_fenceblocked) const {
  TraverseParms parms;
  parms.pawn = pawn;
  parms.mode = mode;
  parms.max_danger = max_danger;
  parms.can_bash_doors = can_bash_doors;
  parms.can_bash_fences = can_bash_fences;
  parms.always_use_avoid_grid = always_use_avoid_grid;
  parms.fence_blocked = fence_blocked || force_fenceblocked;
  parms.avoid_persistent_danger = true;
  return parms;
}

void TraverseParms::validate() const {
  if (mode == TraverseMode::ByPawn && pawn == nullptr) {
    throw std::logic_error("Invalid traverse parameters: ByPawn without a pawn");
  }
}

bool TraverseParms::operator==(const TraverseParms& other) const {
  return pawn == other.pawn && mode == other.mode && can_bash_doors == other.can_bash_doors &&
         can_bash_fences == other.can_bash_fences && max_danger == other.max_danger &&
         always_use_avoid_grid == other.always_use_avoid_grid && fence_blocked == other.fence_blocked &&
         avoid_persistent_danger == other.avoid_persistent_danger;
}

}  // namespace rwsim
