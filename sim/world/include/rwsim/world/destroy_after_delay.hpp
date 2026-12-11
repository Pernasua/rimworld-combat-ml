#pragma once

// RimWorld.CompDestroyAfterDelay: a thing that destroys itself a fixed number
// of ticks after it spawned (the burnout low-shield, the skipshield). Spawning
// records the tick (PostSpawnSetup, in world's spawn); the comp's CompTick runs
// from combat's comps_tick, in the def's comp order.

namespace rwsim {

class World;
struct Thing;

// CompDestroyAfterDelay.TicksLeft: spawnTick + delayTicks - TicksGame. Throws
// std::logic_error for a thing without the comp.
int destroy_after_delay_ticks_left(const World& world, const Thing& thing);

// CompDestroyAfterDelay.CompTick: once no ticks are left, a thing not yet
// destroyed is destroyed with the comp's destroyMode.
void destroy_after_delay_comp_tick(World& world, Thing& thing);

}  // namespace rwsim
