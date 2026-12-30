#include "rwsim/ai/cell_finders.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/world/cell_finder.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// GenList.Shuffle.
template <class T>
void shuffle(std::vector<T>& list, Rand& rand) {
  for (int n = static_cast<int>(list.size()) - 1; n >= 1; --n) {
    const int k = rand.range_inclusive(0, n);
    std::swap(list[static_cast<std::size_t>(n)], list[static_cast<std::size_t>(k)]);
  }
}

template <class T, std::size_t N>
void shuffle(std::array<T, N>& list, Rand& rand) {
  for (int n = static_cast<int>(N) - 1; n >= 1; --n) {
    const int k = rand.range_inclusive(0, n);
    std::swap(list[static_cast<std::size_t>(n)], list[static_cast<std::size_t>(k)]);
  }
}

// CellRect.RandomCell.
Cell rect_random_cell(const CellRect& rect, Rand& rand) {
  const int x = rand.range_inclusive(rect.min_x, rect.max_x);
  const int z = rand.range_inclusive(rect.min_z, rect.max_z);
  return Cell(x, z);
}

// Vector3Utility.HorizontalVectorFromAngle: Quaternion.AngleAxis(angle, up)
// times forward.
Vector3 horizontal_vector_from_angle(float angle) { return rotated_by(Vector3(0.0f, 0.0f, 1.0f), angle); }

// IntVec3.FromVector3: each coordinate truncated toward zero.
Cell from_vector3(Vector3 v) { return Cell(static_cast<int>(v.x), static_cast<int>(v.z)); }

// SanguophageUtility.InSunlight.
bool in_sunlight(const Map& map, Cell cell) {
  if (!cell.in_bounds(map.size())) return false;
  return !gen_grid::roofed(cell, map) && map.conditions.sky_glow > 0.1f;
}

// Pawn_GeneTracker.EnjoysSunlight: no active gene dislikes sunlight.
bool enjoys_sunlight(const Pawn& pawn) {
  for (const GeneRecord& gene : pawn.genes) {
    if (gene.def->dislikes_sunlight && gene_active(pawn, gene)) return false;
  }
  return true;
}

// GridsUtility.ContainsTrap: a Building_Trap edifice.
bool contains_trap(const Map& map, Cell cell) {
  const Building* edifice = gen_grid::get_edifice(cell, map);
  return edifice != nullptr && is_a(*edifice, "Building_Trap");
}

// GenPlace.HaulPlaceBlockerIn(null, c, map, checkBlueprintsAndFrames: false).
const Thing* haul_place_blocker_in(const Map& map, Cell cell) {
  for (const Thing* thing : gen_grid::get_thing_list(cell, map)) {
    const ThingDef& def = *thing->def;
    if ((def.category == ThingCategory::Plant && def.passability == Traversability::Standable) ||
        def.category == ThingCategory::Filth) {
      continue;
    }
    if (def.ever_haulable() || (def.passability != Traversability::Standable && def.surface_type != SurfaceType::Item)) {
      return thing;
    }
  }
  return nullptr;
}

// GenGrid.HasEatSurface: the first thing of the cell with a surface type decides.
bool has_eat_surface(const Map& map, Cell cell) {
  if (!cell.in_bounds(map.size())) return false;
  for (const Thing* thing : gen_grid::get_thing_list(cell, map)) {
    if (thing->def->surface_type != SurfaceType::None) return thing->def->surface_type == SurfaceType::Eat;
  }
  return false;
}

bool cell_has_def(const Map& map, Cell cell, const ThingDef* def) {
  return std::ranges::any_of(gen_grid::get_thing_list(cell, map), [def](const Thing* t) { return t->def == def; });
}

