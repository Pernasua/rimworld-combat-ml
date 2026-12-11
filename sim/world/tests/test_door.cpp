// Building_Door (world/door.hpp) on the vanilla doors.

#include <cstdint>
#include <stdexcept>

#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::Scene;

namespace {

// GetStatValue for the defs here: the def's base value times the stuff's
// factor (StatWorker.GetValueUnfinalized). DoorOpenSpeed has no parts, its
// minValue 0.2 clamps none of these values, and no stuff has an offset for it.
// Counts the DoorOpenSpeed reads made without post-processing.
struct DoorStats : StatSource {
  mutable int door_open_speed_reads = 0;
  mutable int unprocessed_reads = 0;
  float stat_value(const Thing& thing, const StatDef& stat, bool apply_post_process) const override {
    float value = thing.def->stat_base(stat);
    if (thing.stuff != nullptr) {
      for (const StatModifier& factor : thing.stuff->stuff_props->stat_factors) {
        if (factor.stat == &stat) value *= factor.value;
      }
    }
    if (stat.def_name == "DoorOpenSpeed") {
      ++door_open_speed_reads;
      if (!apply_post_process) ++unprocessed_reads;
    }
    return value;
  }
  float stat_value_abstract(const ThingDef& def, const StatDef& stat, const ThingDef*) const override {
    return def.stat_base(stat);
  }
};

// The two questions the door asks about state other areas own.
struct DoorListener : WorldListener {
  bool lord_opens = false;
  bool wild_man_reached_outside = false;
  bool lord_can_open_any_door(const World&, const Pawn&) const override { return lord_opens; }
  bool wild_man_ever_reached_outside(const World&, const Pawn&) const override { return wild_man_reached_outside; }
};

struct DoorScene : Scene {
  DoorStats door_stats;
  DoorListener door_listener;
  DoorScene() {
    world.stats = &door_stats;
    world.listener = &door_listener;
  }
};

// TickManager.DoSingleTick: TicksGame advances, then the lists tick, and the
// game's Thing.DoTick calls door_tick for a door.
void run_ticks(World& world, int ticks) {
  for (int i = 0; i < ticks; ++i) {
    world.set_tick(world.tick() + 1);
    world.tick_manager().tick(world.tick(), [&](Thing& thing) {
      Building* building = as_building(thing);
      if (building != nullptr && building->door.has_value()) door_tick(world, *building);
    });
  }
}

}  // namespace

TEST_CASE("a steel door opens in 45 ticks and closes 110 ticks after it is fully open") {
  DoorScene s;
  World& w = s.world;
  Building& door = s.spawn_building("Door", Cell(5, 5), s.colony, "Steel");
  REQUIRE(door.door.has_value());
  // TicksToOpenNow: 45 / DoorOpenSpeed 1 (no statBase, no steel factor) times
  // the unpowered factor 1. CloseDelayAdjusted: floor(110 * 1).
  CHECK_EQ(ticks_to_open_now(w, door), 45);
  CHECK(s.door_stats.door_open_speed_reads > 0);
  CHECK_EQ(s.door_stats.unprocessed_reads, 0);
  CHECK(!door_power_on(door));
  CHECK(slows_pawns(w, door));
  CHECK(!door.door->open);
  CHECK(will_close_soon(w, door));
  CHECK(!free_passage(w, door));
  CHECK_EQ(ticks_till_fully_opened(w, door), 45);

  // DoorOpen(110) on a closed door: ticksUntilClose = 45 + 110.
  start_manual_open_by(w, door);
  CHECK(door.door->open);
  CHECK_EQ(door.door->ticks_until_close, 155);
  // Not closing soon while ticksUntilClose is above CloseDelayAdjusted + 1.
  CHECK(!will_close_soon(w, door));
  CHECK(free_passage(w, door));
  run_ticks(w, 10);
  CHECK_EQ(door.door->ticks_since_open, 10);
  CHECK_EQ(ticks_till_fully_opened(w, door), 35);
  run_ticks(w, 33);
  CHECK_EQ(door.door->ticks_until_close, 112);
  CHECK(free_passage(w, door));
  run_ticks(w, 1);
  CHECK_EQ(door.door->ticks_until_close, 111);
  CHECK(will_close_soon(w, door));
  CHECK(!free_passage(w, door));
  // ticksSinceOpen stops at TicksToOpenNow; the 155th tick closes the door.
  run_ticks(w, 110);
  CHECK(door.door->open);
  CHECK_EQ(door.door->ticks_since_open, 45);
  CHECK_EQ(door.door->ticks_until_close, 1);
  run_ticks(w, 1);
  CHECK(!door.door->open);
  CHECK_EQ(door.door->ticks_since_open, 45);
  run_ticks(w, 3);
  CHECK_EQ(door.door->ticks_since_open, 42);
  // StartManualCloseBy sets ticksUntilClose to CloseDelayAdjusted.
  start_manual_close_by(door);
  CHECK_EQ(door.door->ticks_until_close, 110);
}

