// Side placement, the raid's edge walk-in and its group split, and every
// library scenario built to the point where its pawns stand on the map.

#include <array>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>

#include "arena_fixture.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/world/pawn.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using scenario_test::Scene;

namespace {

ScenarioSpec library(std::string_view name) {
  return load_scenario_file(test::source_path("data/scenarios/" + std::string(name) + ".json"),
                            *scenario_test::vanilla_pack());
}

SquadSizes listed_sizes(const ScenarioSpec& spec) {
  SquadSizes sizes;
  for (const TeamSpec& team : spec.teams) {
    std::vector<int>& counts = sizes.emplace_back();
    for (const SquadSpec& squad : team.squads) counts.push_back(static_cast<int>(squad.pawns.size()));
  }
  return sizes;
}

// The faction of a team: the scene's colony or pirates.
const Faction& team_faction(const Scene& scene, const TeamSpec& team) {
  return team.faction == "PlayerColony" ? *scene.colony : *scene.pirates;
}

ArenaOwners owners_for(const Scene& scene, const ScenarioSpec& spec) {
  const DataPack& pack = *scenario_test::vanilla_pack();
  const int defender = defending_team(spec, pack);
  const int attacker = attacking_team(spec, pack);
  return {defender >= 0 ? team_faction(scene, spec.teams[static_cast<std::size_t>(defender)]).id : kNoFaction,
          attacker >= 0 ? team_faction(scene, spec.teams[static_cast<std::size_t>(attacker)]).id : kNoFaction};
}

struct Arena {
  std::unique_ptr<Scene> scene;
  ScenarioSpec spec;
  ArenaLayout layout;
};

Arena arena_for(std::string_view name, std::uint64_t seed) {
  Arena arena{std::make_unique<Scene>(seed), library(name), {}};
  Rand rand = arena.scene->world.rand(rng_purpose::kArena, ThingId{0});
  arena.layout = generate_arena(arena.scene->world, arena.spec.map, owners_for(*arena.scene, arena.spec), rand,
                                scenario_test::data_dir());
  return arena;
}

Rot4 facing_center(Cell c, IntVec2 size) {
  return Rot4::from_angle_flat((Cell(size.x / 2, size.z / 2) - c).angle_flat());
}

// An open 40 x 40 arena with nothing on it: Reachability.CanReachColony
// falls back on the biggest district on the edge, which is the whole map.
Arena open_arena(std::uint64_t seed) { return arena_for("duel_pistols", seed); }

}  // namespace

TEST_CASE("placement: explicit starts preserve a close encounter and reserve cells before random placement") {
  Arena arena = open_arena(7);
  const World& world = arena.scene->world;
  Json json = arena.spec.to_json();
  const auto start = [&](std::size_t team, int x, int z) {
    Json& pawn = json.find("teams")->as_array()[team].find("squads")->as_array()[0].find("pawns")->as_array()[0];
    Json cell = Json::object();
    cell.set("x", x);
    cell.set("z", z);
    pawn.set("start_cell", std::move(cell));
  };
  const auto place = [&] {
    const ScenarioSpec spec = ScenarioSpec::from_json(json, world.pack());
    CHECK(ScenarioSpec::from_json(spec.to_json(), world.pack()) == spec);
    Rand rand = world.rand(rng_purpose::kSidePlacement, ThingId{0});
    return place_teams(world, spec, arena.layout, listed_sizes(spec), rand);
  };
  arena.layout.west_zone = {Cell(2, 9), Cell(3, 9)};
  start(1, 2, 9);
  CHECK(place()[0].squads[0][0].cell == Cell(3, 9));
  start(0, 20, 19);
  start(1, 21, 19);
  const auto placed = place();
  CHECK(placed[0].squads[0][0].cell == Cell(20, 19));
  CHECK(placed[1].squads[0][0].cell == Cell(21, 19));
  start(1, 20, 19);
  CHECK_THROWS_AS(place(), std::invalid_argument);
  start(1, 40, 19);
  CHECK_THROWS_AS(place(), std::invalid_argument);
}

