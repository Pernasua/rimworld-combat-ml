#include "rwsim/world/pawn_destination_reservation_manager.hpp"

#include <algorithm>

#include "rwsim/world/faction.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

bool PawnDestinationReservationManager::is_reserved(Cell cell) const {
  return std::ranges::any_of(reservations_, [cell](const Reservation& reservation) { return reservation.cell == cell; });
}

const Pawn* PawnDestinationReservationManager::reserver_of(Cell cell) const {
  const auto found = std::ranges::find_if(reservations_, [cell](const Reservation& reservation) {
    return reservation.cell == cell;
  });
  return found == reservations_.end() ? nullptr : found->pawn;
}

bool PawnDestinationReservationManager::can_reserve(Cell cell, const Pawn& searcher, bool drafted_only) const {
  if (searcher.faction == kNoFaction) return true;
  const World& world = map_->world();
  const Faction* searcher_faction = world.find_faction(searcher.faction);
  if (searcher_faction == nullptr) return true;
  for (const Reservation& reservation : reservations_) {
    if (reservation.cell != cell || reservation.pawn == &searcher ||
        (drafted_only && !reservation.pawn->drafted)) {
      continue;
    }
    const Faction* reserver_faction = world.find_faction(reservation.pawn->faction);
    if (reserver_faction == nullptr) continue;
    if (is_player(*searcher_faction)) {
      if (reserver_faction == searcher_faction) return false;
    } else if (!hostile_to(searcher_faction, reserver_faction)) {
      return false;
    }
  }
  return true;
}

void PawnDestinationReservationManager::reserve(Pawn& pawn, Cell cell) {
  release_all(pawn);
  if (pawn.faction != kNoFaction) reservations_.push_back({cell, &pawn});
}

void PawnDestinationReservationManager::release_all(Pawn& pawn) {
  std::erase_if(reservations_, [&pawn](const Reservation& reservation) { return reservation.pawn == &pawn; });
}

}  // namespace rwsim
