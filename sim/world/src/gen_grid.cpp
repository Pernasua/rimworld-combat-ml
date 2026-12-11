#include "rwsim/world/gen_grid.hpp"

#include <algorithm>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim::gen_grid {

namespace {

bool all_things_standable(Cell c, const Map& map) {
  return std::ranges::all_of(map.thing_grid().things_list_at(c),
                             [](const Thing* t) { return t->def->passability == Traversability::Standable; });
}

}  // namespace

bool in_bounds(Cell c, const Map& map, int contracted_by) {
  const IntVec2 size = map.size();
  return c.x >= contracted_by && c.z >= contracted_by && c.x < size.x - contracted_by && c.z < size.z - contracted_by;
}

bool in_bounds(Vector3 v, const Map& map) {
  const IntVec2 size = map.size();
  return v.x >= 0.0f && v.z >= 0.0f && v.x < static_cast<float>(size.x) && v.z < static_cast<float>(size.z);
}

bool on_edge(Cell c, const Map& map) {
  const IntVec2 size = map.size();
  return c.x == 0 || c.x == size.x - 1 || c.z == 0 || c.z == size.z - 1;
}

bool on_edge(Cell c, const Map& map, Rot4 dir) {
  if (dir == Rot4::north()) return c.z == 0;
  if (dir == Rot4::south()) return c.z == map.size().z - 1;
  if (dir == Rot4::west()) return c.x == 0;
  return c.x == map.size().x - 1;
}

bool walkable_by_normal(Cell c, const Map& map) { return map.pathing().normal().path_grid.walkable(c); }

bool walkable_by_fence_blocked(Cell c, const Map& map) { return map.pathing().fence_blocked().path_grid.walkable(c); }

bool walkable_by(Cell c, const Map& map, const Pawn* pawn) {
  return map.pathing().for_pawn(pawn).path_grid.walkable(c);
}

bool walkable_by_any(Cell c, const Map& map) { return walkable_by_normal(c, map) || walkable_by_fence_blocked(c, map); }

bool walkable(Cell c, const Map& map) { return walkable_by_normal(c, map) && walkable_by_fence_blocked(c, map); }

bool standable(Cell c, const Map& map) { return walkable(c, map) && all_things_standable(c, map); }

bool standable_by(Cell c, const Map& map, const Pawn* pawn) {
  return walkable_by(c, map, pawn) && all_things_standable(c, map);
}

bool standable_by_any(Cell c, const Map& map) { return walkable_by_any(c, map) && all_things_standable(c, map); }

bool impassable(Cell c, const Map& map) {
  return std::ranges::any_of(map.thing_grid().things_list_at_fast(c),
                             [](const Thing* t) { return t->def->passability == Traversability::Impassable; });
}

bool can_be_seen_over(Cell c, const Map& map) { return c.in_bounds(map.size()) && can_be_seen_over_fast(c, map); }

bool can_be_seen_over_fast(Cell c, const Map& map) {
  const Building* edifice = get_edifice(c, map);
  return edifice == nullptr || can_be_seen_over(*edifice);
}

bool can_be_seen_over(const Building& building) {
  return building.def->fillage() != FillCategory::Full || (building.door.has_value() && building.door->open);
}

const std::vector<Thing*>& get_thing_list(Cell c, const Map& map) { return map.thing_grid().things_list_at(c); }

Building* get_edifice(Cell c, const Map& map) { return map.edifice_grid()[c]; }

Building* get_door(Cell c, const Map& map) {
  Building* edifice = get_edifice(c, map);
  return edifice != nullptr && edifice->door.has_value() ? edifice : nullptr;
}

Thing* get_cover(Cell c, const Map& map) { return map.cover_grid()[c]; }

bool filled(Cell c, const Map& map) {
  const Building* edifice = get_edifice(c, map);
  return edifice != nullptr && edifice->def->fillage() == FillCategory::Full;
}

const TerrainDef& get_terrain(Cell c, const Map& map) { return *map.terrain_grid().terrain_at(c); }

const RoofDef* get_roof(Cell c, const Map& map) { return map.roof_grid().roof_at(c); }

bool roofed(Cell c, const Map& map) { return map.roof_grid().roofed(c); }

Thing* get_first_thing(Cell c, const Map& map, const ThingDef& def) {
  for (Thing* thing : get_thing_list(c, map)) {
    if (thing->def == &def) return thing;
  }
  return nullptr;
}

Thing* get_first_item(Cell c, const Map& map) {
  for (Thing* thing : map.thing_grid().things_list_at(c)) {
    if (thing->def->category == ThingCategory::Item) return thing;
  }
  return nullptr;
}

Building* get_first_building(Cell c, const Map& map) {
  for (Thing* thing : map.thing_grid().things_list_at(c)) {
    if (Building* building = as_building(*thing)) return building;
  }
  return nullptr;
}

Pawn* get_first_pawn(Cell c, const Map& map) {
  for (Thing* thing : get_thing_list(c, map)) {
    if (Pawn* pawn = as_pawn(*thing)) return pawn;
  }
  return nullptr;
}

int get_item_count(Cell c, const Map& map) {
  return static_cast<int>(std::ranges::count_if(map.thing_grid().things_list_at(c), [](const Thing* t) {
    return t->def->category == ThingCategory::Item;
  }));
}

int get_max_items_allowed_in_cell(Cell c, const Map& map) {
  const Building* edifice = get_edifice(c, map);
  return edifice != nullptr ? edifice->def->building->max_items_in_cell : 1;
}

bool fogged(Cell c, const Map& map) { return false; }

bool fogged(const Thing& thing) { return false; }

}  // namespace rwsim::gen_grid
