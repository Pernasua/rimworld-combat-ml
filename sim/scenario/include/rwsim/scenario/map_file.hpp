#pragma once

// The rwsim-map-1 format (docs/scenario.md): a map as terrain, roofs, things
// and placement zones, in memory as a MapPlan. The procedural arenas
// (arena.hpp) build a MapPlan too, so every map reaches the World through one
// path (materialize_map). A plan holds resolved defs; loading validates every
// def and stuff against the pack and throws std::invalid_argument naming the
// offending value. The eight dihedral transforms (four quarter turns, each
// with or without a mirror) turn one layout into eight.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

class DataPack;

namespace scenario {

inline constexpr std::string_view kMapFormat = "rwsim-map-1";

// The side that owns a thing; the scenario resolves it to a faction
// (ArenaOwners, arena.hpp).
enum class MapOwner : std::uint8_t { Neutral, Defender, Attacker };

// A thing a building holds when the fight starts: its def and stuff, made at
// full hit points.
struct PlannedContent {
  const ThingDef* def = nullptr;
  const ThingDef* stuff = nullptr;

  friend bool operator==(const PlannedContent&, const PlannedContent&) = default;
};

// One thing of the map: its def and stuff, the position and rotation GenSpawn
// takes, its owner, and the state the scenario sets before the fight starts.
struct PlannedThing {
  const ThingDef* def = nullptr;
  const ThingDef* stuff = nullptr;
  Cell position;
  Rot4 rotation;
  MapOwner owner = MapOwner::Neutral;
  // Thing.HitPoints as a share of MaxHitPoints, in (0, 1]; full when absent.
  std::optional<float> hp_ratio;
  // CompPowerTrader.PowerOn (Building::power_on); make_thing's value when absent.
  std::optional<bool> power_on;
  // CompRefuelable.fuel as a share of fuelCapacity, in [0, 1].
  std::optional<float> fuel_ratio;
  // Under Combat Extended, a turret whose gun has CompAmmoUser
  // (Building_TurretGunCE): CompAmmoUser.curMagCount as a share of the gun's
  // magazine (MagSize), in [0, 1], of its selected round, as a save holds it.
  // Absent, the turret keeps what its first spawn gives it: a full magazine
  // unless it is the player's (Building_TurretGunCE.SpawnSetup).
  std::optional<float> ammo_ratio;
  // Building_Door.openInt as a save holds it (DoorState::open): an open door
  // spawns fully open, its ticksSinceOpen at TicksToOpenNow as
  // Building_Door.ExposeData sets it on load; held open, it stays open and
  // gives free passage.
  std::optional<bool> open;
  // Building_Door.holdOpenInt (DoorState::hold_open).
  std::optional<bool> hold_open;
  // A designer's tag for the env (for example "high_value"); empty for none.
  std::string value_tag;
  // A Building_OutfitStand's innerContainer as a save holds it, in order:
  // apparel that can all be worn together on a human body and at most one
  // weapon, each allowed by the stand's storage settings.
  std::vector<PlannedContent> contents;
  // The ThingCategoryDefs an outfit stand's storage settings allow beyond its
  // def's defaultStorageSettings (StorageSettings.filter.SetAllow), for
  // example Weapons (OutfitStandState::allowed_categories).
  std::vector<std::string> storage_allow;

  friend bool operator==(const PlannedThing&, const PlannedThing&) = default;
};

// Whether the cell lies on the map edge that faces the direction: north is
// the row z = size.z - 1, east the column x = size.x - 1 (the edges of
// CellFinder.RandomEdgeCell(Rot4, Map)).
bool on_map_edge(Cell c, IntVec2 size, Rot4 edge);

// The placement zones a map declares; an absent zone is derived when the map
// is materialized (arena.hpp).
struct MapZones {
  std::optional<std::vector<Cell>> defender_cells;
  // Map edges as the direction they face: north is the row z = size.z - 1.
  std::optional<std::vector<Rot4>> attacker_edges;
  std::optional<Cell> colony_center;

  friend bool operator==(const MapZones&, const MapZones&) = default;
};

// Cells a procedural generator reports about its layout, for the env's
// objective and breach candidates and for tests. A map file has none.
struct ArenaFeatures {
  // The killbox's corridor cells, ending with the entrance gap in the wall.
  std::vector<Cell> funnel;
  // One-cell doorways and gaps a melee pawn can hold.
  std::vector<Cell> chokes;
  // Standable cells right behind the sandbag and barricade firing line.
  std::vector<Cell> firing_line;
  // Weak flank wall cells and back or exterior doors.
  std::vector<Cell> breach_points;

