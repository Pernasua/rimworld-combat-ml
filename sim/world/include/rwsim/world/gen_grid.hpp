#pragma once

// Verse.GenGrid and Verse.GridsUtility: per-cell queries over a map's grids.
// GenGrid.InBounds and IntVec3.InHorDistOf are Cell::in_bounds and
// Cell::in_hor_dist_of (rwsim/core/types.hpp); 1.6 has no InHorDistOfRect.
// Like the game, the queries that index a grid do not check the cell: a cell
// outside the map reads another cell's entry, or throws std::out_of_range when
// its index falls outside the grid (GridIndexOutOfRange for the edifice
// grid, the game's exception that TickList.Tick catches; cell_indices.hpp).

#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

class Map;
struct Building;
struct Pawn;
struct Thing;

namespace gen_grid {

// GenGrid.InBounds for a cell is Cell::in_bounds(map.size()), and
// IntVec3.InHorDistOf is Cell::in_hor_dist_of (core/types.hpp).
// GenGrid.InBounds(contractedBy): at least contracted_by cells in from every
// edge.
bool in_bounds(Cell c, const Map& map, int contracted_by);
// GenGrid.InBounds(Vector3), which Projectile's flight reads: x and z at least
// 0 and below the map's size, compared in float.
bool in_bounds(Vector3 v, const Map& map);

// GenGrid.OnEdge: on the map's outermost ring.
bool on_edge(Cell c, const Map& map);
// GenGrid.OnEdge(dir), with the game's pairing of directions and edges: North
// is z == 0, South z == size.z - 1, West x == 0 and East x == size.x - 1.
bool on_edge(Cell c, const Map& map, Rot4 dir);

// GenGrid.WalkableByNormal, WalkableByFenceBlocked and WalkableBy (the path
// grid of Pathing.For(pawn), which throws for a pawn that can fly).
bool walkable_by_normal(Cell c, const Map& map);
bool walkable_by_fence_blocked(Cell c, const Map& map);
bool walkable_by(Cell c, const Map& map, const Pawn* pawn);
// GenGrid.WalkableByAny: walkable in either context.
bool walkable_by_any(Cell c, const Map& map);
// GenGrid.Walkable: walkable in both contexts.
bool walkable(Cell c, const Map& map);

// GenGrid.Standable, StandableBy and StandableByAny: Walkable, WalkableBy and
// WalkableByAny respectively, and every thing in the cell is Standable.
bool standable(Cell c, const Map& map);
bool standable_by(Cell c, const Map& map, const Pawn* pawn);
bool standable_by_any(Cell c, const Map& map);
// GenGrid.Impassable: a thing in the cell is Impassable.
bool impassable(Cell c, const Map& map);

// GenGrid.CanBeSeenOver: in bounds, and the edifice, if any, can be seen over.
bool can_be_seen_over(Cell c, const Map& map);
// GenGrid.CanBeSeenOverFast: the same without the bounds check.
bool can_be_seen_over_fast(Cell c, const Map& map);
// GenGrid.CanBeSeenOver(Building): not filling its cell fully, or an open door.
bool can_be_seen_over(const Building& building);

// GridsUtility.GetThingList (ThingGrid.ThingsListAt, which throws
// std::out_of_range outside the map).
const std::vector<Thing*>& get_thing_list(Cell c, const Map& map);
// GridsUtility.GetEdifice, GetDoor (the edifice when it is a door) and GetCover.
Building* get_edifice(Cell c, const Map& map);
Building* get_door(Cell c, const Map& map);
Thing* get_cover(Cell c, const Map& map);
// GridsUtility.Filled: the cell's edifice fills it fully. An open door still
// fills its cell; ShootLine.ChangeDestToMissWild tests the door's state apart.
bool filled(Cell c, const Map& map);
// GridsUtility.GetTerrain: never null, since every cell has terrain from the
// start.
const TerrainDef& get_terrain(Cell c, const Map& map);
// GridsUtility.GetRoof (null without a roof) and Roofed.
const RoofDef* get_roof(Cell c, const Map& map);
bool roofed(Cell c, const Map& map);
// GridsUtility.GetFirstThing(def), GetFirstItem (of category Item),
// GetFirstBuilding and GetFirstPawn: the first match in the cell's list, null
// for none.
Thing* get_first_thing(Cell c, const Map& map, const ThingDef& def);
Thing* get_first_item(Cell c, const Map& map);
Building* get_first_building(Cell c, const Map& map);
Pawn* get_first_pawn(Cell c, const Map& map);
// GridsUtility.GetItemCount: the things of category Item in the cell.
int get_item_count(Cell c, const Map& map);
// GridsUtility.GetMaxItemsAllowedInCell: the edifice's Building.MaxItemsInCell
// (its def's maxItemsInCell; no class overrides it), else 1.
int get_max_items_allowed_in_cell(Cell c, const Map& map);

// GridsUtility.Fogged for a cell and for a thing: always false, since the map
// has no fog grid (FogGrid is deferred).
bool fogged(Cell c, const Map& map);
bool fogged(const Thing& thing);

}  // namespace gen_grid
}  // namespace rwsim
