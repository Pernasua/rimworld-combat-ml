#include "rwsim/world/door.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/core/types.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/edifice_grid.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// Building_Door's constants.
constexpr float kOpenTicks = 45.0f;
constexpr int kCloseDelayTicks = 110;
constexpr int kApproachCloseDelayTicks = 300;
constexpr int kMaxTicksSinceFriendlyTouchToAutoClose = 120;
constexpr float kPowerOffDoorOpenSpeedFactor = 0.25f;
constexpr float kNotifyFogGridDoorOpenPct = 0.4f;
// The open time above which a powered door slows pawns (Building_Door.SlowsPawns).
constexpr int kSlowsPawnsOpenTicks = 20;

DoorState& door_state(Building& door) {
  if (!door.door.has_value()) throw std::logic_error(describe(door) + " is not a door");
  return *door.door;
}
const DoorState& door_state(const Building& door) {
  if (!door.door.has_value()) throw std::logic_error(describe(door) + " is not a door");
  return *door.door;
}

// The map of a spawned door, for the members that read base.Map without a check.
const Map& door_map(const Building& door, std::string_view member) {
  if (door.map == nullptr) {
    throw std::logic_error("Building_Door." + std::string(member) + " of unspawned " + describe(door));
  }
  return *door.map;
}

// Building_VacBarrier overrides FreePassage, AlwaysOpen and OpenPct.
bool vac_barrier(const Building& door) { return is_a(door, "Building_VacBarrier"); }

int close_delay_adjusted(const Building& door) {
  const BuildingProperties& props = door.def->building.value();
  const float factor = door_power_on(door) ? props.powered_door_close_speed_factor
                                           : props.unpowered_door_close_speed_factor;
  return mathf::floor_to_int(static_cast<float>(kCloseDelayTicks) * factor);
}

int will_close_soon_threshold(const Building& door) { return close_delay_adjusted(door) + 1; }

bool friendly_touched_recently(const World& world, const DoorState& state) {
  return world.tick() < state.last_friendly_touch_tick + kMaxTicksSinceFriendlyTouchToAutoClose;
}

bool can_try_close_automatically(const World& world, const Building& door) {
  const DoorState& state = door_state(door);
  return !vac_barrier(door) && friendly_touched_recently(world, state) && !state.hold_open;
}

// DoorUtility.EncapsulatingWallAt without unbuilt walls: an edifice of full
// fillage that is not a door.
bool encapsulating_wall_at(const Map& map, Cell c) {
  if (!c.in_bounds(map.size())) return false;
  const Building* edifice = map.edifice_grid()[c];
  return edifice != nullptr && edifice->def->fillage() == FillCategory::Full && !edifice->def->is_door();
}

// Building_Door.StuckOpen. DoorUtility.WallRequirementCells: for each row
// across the door at the def's placing rotation, the cells just past both of
// its ends, turned to the door's rotation.
bool stuck_open(const Building& door) {
  if (vac_barrier(door)) return true;
  if (!door.spawned || door.def->size == IntVec2(1, 1)) return false;
  const Rot4 placing = door.def->default_placing_rot;
  const CellRect rect = gen_adj::occupied_rect(Cell{}, placing, door.def->size);
  const int rows = placing.is_horizontal() ? rect.width() : rect.height();
  for (int i = 0; i < rows; ++i) {
    for (Cell end : {Cell(rect.min_x - 1, rect.min_z + i), Cell(rect.max_x + 1, rect.min_z + i)}) {
      if (!encapsulating_wall_at(*door.map, door.position + end.rotated_by(door.rotation))) return true;
    }
  }
  return false;
}

float open_pct(const World& world, const Building& door) {
  if (vac_barrier(door)) return 1.0f;
  return mathf::clamp01(static_cast<float>(door_state(door).ticks_since_open) /
                        static_cast<float>(ticks_to_open_now(world, door)));
}

// Building_Door.ClearReachabilityCache.
void clear_reachability_cache(const World& world, Building& door, const Map& map) {
  map.reachability().clear_cache();
  door_state(door).free_passage_when_cleared_reachability_cache = free_passage(world, door);
}

// Building_Door.CheckClearReachabilityCacheBecauseOpenedOrClosed.
void check_clear_reachability_cache_because_opened_or_closed(const Building& door) {
  if (door.spawned) door.map->reachability().clear_cache_for_hostile(door);
}

// Building_Door.DoorOpen. The sound and MapEvents.Notify_DoorOpened (read by
// the vacuum) are out of scope, but opening a closed door reads base.Map.
void door_open(const World& world, Building& door, int ticks_to_close = kCloseDelayTicks) {
  DoorState& state = door_state(door);
  if (state.open) {
    state.ticks_until_close = ticks_to_close;
    return;
  }
  if (door.map == nullptr) throw std::logic_error("Building_Door.DoorOpen of unspawned " + describe(door));
  state.ticks_until_close = ticks_to_open_now(world, door) + ticks_to_close;
  state.open = true;
  door.map->door_opened_or_closed();
  check_clear_reachability_cache_because_opened_or_closed(door);
}

