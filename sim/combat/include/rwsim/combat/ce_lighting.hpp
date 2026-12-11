#pragma once

// CombatExtended.LightingTracker, the map component Combat Extended's aim
// reads light and cover through (state in World::lighting_tracker,
// combat/combat_state.hpp): muzzle flashes that light a shooter's cells for
// 500 ticks, the combat glow of a cell (the game's ground glow and the
// flashes, blended over the eight neighbours), and the highest cover of a
// cell. The ground glow and the cover heights are kept per tick
// (TicksAbs): a cell read once in a tick answers the same for the rest of
// it. Every function here belongs to the Combat Extended ruleset and sizes the
// tracker to the map on first use; the reads fill the caches of a const World
// (LightingTrackerState's grids are mutable).

#include "rwsim/core/types.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat::ce {

// LightingTracker.IsNight: the map's sky glow (SkyManager.CurSkyGlow) below
// 0.5.
bool is_night(const World& world);
// LightingTracker.Notify_ShotsFiredAt: nothing out of bounds or at an
// intensity of 0.001 or less; otherwise the shooter's cell and its eight
// neighbours each add a MuzzleRecord of intensity * weight / 13 (weight 1 at
// the centre, 0.8 cardinal, 0.5 diagonal).
void notify_shots_fired_at(World& world, Cell position, float intensity);
// LightingTracker.GetGlowForCell: 0 out of bounds; the ground glow
// (GlowGrid.GroundGlowAt), raised to three quarters of a recent flash's
// decayed intensity and clamped to [0, 1] while the cell's record is recent.
float glow_for_cell(const World& world, Cell position);
// LightingTracker.CombatGlowAt: the weighted mean of the cell's and its
// neighbours' glow, capped at 0.5 at night (sky glow below 0.5) and 1 by day.
float combat_glow_at(const World& world, Cell position);
// LightingTracker.CombatGlowAtFor: CombatGlowAt(target), at least half the
// source's ground glow when the source is lit above 0.5.
float combat_glow_at_for(const World& world, Cell source, Cell target);
// LightingTracker.HighestCoverAt: the higher top (CE_Utility.GetBoundsFor
// max y) of the cell's first pawn and its cover.
float highest_cover_at(const World& world, Cell position);

}  // namespace rwsim::combat::ce
