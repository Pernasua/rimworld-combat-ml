#pragma once

// Small pawn helpers the ai rules share: the pawn's random stream, the pawn
// reachability extensions, the pather's own StartPath, and Pawn.ExitMap.

#include <functional>
#include <string_view>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/world/target.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct JobDef;
struct MentalStateDef;
struct Thing;
struct ThingDef;

// The pawn's ai random stream for the current tick (rng_purpose::kAiPawn,
// keyed by the pawn, sub 0): the first draw of a tick opens it and every
// later draw of the tick continues it, as one Verse.Rand sequence would.
Rand& pawn_rand(World& world, Pawn& pawn);

// Faction.IsPlayer of the pawn's faction (Faction?.IsPlayer ?? false and
// FactionUtility.IsPlayerSafe alike).
bool of_player(const World& world, const Pawn& pawn);

// ReachabilityUtility.CanReach (by pawn) and ReachabilityImmediate.CanReachImmediate
// for a pawn: false for an unspawned pawn.
bool pawn_can_reach(const Pawn& pawn, LocalTarget dest, PathEndMode end_mode, Danger max_danger,
                    bool can_bash_doors = false, bool can_bash_fences = false,
                    TraverseMode mode = TraverseMode::ByPawn);
bool pawn_can_reach_immediate(const Pawn& pawn, LocalTarget dest, PathEndMode end_mode);

// Pawn_PathFollower.StartPath(dest, peMode) (world's start_path): each
// request carries the pawn's own traverse parameters, as
// PathFinder.CreateRequest builds them (TraverseParms.For(pawn, Deadly,
// ByPawn) with the current job's canBashDoors and canBashFences), and the
// job's locomotion urgency prices each step.
void pather_start_path(World& world, Pawn& pawn, LocalTarget dest, PathEndMode end_mode);


// ExitMapGrid.IsExitCell. The fight's map is the player's home map
// (Map.IsPlayerHome), which does not use the exit grid, so no cell is an
// exit cell and pawns leave from the map edge.
bool is_exit_cell(const World& world, Cell cell);

// Pawn.ExitMap for a pawn leaving the fight's map on foot: the lord loses it
// (ExitedMap), a carried pawn of its faction leaves with it (its own
// ExitMap) and a carried item is destroyed, it despawns, and its mind clears
// (ClearMind_NewTemp). A carried pawn of another faction is kidnapped
// (KidnappedPawnsTracker.Kidnap), which throws: kidnapping is deferred. The
// caravan, quest and world pawn steps are outside a fight.
void pawn_exit_map(World& world, AiContext& ctx, Pawn& pawn);

// Pawn_CarryTracker and the inventory's ThingOwner for one carried item:
// Toils_Misc.TakeItemFromInventoryToCarrier's transfer (a count below the
// stack splits a new thing off, Thing.SplitOff) and ThingOwner.TryAddRangeOrTransfer
// back into the inventory (merging into a stack of the same def). Under the
// Combat Extended ruleset each ends with CE's ThingOwner patches' update of
// the pawn's CompInventory.
Thing* take_from_inventory_to_carrier(World& world, Pawn& pawn, Thing& item, int count);
void return_carried_to_inventory(World& world, Pawn& pawn);
// ThingOwner.TryTransferToContainer(item, otherContainer, count, out
// resultingTransferredItem) from one pawn's inventory to another's: count of
// the item splits off (Thing.SplitOff; the whole stack leaves the holder) and
// joins the taker's inventory through ThingOwner.TryAdd, merging into the
// taker's stacks it stacks with, in order, each up to its stack limit, the
// rest a new stack. Returns the thing that moved (destroyed when it merged
// whole), or null for a count of 0 or less. Under the Combat Extended
// ruleset an inventory that gained or lost a thing updates its CompInventory
// (CE's ThingOwner patches). An item the holder's inventory does not hold
// throws (the game logs an error).
Thing* transfer_inventory_thing(World& world, Pawn& holder, Thing& item, Pawn& taker, int count);

// Pawn_CarryTracker.MaxStackSpaceEver: the def's stackLimit, at most the
// pawn's CarryingCapacity over the def's VolumePerUnit, rounded.
int max_stack_space_ever(const World& world, const Pawn& pawn, const ThingDef& def);
// Pawn_CarryTracker.AvailableStackSpace: MaxStackSpaceEver less what the pawn
// carries, of any def.
int available_stack_space(const World& world, const Pawn& pawn, const ThingDef& def);
// Pawn_CarryTracker.TryStartCarry(item, count) for an item spawned or held
// (in an inventory): the pawn takes min(count, AvailableStackSpace, the stack)
// of it (Thing.SplitOff: a part splits off as a new thing, the whole stack
// despawns or leaves its holder) and returns the count taken; a pawn already
// carrying a stack the item stacks with absorbs the part into it
// (ThingOwner.TryAdd's merge). The pickup sound and the reservation of the
// carried thing are left out (physical reservations, ai Approximations). A
// pawn carrying something the item does not stack with throws: the stack the
// carry tracker then loses is not ported.
int try_start_carry(World& world, Pawn& pawn, Thing& item, int count);

// Pawn_CarryTracker.TryDropCarriedThing(dropLoc, ThingPlaceMode.Near): the
// carried thing goes through ThingOwner.TryDrop to GenDrop.TryDropSpawn on the
// pawn's MapHeld (world/gen_place.hpp), which places it at or near the cell
// or merges it into a stack there; spawning or merging takes it out of the
// pawn's hands. When no spot is usable the pawn keeps carrying it and the
// result is false. The callers check that the pawn carries something
// (Pawn.IsCarrying), as the game's do; carrying nothing, or a pawn with no
// map held, throws std::logic_error (the game logs an error). The resulting
// thing of a pawn whose faction is hostile to the player's is forbidden. The
// near place validator is the sim's own: the game's listener refuses the
// cell of the corpse a death makes (the sim makes none) for an item.
bool try_drop_carried_thing(World& world, Pawn& pawn, Cell drop_loc,
                            const std::function<bool(Cell)>& near_place_validator = {});

// DefDatabase lookups by name (JobDefOf and MentalStateDefOf).
const JobDef& job_def(const World& world, std::string_view name);
const MentalStateDef& mental_state_def(const World& world, std::string_view name);

// Pawn.Deathresting: the Deathrest hediff (Biotech is active).
bool deathresting(const World& world, const Pawn& pawn);

// PawnUtility.IsTeetotaler: the ideoligion's drug precepts are out of scope
// (HistoryEvent.DoerWillingToDo holds), so a negative degree of the first
// unsuppressed DrugDesire trait.
bool is_teetotaler(const Pawn& pawn);

// GenTicks.IsTickIntervalDelta(offset, period, delta).
bool is_tick_interval_delta(const World& world, int offset, int period, int delta);

}  // namespace rwsim
