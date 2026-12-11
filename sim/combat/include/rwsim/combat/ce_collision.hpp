#pragma once

// Combat Extended's collision geometry (CombatExtended.CollisionVertical and
// the physics region of CE_Utility): every thing's vertical extent in
// vertical cells (WallCollisionHeight 2 is a wall's height, 1.75 meters a
// cell), the bounds a CE shot is tested against, a pawn's body factors and
// crouching. Thing.DrawPos is the sim's draw position (combat/projectile.hpp:
// docs/ARCHITECTURE.md, Combat approximations).

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/core/unity_bounds.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat::ce {

// CollisionVertical's constants.
inline constexpr float kThickRoofThicknessMultiplier = 2.0f;
inline constexpr float kNaturalRoofThicknessMultiplier = 2.0f;
inline constexpr float kWallCollisionHeight = 2.0f;
inline constexpr float kBodyRegionBottomHeight = 0.45f;
inline constexpr float kBodyRegionMiddleHeight = 0.85f;
// CE_Utility.GravityConst (meters per second squared), MetersPerCellWidth
// and MetersPerCellHeight.
inline constexpr float kGravityConst = 9.8f;
inline constexpr float kMetersPerCellWidth = 5.0f;
inline constexpr float kMetersPerCellHeight = 1.75f;

// CombatExtended.CollisionVertical: a thing's height range and the height it
// shoots from.
struct CollisionVertical {
  FloatRange height_range;
  float shot_height = 0.0f;

  float min() const { return height_range.min; }
  float max() const { return height_range.max; }
  float bottom_height() const { return max() * kBodyRegionBottomHeight; }
  float middle_height() const { return max() * kBodyRegionMiddleHeight; }
  // CollisionVertical.GetCollisionBodyHeight: Bottom below BottomHeight,
  // Middle below MiddleHeight, else Top.
  BodyPartHeight collision_body_height(float projectile_height) const;
};

// CollisionVertical's constructor (CalculateHeightRange): nothing for null; an
// open door none; a building with Fillage Full 0 to WallCollisionHeight,
// another its fillPercent; a ProjectileCE its height; a pawn its body factor's
// height (flying pawns 1 higher: Pawn_FlightTracker is not modelled, so none
// flies), crouched down to just above its highest partial cover of the eight
// cells around it (CE_Utility.IsCrouching); any other thing its fillPercent;
// standing on the cover of its own cell (a sandbag's top); a plant its
// visual size at the growth the sim's plants keep, 0.15 (BoundsInjector.ForPlant
// measures the texture, which the sim takes as the full height).
CollisionVertical collision_vertical(const World& world, const Thing* thing);
// The pawn's CollisionVertical as if it stood on the cell of the map, crouching
// or not (collision_vertical of a pawn reads its own cell, map and crouch):
// what an observer asks of a pawn at a cell it may move to. Without a map the
// pawn stands on nothing.
CollisionVertical pawn_collision_vertical(const World& world, const Pawn& pawn, const Map* map, Cell cell,
                                          bool crouching);

// The highest partial cover around a cell that a crouch rises to
// (CollisionVertical.CalculateHeightRange for a crouching pawn): over the
// eight cells around it on the map, the top of each cover (Fillage Partial,
// not a plant) CollisionVertical gives; 0 without one. A crouching pawn on
// the cell lowers to the higher of this and BottomHeight of its body.
float highest_partial_cover_around(const World& world, const Map& map, Cell cell);

// CE_Utility.IsCrouching: a humanlike pawn, not downed, whose current job's
// def carries a JobDefExtensionCE with isCrouchJob (Wait_Combat,
// AttackStatic, UseVerbOnThing, ManTurret, FleeAndCower, ... in the pack);
// defined with Combat Extended's armor (ce_armor.cpp). A cleared current job
// (Job.Clear) raises the game's NullReferenceException (GameNullReference),
// except to an observer (World::observer_reads).
bool is_crouching(const World& world, const Pawn& pawn);
// IsCrouching as an observer reads it (the env's observation and replay,
// wherever they read): a pawn whose job was cleared is not crouching.
bool observed_crouching(const Pawn& pawn);
// CE_Utility.IsPlant: ThingCategory.Plant.
bool is_plant(const Thing& thing);

// CE_Utility.GetCollisionBodyFactors: width and height factors from
// BoundsInjector.ForPawn ((0.5, 1) for a humanlike with
// Settings.variedHumanHeight off) scaled by the race's
// RacePropertiesExtensionCE, or its override factors; a pawn not standing, or
// downed, takes its BodyShapeDef's laying proportions, and a downed one its
// heightLaying again. A pawn that is not humanlike takes its body size both
// ways: BoundsInjector.ForPawn measures its body texture, which the sim does
// not have, and keeps the body size as its old rule.
Vector2 collision_body_factors(const World& world, const Pawn& pawn);
// CE_Utility.GetCollisionWidth: a pawn's width factor, 1 for anything else.
float collision_width(const World& world, const Thing& thing);
// CE_Utility.GetBoundsFor(Thing): centred on the draw position at the middle
// of the CollisionVertical range, a building's rotated size wide and long,
// anything else its collision width square; empty bounds for null.
Bounds bounds_for(const World& world, const Thing* thing);
// CE_Utility.GetBoundsFor(IntVec3, RoofDef): the slab above WallCollisionHeight
// a roof is (2, doubled for a natural roof and again for a thick one, less
// the wall height, at least 0.1); empty bounds for null.
Bounds bounds_for_roof(Cell cell, const RoofDef* roof);

}  // namespace rwsim::combat::ce
