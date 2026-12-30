#pragma once

// Arena maps. The game's map generator is not ported: a procedural arena is
// the sim's own layout, built as a MapPlan (map_file.hpp) from a MapSpec and
// one Rand, and every map, generated or loaded from an rwsim-map-1 file,
// reaches the World through materialize_map, which spawns it through world's
// API and derives the placement zones.
//
// The six skirmish generators lay out the west half of the map, which runs
// from x = 0 to (size + 1) / 2 - 1 (the odd middle column belongs to both
// halves); with mirror the east half is its reflection across the vertical
// midline, otherwise the east half is laid out again with its own draws and
// reflected. Their structures leave the six-cell side zones empty, and
// reachability between the zones is guaranteed for a humanlike pawn with every
// door closed (through a door or a gap):
//   - open: terrain only;
//   - scattered_cover: chunks, sandbag lines and short granite walls, each
//     with a free ring around it so no piece encloses ground;
//   - walls_and_doors: a granite wall line across the map in each half with
//     door_count steel doors, plus scattered cover; defended, sandbags fill
//     each line two and three rows to either side of every door (firing
//     slits), and the east line is the colony's: its defender zone is the
//     cells right behind its slits, the colony centre their middle, and the
//     raid's edge the east one;
//   - rooms: room_count granite rooms in each half, door_count steel doors
//     each, roofed inside;
//   - chokepoint: a granite wall down the middle with one three-cell gap,
//     sandbags flanking it, plus scattered cover;
//   - trees: oaks with chance tree_density on each field cell.
// The two raid generators build a defended base:
//   - killbox: a granite perimeter with a single one-cell-wide funnel
//     corridor ending in a one-cell gap (the melee-block choke), a killzone, a
//     sandbag and barricade firing line with mini-turrets behind it, a wooden
//     flank section in the north wall and a wooden back door in the east
//     wall, and a roofed core holding a chemfuel generator, batteries and a
//     wooden storeroom;
//   - bunker_breach: a compound split into rooms (two or three by two) joined
//     by doors set at the room corners, steel exterior doors, every door open
//     and held open (a base whose colonists left the doors open behind them,
//     so a raid walks in and the fight goes on room to room through the
//     corner doorways), sandbags inside, roofed rooms, and a generator,
//     batteries and mini-turrets outside.
// A raid base whose spec names an embrasure (MapSpec::embrasure: an
// impassable building with partial cover, which shots pass over) builds it of
// granite blocks: the killbox's firing line has embrasures for barricades
// toward its corners; the bunker has two in the middle of each exterior wall
// of each room, and its defenders stand right inside them. A spec's turret
// count (MapSpec::turrets) spaces the killbox's turrets evenly along its
// firing line and takes the bunker's corners in the order north-west,
// south-east, north-east, south-west.
// A turret stands ready: powered, its barrel full (CompRefuelable) or, a
// Combat Extended turret, its magazine full (PlannedThing::ammo_ratio).
// Walls, doors, embrasures, sandbags, barricades, turrets and power belong to
// the defender (MapOwner::Defender), chunks and trees to nobody. A skirmish
// arena declares an empty defender zone, but for a defended walls_and_doors
// arena; the raid bases list theirs (the cells behind the killbox's firing
// line, the bunker's rooms or the cells inside its embrasures) with the
// colony centre.

#include <filesystem>
#include <string>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/scenario/map_file.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {

class Rand;
class World;

namespace scenario {

// The depth of the west and east placement zones.
inline constexpr int kSideZoneDepth = 6;

// The factions that own a map's defender and attacker things; kNoFaction
// leaves them factionless.
struct ArenaOwners {
  FactionId defender = kNoFaction;
  FactionId attacker = kNoFaction;
};

struct TaggedThing {
  ThingId thing = kNoThing;
  std::string tag;
  friend bool operator==(const TaggedThing&, const TaggedThing&) = default;
};

// What a built map gives placement, the lords and the env.
struct ArenaLayout {
  IntVec2 size;
  // The east half reflects the west half cell for cell.
  bool mirrored = false;
  // Standable cells of the six-cell zones along the west and east edges, in
  // row-major order.
  std::vector<Cell> west_zone;
  std::vector<Cell> east_zone;
  // The defender cells, in row-major order: the map's own list (each must be
  // standable and reachable from the attacker edges through PassDoors), or
  // else the standable cells of the rect around the defender's buildings that
  // the attacker edges reach that way; empty without defender buildings.
  std::vector<Cell> defender_zone;
  // The edges raiders may enter from; all four unless the map limits them.
  std::vector<Rot4> attacker_edges;
  // The map's colony centre, else the centre of the rect around the defender's
  // buildings; invalid without either.
  Cell colony_center = Cell::invalid();
  ArenaFeatures features;
  std::vector<TaggedThing> tagged_things;
  // The map's things in plan order.
  std::vector<ThingId> things;
  // Loaded map-file transform state so explicit spec cells and edges follow
  // MapSpec::dihedral_transform.
  IntVec2 untransformed_size;
  int dihedral_transform = 0;

  Cell transform_spec_cell(Cell c) const {
    return dihedral_transform != 0 ? transform_cell(c, untransformed_size, dihedral_transform) : c;
  }
  Rot4 transform_spec_rot(Rot4 rot) const {
    return dihedral_transform != 0 ? transform_rot(rot, dihedral_transform) : rot;
  }
};

// The most rooms one half of the rooms generator holds at the size.
int max_room_count(int size);

// A raid base's turrets (MapSpec::turrets): the killbox's own count,
// clamp(size / 20, 2, 5), and the bunker's 2; at most 5 along the killbox's
// firing line and 4 off the bunker's corners. 0 for the other generators.
int default_turret_count(ArenaGenerator generator, int size);
int max_turret_count(ArenaGenerator generator);

// The plan of a procedural arena (the spec's generator, size, parameters,
// mirror and terrain). Draws from rand: build_scenario opens
// world.rand(rng_purpose::kArena, ThingId{0}) at tick 0 (rng_purposes.hpp).
// Throws std::invalid_argument for a spec without a generator.
MapPlan generate_arena_plan(const DataPack& pack, const MapSpec& map, Rand& rand);

// World::create_map with the plan's size, the terrain of every cell that is
// not Soil (TerrainGrid.SetTerrain), the roofs, then each thing in plan order:
// make_thing with its stuff, the owner's faction, its hit points, power, fuel
// and door state (open, fully, as a loaded save's; held open), and spawn at
// its position and rotation. Then the zones
// (ArenaLayout). Throws std::invalid_argument for an explicit defender cell
// that is not standable or that the attacker edges cannot reach.
// build_scenario spawns the pawns, then Simulation::start runs Map.FinalizeInit
// and the first Map.MapUpdate.
ArenaLayout materialize_map(World& world, const MapPlan& plan, const ArenaOwners& owners);

// The scenario's map in the world: a generated arena (generate_arena_plan,
// mirrored as the spec says), or the map file resolved under data_dir
// (resolve_map_path) and transformed (transform_map_plan).
ArenaLayout generate_arena(World& world, const MapSpec& map, const ArenaOwners& owners, Rand& rand,
                           const std::filesystem::path& data_dir);

}  // namespace scenario
}  // namespace rwsim
