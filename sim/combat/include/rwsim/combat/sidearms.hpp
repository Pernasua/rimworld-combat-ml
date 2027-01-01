#pragma once

namespace rwsim {

class World;
struct Pawn;
struct Thing;

namespace combat {

// Simple Sidearms uses the inventory directly for humanlike pawns.
bool uses_sidearms(const World& world, const Pawn& pawn);
void select_sidearm(World& world, Pawn& pawn, Thing& weapon);
void clear_sidearm_selection(Pawn& pawn);

// AttackMelee and the victim of a close combat swing use the same comparison.
bool draw_melee_sidearm(World& world, Pawn& pawn, const Pawn& opponent, bool under_attack);
void check_ranged_sidearms(World& world, Pawn& pawn);
void draw_preferred_sidearm(World& world, Pawn& pawn);
void replace_spent_sidearm(World& world, Pawn& pawn, const Thing& spent);

}  // namespace combat
}  // namespace rwsim
