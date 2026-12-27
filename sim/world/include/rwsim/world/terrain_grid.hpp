#pragma once

// Verse.TerrainGrid: natural ground, foundations, and constructed floors.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/cell_indices.hpp"

namespace rwsim {

class GlowGrid;
class Pathing;
class ThingGrid;
class World;

float terrain_stat_abstract(const TerrainDef& terrain, const StatDef& stat);

class TerrainGrid {
 public:
  // soil is TerrainDefOf.Soil; thing_grid is the map's, for the things on a
  // changed cell, glow_grid the map's, for glowing terrain, and pathing the
  // map's, for the path costs of a changed cell.
  TerrainGrid(CellIndices indices, const TerrainDef& soil, const TerrainDef& sand,
              const ThingGrid& thing_grid, GlowGrid& glow_grid,
              Pathing& pathing);

  const TerrainDef* terrain_at(Cell c) const { return terrain_at(indices_.cell_to_index(c)); }
  const TerrainDef* terrain_at(int index) const;
  const TerrainDef* foundation_at(Cell c) const { return foundation_at(indices_.cell_to_index(c)); }
  const TerrainDef* foundation_at(int index) const;
  const TerrainDef* under_terrain_at(Cell c) const { return under_terrain_at(indices_.cell_to_index(c)); }
  const TerrainDef* under_terrain_at(int index) const;
  bool can_remove_top_layer_at(Cell c) const;
  bool can_remove_foundation_at(Cell c) const;

  // Runtime changes need the world for plants that cannot survive the new ground.
  void set_terrain(Cell c, const TerrainDef* terrain, World* world = nullptr);
  void set_foundation(Cell c, const TerrainDef* foundation);
  void remove_top_layer(Cell c);
  void remove_foundation(Cell c);
  void notify_terrain_burned(World& world, Cell c);
  void notify_terrain_destroyed(World& world, Cell c);
  void notify_foundation_destroyed(World& world, Cell c);
  std::uint64_t version() const { return version_; }

 private:
  int checked_index(Cell c) const;
  void update_plants(Cell c, const TerrainDef& terrain, World* world) const;
  void terrain_changed(Cell c, const TerrainDef* old, const TerrainDef* current);

  CellIndices indices_;
  const TerrainDef* soil_;
  const TerrainDef* sand_;
  const ThingGrid* thing_grid_;
  GlowGrid* glow_grid_;
  Pathing* pathing_;
  std::vector<const TerrainDef*> top_grid_;
  std::vector<const TerrainDef*> foundation_grid_;
  std::vector<const TerrainDef*> under_grid_;
  std::uint64_t version_ = 0;
};

}  // namespace rwsim
