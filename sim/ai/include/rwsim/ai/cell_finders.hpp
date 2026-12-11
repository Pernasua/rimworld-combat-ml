#pragma once

// The cell searches the job givers use: RimWorld.RCellFinder (exit spots,
// direct flight, wander destinations, the spot to stand and chew),
// Verse.CellFinder (random cells near a root), Verse.CellFinderLoose
// (GetFleeDest), Verse.AI.WanderUtility, PawnUtility.KnownDangerAt and
// PawnUtility.PawnBlockingPathAt. Every draw continues the pawn's ai stream
// (pawn_rand) in the order Verse.Rand would be called.
//
// The searches walk world's regions (world/region_traverser.hpp) and compare
// its rooms. Region.DangerFor is Danger.None everywhere (room temperature and
// vacuum are out of scope).

#include <functional>
#include <span>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim {

class World;
class Map;
class Rand;
struct AiContext;
struct Pawn;
struct Thing;

using CellPredicate = std::function<bool(Cell)>;

// RCellFinder.IsGoodDestination and IsGoodDestinationFor.
bool is_good_destination(const Map& map, Cell cell, bool care_about_danger);
bool is_good_destination_for(const World& world, const AiContext& ctx, Cell cell, const Pawn& pawn,
                             bool care_about_danger);

// PawnUtility.KnownDangerAt: the cell's edifice is a trap the pawn knows of
// (Building_Trap.KnowsOfTrap: the trap's faction is not hostile to the
// pawn's, a factionless humanlike, a guest of the trap's faction, or the
// lord's ILordAvoidTraps ratio; caravan forming and the returning-to-cell
// flag are outside a fight).
bool known_danger_at(const World& world, const AiContext& ctx, Cell cell, const Pawn& pawn);

// CellFinder.RandomCell: Range(0, size.x) then Range(0, size.z).
Cell random_cell(const Map& map, Rand& rand);
// CellFinder.TryFindRandomCellNear: twenty RangeInclusive tries in the square
// clipped to [0, size] (the size itself included, as in the game, so the
// validator sees cells one past the map), then the shuffled rows and columns.
// A null validator takes the first try. Without a hit the result is the root.
bool try_find_random_cell_near(const Map& map, Cell root, int square_radius, const CellPredicate& validator,
                               Rand& rand, Cell& result, int max_tries = -1);
// RCellFinder.TryFindRandomCellNearWith: thirty CellRect.RandomCell tries in
// the square of the radius clipped to the map, then the radius times 1.5 (at
// most the maximum) until it exceeds both map dimensions twice over.
bool try_find_random_cell_near_with(const Map& map, Cell near, const CellPredicate& validator, Rand& rand,
                                    Cell& result, int starting_search_radius = 5, int max_search_radius = 2147483647);

// RCellFinder.TryFindBestExitSpot, for a pawn that can reach the map edge
// in the mode (the PassAllDestroyable modes with no edge in reach, which
// digging needs, throw: DigUtility is deferred).
bool try_find_best_exit_spot(World& world, const AiContext& ctx, Pawn& pawn, Cell& spot,
                             TraverseMode mode = TraverseMode::ByPawn, bool can_bash = true);
// RCellFinder.TryFindRandomExitSpot.
bool try_find_random_exit_spot(World& world, const AiContext& ctx, Pawn& pawn, Cell& spot,
                               TraverseMode mode = TraverseMode::ByPawn);
// RCellFinder.TryFindDirectFleeDestination.
bool try_find_direct_flee_destination(World& world, Cell root, float dist, Pawn& pawn, Cell& result);
// RCellFinder.RandomWanderDestFor. The validator's arguments are the pawn's
// cell candidate and the root, as JobGiver_Wander.wanderDestValidator.
Cell random_wander_dest_for(World& world, const AiContext& ctx, Pawn& pawn, Cell root, float radius,
                            const std::function<bool(const Pawn&, Cell, Cell)>& validator, Danger max_danger,
                            bool can_bash_doors = false);
// WanderUtility.BestCloseWanderRoot.
Cell best_close_wander_root(const World& world, Cell true_wander_root, const Pawn& pawn);
// CellFinderLoose.GetFleeDest for a tool user (GetFleeDestToolUser): the
// best standable cell of the 20 regions a traversal reaches, by distance
// from the nearest threat, the room, reservations and danger. Animals'
// GetFleeDestAnimal is deferred with animals.
Cell get_flee_dest(World& world, Pawn& pawn, std::span<Thing* const> threats, float distance = 23.0f);
// CellFinderLoose.GetFallbackDest: over the max_regions regions a traversal
// from the pawn's region reaches (TraverseParms.For the pawn), the standable
// cell the validator accepts, between min_distance_from_root and
// max_distance of the pawn and at least min_distance_from_threat from the
// nearest threat, with the best score: the distance to the nearest threat
// (halved when PawnDestinationReservationManager.CanReserve refuses the
// cell) plus CoverUtility.TotalSurroundingCoverScore; the first such cell
// wins a tie. Invalid when none qualifies.
Cell get_fallback_dest(World& world, Pawn& pawn, std::span<Thing* const> threats, float max_distance,
                       float min_distance_from_threat, float min_distance_from_root, int max_regions,
                       const CellPredicate& validator);
// RCellFinder.SpotToChewStandingNear (SpotToStandDuringJob with
// Toils_Ingest.TryFindAdjacentIngestionPlaceSpot and the extra validator).
// The pawn stands in a region: for one in none the game's
// CellFinder.RandomRegionNear throws ArgumentNullException, which the
// caller's driver catches (toils.cpp's chew spot toil starts the error
// recover job first); here it throws std::logic_error.
Cell spot_to_chew_standing_near(World& world, AiContext& ctx, Pawn& pawn, const Thing& ingestible,
                                const CellPredicate& extra_validator);

}  // namespace rwsim
