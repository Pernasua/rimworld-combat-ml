#include "rwsim/scenario/placement.hpp"

#include <algorithm>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>

#include "rwsim/core/rng.hpp"
#include "rwsim/scenario/map_file.hpp"
#include "rwsim/world/cell_finder.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {

namespace {

// Map.Center.
Cell map_center(IntVec2 size) { return {size.x / 2, size.z / 2}; }

Rot4 facing_center(Cell cell, IntVec2 size) { return Rot4::from_angle_flat((map_center(size) - cell).angle_flat()); }

std::string team_name(std::size_t team) { return "team " + std::to_string(team); }

// The free cells of each squad's slot of a zone.
std::vector<std::vector<Cell>> squad_slots(const std::vector<Cell>& free_cells, TeamSide side, int squads,
                                           IntVec2 size) {
  std::vector<std::vector<Cell>> slots(static_cast<std::size_t>(squads));
  if (side == TeamSide::Defender) {
    const std::size_t count = free_cells.size();
    for (int s = 0; s < squads; ++s) {
      const std::size_t begin = count * static_cast<std::size_t>(s) / static_cast<std::size_t>(squads);
      const std::size_t end = count * static_cast<std::size_t>(s + 1) / static_cast<std::size_t>(squads);
      slots[static_cast<std::size_t>(s)].assign(free_cells.begin() + static_cast<std::ptrdiff_t>(begin),
                                                free_cells.begin() + static_cast<std::ptrdiff_t>(end));
    }
    return slots;
  }
  for (const Cell c : free_cells) {
    const int band = c.z * squads / size.z;
    slots[static_cast<std::size_t>(band)].push_back(c);
  }
  return slots;
}

}  // namespace

std::vector<TeamPlacement> place_teams(const World& world, const ScenarioSpec& spec, const ArenaLayout& layout,
                                       const SquadSizes& sizes, Rand& rand) {
  if (sizes.size() != spec.teams.size()) throw std::invalid_argument("place_teams needs the squad sizes of every team");
  const IntVec2 size = world.map().size();
  // The free cells of each zone, row-major.
  std::vector<Cell> west = layout.west_zone;
  std::vector<Cell> east = layout.east_zone;
  std::vector<Cell> defender = layout.defender_zone;
  // Reserve saved positions across all teams before drawing any random start.
  std::set<Cell> reserved;
  for (const TeamSpec& team : spec.teams) {
    for (const SquadSpec& squad : team.squads) {
      for (const PawnSpec& pawn : squad.pawns) {
        if (!pawn.start_cell) continue;
        const Cell cell = layout.transform_spec_cell(*pawn.start_cell);
        if (!cell.in_bounds(size) || !gen_grid::standable(cell, world.map())) {
          throw std::invalid_argument("start_cell: " + pawn.kind + " needs a standable cell on the map");
        }
        if (!reserved.insert(cell).second) throw std::invalid_argument("start_cell: two pawns share a cell");
      }
    }
  }
  if (!reserved.empty()) {
    for (auto* zone : {&west, &east, &defender}) {
      std::erase_if(*zone, [&](Cell c) { return reserved.contains(c); });
    }
  }
  const auto pool_for = [&](TeamSide side) -> std::vector<Cell>& {
    return side == TeamSide::West ? west : (side == TeamSide::East ? east : defender);
  };
  const auto take = [](std::vector<Cell>& pool, Cell c) { pool.erase(std::ranges::find(pool, c)); };

  std::vector<TeamPlacement> placements(spec.teams.size());
  std::vector<bool> mirrored_from(spec.teams.size(), false);
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    const TeamSpec& team = spec.teams[t];
    if (team.side == TeamSide::Edge) continue;
    if (sizes[t].size() != team.squads.size()) {
      throw std::invalid_argument(team_name(t) + ": the squad sizes do not match its squads");
    }
    std::vector<Cell>& pool = pool_for(team.side);
    TeamPlacement& placement = placements[t];

    if (reserved.empty() && layout.mirrored && team.side == TeamSide::East) {
      for (std::size_t w = 0; w < t; ++w) {
        if (spec.teams[w].side != TeamSide::West || mirrored_from[w] || sizes[w] != sizes[t]) continue;
        TeamPlacement reflected;
        bool all_free = true;
        for (const std::vector<PawnStart>& squad : placements[w].squads) {
          std::vector<PawnStart>& out = reflected.squads.emplace_back();
          for (const PawnStart& start : squad) {
            const Cell cell(size.x - 1 - start.cell.x, start.cell.z);
            all_free = all_free && std::ranges::find(pool, cell) != pool.end();
            out.push_back({cell, transform_rot(start.rotation, 4)});
          }
        }
        if (!all_free) continue;
        for (const std::vector<PawnStart>& squad : reflected.squads) {
          for (const PawnStart& start : squad) take(pool, start.cell);
        }
        placement = std::move(reflected);
        mirrored_from[w] = true;
        break;
      }
      if (!placement.squads.empty()) continue;
    }

    std::vector<std::vector<Cell>> slots = squad_slots(pool, team.side, static_cast<int>(team.squads.size()), size);
    for (std::size_t s = 0; s < team.squads.size(); ++s) {
      std::vector<PawnStart>& squad = placement.squads.emplace_back();
      std::vector<Cell>& slot = slots[s];
      const auto& pawns = team.squads[s].pawns;
      for (int p = 0; p < sizes[t][s]; ++p) {
        const auto index_in_squad = static_cast<std::size_t>(p);
        if (index_in_squad < pawns.size() && pawns[index_in_squad].start_cell) {
          const Cell cell = layout.transform_spec_cell(*pawns[index_in_squad].start_cell);
          squad.push_back({cell, facing_center(cell, size)});
          continue;
        }
        if (slot.empty()) {
          throw std::invalid_argument(team_name(t) + " squad " + std::to_string(s) + ": its slot of the " +
                                      std::string(side_name(team.side)) + " zone has no free cell left");
        }
        const std::size_t index = static_cast<std::size_t>(rand.range(0, static_cast<int>(slot.size())));
        const Cell cell = slot[index];
        slot.erase(slot.begin() + static_cast<std::ptrdiff_t>(index));
        take(pool, cell);
        squad.push_back({cell, facing_center(cell, size)});
      }
    }
  }
  return placements;
}

