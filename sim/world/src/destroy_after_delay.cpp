#include "rwsim/world/destroy_after_delay.hpp"

#include <stdexcept>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

const CompProperties_DestroyAfterDelay& props_of(const Thing& thing) {
  const auto* props = thing.def->comp_properties<CompProperties_DestroyAfterDelay>();
  if (props == nullptr || !thing.destroy_after_delay_spawn_tick.has_value()) {
    throw std::logic_error(describe(thing) + " has no CompDestroyAfterDelay");
  }
  return *props;
}

}  // namespace

int destroy_after_delay_ticks_left(const World& world, const Thing& thing) {
  return *thing.destroy_after_delay_spawn_tick + props_of(thing).delay_ticks - world.tick();
}

void destroy_after_delay_comp_tick(World& world, Thing& thing) {
  const CompProperties_DestroyAfterDelay& props = props_of(thing);
  if (destroy_after_delay_ticks_left(world, thing) <= 0 && !thing.destroyed) destroy(world, thing, props.destroy_mode);
}

}  // namespace rwsim
