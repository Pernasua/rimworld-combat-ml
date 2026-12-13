#pragma once

// Verse.AI.AvoidGrid: the per-cell weight (0 to 255) the path finder adds for
// pawns that avoid the player's dangerous turrets. Each cell a combat-dangerous
// colony turret can see within its range plus 4 gets 45 per turret, and an
// edifice next to such a cell takes the largest weight around it.
// PawnUtility.TryGetAvoidGrid (try_get_avoid_grid) picks the pawns that use
// it. 1.6 has no trap term: traps act through
// Building_Trap.PathFindCostFor and the pawn's knowledge of them instead.

#include <cstdint>
#include <vector>

#include "rwsim/core/types.hpp"

namespace rwsim {

class Map;
class World;
struct Building;
struct Pawn;

class AvoidGrid {
 public:
  // Every weight starts at 0 and the grid starts dirty (Map::finalize_init
  // regenerates it).
  explicit AvoidGrid(const Map& map);

  // AvoidGrid.Grid: the weights, regenerated first when the grid is dirty.
  const std::vector<std::uint8_t>& grid();
  // AvoidGrid's indexer: the stored weight, without regenerating.
  std::uint8_t operator[](Cell c) const;
  const std::uint8_t* raw_data() const noexcept { return grid_.data(); }

  // AvoidGrid.Regenerate: clears the grid, prints every combat-dangerous
  // Building_TurretGun in ListerBuildings.allBuildingsColonist in list order,
  // then expands the weights into the edifices next to them.
  void regenerate();
  // AvoidGrid.Notify_BuildingSpawned and Notify_BuildingDespawned (subscribed
  // to MapEvents.BuildingSpawned and BuildingDespawned): a combat-dangerous
  // building or one that cannot be seen over marks the grid dirty.
  void notify_building_spawned(const Building& building);
  void notify_building_despawned(const Building& building);

 private:
  // AvoidGrid.PrintAvoidGridAroundTurret: the cells of the radial pattern from
  // the gun's minimum range (from the turret's own cell when it is below 1) up
  // to its range plus 4, each in bounds, walkable for the Normal context and in
  // line of sight to the turret, get 45. The gun is the turret def's
  // turretGunDef and its verb the primary one (VerbTracker.PrimaryVerb); a
  // turret without a gun def or a primary verb in the gun's verbs throws
  // std::logic_error (tool verbs are not ported).
  void print_avoid_grid_around_turret(const Building& turret);
  // AvoidGrid.IncrementAvoidGrid: adds, capped at 255.
  void increment_avoid_grid(Cell c, int num);
  // AvoidGrid.ExpandAvoidGridIntoEdifices.
  void expand_avoid_grid_into_edifices();

  const Map* map_;
  std::vector<std::uint8_t> grid_;
  bool grid_dirty_ = true;
};

// PawnUtility.TryGetAvoidGrid: whether the pawn uses its map's avoid grid. A
// spawned pawn of a faction that may use it (FactionDef.canUseAvoidGrid),
// other than the player's and hostile to it, uses it when its kind does
// (PawnKindDef.canUseAvoidGrid), or, with only_if_lord_allows, when its lord's
// current toil does (LordToil.useAvoidGrid, the listener's
// lord_toil_uses_avoid_grid), and always without it.
bool try_get_avoid_grid(const World& world, const Pawn& pawn, bool only_if_lord_allows = true);

}  // namespace rwsim
