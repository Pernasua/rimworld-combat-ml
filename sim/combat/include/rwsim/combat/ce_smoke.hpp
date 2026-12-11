#pragma once

// Combat Extended's black smoke (CE 1.6.7.4.0) under its ruleset:
// CombatExtended.Smoke, the Gas thing (Gas_BlackSmoke) a fire on a roofed cell
// feeds (Harmony_Fire_Tick), with RimWorld.Gas's expiry; BlackSmokeTracker's
// spread of its density to the cardinal neighbours; its dissipation, the
// danger it marks for CE's AI (DangerTracker.Notify_SmokeAt) and the
// SmokeInhalation it gives the pawns standing in it (Harmony_GasUtility's
// PawnGasEffectsTickInterval postfix). Its state is the thing's SmokeState
// (combat/combat_state.hpp); Settings.smokeEffects is on by default.

#include "rwsim/core/types.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat::ce {

// Smoke.UpdateRateTicks: a smoke's TickInterval runs every 15 ticks.
inline constexpr int kSmokeUpdateRateTicks = 15;
// Smoke.UpdateIntervalTicks and MaxDensity.
inline constexpr int kSmokeUpdateIntervalTicks = 60;
inline constexpr float kSmokeMaxDensity = 12800.0f;

// The thing's smoke state; throws std::logic_error for a thing that is no
// CombatExtended.Smoke.
SmokeState& smoke_state(Thing& smoke);
const SmokeState& smoke_state(const Thing& smoke);

// GridsUtility.GetGas: the first Gas thing of the cell's things (the sim's
// only Gas things are Combat Extended's smoke), or null.
Thing* smoke_at(const World& world, Cell cell);

// GenSpawn.Spawn of Gas_BlackSmoke on the cell: RimWorld.Gas.SpawnSetup
// destroys the gas already there and draws its expiry
// (expireSeconds.RandomInRange in ticks from now) and its graphic rotation
// speed on the new smoke's kCeSmoke stream; Smoke.SpawnSetup registers it
// with the BlackSmokeTracker (the map's lister keeps the smoke things in the
// tracker's order).
Thing& spawn_smoke(World& world, Cell cell);

// Smoke.UpdateDensityBy: the density moved by the difference, clamped to 0
// and MaxDensity.
void update_density_by(Thing& smoke, float diff);

// Harmony_Fire_Tick.Postfix: every 60 hash ticks a spawned fire on a roofed
// cell adds 1800 to the smoke there, or spawns Gas_BlackSmoke with it.
void fire_tick_postfix(World& world, Fire& fire);

// Smoke.TickInterval: above 30 a smoke's expiry moves on by the delta and its
// density dissipates by max(0.001, density * 0.00001) a tick (above 300 the
// ash filth's chance is drawn; FilthMaker makes no ash in the sim), every 120
// hash ticks it marks the DangerTracker, then RimWorld.Gas.TickInterval
// destroys it once its expiry tick came.
void smoke_tick_interval(World& world, Thing& smoke, int delta);

// BlackSmokeTracker.MapComponentTick: each smoke's ParallelTick (on its 60
// hash ticks: a smoke on a cell it cannot be in expires, one under the open
// sky loses 60, then it plans its transfers to the cardinal neighbours in
// random order, half of the difference to a smoke there or half its density
// to an empty cell), then each one's DoSpreadToAdjacentCells (the planned
// transfers, spawning the smoke an empty cell needs). Game runs it with the
// map components under the Combat Extended ruleset.
void black_smoke_tracker_tick(World& world);

// Harmony_GasUtility's PawnGasEffectsTickInterval postfix: every 60 hash
// ticks a spawned pawn standing in smoke breathes it (Smoke.ApplyHediffs):
// SmokeInhalation rises toward (density / 10000)^1.25 times SmokeSensitivity
// over Breathing (at most 1.5), at a rate slowed for a downed or sleeping
// pawn.
void pawn_smoke_effects_tick_interval(World& world, Pawn& pawn, int delta);

}  // namespace rwsim::combat::ce