TEST_CASE("door open time follows the DoorOpenSpeed stat, the stuff and power") {
  DoorScene s;
  World& w = s.world;
  // 45 / (1 * stuff factor), rounded: wood 1.2 gives 37.5 (rounded to even,
  // 38), uranium 0.75 gives 60, stone blocks 0.45 give 100.
  CHECK_EQ(ticks_to_open_now(w, *as_building(s.make("Door", "WoodLog"))), 38);
  CHECK_EQ(ticks_to_open_now(w, *as_building(s.make("Door", "Uranium"))), 60);
  CHECK_EQ(ticks_to_open_now(w, *as_building(s.make("Door", "BlocksGranite"))), 100);
  // The fence gate's statBase 1.15: steel 45 / 1.15 = 39.13, wood
  // 45 / (1.15 * 1.2) = 32.6.
  CHECK_EQ(ticks_to_open_now(w, *as_building(s.make("FenceGate", "Steel"))), 39);
  CHECK_EQ(ticks_to_open_now(w, *as_building(s.make("FenceGate", "WoodLog"))), 33);

  // A powered autodoor: 45 * (0.25 * 1) = 11.25, which does not slow pawns
  // (SlowsPawns needs more than 20). Without power: 45, and it slows them.
  Building& autodoor = *as_building(s.make("Autodoor", "Steel"));
  REQUIRE(autodoor.power_on.has_value());
  CHECK(door_power_on(autodoor));
  CHECK_EQ(ticks_to_open_now(w, autodoor), 11);
  CHECK(!slows_pawns(w, autodoor));
  set_power_on(autodoor, false);
  CHECK_EQ(ticks_to_open_now(w, autodoor), 45);
  CHECK(slows_pawns(w, autodoor));

  // The security door: powered 45 * (0.25 * 4) = 45, unpowered 45 * 2 = 90,
  // unpowered close delay floor(110 * 2) = 220, powered 110.
  Building& security = *as_building(s.make("SecurityDoor"));
  CHECK_EQ(ticks_to_open_now(w, security), 45);
  CHECK(slows_pawns(w, security));
  start_manual_close_by(security);
  CHECK_EQ(security.door->ticks_until_close, 110);
  set_power_on(security, false);
  CHECK_EQ(ticks_to_open_now(w, security), 90);
  start_manual_close_by(security);
  CHECK_EQ(security.door->ticks_until_close, 220);

  w.stats = nullptr;
  CHECK_THROWS_AS(ticks_to_open_now(w, autodoor), std::logic_error);
}

TEST_CASE("no door reacts to power turning off; the rules read the new state when they run") {
  DoorScene s;
  World& w = s.world;
  Building& autodoor = s.spawn_building("Autodoor", Cell(5, 5), s.colony, "Steel");
  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, Cell(5, 4));
  notify_pawn_approaching(w, autodoor, colonist, 13.0f);
  CHECK_EQ(autodoor.door->ticks_until_close, 311);
  set_power_on(autodoor, false);
  CHECK(autodoor.door->open);
  CHECK_EQ(autodoor.door->ticks_until_close, 311);
  CHECK_EQ(ticks_to_open_now(w, autodoor), 45);
}

