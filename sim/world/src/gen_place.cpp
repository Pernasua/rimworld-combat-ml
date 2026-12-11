#include "rwsim/world/gen_place.hpp"

#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/core/dotnet_sort.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/thing_filter.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/outfit_stand.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// GenPlace.PlaceSpotQuality, worst to best.
enum class PlaceSpotQuality : std::uint8_t { Unusable, Awful, Bad, Okay, Perfect };

// GenPlace.PlaceNearMaxRadialCells and PlaceNearMiddleRadialCells.
constexpr float kPlaceNearMaxRadius = 12.9f;
constexpr float kPlaceNearMiddleRadius = 3.0f;

// ThingDef.HasSingleOrMultipleInteractionCells.
bool has_interaction_cells(const ThingDef& def) {
  return def.has_interaction_cell || !def.multiple_interaction_cell_offsets.empty();
}

// The IHaulDestination classes among buildings: Building_Storage,
// Building_Bookcase, Building_OutfitStand and Building_CorpseCasket.
bool is_haul_destination(const Thing& thing) {
  return is_a(thing, "Building_Storage") || is_a(thing, "Building_Bookcase") || is_a(thing, "Building_OutfitStand") ||
         is_a(thing, "Building_CorpseCasket");
}

// IHaulDestination.Accepts. Building_Storage.Accepts: its StorageSettings
// allow the thing (StorageSettings.AllowedToAccept), its own filter (the
// def's defaultStorageSettings, copied at PostMake; empty without them) and
// the parent's (the def's fixedStorageSettings); a fight changes neither and
// links no storage group. Bookcases reject gear through the same filters
// before an accepted book would need the unmodelled container capacity.
bool haul_destination_accepts(const World& world, const Building& destination, const Thing& thing) {
  if (destination.outfit_stand.has_value()) return stand_accepts(world.pack(), destination, thing);
  const bool storage = is_a(destination, "Building_Storage");
  if (storage || is_a(destination, "Building_Bookcase")) {
    const BuildingProperties& building = *destination.def->building;
    if (!building.default_storage_settings.has_value() ||
        !filter_allows(world.pack(), building.default_storage_settings->filter, *thing.def) ||
        (building.fixed_storage_settings.has_value() &&
         !filter_allows(world.pack(), building.fixed_storage_settings->filter, *thing.def))) {
      return false;
    }
    if (storage) return true;
  }
  throw std::logic_error("Placing " + describe(thing) + " asks whether " + describe(destination) +
                         " accepts it (IHaulDestination.Accepts), which the sim does not model");
}

// GenConstruct.NotBlockingAnyInteractionCells for a placed def: no thing next
// to the footprint has an interaction cell inside it, a standable def passing
// any neighbour of another def. The sim makes no blueprints or frames, whose
// built def the game asks instead.
bool not_blocking_any_interaction_cells(const ThingDef& def, Cell center, Rot4 rot, const Map& map) {
  const CellRect rect = gen_adj::occupied_rect(center, rot, def.size);
  for (const Cell c : gen_adj::cells_adjacent_cardinal(center, rot, def.size)) {
    if (!c.in_bounds(map.size())) continue;
    for (const Thing* thing : map.thing_grid().things_list_at(c)) {
      const ThingDef& other = *thing->def;
      if (!has_interaction_cells(other) || (def.passability == Traversability::Standable && &def != &other)) continue;
      // ThingUtility.InteractionCellsWhenAt: the multiple offsets, else the one cell.
      if (!other.multiple_interaction_cell_offsets.empty()) {
        for (const Cell offset : other.multiple_interaction_cell_offsets) {
          if (rect.contains(thing->position + offset.rotated_by(thing->rotation))) return false;
        }
      } else if (rect.contains(interaction_cell_when_at(other, thing->position, thing->rotation, map))) {
        return false;
      }
    }
  }
  return true;
}

// GenSpawn.CanSpawnAt(def, c, map, rot) with canWipeEdifices for a def that is
// no building and has no interaction cells (try_place_thing turns the others
// away). ThingDef.CanSpawnAt allows every cell (no vanilla override). Like
// the game, each footprint cell's test reads the walkability and the things of
// the centre cell.
bool can_spawn_at(const ThingDef& def, Cell c, const Map& map, Rot4 rot) {
  for (const Cell cell : gen_adj::occupied_rect(c, rot, def.size)) {
    if (!cell.in_bounds(map.size())) return false;
    if (!gen_grid::walkable(c, map)) return false;
    for (const Thing* thing : map.thing_grid().things_list_at(c)) {
      if (spawning_wipes(def, *thing->def, true) && !thing->def->destroyable) return false;
    }
  }
  return not_blocking_any_interaction_cells(def, c, rot, map);
}