// Toils_Ingest.TryFindAdjacentIngestionPlaceSpot. Its cardinal and diagonal
// lists are statics the game shuffles in place on each call; AiContext keeps
// their order.
bool try_find_adjacent_ingestion_place_spot(World& world, AiContext& ctx, Cell root, const ThingDef* ingestible,
                                            Pawn& pawn, Cell& place_spot) {
  const Map& map = *pawn.map;
  place_spot = Cell::invalid();
  for (int i = 0; i < 4; ++i) {
    const Cell cell = root + gen_adj::kCardinalDirections[static_cast<std::size_t>(i)];
    if (has_eat_surface(map, cell) && !cell_has_def(map, cell, ingestible) && !cell_is_forbidden(world, cell, pawn)) {
      place_spot = cell;
      return true;
    }
  }
  Rand& rand = pawn_rand(world, pawn);
  shuffle(ctx.ingest_place_cardinals, rand);
  shuffle(ctx.ingest_place_diagonals, rand);
  std::vector<Cell> search(ctx.ingest_place_cardinals.begin(), ctx.ingest_place_cardinals.end());
  search.insert(search.end(), ctx.ingest_place_diagonals.begin(), ctx.ingest_place_diagonals.end());
  search.push_back(Cell(0, 0));
  for (const Cell offset : search) {
    const Cell cell = root + offset;
    if (gen_grid::walkable(cell, map) && !cell_is_forbidden(world, cell, pawn) && !cell_has_def(map, cell, ingestible)) {
      place_spot = cell;
      return true;
    }
  }
  return false;
}

}  // namespace

// ---- Destinations and danger -------------------------------------------------------

bool is_good_destination(const Map& map, Cell cell, bool care_about_danger) {
  if (!gen_grid::standable(cell, map)) return false;
  return !(care_about_danger && gen_grid::get_terrain(cell, map).dangerous);
}

bool is_good_destination_for(const World& world, const AiContext& ctx, Cell cell, const Pawn& pawn,
                             bool care_about_danger) {
  const Map& map = *pawn.map;
  if (!is_good_destination(map, cell, care_about_danger)) return false;
  if (!gen_grid::walkable_by(cell, map, &pawn)) return false;
  if (!gen_grid::standable(cell, map)) {
    const Building* door = gen_grid::get_door(cell, map);
    if (door == nullptr || !can_physically_pass(world, *door, pawn)) return false;
  }
  if (cell_is_forbidden(world, cell, pawn)) return false;
  // Cell.GetDangerFor is Danger.None (no room temperature), never Deadly.
  if (care_about_danger && known_danger_at(world, ctx, cell, pawn)) return false;
  // IntVec3.VacuumConcernTo: the sim's map has no vacuum.
  return true;
}

bool known_danger_at(const World& world, const AiContext& ctx, Cell cell, const Pawn& pawn) {
  const Building* trap = gen_grid::get_edifice(cell, *pawn.map);
  if (trap == nullptr || !is_a(*trap, "Building_Trap")) return false;
  // Building_Trap.KnowsOfTrap.
  const Faction* pawn_faction = world.find_faction(pawn.faction);
  const Faction* trap_faction = world.find_faction(trap->faction);
  if (pawn_faction != nullptr && !hostile_to(pawn_faction, trap_faction)) return true;
  if (pawn_faction == nullptr && race_props(pawn).animal() && !in_aggro_mental_state(pawn)) return true;
  if (pawn.released) return true;
  if (!pawn.is_prisoner() && trap_faction != nullptr && pawn.host_faction == trap_faction->id) return true;
  if (pawn_faction == nullptr && humanlike(pawn)) return true;
  if (const Lord* lord = lord_of(ctx, pawn)) {
    const float ratio = lord->job().avoid_trap_ratio();
    // Rand.ValueAsync(HashCode.Combine(faction or lord id, thing id)):
    // System.HashCode is seeded per process in the game, so no value is the
    // game's; the sim seeds the game's generator with the two ids mixed.
    const int id = pawn_faction != nullptr ? pawn_faction->id : lord->load_id;
    const std::int32_t seed = static_cast<std::int32_t>(static_cast<std::uint32_t>(id) * 486187739u) ^ trap->id;
    if (ratio > 0.0f && rand_value_seeded(seed) < ratio) return true;
  }
  return false;
}

// ---- Random cells ---------------------------------------------------------------------

Cell random_cell(const Map& map, Rand& rand) {
  const int x = rand.range(0, map.size().x);
  const int z = rand.range(0, map.size().z);
  return Cell(x, z);
}

