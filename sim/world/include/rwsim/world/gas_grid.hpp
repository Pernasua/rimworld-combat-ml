#pragma once

// Verse.GasGrid: the density of each of the four gases in every cell, packed
// into one uint per cell, eight bits a gas at the shift the GasType value
// names. Gas enters through add_gas (GasGrid.AddGas, which GasUtility.AddGas
// wraps): a cell holds at most 255 of a gas and the rest overflows by a flood
// fill into the cells around it that gas can enter. GasGrid.Tick, which game
// runs from Map.MapPostTick, walks the map's shared shuffled cell list
// (Map::cells_in_random_order) with two cursors: dissipation visits
// ceil(area / 64) cells a tick and diffusion ceil(area / 32). Blind smoke never
// diffuses: only overflow spreads it.

#include <array>
#include <cstdint>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/world/cell_indices.hpp"

namespace rwsim {

class Map;
struct Thing;

class GasGrid {
 public:
  // GasGrid.MaxGasPerCell.
  static constexpr int kMaxGasPerCell = 255;
  // The blind smoke a dissipation visit removes from a cell, before the
  // roof factor (GasGrid.TryDissipateGasses); the env estimates a cloud's
  // time left from it.
  static constexpr int kDissipationBlindSmoke = 4;

  // GasGrid's constructor: cycleIndexDiffusion starts at Rand.Range(0, area /
  // 2), drawn from the kWorldGasGridCycleStart stream at the tick the map is
  // made.
  explicit GasGrid(Map& map);
  GasGrid(const GasGrid&) = delete;
  GasGrid& operator=(const GasGrid&) = delete;

  // GasGrid.CalculateGasEffects (anyGasEverAdded): false until gas is added
  // and again after a recheck finds no gas left.
  bool calculate_gas_effects() const { return any_gas_ever_added_; }
  // GasGrid.RecalculateEverHadGas (Map.FinalizeInit and every 600 map hash
  // ticks of Tick).
  void recalculate_ever_had_gas();

  // GasGrid.Tick: nothing without gas; else dissipation over the next
  // ceil(area / 64) shuffled cells, diffusion over the next ceil(area / 32)
  // (each Shuffle of the four cardinal directions draws from the tick's
  // kWorldGasDiffusion stream), then the recheck on Map.IsHashIntervalTick(600).
  void tick();

  // GasGrid.AnyGasAt: any gas in the cell.
  bool any_gas_at(Cell c) const { return density_[index(c)] != 0; }
  // GasGrid.DensityAt and IntVec3.GasDensity: 0 to 255.
  std::uint8_t density_at(Cell c, GasType gas) const { return density_at(index(c), gas); }
  // GasGrid.DensityPercentAt: the density over 255.
  float density_percent_at(Cell c, GasType gas) const;
  // IntVec3.AnyGas (GasUtility.AnyGas): the gas's density is above 0.
  bool any_gas(Cell c, GasType gas) const { return density_at(c, gas) > 0; }
  // GasGrid.GetDirect: the packed densities.
  std::uint32_t get_direct(Cell c) const { return density_[index(c)]; }

  // GasGrid.AddGas (GasUtility.AddGas): nothing for an amount of 0 or less or
  // a cell gas cannot enter; else the cell's density rises to at most 255 and,
  // when can_overflow, what does not fit floods out (Overflow): breadth first
  // from the cell through the cells gas can enter (FloodFiller.FloodFill in
  // GenAdj.CardinalDirectionsAround order, at most
  // GenRadial.NumCellsInRadius(40) cells), each cell taking up to 255 until
  // the amount is spent. Sets CalculateGasEffects.
  void add_gas(Cell c, GasType gas, int amount, bool can_overflow = true);

  // GasGrid.GasCanMoveTo: a cell in bounds whose edifice, if it fills its cell
  // fully, is an open door.
  bool gas_can_move_to(Cell c) const;

  // GasGrid.Notify_ThingSpawned: a spawned thing of full fillage (a wall, a
  // door) clears every gas from the cells it occupies. Thing.SpawnSetup and the
  // Thing.Position setter call it.
  void notify_thing_spawned(const Thing& thing);

  // The state a later tick reads: the cursors, the order the cardinal
  // directions were left in by the last Shuffle (a persistent list in the
  // game), and whether gas was ever added during the fight, which the state
  // hash reads so a fight without gas keeps its digest.
  int cycle_index_diffusion() const { return cycle_index_diffusion_; }
  int cycle_index_dissipation() const { return cycle_index_dissipation_; }
  const std::array<Cell, 4>& cardinal_directions() const { return cardinal_directions_; }
  bool gas_added_this_fight() const { return gas_added_this_fight_; }
  int blind_smoke_cell_count() const { return blind_smoke_cells_; }
  const std::vector<std::uint32_t>& packed_densities() const { return density_; }

 private:
  // The cell's index; throws std::out_of_range for a cell off the map.
  int index(Cell c) const {
    const int i = indices_.cell_to_index(c);
    if (!indices_.contains(i)) throw_off_map(c);
    return i;
  }
  [[noreturn]] static void throw_off_map(Cell c);
  std::uint8_t density_at(int index, GasType gas) const {
    return static_cast<std::uint8_t>((density_[static_cast<std::size_t>(index)] >> static_cast<int>(gas)) & 0xFFu);
  }
  // GasGrid.SetDirect(index, smoke, toxic, rotStink, deadlife): every DLC is
  // active, so no gas is masked out.
  void set_direct(int index, std::uint8_t smoke, std::uint8_t toxic, std::uint8_t rot_stink, std::uint8_t deadlife);
  void overflow(Cell c, GasType gas, int amount);
  void try_dissipate_gases(int index);
  void try_diffuse_gases(Cell c, Rand& rand);

  Map* map_;
  // The map's CellIndices (its size never changes).
  CellIndices indices_;
  std::vector<std::uint32_t> density_;
  int cycle_index_diffusion_ = 0;
  int cycle_index_dissipation_ = 0;
  // GasGrid.cardinalDirections, GenAdj.CardinalDirections at first and
  // shuffled in place by each diffusion.
  std::array<Cell, 4> cardinal_directions_;
  bool any_gas_ever_added_ = false;
  bool gas_added_this_fight_ = false;
  int blind_smoke_cells_ = 0;
  // FloodFiller's traversal grid for Overflow: visited cells, reset after each fill.
  std::vector<std::uint8_t> flood_visited_;
};

}  // namespace rwsim