// GenPlace.PlaceSpotQualityAt with allowStacking. Building's rank (Awful over
// an edifice it would wipe) is not reached: try_place_thing takes no building.
PlaceSpotQuality place_spot_quality_at(const World& world, Cell c, Rot4 rot, const Thing& thing, Cell center,
                                       const std::function<bool(Cell)>& extra_validator) {
  const Map& map = world.map();
  if (!can_spawn_at(*thing.def, c, map, rot)) return PlaceSpotQuality::Unusable;
  if (extra_validator && !extra_validator(c)) return PlaceSpotQuality::Unusable;
  std::vector<Thing*> things;
  for (const Cell cell : gen_adj::occupied_rect(c, rot, thing.def->size)) {
    const std::vector<Thing*>& list = map.thing_grid().things_list_at(cell);
    things.insert(things.end(), list.begin(), list.end());
  }
  const bool item = thing.def->category == ThingCategory::Item;
  bool can_stack = false;
  for (const Thing* other : things) {
    if (thing.def->save_compressible && other->def->save_compressible) return PlaceSpotQuality::Unusable;
    if (item && other->def->category == ThingCategory::Item && other->stack_count < other->def->stack_limit &&
        can_stack_with(*other, thing)) {
      can_stack = true;
    }
  }
  if (item && !can_stack && gen_grid::get_item_count(c, map) >= gen_grid::get_max_items_allowed_in_cell(c, map)) {
    return PlaceSpotQuality::Unusable;
  }
  if (const Building* edifice = gen_grid::get_edifice(c, map);
      edifice != nullptr && is_haul_destination(*edifice) && !haul_destination_accepts(world, *edifice, thing)) {
    return PlaceSpotQuality::Unusable;
  }
  if (room_at(c, map) != room_at(center, map)) {
    if (!map.reachability().can_reach(center, LocalTarget(c), PathEndMode::OnCell, TraverseMode::PassDoors,
                                      Danger::Deadly)) {
      return PlaceSpotQuality::Awful;
    }
    return PlaceSpotQuality::Bad;
  }
  // The game asks CanStackWith before the stack's room; asking the room first
  // gives the same answer and keeps a full stack from reaching the comps
  // whose state the sim does not keep (can_stack_with).
  for (const Thing* other : things) {
    if (other->def->category == ThingCategory::Item && other->stack_count < other->def->stack_limit &&
        can_stack_with(*other, thing)) {
      return PlaceSpotQuality::Perfect;
    }
  }
  const Pawn* placed_pawn = as_pawn(thing);
  const bool placing_downed_pawn = placed_pawn != nullptr && placed_pawn->downed();
  PlaceSpotQuality quality = PlaceSpotQuality::Perfect;
  for (const Thing* other : things) {
    if (other->def->fillage() == FillCategory::Full) return PlaceSpotQuality::Bad;
    if (other->def->prevent_dropping_things_on) return PlaceSpotQuality::Bad;
    if (other->def->is_door()) return PlaceSpotQuality::Bad;
    if (is_a(*other, "Building_WorkTable")) return PlaceSpotQuality::Bad;
    if (const Pawn* pawn = as_pawn(*other); pawn != nullptr && (pawn->downed() || placing_downed_pawn)) {
      return PlaceSpotQuality::Bad;
    }
    if (other->def->category == ThingCategory::Plant && other->def->selectable && quality > PlaceSpotQuality::Okay) {
      quality = PlaceSpotQuality::Okay;
    }
  }
  return quality;
}

// GenPlace.TryFindPlaceSpotNear with allowStacking: three passes over
// GenRadial.RadialPattern around the centre (9 cells, radius 3, radius 12.9),
// each from the centre again, the best spot carried across them.
bool try_find_place_spot_near(const World& world, Cell center, Rot4 rot, const Thing& thing,
                              const std::function<bool(Cell)>& extra_validator, Cell& best_spot) {
  PlaceSpotQuality best = PlaceSpotQuality::Unusable;
  best_spot = center;
  const auto pass = [&](int cells) {
    for (int i = 0; i < cells; ++i) {
      const Cell c = center + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
      const PlaceSpotQuality quality = place_spot_quality_at(world, c, rot, thing, center, extra_validator);
      if (quality > best) {
        best_spot = c;
        best = quality;
      }
      if (best == PlaceSpotQuality::Perfect) break;
    }
  };
  pass(9);
  if (best >= PlaceSpotQuality::Okay) return true;
  pass(gen_radial::num_cells_in_radius(kPlaceNearMiddleRadius));
  if (best >= PlaceSpotQuality::Okay) return true;
  pass(gen_radial::num_cells_in_radius(kPlaceNearMaxRadius));
  if (best > PlaceSpotQuality::Unusable) return true;
  best_spot = center;
  return false;
}

