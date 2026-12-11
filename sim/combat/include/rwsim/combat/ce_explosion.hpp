#pragma once

// Combat Extended's explosions (CE 1.6.7.4.0): GenExplosionCE.DoExplosion and
// CombatExtended.ExplosionCE (the cells its height reaches, the merge of
// explosions close in time and place, the damage and armor penetration by
// the falloff curve that Harmony_ExplosionCE puts in Explosion's place),
// CompExplosiveCE.Explode, CompFragments.Throw with its FragRoutine
// coroutine, and Harmony_CompExplosive_Detonate_Transpiler's replacement of
// CompExplosive's explosion. An ExplosionCE is a Verse.Explosion
// (world/thing.hpp) whose ExplosionState carries its ExplosionCeState; each
// of its cells is affected by Explosion.AffectCell as a vanilla explosion's
// (combat/explosion.hpp), which dispatches here for the damage and
// penetration at a cell.

#include <optional>
#include <vector>

#include "rwsim/combat/explosion.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
class SimpleCurve;
struct CompProperties_Fragments;
}  // namespace rwsim

namespace rwsim::combat::ce {

// The arguments GenExplosionCE.DoExplosion adds to GenExplosion.DoExplosion's.
// propagation_speed keeps its default 1 here: GenExplosionCE's callers pass
// none (DamageDef.expolosionPropagationSpeed is the vanilla callers').
struct CeExplosionParams : ExplosionParams {
  float height = 0.0f;
  // Below or at 0: 1; else clamped to 0.1 (as if a thousandth of the shell
  // went off) to 10 (a thousand shells).
  float scale_factor = 1.0f;
  bool destroy_afterwards = false;
  Thing* explosion_parent_to_destroy = nullptr;
  const SimpleCurve* falloff_curve = nullptr;
};

// GenExplosionCE.DoExplosion: the damage def's defaults for a negative
// amount (an amount still below 0 becomes 1), the amount rounded, the radius
// and the penetration times the scale factor, an ExplosionCE spawned at the
// centre with the arguments (the cells the blast must see from for a flight
// direction, GenExplosion.CalculateNeededLOSToCells), then
// ExplosionCE.StartExplosionCE (which may merge it), then the parent killed
// when asked and not yet destroyed. A centre off the map (ProjectileCE.
// CheckIntercept can put a projectile there) fails the spawn, which the game
// logs before the next field set raises its NullReferenceException: the
// sim makes the ExplosionCE and throws GameNullReference. Throws
// std::logic_error for a damage worker whose explosion rules are not ported.
Explosion& do_explosion(World& world, const CeExplosionParams& params);

// ExplosionCE.ExplosionCellsToHit: the radial cells within the radius; from
// at or above wall height, those open to the sky or, outside a roof, in the
// centre's sight; below it those the centre sees (first cell skipped) and,
// with a flight direction, one of the two cells the blast must see from
// sees. The adjacent walls CE means to add are never added: its list adds a
// wall only when it already holds it.
std::vector<Cell> explosion_cells_to_hit(const World& world, const Explosion& explosion);

// ExplosionCE.FalloffCurve: the explosion's own curve, else its projectile's
// explosionFalloffCurve, else ExplosionCE.defaultCurve (the pack's
// GameSetupStep_ExplosionCurve); kept once read.
const SimpleCurve& falloff_curve(const World& world, Explosion& explosion);

// ExplosionCE.GetDamageAmountAtCE and GetArmorPenetrationAtCE: without falloff
// the amount and the larger of 0.3 per point of damage and the penetration;
// with it both times the falloff curve at the cell's distance (times
// Settings.explosionFalloffFactor, 1) and Settings.explosionPenMultiplier
// (1), the amount RoundRandom'd and at least 1 (one draw).
int damage_amount_at(const Explosion& explosion, Cell cell, Rand& rand);
float armor_penetration_at(const Explosion& explosion, Cell cell);

// ExplosionCE.Tick: unless merged away, affects from the back of its cells
// every cell whose affect tick has come (Explosion.AffectCell); a merged
// explosion or one with no cell left ends and is destroyed. Its draws use
// the explosion's kExplosion stream.
void explosion_tick(World& world, Explosion& explosion);

// CompExplosiveCE.Explode of the thing's comp at the exact position: each of
// its CompFragments throws, then (a radius above 0) GenExplosionCE.DoExplosion
// at the cell with the comp's damage (RoundRandom of damageAmountBase on the
// stream), its penetration (0.4 per point), the thing's def as the
// projectile, the height of the position and the scale. Nothing for a
// position off the map.
void explode(World& world, Thing& thing, Thing* instigator, Vector3 pos, Rand& rand, float scale_factor = 1.0f,
             std::optional<float> direction = std::nullopt, std::vector<Thing*> ignored_things = {});

// CompFragments.Throw of one comp of the thing: nothing without fragments or
// for a position off the map; from a ProjectileCE the height of its exact
// position (the elevation range's floor lowered to -30 times the height
// above 0.1 for the default range) and the horizontal range turned by its
// shot rotation; from any other thing the ground and the comp's ranges. Each
// kind of fragment starts a FragRoutine (FragmentRoutine): its first batch
// now, the rest at the ends of the next frames (fragment_routines_frame_end).
void throw_fragments(World& world, Thing& thing, const CompProperties_Fragments& props, Vector3 pos,
                     Thing* instigator);

// The end of a frame for the FragRoutine coroutines waiting at a
// WaitForEndOfFrame (one frame per tick: game calls it after Map.MapUpdate):
// each throws its next batch, in the order they wait; a routine with
// nothing left ends.
void fragment_routines_frame_end(World& world);

// Harmony_CompExplosive_Detonate_Transpiler: CompExplosive.Detonate's
// explosion, under the Combat Extended ruleset, is GenExplosionCE.DoExplosion
// with the same arguments, height 0, the scale stackCount^0.333, the parent
// to destroy when its detonation destroyed it, then the parent's first
// CompFragments throws from the corner of its held cell.
void detonate_explosion(World& world, Thing& thing, const ExplosionParams& params, bool destroyed_through_detonation);

}  // namespace rwsim::combat::ce
