#pragma once

// RimWorld.CompDisruptorFlare, the burning disruptor flare a bioferrite flare
// round leaves (Combat Extended's Bullet_FlareBioferrite spawns
// CE_DisruptorFlareSmall; Anomaly's own flare pack stays deferred). Its
// CompDestroyAfterDelay burns it out (world/destroy_after_delay.hpp) and its
// CompGlower lights the ground (world/glower.hpp).

#include "rwsim/world/world.hpp"

namespace rwsim::combat {

// CompDisruptorFlare.PostSpawnSetup on a disruptor flare just spawned: the
// light's radius becomes the comp's radius plus 2 (set before CompGlower lit
// it in the game; here the light is lit again with it), and each spawned pawn
// within the radius that the flare's cell sees (GenSight.LineOfSightToThing),
// in AllPawnsSpawned's order, is stunned psychically unless already flashed
// (StunFor(RoundToInt(120 * PsychicSensitivity)) when the sensitivity is
// above 0) and takes the DisruptorFlash hediff. A revenant's escape is
// Anomaly's, outside a fight.
void disruptor_flare_post_spawn_setup(World& world, Thing& flare);

// CompDisruptorFlare.CompTick: the attached effecters are drawing; from
// WarnTick, 900 ticks before CompDestroyAfterDelay's destruction, the light
// fades each tick by WarnAlpha (InverseLerp of the tick over those 900):
// GlowRadius lerps from the comp's radius plus 2 toward 0.1, the colour's
// alpha toward 0, and the colour is set again, which lights it anew.
void disruptor_flare_comp_tick(World& world, Thing& flare);

}  // namespace rwsim::combat
