#include "rwsim/world/mannable.hpp"

#include <stdexcept>

#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

void require_mannable(const Building& building) {
  if (!building.mannable.has_value()) throw std::logic_error(describe(building) + " has no CompMannable");
}

}  // namespace

void man_for_a_tick(World& world, Building& building, const Pawn& pawn) {
  require_mannable(building);
  building.mannable->last_man_tick = world.tick();
  building.mannable->last_man_pawn = pawn.id;
}

bool manned_now(const World& world, const Building& building) {
  require_mannable(building);
  const MannableState& state = *building.mannable;
  if (world.tick() - state.last_man_tick > 1 || state.last_man_pawn == kNoThing) return false;
  return world.find(state.last_man_pawn)->spawned;
}

const Pawn* manning_pawn(const World& world, const Building& building) {
  if (!manned_now(world, building)) return nullptr;
  return as_pawn(*world.find(building.mannable->last_man_pawn));
}

}  // namespace rwsim
