#pragma once

// Verse.GenPlace and Verse.GenDrop.TryDropSpawn: placing a thing on the map at
// a cell or near it, merging an item into a stack that can take it. GenPlace
// draws no random number in the modes ported here.

#include <cstdint>
#include <functional>

#include "rwsim/core/types.hpp"

namespace rwsim {

class World;
struct Thing;

// Verse.ThingPlaceMode's Direct and Near. Radius (TryFindPlaceSpotInRadius
// over CellFinder.TryRandomClosewalkCellNear) has no caller in a fight.
enum class ThingPlaceMode : std::uint8_t { Direct, Near };

// GenPlace's placedAction (Action<Thing, int>): the thing a placement put on
// the map or merged into, and the count it took.
using PlacedAction = std::function<void(Thing&, int)>;

// GenPlace.TryPlaceThing on the world's map at the def's defaultPlacingRot.
// The extra validator, when given, makes every cell it refuses Unusable for
// Near (GenSpawn.Spawn's move-aside keeps the moved item off the new thing's
// cells); Direct does not read it. The placed action, when given, runs on the
// stack each merge went into with the count it took, and on each piece
// spawned with its count (Pawn_InventoryTracker.DropAllNearPawn forbids what
// it drops this way). last_resulting_thing, when given, receives the last
// stack merged into or piece spawned (null when nothing was placed). Filth is
// always placed Direct. Direct is GenPlace.TryPlaceDirect at the
// cell: an item merges into the cell's stacks that can take it, the largest
// first (its things sorted by stack count with .NET's unstable sort), then
// what is left spawns there as stacks of at most the stack limit, while the
// cell's item room (GridsUtility.GetMaxItemsAllowedInCell less its items)
// lasts; a thing that is no item, or one with a stack limit of 1, spawns
// regardless. Near repeats TryFindPlaceSpotNear and TryPlaceDirect while the
// stack keeps shrinking: the spot is the best by PlaceSpotQualityAt (Unusable,
// Awful, Bad, Okay, Perfect) of the first 9 cells of GenRadial.RadialPattern
// around the centre, then of the cells within radius 3, then within 12.9,
// each pass stopping at a Perfect cell and keeping the earlier of equals; the
// first two passes take an Okay spot, the last any usable one. Returns
// whether the whole thing was placed (spawned, or merged into stacks, which
// destroys it); false leaves it where it was, as the game does when no spot
// is usable. A building, or a def with interaction cells, throws
// std::logic_error: no fight places one, and the game ranks those spots with
// construction rules the sim does not port (GenConstruct.CanBuildOnTerrain,
// InteractionCellStandable). A candidate cell whose edifice is a haul
// destination that does not accept the thing is Unusable
// (IHaulDestination.Accepts): a shelf (Building_Storage) by its def's storage
// settings, an outfit stand by its settings and what it holds
// (Building_OutfitStand's Accepts, outfit_stand.hpp); a bookcase or grave
// throws, their rules not modelled. The game's error when a Near placement makes no progress throws
// std::logic_error.
bool try_place_thing(World& world, Thing& thing, Cell center, ThingPlaceMode mode,
                     const std::function<bool(Cell)>& extra_validator = {}, const PlacedAction& placed_action = {},
                     Thing** last_resulting_thing = nullptr);

// GenPlace.TryFindPlaceSpotNear for the thing at the def's defaultPlacingRot,
// with no change to the world: the cell a Near placement would first place
// it on (the whole of a thing whose stack limit is 1 spawns there). False
// when no cell takes it. A building, or a def with interaction cells, throws
// as try_place_thing does.
bool find_place_spot_near(const World& world, const Thing& thing, Cell center, Cell& spot,
                          const std::function<bool(Cell)>& extra_validator = {});

// GenDrop.TryDropSpawn on the world's map: a cell outside the map throws
// std::out_of_range (the game logs an error), a def with destroyOnDrop is
// destroyed and counts as dropped (resulting in nothing), anything else goes
// through try_place_thing with the placed action and the near place
// validator. The drop sound is not modelled.
bool try_drop_spawn(World& world, Thing& thing, Cell drop_cell, ThingPlaceMode mode,
                    Thing** resulting_thing = nullptr, const PlacedAction& placed_action = {},
                    const std::function<bool(Cell)>& near_place_validator = {});

}  // namespace rwsim