TEST_CASE("placement: side teams take free standable cells of their squads' bands, facing the centre") {
  const Arena arena = arena_for("squad_4v4_rooms", 3);
  const World& world = arena.scene->world;
  SquadSizes sizes = listed_sizes(arena.spec);
  sizes[1] = {3, 1};  // unequal squads: the east team draws its own cells
  Rand rand = world.rand(rng_purpose::kSidePlacement, ThingId{0});
  const std::vector<TeamPlacement> placed = place_teams(world, arena.spec, arena.layout, sizes, rand);
  // One Range draw per pawn.
  CHECK_EQ(rand.draws(), 8u);
  std::set<Cell> taken;
  for (std::size_t t = 0; t < 2; ++t) {
    const std::vector<Cell>& zone = t == 0 ? arena.layout.west_zone : arena.layout.east_zone;
    REQUIRE(placed[t].squads.size() == 2u);
    for (std::size_t s = 0; s < 2; ++s) {
      CHECK_EQ(placed[t].squads[s].size(), static_cast<std::size_t>(sizes[t][s]));
      for (const PawnStart& start : placed[t].squads[s]) {
        CHECK(std::ranges::find(zone, start.cell) != zone.end());
        CHECK(gen_grid::standable(start.cell, world.map()));
        // Two squads split the 60 rows into the bands 0 to 29 and 30 to 59.
        CHECK_EQ(start.cell.z / 30, static_cast<int>(s));
        CHECK(start.rotation == facing_center(start.cell, IntVec2(60, 60)));
        CHECK(taken.insert(start.cell).second);
      }
    }
  }
}

TEST_CASE("placement: on a mirrored map an east team with the west team's squads takes the reflected cells") {
  const Arena arena = arena_for("team_8v8_chokepoint", 5);
  const World& world = arena.scene->world;
  Rand rand = world.rand(rng_purpose::kSidePlacement, ThingId{0});
  const std::vector<TeamPlacement> placed =
      place_teams(world, arena.spec, arena.layout, listed_sizes(arena.spec), rand);
  // Only the west team draws.
  CHECK_EQ(rand.draws(), 8u);
  for (std::size_t s = 0; s < 2; ++s) {
    for (std::size_t p = 0; p < 4; ++p) {
      const PawnStart& west = placed[0].squads[s][p];
      const PawnStart& east = placed[1].squads[s][p];
      CHECK(east.cell == Cell(79 - west.cell.x, west.cell.z));
      CHECK(east.rotation == transform_rot(west.rotation, 4));
    }
  }
}

TEST_CASE("placement: the defenders fill the base's defender zone, a slot per squad") {
  const Arena arena = arena_for("raid_killbox_8v5", 2);
  const World& world = arena.scene->world;
  Rand rand = world.rand(rng_purpose::kSidePlacement, ThingId{0});
  const std::vector<TeamPlacement> placed =
      place_teams(world, arena.spec, arena.layout, listed_sizes(arena.spec), rand);
  // The raid team waits for its arrival.
  CHECK(placed[1].squads.empty());
  const std::vector<Cell>& zone = arena.layout.defender_zone;
  const auto index_of = [&](Cell c) { return std::ranges::find(zone, c) - zone.begin(); };
  std::ptrdiff_t last_of_first = -1;
  for (const PawnStart& start : placed[0].squads[0]) {
    REQUIRE(index_of(start.cell) < static_cast<std::ptrdiff_t>(zone.size()));
    last_of_first = std::max(last_of_first, index_of(start.cell));
  }
  // The second squad's slot is the second half of the zone in row-major order.
  for (const PawnStart& start : placed[0].squads[1]) CHECK(index_of(start.cell) > last_of_first);
  CHECK(index_of(placed[0].squads[1][0].cell) >= static_cast<std::ptrdiff_t>(zone.size() / 2));
  // A squad larger than its slot throws.
  SquadSizes too_many = listed_sizes(arena.spec);
  too_many[0][0] = static_cast<int>(zone.size());
  Rand again = world.rand(rng_purpose::kSidePlacement, ThingId{0});
  CHECK_THROWS_AS(place_teams(world, arena.spec, arena.layout, too_many, again), std::invalid_argument);
}

