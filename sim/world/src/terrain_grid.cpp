#include "rwsim/world/terrain_grid.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

float terrain_stat_abstract(const TerrainDef& terrain, const StatDef& stat) {
  if (!stat.parts.empty() || !stat.post_process_curve.empty() || !stat.post_process_stat_factors.empty() ||
      stat.round_value) {
    throw std::logic_error("the terrain value of " + stat.def_name + " needs StatWorker parts the sim does not model");
  }
  float value = stat.default_base_value;
  for (const StatModifier& modifier : terrain.stat_bases) {
    if (modifier.stat == &stat) {
      value = modifier.value;
      break;
    }
  }
  return mathf::clamp(value, stat.min_value, stat.max_value);
}

TerrainGrid::TerrainGrid(CellIndices indices, const TerrainDef& soil, const TerrainDef& sand,
                         const ThingGrid& thing_grid, GlowGrid& glow_grid, Pathing& pathing)
    : indices_(indices),
      soil_(&soil),
      sand_(&sand),
      thing_grid_(&thing_grid),
      glow_grid_(&glow_grid),
      pathing_(&pathing),
      top_grid_(static_cast<std::size_t>(indices.num_grid_cells()), nullptr),
      foundation_grid_(top_grid_.size(), nullptr),
      under_grid_(top_grid_.size(), nullptr) {}

const TerrainDef* TerrainGrid::terrain_at(int index) const {
  const TerrainDef* top = top_grid_.at(index);
  const TerrainDef* foundation = foundation_grid_[index];
  if (foundation != nullptr && under_grid_[index] == nullptr) return foundation;
  return top != nullptr ? top : soil_;
}

const TerrainDef* TerrainGrid::foundation_at(int index) const { return foundation_grid_.at(index); }

const TerrainDef* TerrainGrid::under_terrain_at(int index) const { return under_grid_.at(index); }

bool TerrainGrid::can_remove_top_layer_at(Cell c) const {
  const int index = checked_index(c);
  return under_terrain_at(index) != nullptr && top_grid_.at(index)->removable();
}

bool TerrainGrid::can_remove_foundation_at(Cell c) const {
  const TerrainDef* foundation = foundation_at(checked_index(c));
  return foundation != nullptr && foundation->removable();
}

int TerrainGrid::checked_index(Cell c) const {
  if (!c.in_bounds(indices_.map_size())) throw std::out_of_range("terrain cell out of bounds at " + to_string(c));
  return indices_.cell_to_index(c);
}

// TerrainGrid.DoTerrainChangedEffects. Destruction removes a grid entry.
void TerrainGrid::update_plants(Cell c, const TerrainDef& terrain, World* world) const {
  const auto& things = thing_grid_->things_list_at(c);
  for (std::size_t i = things.size(); i > 0; --i) {
    Thing& thing = *things[i - 1];
    if (!thing.def->plant) continue;
    const PlantProperties& plant = *thing.def->plant;
    const bool too_poor = !plant.completely_ignore_fertility && terrain.fertility < plant.fertility_min;
    const bool wrong_tags = !plant.wild_terrain_tags.empty() &&
        std::ranges::none_of(plant.wild_terrain_tags, [&](const auto& tag) { return terrain.has_tag(tag); });
    if (!too_poor && !wrong_tags) continue;
    if (!world) throw std::logic_error("Changing terrain under a plant requires the world at " + to_string(c));
    destroy(*world, thing);
  }
}

void TerrainGrid::terrain_changed(Cell c, const TerrainDef* old, const TerrainDef* current) {
  if (old == current) return;
  ++version_;
  if (old->glow_radius > 0.0f) glow_grid_->deregister_terrain(c);
  if (current->glow_radius > 0.0f) glow_grid_->register_terrain(c);
  // PathGrid notifies the region dirtyer and clears reachability on a walkability change.
  pathing_->recalculate_perceived_path_cost_at(c);
}

void TerrainGrid::set_terrain(Cell c, const TerrainDef* terrain, World* world) {
  const int index = checked_index(c);
  if (terrain == nullptr) throw std::logic_error("SetTerrain to null at " + to_string(c));
  if (terrain->temporary) throw std::logic_error("SetTerrain of temporary terrain " + terrain->def_name + " is deferred");
  if (terrain->is_foundation) {
    set_foundation(c, terrain);
    return;
  }
  update_plants(c, *terrain, world);
  const TerrainDef* old = terrain_at(index);
  const TerrainDef*& top = top_grid_[index];
  const TerrainDef*& under = under_grid_[index];
  if (!terrain->layerable) {
    under = nullptr;
  } else if (under == nullptr) {
    // Verse.TerrainGrid.SetTerrain uses the generator's default under-terrain or Sand.
    under = top != nullptr && (top->exposes_to_vacuum || top->passability != Traversability::Impassable)
                ? top : sand_;
  }
  top = terrain;
  terrain_changed(c, old, terrain_at(index));
}

void TerrainGrid::set_foundation(Cell c, const TerrainDef* foundation) {
  const int index = checked_index(c);
  if (foundation == nullptr || !foundation->is_foundation || foundation->temporary) {
    throw std::logic_error("SetFoundation requires a permanent foundation at " + to_string(c));
  }
  if (under_terrain_at(index) != nullptr) throw std::logic_error("SetFoundation under a floor at " + to_string(c));
  update_plants(c, *foundation, nullptr);
  const TerrainDef* old = terrain_at(index);
  foundation_grid_[index] = foundation;
  terrain_changed(c, old, terrain_at(index));
}

void TerrainGrid::remove_top_layer(Cell c) {
  const int index = checked_index(c);
  if (under_terrain_at(index) == nullptr) {
    remove_foundation(c);
    return;
  }
  const TerrainDef* old = terrain_at(index);
  top_grid_[index] = under_grid_[index];
  under_grid_[index] = nullptr;
  terrain_changed(c, old, terrain_at(index));
}

void TerrainGrid::remove_foundation(Cell c) {
  const int index = checked_index(c);
  const TerrainDef* old = terrain_at(index);
  foundation_grid_[index] = nullptr;
  terrain_changed(c, old, terrain_at(index));
}

void TerrainGrid::notify_terrain_burned(World& world, Cell c) {
  const TerrainDef* foundation = foundation_at(c);
  if (foundation != nullptr &&
      terrain_stat_abstract(*foundation, world.pack().get<StatDef>("Flammability")) > 0.01f) {
    notify_foundation_destroyed(world, c);
    return;
  }
  const TerrainDef* burned = terrain_at(c)->burned_def;
  notify_terrain_destroyed(world, c);
  if (burned != nullptr) set_terrain(c, burned, &world);
}

void TerrainGrid::notify_terrain_destroyed(World& world, Cell c) {
  if (!can_remove_top_layer_at(c)) return;
  const TerrainDef& terrain = *terrain_at(c);
  remove_top_layer(c);
  if (terrain.destroy_buildings_on_destroyed) {
    if (Building* building = gen_grid::get_first_building(c, world.map())) kill(world, *building);
  }
}

void TerrainGrid::notify_foundation_destroyed(World& world, Cell c) {
  const TerrainDef* foundation = foundation_at(c);
  if (foundation == nullptr) return;
  notify_terrain_destroyed(world, c);
  remove_foundation(c);
  if (foundation->destroy_buildings_on_destroyed) {
    if (Building* building = gen_grid::get_first_building(c, world.map())) kill(world, *building);
  }
}

}  // namespace rwsim
