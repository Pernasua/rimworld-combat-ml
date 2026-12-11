#pragma once

// Verse.GlowGrid with the light flood of Verse.Glow (ComputeGlowGridsJob,
// GlowLight, GlowUniqueState, GlowCellComparer, LocalGlowArea): the map's lights
// in registration order, the light blockers, and the glow accumulated from the
// lights with and without cave plants. The game runs the flood and the combine
// as parallel jobs; each light's flood is independent and each cell combines the
// lights in list order, so running them in sequence gives the same colours.
//
// Changes take effect in glow_grid_update_first, which Map::map_update runs once
// per frame; ground_glow_at and the other reads see the grid as of the last
// update and never recompute.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rwsim/core/color.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/world/cell_indices.hpp"

namespace rwsim {

class Map;
struct Thing;

// Verse.PsychGlow.
enum class PsychGlow : std::uint8_t { Dark, Lit, Overlit };

class GlowGrid {
 public:
  // GlowGrid.MaxLightDiameter: the flood buffers hold 81 x 81 cells
  // (GlowGrid.MaxLightCells), so a light's radius is at most 40.
  static constexpr int kMaxLightDiameter = 81;

  // Reads the map's roof grid, terrain grid and MapConditions::sky_glow.
  explicit GlowGrid(const Map& map);
  GlowGrid(const GlowGrid&) = delete;
  GlowGrid& operator=(const GlowGrid&) = delete;

  // GlowGrid.GroundGlowAt: on an unroofed cell (unless ignore_sky) the sky
  // glow, MapConditions::sky_glow (SkyManager.CurSkyGlow), which is the answer
  // when it is 1 or more; otherwise 1 on an overlit cell, else the larger of the
  // sky glow and the brightest accumulated channel / 255 * 3.6 capped at 0.5.
  float ground_glow_at(Cell c, bool ignore_cave_plants = false, bool ignore_sky = false) const;
  // GlowGrid.PsychGlowAt and PsychGlowAtGlow.
  PsychGlow psych_glow_at(Cell c) const;
  static PsychGlow psych_glow_at_glow(float glow);
  // GlowGrid.GetAccumulatedGlowAt (private in the game, read by VisualGlowAt
  // and GroundGlowAt): the colour summed from the lights, alpha 1 on an overlit
  // cell, black on terrain that exposes to vacuum.
  Color32 accumulated_glow_at(Cell c, bool ignore_cave_plants = false) const;

  // GlowGrid.RegisterGlower and DeRegisterGlower, which CompGlower.UpdateLit
  // calls. register_glower throws std::logic_error for a thing without
  // CompProperties_Glower. The light keeps the position, radius and colour it
  // was registered with; registering a registered glower again or
  // deregistering one that is not registered does nothing.
  void register_glower(const Thing& glower);
  void deregister_glower(const Thing& glower);
  // GlowGrid.litGlowers.Contains: whether the grid holds the glower's light.
  bool is_lit_glower(const Thing& glower) const;
  // GlowGrid.RegisterTerrain and DeregisterTerrain, which
  // TerrainGrid.SetTerrain calls for terrain with a glow radius.
  void register_terrain(Cell c);
  void deregister_terrain(Cell c);

  // GlowGrid.DirtyCell: the cell is combined again at the next update. Before
  // the first update every cell is, and this does nothing.
  void dirty_cell(Cell c);
  // GlowGrid.LightBlockerAdded and LightBlockerRemoved, which
  // Building.SpawnSetup and DeSpawn call per occupied cell of a def with
  // blockLight. The lights whose area holds the cell flood again.
  void light_blocker_added(Cell c);
  void light_blocker_removed(Cell c);

  // GlowGrid.GlowGridUpdate_First: floods the dirty lights, then combines the
  // dirty cells (every cell the first time).
  void glow_grid_update_first();

 private:
  // Verse.Glow.GlowLight with its LocalGlowArea colours.
  struct Light {
    float overlight_radius = 0.0f;
    float glow_radius = 0.0f;
    ColorInt glow_color;
    bool is_cave_plant = false;
    bool is_terrain = false;
    Cell position;
    // GlowLight.radius: the glow radius rounded up; the area's start is the
    // position less this on both axes.
    int radius = 0;
    int diameter = 0;
    // GlowLight.id: the glower's thingIDNumber, or the cell index of terrain.
    int id = 0;
    bool dirty = true;
    // LocalGlowArea.colors: diameter x diameter, alpha holding the distance.
    std::vector<Color32> colors;

    CellRect affected_rect() const { return CellRect(position.x - radius, position.z - radius, diameter, diameter); }
    // GlowLight.DeltaToLocalIndex: row-major in the area without a range check,
    // so a delta past the area's side reads the next row as the game does.
    int delta_to_local_index(Cell delta) const { return (radius + delta.z) * diameter + (radius + delta.x); }
  };

  Light make_light(Cell position, float glow_radius, ColorInt glow_color) const;
  void add_light(Light light);
  void remove_light(std::size_t index);
  void flood(Light& light) const;
  void combine_colors(bool all_dirty);
  void dirty_lights_around(Cell c);

  const Map* map_;
  CellIndices indices_;
  std::vector<Light> lights_;
  std::vector<bool> light_blockers_;
  std::vector<bool> dirty_cells_;
  std::vector<Color32> accumulated_glow_;
  std::vector<Color32> accumulated_glow_no_cave_plants_;
  bool any_dirty_cell_ = true;
  bool any_dirty_light_ = false;
  bool has_run_initially_ = false;
};

}  // namespace rwsim
