#pragma once

// Helpers for the arena, map file and placement tests: a scene with a map
// built from a plan or a spec, and connectivity checks through world's
// traversal rules.

#include <algorithm>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/scenario/arena.hpp"
#include "rwsim/scenario/map_file.hpp"
#include "rwsim/scenario/placement.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "scenario_fixture.hpp"

namespace rwsim::scenario_test {

inline std::string data_dir() { return test::source_path("data"); }

inline Json read_json(std::string_view relative) { return Json::parse(io::read_file(test::source_path(relative))); }

// The owners of the scene's maps: the colony defends, the pirates attack.
inline scenario::ArenaOwners owners_of(const Scene& scene) { return {scene.colony->id, scene.pirates->id}; }

// The cells a cardinal flood reaches from the sources under the traverse
// mode (a diagonal step the path finder takes has both side cells passable,
// so cardinal steps reach the same cells).
inline std::vector<bool> flood(const Map& map, const std::vector<Cell>& sources, TraverseMode mode) {
  const TraverseParms parms = TraverseParms::for_mode(mode);
  const CellIndices& indices = map.cell_indices();
  std::vector<bool> reached(static_cast<std::size_t>(indices.num_grid_cells()), false);
  std::deque<Cell> open;
  for (const Cell c : sources) {
    reached[static_cast<std::size_t>(indices.cell_to_index(c))] = true;
    open.push_back(c);
  }
  while (!open.empty()) {
    const Cell c = open.front();
    open.pop_front();
    for (const Cell offset : gen_adj::kCardinalDirections) {
      const Cell next = c + offset;
      if (!next.in_bounds(map.size())) continue;
      const std::size_t index = static_cast<std::size_t>(indices.cell_to_index(next));
      if (reached[index] || !can_traverse_cell(map, next, parms)) continue;
      reached[index] = true;
      open.push_back(next);
    }
  }
  return reached;
}

inline bool all_reached(const Map& map, const std::vector<bool>& reached, const std::vector<Cell>& cells) {
  for (const Cell c : cells) {
    if (!reached[static_cast<std::size_t>(map.cell_indices().cell_to_index(c))]) return false;
  }
  return true;
}

// The standable cells on the given edges.
inline std::vector<Cell> edge_cells(const Map& map, const std::vector<Rot4>& edges) {
  std::vector<Cell> out;
  const IntVec2 size = map.size();
  for (const Cell c : CellRect::whole_map(size).cells()) {
    const bool on_edge = std::ranges::any_of(edges, [&](Rot4 edge) { return scenario::on_map_edge(c, size, edge); });
    if (on_edge && gen_grid::standable(c, map)) out.push_back(c);
  }
  return out;
}

// The things of the map whose def has the name.
inline std::vector<Thing*> things_of(const World& world, std::string_view def_name) {
  std::vector<Thing*> out;
  for (const auto& thing : world.things()) {
    if (thing->spawned && thing->def->def_name == def_name) out.push_back(thing.get());
  }
  return out;
}

}  // namespace rwsim::scenario_test