TEST_CASE("an approaching pawn opens a powered door with the approach delay") {
  DoorScene s;
  World& w = s.world;
  Building& autodoor = s.spawn_building("Autodoor", Cell(5, 5), s.colony, "Steel");
  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, Cell(5, 4));
  Pawn& pirate = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(5, 6));
  // A pawn that cannot open the closed door neither opens it nor becomes the
  // approaching pawn.
  notify_pawn_approaching(w, autodoor, pirate, 13.0f);
  CHECK(!autodoor.door->open);
  CHECK_EQ(autodoor.door->approaching_pawn, kNoThing);
  CHECK_EQ(autodoor.door->last_friendly_touch_tick, -9999);

  w.set_tick(1000);
  // DoorOpen(max(300, ceil(13) + 1)) on the closed door: 11 + 300.
  notify_pawn_approaching(w, autodoor, colonist, 13.0f);
  CHECK(autodoor.door->open);
  CHECK_EQ(autodoor.door->ticks_until_close, 311);
  CHECK_EQ(autodoor.door->approaching_pawn, colonist.id);
  CHECK_EQ(autodoor.door->last_friendly_touch_tick, 1000);
  // On the open door: max(300, ceil(400.5) + 1) = 402, without the open time.
  notify_pawn_approaching(w, autodoor, colonist, 400.5f);
  CHECK_EQ(autodoor.door->ticks_until_close, 402);
  // The open door takes anyone as the approaching pawn.
  notify_pawn_approaching(w, autodoor, pirate, 13.0f);
  CHECK_EQ(autodoor.door->approaching_pawn, pirate.id);
  CHECK_EQ(autodoor.door->ticks_until_close, 402);
  // The door lets go of it once OpenPct reaches 0.4: 4 / 11 is below, 5 / 11 is not.
  run_ticks(w, 4);
  CHECK_EQ(autodoor.door->approaching_pawn, pirate.id);
  run_ticks(w, 1);
  CHECK_EQ(autodoor.door->approaching_pawn, kNoThing);

  // A door that slows pawns does not open for the approach.
  Building& door = s.spawn_building("Door", Cell(8, 5), s.colony, "Steel");
  notify_pawn_approaching(w, door, colonist, 13.0f);
  CHECK(!door.door->open);
  CHECK_EQ(door.door->approaching_pawn, colonist.id);
}

TEST_CASE("a pawn in the doorway holds the close delay, and the door closes after it leaves") {
  DoorScene s;
  World& w = s.world;
  Building& door = s.spawn_building("Door", Cell(5, 5), s.colony, "Steel");
  start_manual_open_by(w, door);
  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, Cell(5, 5));
  // Each tick the pawn resets ticksUntilClose to 110 before the decrement, and
  // touches the door.
  run_ticks(w, 300);
  CHECK(door.door->open);
  CHECK_EQ(door.door->ticks_until_close, 109);
  CHECK_EQ(door.door->last_friendly_touch_tick, w.tick());
  CHECK(blocked_open_momentary(door));
  despawn(w, colonist);
  run_ticks(w, 108);
  CHECK(door.door->open);
  CHECK_EQ(door.door->ticks_until_close, 1);
  run_ticks(w, 1);
  CHECK(!door.door->open);

  // A hostile pawn holds the delay too, but does not touch the door.
  const int touched = door.door->last_friendly_touch_tick;
  start_manual_open_by(w, door);
  Pawn& pirate = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(5, 5));
  run_ticks(w, 200);
  CHECK(door.door->open);
  CHECK_EQ(door.door->ticks_until_close, 109);
  CHECK_EQ(door.door->last_friendly_touch_tick, touched);
  despawn(w, pirate);
}