  friend bool operator==(const ArenaFeatures&, const ArenaFeatures&) = default;
};

struct MapPlan {
  std::string name;
  std::string source;
  IntVec2 size;
  const TerrainDef* default_terrain = nullptr;
  bool in_vacuum = false;
  // One entry per cell in CellIndices order (index z * size.x + x).
  std::vector<const TerrainDef*> terrain;
  std::vector<const TerrainDef*> foundations;
  std::vector<const RoofDef*> roofs;
  // In spawn order.
  std::vector<PlannedThing> things;
  MapZones zones;
  ArenaFeatures features;

  int index_of(Cell c) const { return c.z * size.x + c.x; }
  const TerrainDef* terrain_at(Cell c) const { return terrain.at(static_cast<std::size_t>(index_of(c))); }
  const TerrainDef* foundation_at(Cell c) const {
    return foundations.empty() ? nullptr : foundations.at(static_cast<std::size_t>(index_of(c)));
  }
  const RoofDef* roof_at(Cell c) const { return roofs.at(static_cast<std::size_t>(index_of(c))); }

  friend bool operator==(const MapPlan&, const MapPlan&) = default;
};

// An empty plan of the size: every cell default_terrain, no roof, no thing.
MapPlan make_empty_plan(IntVec2 size, const TerrainDef& default_terrain);

// Whether the def is a turret whose gun has CompProperties_AmmoUser (the
// Combat Extended pack's Building_TurretGunCE guns): the things ammo_ratio
// applies to.
bool turret_gun_uses_ammo(const ThingDef& def);

// The occupied rect of a planned thing (GenAdj.OccupiedRect).
CellRect occupied_rect(const PlannedThing& thing);

// The rules every plan keeps; throws std::invalid_argument naming the thing
// or cell: a positive size with matching grids; things of category Building,
// Plant or Item; stuff exactly when the def is made from stuff, of a category
// the def accepts (StuffProperties.CanMake); a rotation of defaultPlacingRot
// for a def that cannot rotate unless it is a non-square building; footprints
// inside the map that share no cell; hp_ratio in (0, 1] on a def with hit
// points; power_on only with a CompPowerTrader; fuel_ratio in [0, 1] only with
// a CompRefuelable; ammo_ratio in [0, 1] only on a turret whose gun has
// CompAmmoUser; open and hold_open only on a door; value tags of lowercase letters,
// digits and underscores; contents and storage_allow only on an outfit stand
// (Building_OutfitStand), each content apparel or a weapon with the stuff
// rules of a thing; zone cells inside the map and distinct edges.
void validate_map_plan(const MapPlan& plan);
// The rules of the outfit stands' contents that read the pack: storage_allow
// names ThingCategoryDefs, the stand's settings with them allowed accept each
// content (stand_settings_allow), its apparel can all be worn together on a
// human body (HasRoomForApparelOfDef) and it holds at most one weapon. Throws
// std::invalid_argument.
void validate_outfit_stands(const MapPlan& plan, const DataPack& pack);

// Reads and validates an rwsim-map-1 document. Unknown keys, unknown def
// names, duplicate terrain or roof cells and the rules of validate_map_plan
// and validate_outfit_stands throw std::invalid_argument.
MapPlan map_plan_from_json(const Json& json, const DataPack& pack);
// The plan as an rwsim-map-1 document: terrain and roofs listed in row-major
// order for the cells that differ from the default, optional fields only when
// set, rot only when not north. Features are not part of the format.
Json map_plan_to_json(const MapPlan& plan);
// Parses the file at path; errors name the path.
MapPlan load_map_file(const std::filesystem::path& path, const DataPack& pack);
// A scenario's map_file: absolute as given, otherwise relative to the
// repository's data directory (data/maps/train/x.json is "maps/train/x.json").
std::filesystem::path resolve_map_path(std::string_view map_file, const std::filesystem::path& data_dir);

// The dihedral transforms 0 to 7: transform t mirrors x (x to size.x - 1 - x)
// when t >= 4, then turns the map t % 4 quarter turns clockwise, each taking
// (x, z) to (z, size.x - 1 - x) and swapping the sides. Transform 0 is the
// identity; each mirroring transform is its own inverse.
inline constexpr int kDihedralTransforms = 8;
IntVec2 transformed_size(IntVec2 size, int transform);
Cell transform_cell(Cell c, IntVec2 size, int transform);
// The facing of a rotated thing or a map edge: a mirror swaps east and west,
// a quarter turn clockwise adds one.
Rot4 transform_rot(Rot4 rot, int transform);
int inverse_dihedral_transform(int transform);
// The plan under a transform. Each thing covers the transformed cells of its
// old footprint; its rotation follows the transform, except that a def that
// cannot rotate keeps defaultPlacingRot when it is square or not a building
// (the rule RimWorld.Planet.Gravship.GetPlacementValues applies to a landing
// gravship), its centre moving so the footprint still lands on those cells.
MapPlan transform_map_plan(const MapPlan& plan, int transform);

}  // namespace scenario
}  // namespace rwsim