bool try_find_random_cell_near(const Map& map, Cell root, int square_radius, const CellPredicate& validator,
                               Rand& rand, Cell& result, int max_tries) {
  int min_x = root.x - square_radius;
  int max_x = root.x + square_radius;
  int min_z = root.z - square_radius;
  int max_z = root.z + square_radius;
  const int area = (max_x - min_x + 1) * (max_z - min_z + 1);
  if (min_x < 0) min_x = 0;
  if (min_z < 0) min_z = 0;
  if (max_x > map.size().x) max_x = map.size().x;
  if (max_z > map.size().z) max_z = map.size().z;
  int tries = 20;
  bool limited = false;
  if (!(max_tries < 0 || max_tries >= area)) {
    tries = max_tries;
    limited = true;
  }
  for (int i = 0; i < tries; ++i) {
    const int x = rand.range_inclusive(min_x, max_x);
    const int z = rand.range_inclusive(min_z, max_z);
    const Cell cell(x, z);
    if (!validator || validator(cell)) {
      result = cell;
      return true;
    }
  }
  if (limited) {
    result = root;
    return false;
  }
  std::vector<int> xs;
  std::vector<int> zs;
  for (int x = min_x; x <= max_x; ++x) xs.push_back(x);
  for (int z = min_z; z <= max_z; ++z) zs.push_back(z);
  shuffle(xs, rand);
  shuffle(zs, rand);
  for (const int x : xs) {
    for (const int z : zs) {
      const Cell cell(x, z);
      if (validator(cell)) {
        result = cell;
        return true;
      }
    }
  }
  result = root;
  return false;
}

bool try_find_random_cell_near_with(const Map& map, Cell near, const CellPredicate& validator, Rand& rand,
                                    Cell& result, int starting_search_radius, int max_search_radius) {
  int radius = starting_search_radius;
  CellRect rect = CellRect::centered_on(near, radius).clip_inside_map(map.size());
  int tries = 0;
  while (true) {
    ++tries;
    if (tries > 30) {
      if (radius >= max_search_radius || (radius > map.size().x * 2 && radius > map.size().z * 2)) break;
      radius = std::min(static_cast<int>(static_cast<float>(radius) * 1.5f), max_search_radius);
      rect = CellRect::centered_on(near, radius).clip_inside_map(map.size());
      tries = 0;
    }
    const Cell cell = rect_random_cell(rect, rand);
    if (validator(cell)) {
      result = cell;
      return true;
    }
  }
  result = near;
  return false;
}

// ---- Exit spots and flight -------------------------------------------------------

bool try_find_best_exit_spot(World& world, const AiContext& ctx, Pawn& pawn, Cell& spot, TraverseMode mode,
                             bool can_bash) {
  if (mode == TraverseMode::PassAllDestroyableThings || mode == TraverseMode::PassAllDestroyableThingsNotWater ||
      mode == TraverseMode::PassAllDestroyablePlayerOwnedThings) {
    // The first branch (no map edge in reach without digging) picks an entry
    // cell the dig mode reaches; digging (DigUtility) is deferred.
    throw std::logic_error("RCellFinder.TryFindBestExitSpot with a digging mode is deferred with DigUtility");
  }
  const Map& map = *pawn.map;
  Rand& rand = pawn_rand(world, pawn);
  int radius = 0;
  int attempts = 0;
  Cell exit_cell;
  while (true) {
    ++attempts;
    if (attempts > 30) {
      spot = pawn.position;
      return false;
    }
    Cell result;
    const bool found = try_find_random_cell_near(map, pawn.position, radius, {}, rand, result);
    radius += 4;
    if (!found) continue;
    int nearest = result.x;
    exit_cell = Cell(0, result.z);
    if (map.size().z - result.z < nearest) {
      nearest = map.size().z - result.z;
      exit_cell = Cell(result.x, map.size().z - 1);
    }
    if (map.size().x - result.x < nearest) {
      nearest = map.size().x - result.x;
      exit_cell = Cell(map.size().x - 1, result.z);
    }
    if (result.z < nearest) exit_cell = Cell(result.x, 0);
    if (is_good_destination_for(world, ctx, exit_cell, pawn, true) &&
        pawn_can_reach(pawn, LocalTarget(exit_cell), PathEndMode::OnCell, Danger::Deadly, can_bash, false, mode)) {
      break;
    }
  }
  spot = exit_cell;
  return true;
}

