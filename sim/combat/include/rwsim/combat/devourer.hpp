#pragma once

namespace rwsim {
class World;
struct Pawn;

namespace combat {

// CompAbilityEffect_ConsumeLeap.OnJumpCompleted uses the original pawn, even if it moved during flight.
void consume_on_landing(World& world, Pawn& devourer, Pawn* victim);
void digestion_tick(World& world, Pawn& devourer);
// CompDevourer.DigestJobFinished, Notify_Downed and Notify_Killed. A rescue always interrupts digestion.
void finish_digestion(World& world, Pawn& devourer, bool rescued = false);
bool is_being_digested(const World& world, const Pawn& pawn);

}  // namespace combat
}  // namespace rwsim
