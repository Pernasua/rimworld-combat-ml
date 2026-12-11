#pragma once

// Verse.AI.AttackTargetReservationManager: preferred faction capacity for an
// attack target, based on its standable adjacent cells. A reservation names
// the job it was made for by Job.loadID (the ai area's jobs).

#include <vector>

namespace rwsim {

class Map;
struct Pawn;
struct Thing;

class AttackTargetReservationManager {
 public:
  explicit AttackTargetReservationManager(const Map& map) : map_(&map) {}

  bool can_reserve(const Pawn& claimant, const Thing& target) const;
  bool is_reserved_by(const Pawn& claimant, const Thing& target) const;
  void reserve(Pawn& claimant, int job_load_id, Thing& target);
  void release(Pawn& claimant, int job_load_id, Thing& target);
  // AttackTargetReservationManager.ReleaseClaimedBy(claimant, job).
  void release_claimed_by(Pawn& claimant, int job_load_id);
  void release_all_claimed_by(Pawn& claimant);
  void release_all_for_target(Thing& target);
  const Thing* first_reservation_for(const Pawn& claimant) const;

 private:
  struct Reservation {
    Thing* target;
    Pawn* claimant;
    int job_load_id;
  };

  const Map* map_;
  std::vector<Reservation> reservations_;
};

}  // namespace rwsim
