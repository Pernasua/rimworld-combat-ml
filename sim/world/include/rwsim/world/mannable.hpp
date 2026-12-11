#pragma once

// RimWorld.CompMannable: a building that works only while a pawn mans it (the
// mortar). The state is Building::mannable (thing.hpp); every function here
// throws std::logic_error for a building without the comp.

namespace rwsim {

class World;
struct Building;
struct Pawn;

// CompMannable.ManForATick. The ai area calls it from its
// JobDriver_ManTurret port (JobDriver_ManTurret.cs:193) on each tick the pawn
// mans the building. The C# method also sets pawn.mindState.lastMannedThing;
// Pawn_MindState is ai state, so the ai area sets that field in the same step
// (MannableUtility.MannedThing reads it back through manning_pawn).
void man_for_a_tick(World& world, Building& building, const Pawn& pawn);

// CompMannable.MannedNow: manned on this tick or the one before by a pawn that
// is still spawned.
bool manned_now(const World& world, const Building& building);

// CompMannable.ManningPawn: the pawn while manned_now, otherwise null.
const Pawn* manning_pawn(const World& world, const Building& building);

}  // namespace rwsim
