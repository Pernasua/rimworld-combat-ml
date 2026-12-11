#pragma once

// Verse.Map: one map of the fight with its grids and listers. The World owns
// the map (World::create_map); things record the map they are spawned on.

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/attack_target_reservation_manager.hpp"
#include "rwsim/world/avoid_grid.hpp"
#include "rwsim/world/cell_indices.hpp"
#include "rwsim/world/cover_grid.hpp"
#include "rwsim/world/edifice_grid.hpp"
#include "rwsim/world/gas_grid.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/lister_buildings.hpp"
#include "rwsim/world/ce_weather.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/power_net.hpp"
#include "rwsim/world/pawn_destination_reservation_manager.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/region_traverser.hpp"
#include "rwsim/world/roof_grid.hpp"
#include "rwsim/world/terrain_grid.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/world/things_tracker.hpp"

namespace rwsim {

class World;
class VacuumGrid;

// Values the map's systems read from managers that act outside a fight (sky,
// weather, game conditions, the quest that made the map). The scenario sets
// them; each starts at the value the game has with no weather, condition or
// quest in effect.
struct MapConditions {
  // SkyManager.CurSkyGlow.
  float sky_glow = 1.0f;
  // WeatherManager.CurMoveSpeedMultiplier.
  float move_speed_multiplier = 1.0f;
  // WeatherManager.CurWeatherAccuracyMultiplier.
  float weather_accuracy_multiplier = 1.0f;
  // GameCondition_UnnaturalDarkness.UnnaturalDarknessOnMap.
  bool unnatural_darkness = false;
  // GameConditionManager.ElectricityDisabled, such as during a solar flare.
  bool electricity_disabled = false;
  // MapParent.doorsAlwaysOpenForPlayerPawns, which only the sites of two quests
  // set (QuestNode_Root_Hack_WorshippedTerminal, QuestNode_Root_Gravcore_AbandonedSettlement).
  bool doors_always_open_for_player_pawns = false;
  // WindManager.WindSpeed. The game draws it from Perlin noise over the
  // absolute tick, seeded by the map object's runtime hash code (which no
  // fight state determines), times the weather's windSpeedFactor; 0.5 is the
  // noise's centre (ScaleBias(1.5, 0.5) of a Perlin value of 0). Only Combat
  // Extended's rules read it (world/ce_weather.hpp).
  float wind_speed = 0.5f;
};

class Map {
 public:
  // The size must be positive; Soil (TerrainDefOf.Soil) comes from the pack.
  Map(World& world, IntVec2 size);
  ~Map();
  Map(const Map&) = delete;
  Map& operator=(const Map&) = delete;

  World& world() { return *world_; }
  const World& world() const { return *world_; }
  // Map.Size.
  IntVec2 size() const { return cell_indices_.map_size(); }

  const CellIndices& cell_indices() const { return cell_indices_; }
  Pathing& pathing() { return pathing_; }
  const Pathing& pathing() const { return pathing_; }
  // Map.reachability. Its searches fill its cache and mark regions, so the
  // const Map hands it out for queries.
  const Reachability& reachability() const { return reachability_; }
  // Map.regionGrid, regionMaker, regionLinkDatabase, regionDirtyer,
  // regionAndRoomUpdater and RegionTraverser's workers (region_grid.hpp,
  // region_traverser.hpp). A region query rebuilds dirty regions and a
  // traversal marks regions, so a const Map hands them out mutable
  // (docs/ARCHITECTURE.md, World, Decisions).
  RegionGrid& region_grid() const { return region_grid_; }
  RegionMaker& region_maker() const { return region_maker_; }
  RegionLinkDatabase& region_link_database() const { return region_link_database_; }
  RegionDirtyer& region_dirtyer() const { return region_dirtyer_; }
  RegionAndRoomUpdater& region_and_room_updater() const { return region_and_room_updater_; }
  RegionTraverser& region_traverser() const { return region_traverser_; }
  PawnDestinationReservationManager& pawn_destination_reservation_manager() { return destination_reservations_; }
  const PawnDestinationReservationManager& pawn_destination_reservation_manager() const { return destination_reservations_; }
  TerrainGrid& terrain_grid() { return terrain_grid_; }
  const TerrainGrid& terrain_grid() const { return terrain_grid_; }
  ThingGrid& thing_grid() { return thing_grid_; }
  const ThingGrid& thing_grid() const { return thing_grid_; }
  GlowGrid& glow_grid() { return glow_grid_; }
  const GlowGrid& glow_grid() const { return glow_grid_; }
  EdificeGrid& edifice_grid() { return edifice_grid_; }
  const EdificeGrid& edifice_grid() const { return edifice_grid_; }
  CoverGrid& cover_grid() { return cover_grid_; }
  const CoverGrid& cover_grid() const { return cover_grid_; }
  RoofGrid& roof_grid() { return roof_grid_; }
  const RoofGrid& roof_grid() const { return roof_grid_; }
  ListerThings& lister_things() { return lister_things_; }
  const ListerThings& lister_things() const { return lister_things_; }
  ListerBuildings& lister_buildings() { return lister_buildings_; }
  const ListerBuildings& lister_buildings() const { return lister_buildings_; }
  MapPawns& map_pawns() { return map_pawns_; }
  const MapPawns& map_pawns() const { return map_pawns_; }
  AttackTargetsCache& attack_targets_cache() { return attack_targets_cache_; }
  const AttackTargetsCache& attack_targets_cache() const { return attack_targets_cache_; }
  AttackTargetReservationManager& attack_target_reservation_manager() { return attack_target_reservations_; }
  const AttackTargetReservationManager& attack_target_reservation_manager() const { return attack_target_reservations_; }
  AvoidGrid& avoid_grid() { return avoid_grid_; }
  const AvoidGrid& avoid_grid() const { return avoid_grid_; }
  PowerGrid& power_grid() { return power_grid_; }
  const PowerGrid& power_grid() const { return power_grid_; }
  GasGrid& gas_grid() { return gas_grid_; }
  const GasGrid& gas_grid() const { return gas_grid_; }
  // CombatExtended.Utilities.ThingsTracker (world/things_tracker.hpp): made
  // with the map under the Combat Extended ruleset only, null otherwise.
  ThingsTracker* things_tracker() { return things_tracker_ ? &*things_tracker_ : nullptr; }
  const ThingsTracker* things_tracker() const { return things_tracker_ ? &*things_tracker_ : nullptr; }
  // CombatExtended.WeatherTracker (world/ce_weather.hpp): made with the map
  // under the Combat Extended ruleset when the pack set has CE's fire values
  // (the Fire def's FireSpreadExtension), null otherwise.
  CeWeatherTracker* weather_tracker() { return weather_tracker_ ? &*weather_tracker_ : nullptr; }
  const CeWeatherTracker* weather_tracker() const { return weather_tracker_ ? &*weather_tracker_ : nullptr; }

