#include "rwsim/world/flight.hpp"

#include <stdexcept>

#include "rwsim/core/ticks.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
namespace {

constexpr int kTransitionTicks = 50;

float flight_time(const World& world, const Pawn& pawn) {
  if (!world.stats || !world.defs().max_flight_time) {
    throw std::logic_error("Flight needs a StatSource and the MaxFlightTime stat");
  }
  return world.stats->stat_value(pawn, *world.defs().max_flight_time, true);
}

}  // namespace

bool PawnFlight::can_start(const World& world, const Pawn& pawn) const {
  if (airborne() || cooldown > 0 || (pawn.mutant && pawn.mutant->disable_flying)) return false;
  if (world.map().vacuum() && !race_props(pawn).can_fly_in_vacuum) return false;
  return flight_time(world, pawn) > 0.0f;
}

void PawnFlight::start() {
  phase = Phase::TakingOff;
  ticks = 0;
}

void PawnFlight::force_land() {
  if (phase != Phase::TakingOff && phase != Phase::Flying) return;
  phase = Phase::Landing;
  ticks = kTransitionTicks / 2;
}

void PawnFlight::tick(World& world, Pawn& pawn) {
  switch (phase) {
    case Phase::Grounded:
      if (cooldown > 0) --cooldown;
      return;
    case Phase::TakingOff:
      if (++ticks >= kTransitionTicks) {
        phase = Phase::Flying;
        ticks = -1;
      }
      return;
    case Phase::Flying:
      if (++ticks >= ticks::seconds_to_ticks(flight_time(world, pawn))) {
        phase = Phase::Landing;
        ticks = 0;
      }
      return;
    case Phase::Landing:
      if (++ticks < kTransitionTicks) return;
      phase = Phase::Grounded;
      ticks = 0;
      const StatDef& stat = world.pack().get<StatDef>("FlightCooldown");
      cooldown = ticks::seconds_to_ticks(world.stats->stat_value(pawn, stat, true));
      if (pawn.downed() && !gen_grid::walkable_by(pawn.position, world.map(), &pawn)) kill(world, pawn);
      return;
  }
}

}  // namespace rwsim