TEST_CASE("hold open keeps a door open until it is released and a friendly pawn touches it") {
  DoorScene s;
  World& w = s.world;
  Building& door = s.spawn_building("Door", Cell(5, 5), s.colony, "Steel");
  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, Cell(5, 3));
  Pawn& pirate = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(5, 8));
  toggle_hold_open(w, door);
  CHECK(door.door->hold_open);
  CHECK(!free_passage(w, door));
  start_manual_open_by(w, door);
  CHECK(!will_close_soon(w, door));
  CHECK(free_passage(w, door));
  // ticksUntilClose runs down to 0 and stays there while the door is held.
  run_ticks(w, 155);
  CHECK(door.door->open);
  CHECK_EQ(door.door->ticks_until_close, 0);
  run_ticks(w, 50);
  CHECK(door.door->open);
  CHECK_EQ(door.door->ticks_until_close, 0);
  // Released, it stays open: nothing counts down and nobody touched it.
  toggle_hold_open(w, door);
  CHECK(!door.door->hold_open);
  run_ticks(w, 500);
  CHECK(door.door->open);
  CHECK(!will_close_soon(w, door));
  CHECK(free_passage(w, door));
  // A hostile touch does not count.
  check_friendly_touched(w, door, pirate);
  CHECK_EQ(door.door->last_friendly_touch_tick, -9999);
  // A friendly touch: CanTryCloseAutomatically, so it will close soon, and the
  // next tick sets ticksUntilClose to CloseDelayAdjusted.
  check_friendly_touched(w, door, colonist);
  CHECK_EQ(door.door->last_friendly_touch_tick, w.tick());
  CHECK(will_close_soon(w, door));
  CHECK(!free_passage(w, door));
  run_ticks(w, 1);
  CHECK_EQ(door.door->ticks_until_close, 110);
  run_ticks(w, 109);
  CHECK(door.door->open);
  run_ticks(w, 1);
  CHECK(!door.door->open);

  // The toggle is offered for the player's and factionless doors only.
  Building& pirate_door = s.spawn_building("Door", Cell(9, 9), s.pirates, "Steel");
  CHECK_THROWS_AS(toggle_hold_open(w, pirate_door), std::logic_error);
  Building& wild_door = s.spawn_building("Door", Cell(12, 12), nullptr, "Steel");
  toggle_hold_open(w, wild_door);
  CHECK(wild_door.door->hold_open);
}

TEST_CASE("a door opens over an item in its doorway and cannot close until the item goes") {
  DoorScene s;
  World& w = s.world;
  Thing& steel = s.spawn_new("Steel", Cell(5, 5));
  Building& door = s.spawn_building("Door", Cell(5, 5), s.colony, "Steel");
  // SpawnSetup: BlockedOpenMomentary, so DoorOpen: 45 + 110.
  CHECK(door.door->open);
  CHECK_EQ(door.door->ticks_until_close, 155);
  // DoorTryClose fails at 0 and ticksUntilClose goes back to 1.
  run_ticks(w, 155);
  CHECK(door.door->open);
  CHECK_EQ(door.door->ticks_until_close, 1);
  run_ticks(w, 10);
  CHECK(door.door->open);
  CHECK_EQ(door.door->ticks_until_close, 1);
  // Blocked, it does not count as closing soon.
  CHECK(!will_close_soon(w, door));
  CHECK(free_passage(w, door));
  destroy(w, steel);
  CHECK(!blocked_open_momentary(door));
  CHECK(will_close_soon(w, door));
  run_ticks(w, 1);
  CHECK(!door.door->open);
}

TEST_CASE("a friendly pawn stepping into an open door makes it close soon") {
  DoorScene s;
  World& w = s.world;
  Building& door = s.spawn_building("Door", Cell(5, 5), s.colony, "Steel");
  start_manual_open_by(w, door);
  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, Cell(5, 4));
  Pawn& pirate = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(5, 6));
  CHECK(!will_close_soon(w, door));
  pirate.pather.moving = true;
  pirate.pather.next_cell = Cell(5, 5);
  CHECK(!will_close_soon(w, door));
  colonist.pather.moving = true;
  colonist.pather.next_cell = Cell(5, 5);
  CHECK(will_close_soon(w, door));
  CHECK(!free_passage(w, door));
  colonist.health.state = PawnHealthState::Down;
  CHECK(!will_close_soon(w, door));
}