std::vector<RaidArrivalGroup> split_into_random_groups_near_map_edge(const Map& map, int pawn_count,
                                                                     const EntryValidator& validator, Rand& rand) {
  std::vector<RaidArrivalGroup> groups;
  if (pawn_count <= 0) return groups;
  // PawnsArrivalModeWorkerUtility.GetMaxGroupsCount.
  const int max_groups = pawn_count <= 1 ? 1 : std::clamp(pawn_count / 2, 2, 3);
  const int count = max_groups == 1 ? 1 : rand.range_inclusive(2, max_groups);
  for (int i = 0; i < count; ++i) {
    // FindNewMapEdgeGroupCenter.
    Cell best = Cell::invalid();
    float best_distance = 0.0f;
    for (int attempt = 0; attempt < 4; ++attempt) {
      const auto entry = r_cell_finder::try_find_random_pawn_entry_cell(map, cell_finder::kEdgeRoadChanceHostile,
                                                                         rand, validator);
      if (!entry.has_value()) {
        throw std::invalid_argument(
            "the raid found no entry cell on the map edge; the drop pod fallback "
            "(DropCellFinder.FindRaidDropCenterDistant) is deferred");
      }
      if (groups.empty()) {
        best = *entry;
        break;
      }
      float nearest = std::numeric_limits<float>::max();
      for (const RaidArrivalGroup& group : groups) {
        nearest = std::min(nearest, static_cast<float>(entry->distance_to_squared(group.center)));
      }
      if (!best.is_valid() || nearest > best_distance) {
        best_distance = nearest;
        best = *entry;
      }
    }
    groups.push_back({best, {i}});
  }
  for (int j = count; j < pawn_count; ++j) {
    groups[static_cast<std::size_t>(rand.range(0, static_cast<int>(groups.size())))].pawns.push_back(j);
  }
  return groups;
}

RaidArrival arrive_raid(const World& world, const RaidSpec& raid, const ArenaLayout& layout, int pawn_count,
                        Rand& rand) {
  const Map& map = world.map();
  const IntVec2 size = map.size();
  std::vector<Rot4> edges;
  if (raid.edges.empty()) {
    edges = layout.attacker_edges;
  } else {
    edges.reserve(raid.edges.size());
    for (const Rot4 edge : raid.edges) edges.push_back(layout.transform_spec_rot(edge));
  }
  const EntryValidator on_edges = [&](Cell c) {
    return std::ranges::any_of(edges, [&](Rot4 edge) { return on_map_edge(c, size, edge); });
  };
  RaidArrival arrival;
  if (raid.groups == RaidGroups::One) {
    const auto center =
        r_cell_finder::try_find_random_pawn_entry_cell(map, cell_finder::kEdgeRoadChanceHostile, rand, on_edges);
    if (!center.has_value()) throw std::invalid_argument("the raid found no entry cell on the map edge");
    arrival.spawn_rotation = facing_center(*center, size);
    RaidArrivalGroup& group = arrival.groups.emplace_back();
    group.center = *center;
    for (int p = 0; p < pawn_count; ++p) group.pawns.push_back(p);
  } else {
    // Rot4.Random.
    arrival.spawn_rotation = Rot4(rand.range_inclusive(0, 3));
    arrival.groups = split_into_random_groups_near_map_edge(map, pawn_count, on_edges, rand);
    arrival.pawn_groups.assign(static_cast<std::size_t>(pawn_count), -1);
    for (std::size_t g = 0; g < arrival.groups.size(); ++g) {
      for (const int p : arrival.groups[g].pawns) {
        arrival.pawn_groups[static_cast<std::size_t>(p)] = static_cast<int>(g);
      }
    }
  }
  arrival.cells.assign(static_cast<std::size_t>(pawn_count), Cell::invalid());
  for (const RaidArrivalGroup& group : arrival.groups) {
    for (const int p : group.pawns) {
      arrival.cells[static_cast<std::size_t>(p)] = cell_finder::random_closewalk_cell_near(map, group.center, 8, rand);
    }
  }
  return arrival;
}

std::vector<std::vector<int>> split_into_groups(int pawn_count, const std::vector<int>& pawn_groups) {
  if (!pawn_groups.empty() && pawn_groups.size() != static_cast<std::size_t>(pawn_count)) {
    throw std::invalid_argument("split_into_groups needs a group for every pawn or none");
  }
  const auto group_of = [&](int pawn) {
    return pawn_groups.empty() ? -1 : pawn_groups[static_cast<std::size_t>(pawn)];
  };
  std::vector<int> remaining;
  for (int p = 0; p < pawn_count; ++p) remaining.push_back(p);
  std::vector<std::vector<int>> groups;
  while (!remaining.empty()) {
    const int last = remaining.back();
    remaining.pop_back();
    std::vector<int>& group = groups.emplace_back(std::vector<int>{last});
    for (int k = static_cast<int>(remaining.size()) - 1; k >= 0; --k) {
      if (group_of(remaining[static_cast<std::size_t>(k)]) == group_of(last)) {
        group.push_back(remaining[static_cast<std::size_t>(k)]);
        remaining.erase(remaining.begin() + k);
      }
    }
  }
  return groups;
}

}  // namespace rwsim::scenario
