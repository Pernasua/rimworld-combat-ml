#pragma once

// RimWorld.Building_Door, with the subclasses that keep its rules
// (Building_SupportedDoor and Building_MultiTileDoor add only sounds and
// drawing) and Building_VacBarrier (always open, free passage). Building::door
// (DoorState, thing.hpp) holds the state; a building is a door when it has
// one, which make_thing gives every def whose thingClass is a Building_Door.
// Each function throws std::logic_error for a building without door state.
//
// A door is a portal region of its own (region.hpp); spawning and despawning
// one dirties regions as any thing that affects them does. Opening and closing
// it dirties none in 1.6: Building_Door only clears the reachability cache,
// entirely when it spawns, despawns or its FreePassage changes
// (ClearReachabilityCache), and for the pawns hostile to it when it opens or
// closes (CheckClearReachabilityCacheBecauseOpenedOrClosed).

namespace rwsim {

class Map;
class World;
struct Building;
struct Pawn;
struct Thing;

// Building_Door.DoorPowerOn: CompPowerTrader.PowerOn (Building::power_on) for
// a def with the comp, false otherwise. Door rules read it when they run.
// Vacuum exchange checks a vac barrier's current power on its periodic tick.
bool door_power_on(const Building& door);
// Building_Door.TicksToOpenNow: 45 over the DoorOpenSpeed stat (through
// world.stats, post-processed), times the unpowered factor, or when powered
// times 0.25 (the game's PowerOffDoorOpenSpeedFactor, applied in the powered
// branch despite its name) and the powered factor; rounded. Throws
// std::logic_error without a StatSource or the DoorOpenSpeed stat.
int ticks_to_open_now(const World& world, const Building& door);
// Building_Door.TicksTillFullyOpened.
int ticks_till_fully_opened(const World& world, const Building& door);
// Building_Door.SlowsPawns: unpowered, or powered and opening in more than 20
// ticks.
bool slows_pawns(const World& world, const Building& door);
// Building_Door.WillCloseSoon and FreePassage (always true for a vac barrier).
bool will_close_soon(const World& world, const Building& door);
bool free_passage(const World& world, const Building& door);
// Building_Door.BlockedOpenMomentary: stuck open (a vac barrier, or a
// multi-cell door missing a wall at one of DoorUtility.WallRequirementCells),
// or an item, pawn or corpse in the doorway. Throws std::logic_error for an
// unspawned door that is not a vac barrier: the game reads its cells through
// a null map.
bool blocked_open_momentary(const Building& door);
// Building_Door.PawnCanOpen. Roping (Pawn_RopeTracker) is out of scope, so a
// fence-blocked pawn is never roped.
bool pawn_can_open(const World& world, const Building& door, const Pawn& pawn);
// Building_Door.CanPhysicallyPass.
bool can_physically_pass(const World& world, const Building& door, const Pawn& pawn);
// Thing.BlocksPawn and Thing.FireBulwark with their only overrides,
// Building_Door's; any thing.
bool blocks_pawn(const World& world, const Thing& thing, const Pawn& pawn);
bool fire_bulwark(const Thing& thing);

// Building_Door.CheckFriendlyTouched.
void check_friendly_touched(const World& world, Building& door, const Pawn& pawn);
// Building_Door.Notify_PawnApproaching, which Pawn_PathFollower calls with the
// cost of the move into the door.
void notify_pawn_approaching(const World& world, Building& door, const Pawn& pawn, float move_cost);
// Building_Door.StartManualOpenBy and StartManualCloseBy (neither reads the
// pawn). Opening throws std::logic_error for an unspawned closed door, whose
// MapEvents the game reads through a null map.
void start_manual_open_by(const World& world, Building& door);
void start_manual_close_by(Building& door);
// The hold-open toggle of Building_Door.GetGizmos, a player command that flips
// DoorState::hold_open. The game offers it for a door of the player or of no
// faction that is not always open; for any other door this throws
// std::logic_error.
void toggle_hold_open(const World& world, Building& door);

// Building_Door.Tick, which the game's Thing.DoTick calls for a Building whose
// door is set (docs/ARCHITECTURE.md, "Tick order"): first the reachability
// cache is cleared when FreePassage differs from the last clear's. Throws
// std::logic_error for an unspawned open door.
void door_tick(const World& world, Building& door);

// Called by spawn (thing_lifecycle.hpp). require_supported_door, before
// anything changes, throws std::logic_error for a Building_JammedDoor or a
// Building_HackableDoor, whose PawnCanOpen reads a lock that a comp the sim
// does not model controls: CompLabyrinthDoor (which draws at spawn to unjam
// the door) and CompHackable. door_spawn_setup is Building_Door's SpawnSetup
// after its base: the reachability cache is cleared, then a door blocked open
// opens. door_despawn is its DeSpawn after its base: the cache of the map the
// door left is cleared.
void require_supported_door(const Building& door);
void door_spawn_setup(const World& world, Building& door);
void door_despawn(const World& world, Building& door, const Map& map);

}  // namespace rwsim
