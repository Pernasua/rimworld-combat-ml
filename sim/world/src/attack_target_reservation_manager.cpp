#include "rwsim/world/attack_target_reservation_manager.hpp"

#include <algorithm>
#include <stdexcept>

#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

int max_preferred_reservations(const Map& map, const Thing& target) {
  int count = 0;
  for (Cell cell : gen_adj::cells_adjacent_8way(target)) {
    if (cell.in_bounds(map.size()) && gen_grid::standable(cell, map)) ++count;
  }
  return count;
}

}  // namespace

bool AttackTargetReservationManager::is_reserved_by(const Pawn& claimant, const Thing& target) const {
  return std::ranges::any_of(reservations_, [&claimant, &target](const Reservation& reservation) {
    return reservation.target == &target && reservation.claimant == &claimant;
  });
}

bool AttackTargetReservationManager::can_reserve(const Pawn& claimant, const Thing& target) const {
  if (is_reserved_by(claimant, target)) return true;
  const int reserved = static_cast<int>(std::ranges::count_if(
      reservations_, [&claimant, &target](const Reservation& reservation) {
        return reservation.target == &target && reservation.claimant->faction == claimant.faction;
      }));
  return reserved < max_preferred_reservations(*map_, target);
}

void AttackTargetReservationManager::reserve(Pawn& claimant, int job_load_id, Thing& target) {
  if (!is_attack_target(target)) throw std::logic_error(describe(target) + " is not an IAttackTarget");
  if (!is_reserved_by(claimant, target)) reservations_.push_back({&target, &claimant, job_load_id});
}

void AttackTargetReservationManager::release(Pawn& claimant, int job_load_id, Thing& target) {
  const auto found = std::ranges::find_if(reservations_, [&](const Reservation& reservation) {
    return reservation.target == &target && reservation.claimant == &claimant && reservation.job_load_id == job_load_id;
  });
  if (found != reservations_.end()) reservations_.erase(found);
}

void AttackTargetReservationManager::release_claimed_by(Pawn& claimant, int job_load_id) {
  std::erase_if(reservations_, [&](const Reservation& reservation) {
    return reservation.claimant == &claimant && reservation.job_load_id == job_load_id;
  });
}

void AttackTargetReservationManager::release_all_claimed_by(Pawn& claimant) {
  std::erase_if(reservations_, [&claimant](const Reservation& reservation) { return reservation.claimant == &claimant; });
}

void AttackTargetReservationManager::release_all_for_target(Thing& target) {
  std::erase_if(reservations_, [&target](const Reservation& reservation) { return reservation.target == &target; });
}

const Thing* AttackTargetReservationManager::first_reservation_for(const Pawn& claimant) const {
  const auto found = std::ranges::find_if(reservations_.rbegin(), reservations_.rend(), [&claimant](const Reservation& reservation) {
    return reservation.claimant == &claimant;
  });
  return found == reservations_.rend() ? nullptr : found->target;
}

}  // namespace rwsim
