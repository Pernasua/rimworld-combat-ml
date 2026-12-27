#pragma once

namespace rwsim {

struct AiContext;
struct CompProperties_SpawnPawnOnDestroyed;
struct Thing;
class World;

// CompSpawnLarva.PostDestroy, after an egg sac is killed.
void hatch_larva(World& world, AiContext& ctx, const Thing& sac, const CompProperties_SpawnPawnOnDestroyed& props);

}  // namespace rwsim
