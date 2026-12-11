#pragma once

// Verse.PawnDestinationReservationManager: a pawn's currently claimed move
// destination, kept by map and faction so friendly pawns do not select the
// same cell.

#include <vector>

#include "rwsim/core/types.hpp"

namespace rwsim {

class Map;
struct Pawn;

class PawnDestinationReservationManager {
 public:
  explicit PawnDestinationReservationManager(const Map& map) : map_(&map) {}

  bool is_reserved(Cell cell) const;
  const Pawn* reserver_of(Cell cell) const;
  bool can_reserve(Cell cell, const Pawn& searcher, bool drafted_only = false) const;
  void reserve(Pawn& pawn, Cell cell);
  void release_all(Pawn& pawn);

 private:
  struct Reservation {
    Cell cell;
    Pawn* pawn;
  };

  const Map* map_;
  std::vector<Reservation> reservations_;
};

}  // namespace rwsim
