#pragma once

namespace rwsim {
class World;
struct Building;
struct Pawn;

// CompMannable.CompFloatMenuOptions and the man/reload jobs' reservation of
// the emplacement. Reach can be checked separately while a job is running.
bool can_crew_turret(const World& world, const Pawn& pawn, const Building& turret);
bool can_man_turret(const World& world, const Pawn& pawn, Building& turret);
bool turret_has_supply(World& world, Pawn& pawn, Building& turret);

}  // namespace rwsim