// Building_Door.DoorTryClose. The sound and MapEvents.Notify_DoorClosed are out
// of scope.
bool door_try_close(Building& door) {
  DoorState& state = door_state(door);
  if (state.hold_open || blocked_open_momentary(door)) return false;
  if (state.open && door.map != nullptr) door.map->door_opened_or_closed();
  state.open = false;
  check_clear_reachability_cache_because_opened_or_closed(door);
  return true;
}

}  // namespace

bool door_power_on(const Building& door) {
  door_state(door);
  return door.power_on.value_or(false);
}

int ticks_to_open_now(const World& world, const Building& door) {
  door_state(door);
  if (world.stats == nullptr || world.defs().door_open_speed == nullptr) {
    throw std::logic_error("TicksToOpenNow of " + describe(door) + " needs the DoorOpenSpeed stat and a StatSource");
  }
  const BuildingProperties& props = door.def->building.value();
  float ticks = kOpenTicks / world.stats->stat_value(door, *world.defs().door_open_speed, true);
  ticks = door_power_on(door) ? ticks * (kPowerOffDoorOpenSpeedFactor * props.powered_door_open_speed_factor)
                              : ticks * props.unpowered_door_open_speed_factor;
  return mathf::round_to_int(ticks);
}

int ticks_till_fully_opened(const World& world, const Building& door) {
  return mathf::max(0, ticks_to_open_now(world, door) - door_state(door).ticks_since_open);
}

bool slows_pawns(const World& world, const Building& door) {
  return !door_power_on(door) || ticks_to_open_now(world, door) > kSlowsPawnsOpenTicks;
}

bool will_close_soon(const World& world, const Building& door) {
  const DoorState& state = door_state(door);
  if (!door.spawned || !state.open) return true;
  if (state.hold_open) return false;
  if (state.ticks_until_close > 0 && state.ticks_until_close <= will_close_soon_threshold(door) &&
      !blocked_open_momentary(door)) {
    return true;
  }
  if (can_try_close_automatically(world, door) && !blocked_open_momentary(door)) return true;
  // A friendly pawn that can open the door, standing in it or stepping into it
  // from next to it.
  const Map& map = *door.map;
  for (Cell cell : gen_adj::occupied_rect(door)) {
    for (Cell offset : gen_adj::kCardinalDirectionsAndInside) {
      const Cell c = cell + offset;
      if (!c.in_bounds(map.size())) continue;
      for (const Thing* thing : map.thing_grid().things_list_at(c)) {
        const Pawn* pawn = as_pawn(*thing);
        if (pawn != nullptr && !hostile_to(world, *pawn, door) && !pawn->downed() &&
            pawn_can_open(world, door, *pawn) &&
            (pawn->position == cell || (pawn->pather.moving && pawn->pather.next_cell == cell))) {
          return true;
        }
      }
    }
  }
  return false;
}

bool free_passage(const World& world, const Building& door) {
  const DoorState& state = door_state(door);
  if (vac_barrier(door)) return true;
  if (!state.open) return false;
  return state.hold_open || !will_close_soon(world, door);
}

bool blocked_open_momentary(const Building& door) {
  door_state(door);
  if (stuck_open(door)) return true;
  const Map& map = door_map(door, "BlockedOpenMomentary");
  for (Cell cell : gen_adj::occupied_rect(door)) {
    for (const Thing* thing : map.thing_grid().things_list_at(cell)) {
      const ThingCategory category = thing->def->category;
      if (category == ThingCategory::Item || category == ThingCategory::Pawn || thing->kind == ThingKind::Corpse) {
        return true;
      }
    }
  }
  return false;
}

bool pawn_can_open(const World& world, const Building& door, const Pawn& pawn) {
  door_state(door);
  if (!can_open_doors(pawn)) return false;
  // Faction.OfPlayer compared by reference, as the game does.
  if (door.map != nullptr && door.map->conditions.doors_always_open_for_player_pawns &&
      world.find_faction(pawn.faction) == world.player_faction()) {
    return true;
  }
  if (can_open_any_door(world, pawn)) return true;
  if (fence_blocked(pawn) && !door.def->building.value().roamer_can_open) return false;
  const Faction* faction = world.find_faction(door.faction);
  if (faction == nullptr) return race_props(pawn).can_open_factionless_doors;
  if (pawn.released) return true;
  // Building_Door.CheckFaction is false only for Building_HackableDoor, which
  // require_supported_door keeps off the map.
  return machines_like(world, faction, pawn);
}

bool can_physically_pass(const World& world, const Building& door, const Pawn& pawn) {
  if (free_passage(world, door) || pawn_can_open(world, door, pawn)) return true;
  return door_state(door).open && hostile_to(world, pawn, door);
}