bool try_find_random_exit_spot(World& world, const AiContext& ctx, Pawn& pawn, Cell& spot, TraverseMode mode) {
  const Map& map = *pawn.map;
  Rand& rand = pawn_rand(world, pawn);
  Danger max_danger = Danger::Some;
  int attempts = 0;
  Cell cell;
  do {
    ++attempts;
    if (attempts > 40) {
      spot = pawn.position;
      return false;
    }
    if (attempts > 15) max_danger = Danger::Deadly;
    cell = random_cell(map, rand);
    const int side = rand.range_inclusive(0, 3);
    if (side == 0) cell.x = 0;
    if (side == 1) cell.x = map.size().x - 1;
    if (side == 2) cell.z = 0;
    if (side == 3) cell.z = map.size().z - 1;
  } while (!is_good_destination_for(world, ctx, cell, pawn, true) ||
           !pawn_can_reach(pawn, LocalTarget(cell), PathEndMode::OnCell, max_danger, false, false, mode));
  spot = cell;
  return true;
}

bool try_find_direct_flee_destination(World& world, Cell root, float dist, Pawn& pawn, Cell& result) {
  const Map& map = *pawn.map;
  Rand& rand = pawn_rand(world, pawn);
  for (int i = 0; i < 30; ++i) {
    // Rand.Range(0, 360): the int overload, 0 to 359.
    const float angle = static_cast<float>(rand.range(0, 360));
    result = root + from_vector3(horizontal_vector_from_angle(angle) * dist);
    if (gen_grid::walkable_by(result, map, &pawn) &&
        result.distance_to_squared(pawn.position) < result.distance_to_squared(root) &&
        gen_sight::line_of_sight(root, result, map, true)) {
      return true;
    }
  }
  Region* region = get_region(pawn);
  const TraverseParms parms = TraverseParms::for_pawn(world, pawn);
  for (int j = 0; j < 30; ++j) {
    if (region == nullptr) throw GameNullReference(describe(pawn) + " has no region to flee from");
    const Cell cell = cell_finder::random_region_near(*region, 15, parms, rand).random_cell(rand);
    if (!gen_grid::walkable_by(cell, map, &pawn) ||
        !(static_cast<float>((root - cell).length_horizontal_squared()) > dist * dist)) {
      continue;
    }
    const std::optional<PawnPath> path = find_path_now(map, pawn.position, LocalTarget(cell), PathEndMode::OnCell, parms);
    // PawnPathUtility.TryFindCellAtIndex.
    const int index = static_cast<int>(dist) + 3;
    if (path.has_value() && path->found() && index >= 0 && static_cast<int>(path->nodes.size()) > index) {
      result = path->nodes[path->nodes.size() - 1 - static_cast<std::size_t>(index)];
      return true;
    }
  }
  result = pawn.position;
  return false;
}

// ---- Wandering ---------------------------------------------------------------------------

namespace {

// RCellFinder.CanWanderToCell. The pollution term reads a grid the sim's map
// does not have (no cell is polluted).
bool can_wander_to_cell(World& world, const AiContext& ctx, Cell c, const Pawn& pawn, Cell root,
                        const std::function<bool(const Pawn&, Cell, Cell)>& validator, int try_index, Danger max_danger,
                        bool care_about_sunlight, bool care_about_rot_stink, bool can_bash_doors) {
  const Map& map = *pawn.map;
  if (!gen_grid::walkable_by(c, map, &pawn)) return false;
  if (cell_is_forbidden(world, c, pawn)) return false;
  if (try_index < 10 && !gen_grid::standable(c, map)) return false;
  if (!pawn_can_reach(pawn, LocalTarget(c), PathEndMode::OnCell, max_danger, can_bash_doors)) return false;
  if (known_danger_at(world, ctx, c, pawn)) return false;
  if (care_about_sunlight && try_index < 20 && in_sunlight(map, c)) return false;
  if (care_about_rot_stink && try_index < 20 && map.gas_grid().any_gas(c, GasType::RotStink)) return false;
  const TerrainDef& terrain = gen_grid::get_terrain(c, map);
  if (try_index < 10) {
    // RaceProperties.waterSeeker is an animal's (not bound): no humanlike
    // seeks water, so avoidWander terrain is avoided whatever it is.
    if (terrain.avoid_wander) return false;
    // Pawn_PathFollower.GetPawnCellBaseCostOverride: a pawn's WaterCellCost
    // (RaceProperties.waterCellCost) is an animal's, so the grid cost holds.
    if (map.pathing().for_pawn(&pawn).path_grid.cost(c) > 20) return false;
    // Cell.GetDangerFor is Danger.None: never more than None.
  }
  if (!map.pawn_destination_reservation_manager().can_reserve(c, pawn)) return false;
  if (validator && !validator(pawn, c, root)) return false;
  if (gen_grid::get_door(c, map) != nullptr) return false;
  if (combat::contains_static_fire(map, c)) return false;
  if (terrain.dangerous) return false;
  // The water seeker's search for water nearby is an animal's.
  return true;
}

}  // namespace

