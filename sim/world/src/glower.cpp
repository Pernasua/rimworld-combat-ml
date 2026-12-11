#include "rwsim/world/glower.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/refuelable.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim {

namespace {

// The comps whose state the light reads (IThingGlower.ShouldBeLitNow), none of
// them modelled.
constexpr std::string_view kUnsupportedComps[] = {
    "CompMechGestatorTank",
    "CompSendSignalOnCountdown",
    "CompSendSignalOnMotion",
    "Comp_AtmosphericHeater",
};

void require_glower(const Thing& thing) {
  if (!has_glower(thing)) throw std::logic_error(describe(thing) + " has no CompGlower");
}

// CompGlower.ShouldBeLitNow: spawned, wanting to be on, and lit by the thing's
// own IThingGlower.ShouldBeLitNow and by that of each IThingGlower comp. None
// of those has a side effect, so their order does not matter.
bool should_be_lit_now(const Thing& glower) {
  if (!glower.spawned || !wants_to_be_on(glower)) return false;
  // Of the IThingGlower classes only Fire spawns (require_supported_glower), and
  // Fire.ShouldBeLitNow is true.
  if (const Building* building = as_building(glower)) {
    // CompPowerTrader.ShouldBeLitNow and CompRefuelable.ShouldBeLitNow.
    if (building->power_on.has_value() && !*building->power_on) return false;
    if (building->fuel.has_value() && !has_fuel(*building)) return false;
  }
  // CompRitualSignalSender.ShouldBeLitNow: only a ritual target, and rituals
  // are out of scope. CompLoudspeaker.ShouldBeLitNow (Active) is false whenever
  // wants_to_be_on is, and CompHackable.ShouldBeLitNow is true while the thing
  // is not hacked, which it never is in the sim.
  return !has_comp_class(*glower.def, "CompRitualSignalSender");
}

}  // namespace

bool has_glower(const Thing& thing) {
  return is_a(thing, "ThingWithComps") && has_comp_class(*thing.def, "CompGlower");
}

void require_supported_glower(const Thing& thing) {
  auto reject = [&](std::string_view needs) {
    throw std::logic_error("The light of " + describe(thing) + " needs " + std::string(needs) +
                           ", which the sim does not model");
  };
  if (implements(thing, ThingInterface::kThingGlower) && !is_a(thing, "Fire")) {
    reject(thing.def->thing_class + ".ShouldBeLitNow");
  }
  for (std::string_view comp_class : kUnsupportedComps) {
    if (has_comp_class(*thing.def, comp_class)) reject(comp_class);
  }
}

bool glows(const Thing& glower) {
  require_glower(glower);
  return glower.spawned && glower.map->glow_grid().is_lit_glower(glower);
}

float glow_radius(const Thing& glower) {
  require_glower(glower);
  return glower.glow_radius_override.value_or(glower.def->comp_properties<CompProperties_Glower>()->glow_radius);
}

ColorInt glow_color(const Thing& glower) {
  require_glower(glower);
  return glower.glow_color_override.value_or(glower.def->comp_properties<CompProperties_Glower>()->glow_color);
}

void set_glow_color(Thing& glower, ColorInt color) {
  require_glower(glower);
  // CompGlower.SetGlowColorInternal: out of the grid while lit, the colour
  // set, back in with the radius it has now.
  if (should_be_lit_now(glower)) glower.map->glow_grid().deregister_glower(glower);
  glower.glow_color_override = color;
  if (should_be_lit_now(glower)) glower.map->glow_grid().register_glower(glower);
}

void glower_update_lit(Map& map, const Thing& glower) {
  require_glower(glower);
  GlowGrid& grid = map.glow_grid();
  const bool lit = should_be_lit_now(glower);
  if (lit == grid.is_lit_glower(glower)) return;
  if (lit) {
    grid.register_glower(glower);
  } else {
    grid.deregister_glower(glower);
  }
}

}  // namespace rwsim
