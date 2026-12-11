#pragma once

// Verse.CellFinder and RimWorld.RCellFinder: the random cell searches that
// arrivals and AI destinations use, over cells and over regions. Each search
// draws from the Rand its caller passes, in Verse.Rand's order.

#include <functional>
#include <optional>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/world/region.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim {

class Map;
class Rand;

namespace cell_finder {

using CellValidator = std::function<bool(Cell)>;
using RegionValidator = std::function<bool(const Region&)>;

// CellFinder.EdgeRoadChance_Ignore, _Hostile, _Neutral, _Friendly and _Always.
inline constexpr float kEdgeRoadChanceIgnore = 0.0f;
inline constexpr float kEdgeRoadChanceHostile = 0.2f;
inline constexpr float kEdgeRoadChanceNeutral = 0.75f;
inline constexpr float kEdgeRoadChanceFriendly = 0.75f;
inline constexpr float kEdgeRoadChanceAlways = 1.0f;

// CellFinder.RandomEdgeCell(Map): Value < 0.5 picks a west or east column
// (Value < 0.5 for x = 0) and Range(0, size.z) for z; otherwise a south or
// north row (Value < 0.5 for z = 0) and Range(0, size.x) for x. Three draws.
Cell random_edge_cell(const Map& map, Rand& rand);

// CellFinder.TryFindRandomEdgeCellWith(validator, map, roadChance): Chance(roadChance),
// then the map's road edge tiles (an arena map has no roads, so a passed
// chance finds none and draws nothing more), then up to 100 random_edge_cell
// tries, then CellRect.WholeMap(map).EdgeCells shuffled (GenList.Shuffle) and
// scanned in order. The game keeps that list in a static field and shuffles it
// again on each call; the sim shuffles a fresh EdgeCells list, which gives the
// same uniform permutation without state shared between fights.
std::optional<Cell> try_find_random_edge_cell_with(const Map& map, float road_chance, const CellValidator& validator,
                                                   Rand& rand);

// CellFinder.TryFindClosestRegionWith: the first region, in a walk of
// max_regions admitting the regions that allow the parameters as a
// destination, that passes the validator; null without a root or a match.
Region* try_find_closest_region_with(Region* root, const TraverseParms& parms, const RegionValidator& validator,
                                     int max_regions, RegionTypeMask traversable_region_types = kRegionSetPassable);

// CellFinder.RandomRegionNear: the root for max_regions <= 1; otherwise one
// of the regions a walk of max_regions admits (the validator's and the ones
// that allow the parameters as a destination), drawn by RandomElementByWeight
// of their cell counts. Region.IsForbiddenEntirely (pawnToAllow) reads area
// restrictions, out of scope.
Region& random_region_near(Region& root, int max_regions, const TraverseParms& parms, Rand& rand,
                           const RegionValidator& validator = {},
                           RegionTypeMask traversable_region_types = kRegionSetPassable);

// CellFinder.AllRegionsNear: the regions such a walk admits, in walk order.
void all_regions_near(std::vector<Region*>& results, Region& root, int max_regions, const TraverseParms& parms,
                      const RegionValidator& validator = {},
                      RegionTypeMask traversable_region_types = kRegionSetPassable);

// CellFinder.TryFindRandomCellInRegion (Region.TryFindRandomCellInRegion):
// ten Region.RandomCell tries, then the region's cells shuffled
// (GenList.Shuffle) and scanned; on failure result takes one more RandomCell.
bool try_find_random_cell_in_region(const Region& region, const CellValidator& validator, Rand& rand, Cell& result);

// CellFinder.TryFindRandomReachableNearbyCell: from a root that is not
// standable, the first standable cell around the first of its things that is
// not standable (GenAdj.CellsAdjacent8Way) stands in for it; then the regions
// a walk of max_regions from the root's region admits (allowing the parameters
// as a destination, within the radius by their extentsClose unless it is above
// 1000, passing the region validator), and among them, drawn by cell count
// until one has it, a cell within the radius that passes the cell validator
// (TryFindRandomCellInRegion). Empty when the root has no region or nothing
// qualifies.
std::optional<Cell> try_find_random_reachable_nearby_cell(Cell root, const Map& map, float radius,
                                                          const TraverseParms& parms,
                                                          const CellValidator& cell_validator,
                                                          const RegionValidator& region_validator, Rand& rand,
                                                          int max_regions = 999999);

// CellFinder.TryRandomClosewalkCellNear(root, map, radius, extraValidator):
// TryFindRandomReachableNearbyCell with NoPassClosedDoors parameters made
// fence-blocked, for a standable cell passing the extra validator.
std::optional<Cell> try_random_closewalk_cell_near(const Map& map, Cell root, int radius, Rand& rand,
                                                   const CellValidator& extra_validator = {});

// CellFinder.RandomClosewalkCellNear: the root itself when the search fails.
Cell random_closewalk_cell_near(const Map& map, Cell root, int radius, Rand& rand,
                                const CellValidator& extra_validator = {});

}  // namespace cell_finder

namespace r_cell_finder {

// RCellFinder.TryFindRandomPawnEntryCell(out result, map, roadChance,
// allowFogged, extraValidator): an edge cell through
// try_find_random_edge_cell_with that is standable on terrain that is not
// dangerous (RCellFinder.IsGoodDestination), unroofed (no tile mutator of an
// arena allows roofed walk-ins: Tile.AllowRoofedEdgeWalkIn), reaches the colony
// (Reachability::can_reach_colony), lies in a district touching the map edge
// and passes the extra validator, tested in that order. Nothing is fogged
// (the map has no fog grid).
std::optional<Cell> try_find_random_pawn_entry_cell(const Map& map, float road_chance, Rand& rand,
                                                    const cell_finder::CellValidator& extra_validator = {});

}  // namespace r_cell_finder
}  // namespace rwsim