Cell random_wander_dest_for(World& world, const AiContext& ctx, Pawn& pawn, Cell root, float radius,
                            const std::function<bool(const Pawn&, Cell, Cell)>& validator, Danger max_danger,
                            bool can_bash_doors) {
  // The game warns about a radius above Region.GridSize.
  const Map& map = *pawn.map;
  Rand& rand = pawn_rand(world, pawn);
  if (Region* root_region = region_at(root, map)) {
    const int max_regions = std::max(static_cast<int>(radius) / 3, 13);
    const bool care_about_sunlight = !enjoys_sunlight(pawn);
    // A humanlike below 1 ToxicEnvironmentResistance (an animal below 0.5)
    // keeps out of rot stink.
    const float resistance_needed = race_props(pawn).humanlike() ? 1.0f : 0.5f;
    if (world.stats == nullptr) throw std::logic_error("RandomWanderDestFor requires World.stats");
    const bool care_about_rot_stink =
        world.stats->stat_value(pawn, world.pack().get<StatDef>("ToxicEnvironmentResistance"), true) <
        resistance_needed;
    const TraverseParms parms = TraverseParms::for_pawn(world, pawn, max_danger, TraverseMode::ByPawn, can_bash_doors);
    std::vector<Region*> near;
    cell_finder::all_regions_near(near, *root_region, max_regions, parms, [&](const Region& r) {
      return r.extents_close.closest_dist_squared_to(root) <= radius * radius;
    });
    if (!near.empty()) {
      for (int attempt = 0; attempt < 35; ++attempt) {
        Cell picked = Cell::invalid();
        for (int inner = 0; inner < 5; ++inner) {
          Region** region =
              rand.random_element_by_weight(near, [](const Region* r) { return static_cast<float>(r->cell_count()); });
          const Cell cell = (*region)->random_cell(rand);
          if (static_cast<float>(cell.distance_to_squared(root)) <= radius * radius) {
            picked = cell;
            break;
          }
        }
        if (!picked.is_valid()) continue;
        if (!can_wander_to_cell(world, ctx, picked, pawn, root, validator, attempt, max_danger, care_about_sunlight,
                                care_about_rot_stink, can_bash_doors)) {
          continue;
        }
        return picked;
      }
    }
  }
  const int square = mathf::floor_to_int(radius);
  const auto reach = [&pawn, &map](Cell c, Danger danger) {
    return c.in_bounds(map.size()) && pawn_can_reach(pawn, LocalTarget(c), PathEndMode::OnCell, danger);
  };
  Cell result;
  if (try_find_random_cell_near(
          map, root, square,
          [&](Cell c) {
            return reach(c, Danger::None) && !cell_is_forbidden(world, c, pawn) && (!validator || validator(pawn, c, root));
          },
          rand, result) ||
      try_find_random_cell_near(
          map, root, square, [&](Cell c) { return reach(c, Danger::None) && !cell_is_forbidden(world, c, pawn); }, rand,
          result) ||
      try_find_random_cell_near(map, root, square, [&](Cell c) { return reach(c, Danger::Deadly); }, rand, result) ||
      try_find_random_cell_near(
          map, root, 20, [&](Cell c) { return reach(c, Danger::None) && !cell_is_forbidden(world, c, pawn); }, rand,
          result) ||
      try_find_random_cell_near(map, root, 30, [&](Cell c) { return reach(c, Danger::Deadly); }, rand, result) ||
      try_find_random_cell_near(map, pawn.position, 5, [&](Cell c) { return reach(c, Danger::Deadly); }, rand,
                                result)) {
    return result;
  }
  return pawn.position;
}