  // Map.cellsInRandomOrder (MapCellsInRandomOrder.GetAll): every cell of the
  // map in Map.AllCells order (row by row from z 0), shuffled once by
  // GenList.Shuffle on the kWorldCellsInRandomOrder stream when first asked
  // for. GasGrid.Tick walks it.
  const std::vector<Cell>& cells_in_random_order() const;

  // BiomeDef.inVacuum is set before materializing an orbital map.
  void enable_vacuum();
  VacuumGrid* vacuum() { return vacuum_.get(); }
  const VacuumGrid* vacuum() const { return vacuum_.get(); }

  // Map.uniqueID: the sim's one map is the first a game makes
  // (UniqueIDsManager.nextMapID starts at 0).
  static constexpr int kUniqueId = 0;
  // Gen.IsHashIntervalTick(Map, interval): (TicksGame +
  // uniqueID.HashOffset()) % interval == 0.
  bool is_hash_interval_tick(int interval) const;

  MapConditions conditions;

  // Grows whenever something GenSight and CoverUtility read changes: the
  // edifice grid, the cover grid or a door's open state. Line of sight and
  // cover between two cells are functions of the map at one sight version, so
  // the env shares them between observations until it changes. A fight's
  // initial door states are set before it starts.
  std::uint64_t sight_version() const { return edifice_grid_.version() + cover_grid_.version() + door_changes_; }
  // Building_Door.DoorOpen or DoorTryClose changed a door's open state.
  void door_opened_or_closed() { ++door_changes_; }

  // The world's part of Map.FinalizeInit (Verse/Map.cs:801), which the
  // game's Simulation::start calls once after the initial spawns, before the first map_update
  // (docs/ARCHITECTURE.md, "Finalize init"), in the game's order:
  // Pathing.RecalculateAllPerceivedPathCosts,
  // RegionAndRoomUpdater.RebuildAllRegionsAndRooms, AvoidGrid.Regenerate,
  // GasGrid.RecalculateEverHadGas, then Thing.PostMapInit for each thing in ListerThings order, which relights a
  // glower (CompGlower.PostMapInit) unless it is a plant (Plant.PostMapInit
  // does not call its base). Throws std::logic_error, before it changes
  // anything, for a spawned pawn that is moving: Pawn.PostMapInit resumes its
  // path (Pawn_PathFollower.TryResumePathingAfterLoading), which the sim has
  // not ported.
  void finalize_init();

  // The world's part of Map.MapUpdate (Verse/Map.cs:1148), which the game runs
  // once per rendered frame and the sim once after every tick (docs/ARCHITECTURE.md,
  // "Map update"): RegionGrid.UpdateClean,
  // RegionAndRoomUpdater.TryRebuildDirtyRegionsAndRooms, then
  // GlowGrid.GlowGridUpdate_First.
  void map_update();

 private:
  World* world_;
  CellIndices cell_indices_;
  Pathing pathing_;
  Reachability reachability_;
  mutable RegionGrid region_grid_;
  mutable RegionMaker region_maker_;
  mutable RegionLinkDatabase region_link_database_;
  mutable RegionDirtyer region_dirtyer_;
  mutable RegionAndRoomUpdater region_and_room_updater_;
  mutable RegionTraverser region_traverser_;
  PawnDestinationReservationManager destination_reservations_;
  ThingGrid thing_grid_;
  GlowGrid glow_grid_;
  TerrainGrid terrain_grid_;
  EdificeGrid edifice_grid_;
  CoverGrid cover_grid_;
  RoofGrid roof_grid_;
  ListerThings lister_things_;
  ListerBuildings lister_buildings_;
  MapPawns map_pawns_;
  AttackTargetsCache attack_targets_cache_;
  AttackTargetReservationManager attack_target_reservations_;
  AvoidGrid avoid_grid_;
  GasGrid gas_grid_;
  PowerGrid power_grid_;
  std::optional<ThingsTracker> things_tracker_;
  std::optional<CeWeatherTracker> weather_tracker_;
  mutable std::vector<Cell> cells_in_random_order_;
  std::uint64_t door_changes_ = 0;
  std::unique_ptr<VacuumGrid> vacuum_;
};

}  // namespace rwsim
