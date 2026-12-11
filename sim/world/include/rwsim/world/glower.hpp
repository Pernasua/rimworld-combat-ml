#pragma once

// Verse.CompGlower. The sim keeps no CompGlower instance. CompGlower.glowOnInt
// is whether the map's glow grid holds the thing's light
// (GlowGrid::is_lit_glower), which the game keeps equal on every path the sim
// ports, and GlowRadius and GlowColor are the thing's overrides, else the
// def's CompProperties_Glower values (GlowGrid::register_glower reads them as
// it lights). spawn and despawn call glower_update_lit
// where CompGlower.PostSpawnSetup and PostDeSpawn run, Map::finalize_init
// where CompGlower.PostMapInit runs, and set_power_on where the power signals
// reach CompGlower.ReceiveCompSignal.

#include "rwsim/core/color.hpp"

namespace rwsim {

class Map;
struct Thing;

// Whether the thing has a CompGlower (ThingWithComps.GetComp<CompGlower>).
bool has_glower(const Thing& thing);

// Throws std::logic_error when the thing's light reads state the sim does not
// model: the ShouldBeLitNow of Building_Crate (the crate's contents),
// Building_ProximityDetector (triggered), Building_VoidMonolith (the Anomaly
// level's monolithGlows), CompMechGestatorTank (the tank state),
// CompSendSignalOnCountdown (the countdown), CompSendSignalOnMotion (Sent)
// and Comp_AtmosphericHeater (Working). spawn calls it for a glower before it
// changes anything.
void require_supported_glower(const Thing& thing);

// CompGlower.GlowRadius and GlowColor: the thing's overrides
// (Thing::glow_radius_override, glow_color_override), else its def's
// CompProperties_Glower values. Setting GlowRadius only sets the override; the
// grid keeps the light it registered.
float glow_radius(const Thing& glower);
ColorInt glow_color(const Thing& glower);
// The GlowColor setter (CompGlower.SetGlowColorInternal): a light that should
// be lit leaves the grid, takes the colour and comes back with the radius it
// has now.
void set_glow_color(Thing& glower, ColorInt color);

// CompGlower.Glows: whether the thing's light is lit.
bool glows(const Thing& glower);

// CompGlower.UpdateLit on the map the glower is on, or the one it has just
// left (CompGlower.PostDeSpawn): lights the glower when ShouldBeLitNow holds
// and it is dark, and puts it out in the reverse case. It also stands for
// CompGlower.RefreshGlower (PostSpawnSetup, PostMapInit), which does the same
// while glowOnInt follows the grid. Throws std::logic_error for a thing
// without a CompGlower.
void glower_update_lit(Map& map, const Thing& glower);

}  // namespace rwsim