Cell best_close_wander_root(const World& world, Cell true_wander_root, const Pawn& pawn) {
  const Map& map = *pawn.map;
  const auto& pattern = gen_radial::radial_pattern();
  for (int i = 0; i < 50; ++i) {
    const Cell cell = i >= 8 ? true_wander_root + pattern[static_cast<std::size_t>(i - 8 + 1)] * 7
                             : true_wander_root + pattern[static_cast<std::size_t>(i)];
    if (cell.in_bounds(map.size()) && gen_grid::walkable_by(cell, map, &pawn) &&
        pawn_can_reach(pawn, LocalTarget(cell), PathEndMode::OnCell, Danger::Some)) {
      return cell;
    }
  }
  return Cell::invalid();
}

// ---- Flight and chewing ------------------------------------------------------------------

Cell get_flee_dest(World& world, Pawn& pawn, std::span<Thing* const> threats, float distance) {
  if (race_props(pawn).animal()) {
    throw std::logic_error("CellFinderLoose.GetFleeDestAnimal is deferred with animals");
  }
  const Map& map = *pawn.map;
  Cell best = pawn.position;
  float best_score = -1.0f;
  const TraverseParms parms = TraverseParms::for_pawn(world, pawn);
  Region* root = get_region(pawn);
  if (root == nullptr) return best;
  breadth_first_traverse(
      *root, [&](const Region&, const Region& reg) { return reg.allows(parms, false); },
      [&](Region& reg) {
        // Region.DangerFor is Danger.None, never Deadly.
        for (const Cell cell : reg.cells()) {
          if (!gen_grid::standable(cell, map) || reg.is_doorway()) continue;
          if (gen_grid::get_terrain(cell, map).dangerous) return false;
          const Thing* nearest = nullptr;
          float nearest_squared = 0.0f;
          for (const Thing* threat : threats) {
            const float squared = static_cast<float>(cell.distance_to_squared(threat->position));
            if (nearest == nullptr || squared < nearest_squared) {
              nearest = threat;
              nearest_squared = squared;
            }
          }
          const float dist = mathf::sqrt(nearest_squared);
          float score = mathf::pow(std::min(dist, distance), 1.2f);
          score *= mathf::inverse_lerp(50.0f, 0.0f, (cell - pawn.position).length_horizontal());
          if (room_at(cell, map) != get_room(*nearest)) {
            score *= 4.2f;
          } else if (dist < 8.0f) {
            score *= 0.05f;
          }
          if (!map.pawn_destination_reservation_manager().can_reserve(cell, pawn)) score *= 0.5f;
          // The darkness factor needs Anomaly's unnatural darkness (MapBrightness
          // below 0.1), which the sim's map conditions never reach.
          if (score > best_score) {
            best = cell;
            best_score = score;
          }
        }
        return false;
      },
      20);
  return best;
}

Cell get_fallback_dest(World& world, Pawn& pawn, std::span<Thing* const> threats, float max_distance,
                       float min_distance_from_threat, float min_distance_from_root, int max_regions,
                       const CellPredicate& validator) {
  const Map& map = *pawn.map;
  Cell best = Cell::invalid();
  float best_score = -1.0f;
  const TraverseParms parms = TraverseParms::for_pawn(world, pawn);
  Region* root = get_region(pawn);
  if (root == nullptr) return best;
  breadth_first_traverse(
      *root, [&](const Region&, const Region& reg) { return reg.allows(parms, false); },
      [&](Region& reg) {
        // Region.DangerFor's value is dropped (and is Danger.None in the sim).
        for (const Cell cell : reg.cells()) {
          if ((validator && !validator(cell)) || !gen_grid::standable(cell, map)) continue;
          const auto from_root = static_cast<float>(cell.distance_to_squared(pawn.position));
          if (from_root < min_distance_from_root * min_distance_from_root || from_root > max_distance * max_distance) {
            continue;
          }
          const Thing* nearest = nullptr;
          float nearest_squared = 0.0f;
          for (const Thing* threat : threats) {
            const auto squared = static_cast<float>(cell.distance_to_squared(threat->position));
            if (nearest == nullptr || squared < nearest_squared) {
              nearest = threat;
              nearest_squared = squared;
            }
          }
          if (nearest_squared < min_distance_from_threat * min_distance_from_threat) continue;
          float score = mathf::sqrt(nearest_squared);
          if (!map.pawn_destination_reservation_manager().can_reserve(cell, pawn)) score *= 0.5f;
          score += total_surrounding_cover_score(cell, map);
          if (score > best_score) {
            best = cell;
            best_score = score;
          }
        }
        return false;
      },
      max_regions);
  return best;
}