bool blocks_pawn(const World& world, const Thing& thing, const Pawn& pawn) {
  const Building* building = as_building(thing);
  if (building != nullptr && building->door.has_value()) {
    return !building->door->open && !pawn_can_open(world, *building, pawn);
  }
  if (thing.def->passability == Traversability::Impassable) return true;
  // ThingDef.IsFence.
  return thing.def->building.has_value() && thing.def->building->is_fence && fence_blocked(pawn);
}

bool fire_bulwark(const Thing& thing) {
  const Building* building = as_building(thing);
  if (building != nullptr && building->door.has_value() && building->door->open) return false;
  return thing.def->fillage() == FillCategory::Full;
}

void check_friendly_touched(const World& world, Building& door, const Pawn& pawn) {
  DoorState& state = door_state(door);
  if (!hostile_to(world, pawn, door) && pawn_can_open(world, door, pawn)) state.last_friendly_touch_tick = world.tick();
}

void notify_pawn_approaching(const World& world, Building& door, const Pawn& pawn, float move_cost) {
  check_friendly_touched(world, door, pawn);
  DoorState& state = door_state(door);
  const bool can_open = pawn_can_open(world, door, pawn);
  if (can_open || state.open) state.approaching_pawn = pawn.id;
  if (can_open && !slows_pawns(world, door)) {
    door_open(world, door, mathf::max(kApproachCloseDelayTicks, mathf::ceil_to_int(move_cost) + 1));
  }
}

void start_manual_open_by(const World& world, Building& door) { door_open(world, door); }

void start_manual_close_by(Building& door) { door_state(door).ticks_until_close = close_delay_adjusted(door); }

void toggle_hold_open(const World& world, Building& door) {
  DoorState& state = door_state(door);
  const Faction* faction = world.find_faction(door.faction);
  if ((faction != world.player_faction() && faction != nullptr) || vac_barrier(door)) {
    throw std::logic_error("The hold-open toggle is not offered for " + describe(door));
  }
  state.hold_open = !state.hold_open;
}

void door_tick(const World& world, Building& door) {
  DoorState& state = door_state(door);
  // ThingWithComps.Tick runs CompTick, which no door comp overrides. ticksOpen
  // (ContainmentBreached) and the temperature exchange are out of scope.
  if (free_passage(world, door) != state.free_passage_when_cleared_reachability_cache) {
    clear_reachability_cache(world, door, door_map(door, "Tick"));
  }
  if (!state.open) {
    if (state.ticks_since_open > 0) --state.ticks_since_open;
    return;
  }
  const Map& map = door_map(door, "Tick");
  if (state.ticks_since_open < ticks_to_open_now(world, door)) ++state.ticks_since_open;
  const CellRect rect = gen_adj::occupied_rect(door);
  for (Cell cell : rect) {
    for (const Thing* thing : map.thing_grid().things_list_at(cell)) {
      if (const Pawn* pawn = as_pawn(*thing)) check_friendly_touched(world, door, *pawn);
    }
  }
  if (state.ticks_until_close > 0 && !vac_barrier(door)) {
    for (Cell cell : rect) {
      if (map.thing_grid().cell_contains(cell, ThingCategory::Pawn)) {
        state.ticks_until_close = close_delay_adjusted(door);
        break;
      }
    }
    --state.ticks_until_close;
    if (state.ticks_until_close <= 0 && !state.hold_open && !door_try_close(door)) state.ticks_until_close = 1;
  } else if (can_try_close_automatically(world, door)) {
    state.ticks_until_close = close_delay_adjusted(door);
  }
  // FogGrid.Notify_PawnEnteringDoor is deferred with the fog grid; the door
  // still lets go of the approaching pawn.
  if (open_pct(world, door) >= kNotifyFogGridDoorOpenPct && state.approaching_pawn != kNoThing) {
    state.approaching_pawn = kNoThing;
  }
}

void require_supported_door(const Building& door) {
  door_state(door);
  struct LockedDoor {
    std::string_view door_class;
    std::string_view lock_comp;
  };
  for (LockedDoor locked : {LockedDoor{"Building_JammedDoor", "CompLabyrinthDoor"},
                            LockedDoor{"Building_HackableDoor", "CompHackable"}}) {
    if (is_a(door, locked.door_class)) {
      throw std::logic_error(describe(door) + " is a " + std::string(locked.door_class) + ", whose lock (" +
                             std::string(locked.lock_comp) + ") the sim does not model");
    }
  }
}

void door_spawn_setup(const World& world, Building& door) {
  clear_reachability_cache(world, door, door_map(door, "SpawnSetup"));
  if (blocked_open_momentary(door)) door_open(world, door);
}

void door_despawn(const World& world, Building& door, const Map& map) { clear_reachability_cache(world, door, map); }

}  // namespace rwsim