// GenPlace.SplitAndSpawnOneStackOnCell: a stack over the limit spawns a piece
// of stackLimit split off it (GenSpawn.Spawn, Rot4 as given), the placed
// action runs on the piece; true when the thing itself spawned.
bool split_and_spawn_one_stack_on_cell(World& world, Thing& thing, Cell loc, Rot4 rot, const PlacedAction& placed,
                                       Thing*& resulting) {
  Thing& piece = thing.stack_count <= thing.def->stack_limit ? thing : split_off(world, thing, thing.def->stack_limit);
  spawn(world, piece, loc, rot);
  resulting = &piece;
  if (placed) placed(piece, piece.stack_count);
  return &piece == &thing;
}

// GenPlace.TryPlaceDirect: the resulting thing is the stack the thing merged
// into or the last piece spawned; the placed action runs on each with the
// count it took.
bool try_place_direct(World& world, Thing& thing, Cell loc, Rot4 rot, const PlacedAction& placed,
                      Thing*& resulting) {
  resulting = nullptr;
  std::vector<Thing*> cell_things = world.map().thing_grid().things_list_at(loc);
  dotnet::sort(cell_things, [](const Thing* lhs, const Thing* rhs) {
    return dotnet::compare_to(rhs->stack_count, lhs->stack_count);
  });
  if (thing.def->stack_limit > 1) {
    for (Thing* other : cell_things) {
      if (!can_stack_with(*other, thing)) continue;
      const int before = thing.stack_count;
      if (try_absorb_stack(world, *other, thing, true)) {
        resulting = other;
        if (placed) placed(*other, before);
        return true;
      }
      if (placed && before != thing.stack_count) placed(*other, before - thing.stack_count);
    }
  }
  int room = 0;
  if (thing.def->category == ThingCategory::Item) {
    int items = 0;
    for (const Thing* other : cell_things) {
      if (other->def->category == ThingCategory::Item) ++items;
    }
    room = gen_grid::get_max_items_allowed_in_cell(loc, world.map()) - items;
  } else {
    room = thing.stack_count + 1;
  }
  if (room <= 0 && thing.def->stack_limit <= 1) room = 1;
  for (int i = 0; i < room; ++i) {
    if (split_and_spawn_one_stack_on_cell(world, thing, loc, rot, placed, resulting)) return true;
  }
  return false;
}

}  // namespace

bool find_place_spot_near(const World& world, const Thing& thing, Cell center, Cell& spot,
                          const std::function<bool(Cell)>& extra_validator) {
  const ThingDef& def = *thing.def;
  if (def.category == ThingCategory::Building || has_interaction_cells(def)) {
    throw std::logic_error("GenPlace.TryFindPlaceSpotNear for " + describe(thing) +
                           " ranks spots with construction rules the sim does not port");
  }
  return try_find_place_spot_near(world, center, def.default_placing_rot, thing, extra_validator, spot);
}

bool try_place_thing(World& world, Thing& thing, Cell center, ThingPlaceMode mode,
                     const std::function<bool(Cell)>& extra_validator, const PlacedAction& placed_action,
                     Thing** last_resulting_thing) {
  Thing* resulting = nullptr;
  if (last_resulting_thing != nullptr) *last_resulting_thing = nullptr;
  const ThingDef& def = *thing.def;
  if (def.category == ThingCategory::Building || has_interaction_cells(def)) {
    throw std::logic_error("GenPlace.TryPlaceThing of " + describe(thing) +
                           " ranks spots with construction rules the sim does not port");
  }
  const Rot4 rot = def.default_placing_rot;
  if (def.category == ThingCategory::Filth) mode = ThingPlaceMode::Direct;
  if (mode == ThingPlaceMode::Direct) {
    const bool placed = try_place_direct(world, thing, center, rot, placed_action, resulting);
    if (last_resulting_thing != nullptr) *last_resulting_thing = resulting;
    return placed;
  }
  int stack_count = 0;
  do {
    stack_count = thing.stack_count;
    Cell best_spot;
    if (!try_find_place_spot_near(world, center, rot, thing, extra_validator, best_spot)) return false;
    const bool placed = try_place_direct(world, thing, best_spot, rot, placed_action, resulting);
    if (last_resulting_thing != nullptr) *last_resulting_thing = resulting;
    if (placed) return true;
  } while (thing.stack_count != stack_count);
  throw std::logic_error("Failed to place " + describe(thing) + " at " + to_string(center) + " in mode Near");
}

bool try_drop_spawn(World& world, Thing& thing, Cell drop_cell, ThingPlaceMode mode, Thing** resulting_thing,
                    const PlacedAction& placed_action, const std::function<bool(Cell)>& near_place_validator) {
  if (resulting_thing != nullptr) *resulting_thing = nullptr;
  if (!drop_cell.in_bounds(world.map().size())) {
    throw std::out_of_range("Dropped " + describe(thing) + " out of bounds at " + to_string(drop_cell));
  }
  if (thing.def->destroy_on_drop) {
    destroy(world, thing);
    return true;
  }
  return try_place_thing(world, thing, drop_cell, mode, near_place_validator, placed_action, resulting_thing);
}

}  // namespace rwsim
