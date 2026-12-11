#include "rwsim/world/lifespan.hpp"

#include <stdexcept>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim {

namespace {

const CompProperties_Lifespan& props_of(const Thing& thing) {
  const auto* props = thing.def->comp_properties<CompProperties_Lifespan>();
  if (props == nullptr || !thing.lifespan_age.has_value()) throw std::logic_error(describe(thing) + " has no CompLifespan");
  return *props;
}

// CompLifespan.Expire.
void expire(World& world, Thing& thing, const CompProperties_Lifespan& props) {
  if (!thing.spawned) return;
  // No vanilla def with the comp names a plant to leave; plants are outside a
  // fight.
  if (props.plant_def_to_spawn != nullptr) {
    throw std::logic_error(describe(thing) + " would leave a plant on expiry (CompLifespan.plantDefToSpawn)");
  }
  destroy(world, thing, DestroyMode::KillFinalize);
}

void age_by(World& world, Thing& thing, int ticks) {
  const CompProperties_Lifespan& props = props_of(thing);
  *thing.lifespan_age += ticks;
  if (*thing.lifespan_age >= props.lifespan_ticks) expire(world, thing, props);
}

}  // namespace

int lifespan_ticks_left(const Thing& thing) { return props_of(thing).lifespan_ticks - *thing.lifespan_age; }

void lifespan_comp_tick(World& world, Thing& thing) { age_by(world, thing, 1); }

void lifespan_comp_tick_rare(World& world, Thing& thing) { age_by(world, thing, 250); }

}  // namespace rwsim
