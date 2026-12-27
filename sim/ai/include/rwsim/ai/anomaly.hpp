#pragma once

namespace rwsim {

class World;
struct Pawn;

// JobGiver_NociosphereSkip constrains destinations more tightly than the verb.
inline constexpr float kNociosphereSkipRadius = 19.9f;

void entity_tick(World& world, Pawn& pawn);
void sightstealer_used_verb(World& world, Pawn& pawn);
void release_revenant_victims(World& world, Pawn& pawn);

}  // namespace rwsim