TEST_CASE("a multi-cell door without its walls is stuck open") {
  DoorScene s;
  World& w = s.world;
  // OrnateDoor (2, 1) facing north at (5, 5) covers (5, 5) and (6, 5);
  // DoorUtility.WallRequirementCells are (4, 5) and (7, 5).
  Building& stuck = s.spawn_building("OrnateDoor", Cell(5, 5), s.colony, "Steel");
  CHECK(stuck.door->open);
  CHECK_EQ(stuck.door->ticks_until_close, 155);
  CHECK(blocked_open_momentary(stuck));
  run_ticks(w, 200);
  CHECK(stuck.door->open);

  s.spawn_building("Wall", Cell(4, 10), s.colony, "Steel");
  s.spawn_building("Wall", Cell(7, 10), s.colony, "Steel");
  Building& walled = s.spawn_building("OrnateDoor", Cell(5, 10), s.colony, "Steel");
  CHECK(!walled.door->open);
  CHECK(!blocked_open_momentary(walled));
  // Facing east at (15, 5) it covers (15, 4) and (15, 5); the cells (-1, 0)
  // and (2, 0) turned east are (0, 1) and (0, -2): (15, 6) and (15, 3).
  s.spawn_building("Wall", Cell(15, 6), s.colony, "Steel");
  s.spawn_building("Wall", Cell(15, 3), s.colony, "Steel");
  Building& east = s.spawn_building("OrnateDoor", Cell(15, 5), s.colony, "Steel", Rot4::east());
  CHECK(!east.door->open);
  // A door is no wall for another.
  s.spawn_building("Door", Cell(4, 15), s.colony, "Steel");
  s.spawn_building("Wall", Cell(7, 15), s.colony, "Steel");
  CHECK(s.spawn_building("OrnateDoor", Cell(5, 15), s.colony, "Steel").door->open);
}

TEST_CASE("PawnCanOpen for colonists, enemies, prisoners and the lord") {
  DoorScene s;
  World& w = s.world;
  Building& door = s.spawn_building("Door", Cell(5, 5), s.colony, "Steel");
  Pawn& colonist = s.make_pawn("Colonist", s.colony);
  Pawn& pirate = s.make_pawn("Mercenary_Gunner", s.pirates);
  CHECK(pawn_can_open(w, door, colonist));
  // GenAI.MachinesLike: the pawn's faction is hostile to the door's.
  CHECK(!pawn_can_open(w, door, pirate));
  // A prisoner of the door's faction, until released.
  Pawn& prisoner = s.make_pawn("Mercenary_Gunner", s.pirates);
  prisoner.guest_status = GuestStatus::Prisoner;
  prisoner.host_faction = s.colony->id;
  CHECK(!pawn_can_open(w, door, prisoner));
  prisoner.released = true;
  CHECK(pawn_can_open(w, door, prisoner));
  // LordJob.CanOpenAnyDoor (a prison break, say).
  s.door_listener.lord_opens = true;
  CHECK(pawn_can_open(w, door, pirate));
  s.door_listener.lord_opens = false;
  // A factionless door opens for any race that can open factionless doors.
  Building& wild_door = s.spawn_building("Door", Cell(8, 5), nullptr, "Steel");
  CHECK(pawn_can_open(w, wild_door, pirate));
  // MapParent.doorsAlwaysOpenForPlayerPawns.
  s.map->conditions.doors_always_open_for_player_pawns = true;
  CHECK(!pawn_can_open(w, door, pirate));
  CHECK(pawn_can_open(w, door, colonist));
}