TEST_CASE("raid arrival: the group count follows the clamp rule and the first pawns seed the groups") {
  const Arena arena = open_arena(1);
  const World& world = arena.scene->world;
  RaidSpec raid;
  // GetMaxGroupsCount: 1 for one pawn, else clamp(n / 2, 2, 3), and
  // RangeInclusive(2, max): 2 for 2 and 5 pawns, 2 or 3 for 7 and 12.
  const std::array<std::pair<int, std::set<std::size_t>>, 5> expected{{
      {1, {1}}, {2, {2}}, {5, {2}}, {7, {2, 3}}, {12, {2, 3}}}};
  for (const auto& [pawns, counts] : expected) {
    std::set<std::size_t> seen;
    for (std::uint16_t sub = 0; sub < 40; ++sub) {
      Rand rand = world.rand(rng_purpose::kRaidArrival, ThingId{0}, sub);
      const RaidArrival arrival = arrive_raid(world, raid, arena.layout, pawns, rand);
      seen.insert(arrival.groups.size());
      REQUIRE(arrival.pawn_groups.size() == static_cast<std::size_t>(pawns));
      std::vector<int> membership(static_cast<std::size_t>(pawns), 0);
      for (std::size_t g = 0; g < arrival.groups.size(); ++g) {
        const RaidArrivalGroup& group = arrival.groups[g];
        CHECK_EQ(group.pawns.front(), static_cast<int>(g));
        CHECK(gen_grid::on_edge(group.center, world.map()));
        for (const int p : group.pawns) {
          ++membership[static_cast<std::size_t>(p)];
          CHECK_EQ(arrival.pawn_groups[static_cast<std::size_t>(p)], static_cast<int>(g));
          const Cell cell = arrival.cells[static_cast<std::size_t>(p)];
          CHECK(gen_grid::standable(cell, world.map()));
          CHECK(cell.distance_to_squared(group.center) <= 64);
        }
      }
      CHECK(std::ranges::all_of(membership, [](int m) { return m == 1; }));
      CHECK(arrival.spawn_rotation.as_int() >= 0 && arrival.spawn_rotation.as_int() <= 3);
    }
    if (seen != counts) test::fail(__FILE__, __LINE__, std::to_string(pawns) + " pawns gave other group counts");
  }
}

TEST_CASE("raid arrival: one group walks in at one centre facing the map centre") {
  const Arena arena = open_arena(1);
  const World& world = arena.scene->world;
  RaidSpec raid;
  raid.groups = RaidGroups::One;
  Rand rand = world.rand(rng_purpose::kRaidArrival, ThingId{0});
  const RaidArrival arrival = arrive_raid(world, raid, arena.layout, 6, rand);
  REQUIRE(arrival.groups.size() == 1u);
  CHECK(arrival.groups[0].pawns == std::vector<int>({0, 1, 2, 3, 4, 5}));
  CHECK(arrival.pawn_groups.empty());
  CHECK(arrival.spawn_rotation == facing_center(arrival.groups[0].center, IntVec2(40, 40)));
  for (const Cell cell : arrival.cells) CHECK(cell.distance_to_squared(arrival.groups[0].center) <= 64);
  // Without recorded groups the lords get one group, last pawn first.
  CHECK(split_into_groups(6, arrival.pawn_groups) == std::vector<std::vector<int>>({{5, 4, 3, 2, 1, 0}}));
}

TEST_CASE("raid arrival: SplitIntoGroups forms groups from the last pawn backwards") {
  // Pawns 0 to 4 in groups 0, 1, 0, 1, 0: pawn 4 starts a group and takes 2
  // and 0 scanning backwards; pawn 3 then takes 1.
  CHECK(split_into_groups(5, {0, 1, 0, 1, 0}) == std::vector<std::vector<int>>({{4, 2, 0}, {3, 1}}));
  // The group whose last pawn comes last goes first.
  CHECK(split_into_groups(4, {1, 1, 0, 2}) == std::vector<std::vector<int>>({{3}, {2}, {1, 0}}));
  CHECK(split_into_groups(0, {}).empty());
  CHECK_THROWS_AS(split_into_groups(3, {0, 1}), std::invalid_argument);
}

TEST_CASE("raid arrival: the entry keeps to the raid's edges and throws when no edge cell qualifies") {
  Arena arena = open_arena(4);
  World& world = arena.scene->world;
  RaidSpec raid;
  raid.edges = {Rot4::east()};
  for (std::uint16_t sub = 0; sub < 10; ++sub) {
    Rand rand = world.rand(rng_purpose::kRaidArrival, ThingId{0}, sub);
    const RaidArrival arrival = arrive_raid(world, raid, arena.layout, 7, rand);
    for (const RaidArrivalGroup& group : arrival.groups) CHECK_EQ(group.center.x, 39);
  }
  // A roof over every edge cell leaves no entry (RCellFinder.TryFindRandomPawnEntryCell
  // refuses roofed cells); the drop pod fallback is deferred.
  const RoofDef* roof = &world.pack().get<RoofDef>("RoofConstructed");
  for (const Cell c : CellRect::whole_map(IntVec2(40, 40)).edge_cells()) world.map().roof_grid().set_roof(c, roof);
  Rand rand = world.rand(rng_purpose::kRaidArrival, ThingId{0});
  CHECK_THROWS_AS(arrive_raid(world, RaidSpec{}, arena.layout, 3, rand), std::invalid_argument);
}

