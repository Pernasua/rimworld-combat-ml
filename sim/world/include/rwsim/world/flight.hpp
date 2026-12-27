#pragma once

#include <cstdint>

namespace rwsim {

class World;
struct Pawn;

// RimWorld.Pawn_FlightTracker. This is ordinary pawn movement, separate
// from a jump pack's PawnFlyer, which carries the pawn off the map.
struct PawnFlight {
  enum class Phase : std::uint8_t { Grounded, TakingOff, Flying, Landing };

  Phase phase = Phase::Grounded;
  int ticks = 0;
  int cooldown = 0;

  bool airborne() const { return phase != Phase::Grounded; }
  bool can_start(const World& world, const Pawn& pawn) const;
  void start();
  void force_land();
  void tick(World& world, Pawn& pawn);
};

}  // namespace rwsim