TEST_CASE("PawnCanOpen for animals, wild men, entities and machines") {
  DoorScene s;
  World& w = s.world;
  Building& door = s.spawn_building("Door", Cell(5, 5), s.colony, "Steel");
  Building& gate = s.spawn_building("FenceGate", Cell(7, 5), s.colony, "WoodLog");
  Building& flap = s.spawn_building("AnimalFlap", Cell(9, 5), s.colony, "Cloth");
  Building& wild_door = s.spawn_building("Door", Cell(11, 5), nullptr, "Steel");
  // A roamer is fence-blocked: only a door with roamerCanOpen lets it through.
  Pawn& muffalo = s.make_pawn("Muffalo", s.colony);
  REQUIRE(fence_blocked(muffalo));
  CHECK(!pawn_can_open(w, door, muffalo));
  CHECK(!pawn_can_open(w, gate, muffalo));
  CHECK(pawn_can_open(w, flap, muffalo));
  CHECK(!pawn_can_open(w, wild_door, muffalo));
  s.map->conditions.doors_always_open_for_player_pawns = true;
  CHECK(pawn_can_open(w, gate, muffalo));
  s.map->conditions.doors_always_open_for_player_pawns = false;
  // A wild animal: MachinesLike refuses a factionless non-humanlike.
  Pawn& wild_muffalo = s.make_pawn("Muffalo", nullptr);
  CHECK(!pawn_can_open(w, flap, wild_muffalo));
  Pawn& husky = s.make_pawn("Husky", nullptr);
  CHECK(!pawn_can_open(w, door, husky));
  CHECK(pawn_can_open(w, wild_door, husky));
  CHECK(pawn_can_open(w, door, s.make_pawn("Husky", s.colony)));
  // Fleshbeasts cannot open factionless doors.
  CHECK(!pawn_can_open(w, wild_door, s.make_pawn("Fingerspike", nullptr)));

  // WildManUtility.WildManShouldReachOutsideNow opens any door until the wild
  // man has reached outside, or for a captured one, once released.
  Pawn& wild_man = s.make_pawn("WildMan", nullptr);
  CHECK(pawn_can_open(w, door, wild_man));
  s.door_listener.wild_man_reached_outside = true;
  CHECK(!pawn_can_open(w, door, wild_man));
  s.door_listener.wild_man_reached_outside = false;
  wild_man.guest_status = GuestStatus::Prisoner;
  wild_man.host_faction = s.colony->id;
  CHECK(!pawn_can_open(w, door, wild_man));
  wild_man.released = true;
  CHECK(pawn_can_open(w, door, wild_man));

  // PawnKindDef.canOpenAnyDoor and canOpenDoors.
  CHECK(pawn_can_open(w, door, s.make_pawn("Revenant", nullptr)));
  CHECK(pawn_can_open(w, door, s.make_pawn("Drone_Hunter", s.pirates)));
  CHECK(!pawn_can_open(w, door, s.make_pawn("Drone_Wasp", s.colony)));

  // A mechanoid opens the doors of factions that are not hostile to its own.
  Faction& mechanoids = w.make_faction(&s.pack->get<FactionDef>("Mechanoid"), "Mechanoids");
  set_relation(*s.colony, mechanoids, -100, FactionRelationKind::Hostile);
  CHECK(!pawn_can_open(w, door, s.make_pawn("Mech_Scyther", &mechanoids)));
  CHECK(pawn_can_open(w, door, s.make_pawn("Mech_Scyther", s.colony)));
}

TEST_CASE("CanPhysicallyPass, BlocksPawn and FireBulwark of a door") {
  DoorScene s;
  World& w = s.world;
  Building& door = s.spawn_building("Door", Cell(5, 5), s.colony, "Steel");
  Pawn& colonist = s.make_pawn("Colonist", s.colony);
  Pawn& pirate = s.make_pawn("Mercenary_Gunner", s.pirates);
  Pawn& wild_muffalo = s.make_pawn("Muffalo", nullptr);
  CHECK(can_physically_pass(w, door, colonist));
  CHECK(!can_physically_pass(w, door, pirate));
  CHECK(!blocks_pawn(w, door, colonist));
  CHECK(blocks_pawn(w, door, pirate));
  CHECK(fire_bulwark(door));
  start_manual_open_by(w, door);
  // Open and not closing soon: free passage for anyone.
  CHECK(free_passage(w, door));
  CHECK(can_physically_pass(w, door, pirate));
  CHECK(can_physically_pass(w, door, wild_muffalo));
  CHECK(!blocks_pawn(w, door, pirate));
  CHECK(!fire_bulwark(door));
  // Open but closing soon: a hostile pawn still passes, a wild animal that is
  // not hostile does not.
  run_ticks(w, 44);
  CHECK(!free_passage(w, door));
  CHECK(can_physically_pass(w, door, pirate));
  CHECK(!can_physically_pass(w, door, wild_muffalo));

  // Thing.BlocksPawn for other things: impassable, or a fence to a
  // fence-blocked pawn.
  Building& wall = s.spawn_building("Wall", Cell(9, 9), s.colony, "Steel");
  Building& fence = s.spawn_building("Fence", Cell(11, 9), s.colony, "WoodLog");
  CHECK(blocks_pawn(w, wall, colonist));
  CHECK(fire_bulwark(wall));
  CHECK(blocks_pawn(w, fence, wild_muffalo));
  CHECK(!blocks_pawn(w, fence, colonist));
  CHECK(!fire_bulwark(fence));
  CHECK_THROWS_AS(door_power_on(wall), std::logic_error);
}