TEST_CASE("library: every scenario builds its map and stands every pawn on a standable cell") {
  for (const std::string_view name : kLibraryScenarios) {
    Arena arena = arena_for(name, 17);
    World& world = arena.scene->world;
    const ScenarioSpec& spec = arena.spec;
    // The pawns, generated per listed kind as a raid's group maker asks.
    std::vector<std::vector<std::vector<Pawn*>>> pawns;
    ThingId slot = 0;
    for (const TeamSpec& team : spec.teams) {
      auto& squads = pawns.emplace_back();
      for (const SquadSpec& squad : team.squads) {
        auto& members = squads.emplace_back();
        for (const PawnSpec& pawn : squad.pawns) {
          PawnGenerationRequest request = arena.scene->request(pawn.kind, &team_faction(*arena.scene, team));
          request.must_be_capable_of_violence = true;
          Rand rand = world.rand(rng_purpose::kPawnGen, slot++);
          members.push_back(&generate_pawn(world, request, rand));
        }
      }
    }
    // The side teams first, so the raid's entry reaches the colony.
    Rand side_rand = world.rand(rng_purpose::kSidePlacement, ThingId{0});
    const std::vector<TeamPlacement> placed = place_teams(world, spec, arena.layout, listed_sizes(spec), side_rand);
    int spawned = 0;
    for (std::size_t t = 0; t < spec.teams.size(); ++t) {
      for (std::size_t s = 0; s < placed[t].squads.size(); ++s) {
        for (std::size_t p = 0; p < placed[t].squads[s].size(); ++p) {
          const PawnStart& start = placed[t].squads[s][p];
          if (!gen_grid::standable(start.cell, world.map())) test::fail(__FILE__, __LINE__, std::string(name));
          spawn(world, *pawns[t][s][p], start.cell, start.rotation);
          ++spawned;
        }
      }
    }
    if (const int raider_team = raid_team(spec); raider_team >= 0) {
      std::vector<Pawn*> raiders;
      for (const auto& squad : pawns[static_cast<std::size_t>(raider_team)]) {
        raiders.insert(raiders.end(), squad.begin(), squad.end());
      }
      Rand raid_rand = world.rand(rng_purpose::kRaidArrival, ThingId{0});
      const RaidArrival arrival =
          arrive_raid(world, *spec.raid, arena.layout, static_cast<int>(raiders.size()), raid_rand);
      for (const RaidArrivalGroup& group : arrival.groups) {
        for (const int p : group.pawns) {
          const Cell cell = arrival.cells[static_cast<std::size_t>(p)];
          if (!gen_grid::standable(cell, world.map())) test::fail(__FILE__, __LINE__, std::string(name));
          spawn(world, *raiders[static_cast<std::size_t>(p)], cell, arrival.spawn_rotation);
          ++spawned;
        }
      }
      if (!spec.raid->edges.empty()) {
        for (const RaidArrivalGroup& group : arrival.groups) CHECK_EQ(group.center.x, world.map().size().x - 1);
      }
    }
    int listed = 0;
    for (const auto& sizes : listed_sizes(spec)) {
      for (const int n : sizes) listed += n;
    }
    CHECK_EQ(spawned, listed);
    CHECK_EQ(world.map().map_pawns().all_pawns_spawned().size(), static_cast<std::size_t>(listed));
    // The map is ready for its first tick.
    world.map().finalize_init();
    world.map().map_update();
  }
}

TEST_CASE("library: the same seed places the same pawns on the same map, another seed elsewhere") {
  const auto starts = [](std::string_view name, std::uint64_t seed) {
    Arena arena = arena_for(name, seed);
    Rand rand = arena.scene->world.rand(rng_purpose::kSidePlacement, ThingId{0});
    std::vector<Cell> cells;
    for (const TeamPlacement& team :
         place_teams(arena.scene->world, arena.spec, arena.layout, listed_sizes(arena.spec), rand)) {
      for (const auto& squad : team.squads) {
        for (const PawnStart& start : squad) cells.push_back(start.cell);
      }
    }
    if (const int raider_team = raid_team(arena.spec); raider_team >= 0) {
      int raiders = 0;
      const SquadSizes sizes = listed_sizes(arena.spec);
      for (const int n : sizes[static_cast<std::size_t>(raider_team)]) raiders += n;
      Rand raid_rand = arena.scene->world.rand(rng_purpose::kRaidArrival, ThingId{0});
      const RaidArrival arrival = arrive_raid(arena.scene->world, *arena.spec.raid, arena.layout, raiders, raid_rand);
      cells.insert(cells.end(), arrival.cells.begin(), arrival.cells.end());
    }
    return cells;
  };
  for (const std::string_view name : {"duel_cover", "raid_killbox_8v5", "raid_bunker_6v4"}) {
    CHECK(starts(name, 31) == starts(name, 31));
    if (starts(name, 31) == starts(name, 32)) test::fail(__FILE__, __LINE__, std::string(name) + " ignores the seed");
  }
}
