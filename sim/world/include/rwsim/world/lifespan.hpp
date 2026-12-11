#pragma once

// Verse.CompLifespan: a thing killed once it has lived lifespanTicks, such as
// the raised rocks Wallraise spawns (10,000 ticks) and the glow pod. The age
// is Thing::lifespan_age, which starts at -1 when the thing is made; a thing
// on the Rare tick list ages by 250 on each of its rare ticks, one on the
// Normal list by 1 each tick.

namespace rwsim {

class World;
struct Thing;

// The ticks left before the comp expires the thing: lifespanTicks - age (the
// inspect string's count). Throws std::logic_error for a thing without the
// comp.
int lifespan_ticks_left(const Thing& thing);

// CompLifespan.CompTick and CompTickRare: the age grows by 1 or by 250, and
// at lifespanTicks or more the comp expires the thing (Expire: a spawned
// thing is killed, DestroyMode.KillFinalize; its expire effecter is
// drawing).
void lifespan_comp_tick(World& world, Thing& thing);
void lifespan_comp_tick_rare(World& world, Thing& thing);

}  // namespace rwsim