TEST_CASE("a vac barrier is always open and gives free passage") {
  DoorScene s;
  World& w = s.world;
  Building& barrier = s.spawn_building("VacBarrier", Cell(5, 5), s.colony);
  CHECK(barrier.door->open);
  CHECK(free_passage(w, barrier));
  CHECK(blocked_open_momentary(barrier));
  const int ticks_until_close = barrier.door->ticks_until_close;
  run_ticks(w, 400);
  CHECK(barrier.door->open);
  CHECK_EQ(barrier.door->ticks_until_close, ticks_until_close);
  CHECK_THROWS_AS(toggle_hold_open(w, barrier), std::logic_error);
}

TEST_CASE("jammed and hackable doors throw at spawn, and so do rules that read an unspawned door's map") {
  DoorScene s;
  World& w = s.world;
  Thing& gray = s.make("GrayDoor", "Steel");
  CHECK_THROWS_AS(spawn(w, gray, Cell(5, 5)), std::logic_error);
  CHECK(!gray.spawned);
  Thing& blast = s.make("AncientBlastDoor");
  CHECK_THROWS_AS(spawn(w, blast, Cell(8, 5)), std::logic_error);
  CHECK(!blast.spawned);
  // BlockedOpenMomentary and DoorOpen read the map of a spawned door.
  Building& door = *as_building(s.make("Door", "Steel"));
  CHECK_THROWS_AS(blocked_open_momentary(door), std::logic_error);
  CHECK_THROWS_AS(start_manual_open_by(w, door), std::logic_error);
  CHECK(!door.door->open);
  CHECK(will_close_soon(w, door));
}

TEST_CASE("the map's sight version grows when an edifice, a cover thing or a door's open state changes, and only then") {
  DoorScene s;
  World& w = s.world;
  const Map& map = *s.map;
  std::uint64_t version = map.sight_version();
  const auto changed = [&] {
    const bool grew = map.sight_version() > version;
    version = map.sight_version();
    return grew;
  };
  // A colonist has no fillage and is no edifice: spawning and moving it leave
  // the grids as they were.
  Pawn& pawn = s.spawn_pawn("Colonist", s.colony, Cell(2, 2));
  CHECK(!changed());
  set_position(pawn, Cell(2, 3));
  CHECK(!changed());
  // A wall enters the edifice grid and, at fillPercent 1, the cover grid.
  Building& wall = s.spawn_building("Wall", Cell(8, 8), s.colony, "Steel");
  CHECK(changed());
  // A granite chunk (fillPercent 0.5) is no edifice but enters the cover
  // grid, and leaves it when it despawns.
  Thing& chunk = s.spawn_new("ChunkGranite", Cell(10, 10));
  CHECK(changed());
  despawn(w, chunk);
  CHECK(changed());

  Building& door = s.spawn_building("Door", Cell(5, 5), s.colony, "Steel");
  CHECK(changed());
  start_manual_open_by(w, door);
  CHECK(door.door->open);
  CHECK(changed());
  // DoorOpen on an open door only resets the close delay, to 110 ticks.
  start_manual_open_by(w, door);
  CHECK_EQ(door.door->ticks_until_close, 110);
  CHECK(!changed());
  run_ticks(w, 109);
  CHECK(door.door->open);
  CHECK(!changed());
  run_ticks(w, 1);
  CHECK(!door.door->open);
  CHECK(changed());
  despawn(w, wall);
  CHECK(changed());
}