namespace {

// RCellFinder.SpotToStandDuringJobInRegion through
// TryFindRandomCellInRegionUnforbidden (Region.IsForbiddenEntirely reads area
// restrictions, out of scope).
Cell spot_to_stand_during_job_in_region(World& world, const AiContext& ctx, const Region& region, Pawn& pawn,
                                        float max_distance, bool desperate, bool ignore_danger,
                                        const CellPredicate& extra_validator) {
  const Map& map = *pawn.map;
  Cell result;
  const bool found = cell_finder::try_find_random_cell_in_region(
      region,
      [&](Cell c) {
        if (cell_is_forbidden(world, c, pawn)) return false;
        if (static_cast<float>((pawn.position - c).length_horizontal_squared()) > max_distance * max_distance) {
          return false;
        }
        if (pawn.host_faction != kNoFaction && room_at(c, map) != get_room(pawn)) return false;
        if (!desperate) {
          if (!is_good_destination_for(world, ctx, c, pawn, !ignore_danger)) return false;
          if (haul_place_blocker_in(map, c) != nullptr) return false;
          if (region_at(c, map)->type == RegionType::Portal) return false;
        }
        if (combat::contains_static_fire(map, c) || contains_trap(map, c)) return false;
        if (!map.pawn_destination_reservation_manager().can_reserve(c, pawn)) return false;
        return !extra_validator || extra_validator(c);
      },
      pawn_rand(world, pawn), result);
  return found ? result : Cell::invalid();
}

}  // namespace

Cell spot_to_chew_standing_near(World& world, AiContext& ctx, Pawn& pawn, const Thing& ingestible,
                                const CellPredicate& extra_validator) {
  const auto validator = [&](Cell c) {
    Cell place;
    if (!try_find_adjacent_ingestion_place_spot(world, ctx, c, ingestible.def, pawn, place)) return false;
    return !extra_validator || extra_validator(c);
  };
  // RCellFinder.SpotToStandDuringJob.
  bool desperate = false;
  bool ignore_danger = false;
  float max_distance = 4.0f;
  int max_regions = 1;
  Region* region = get_region(pawn);
  // The caller handles a pawn in no region (the toil's error recovery).
  if (region == nullptr) throw std::logic_error(describe(pawn) + " has no region to stand in");
  const TraverseParms parms = TraverseParms::for_pawn(world, pawn);
  for (int i = 0; i < 30; ++i) {
    switch (i) {
      case 1: desperate = true; break;
      case 2: desperate = false; max_regions = 4; break;
      case 6: desperate = true; break;
      case 10: desperate = false; max_distance = 8.0f; max_regions = 12; break;
      case 15: desperate = true; break;
      case 20: max_distance = 15.0f; max_regions = 16; break;
      case 26: max_distance = 5.0f; max_regions = 4; ignore_danger = true; break;
      case 29: max_distance = 15.0f; max_regions = 16; break;
      default: break;
    }
    const Region& near = cell_finder::random_region_near(*region, max_regions, parms, pawn_rand(world, pawn));
    const Cell cell = spot_to_stand_during_job_in_region(world, ctx, near, pawn, max_distance, desperate,
                                                         ignore_danger, validator);
    if (cell.is_valid()) return cell;
  }
  const Cell random = region->random_cell(pawn_rand(world, pawn));
  if (!validator(random)) return Cell::invalid();
  return region->random_cell(pawn_rand(world, pawn));
}

}  // namespace rwsim
