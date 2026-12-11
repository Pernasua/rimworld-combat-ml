// The raid bases' Combat Extended options and a Combat Extended turret's
// magazine on a map, on the vanilla pack with the Combat Extended overlay:
// the killbox's and the bunker's embrasures (MapSpec::embrasure, an
// impassable building with partial cover: CE_Embrasure), their turret count
// (MapSpec::turrets), the generators' loaded turrets, rwsim-map-1's
// ammo_ratio, and the parameters' validation and canonical form.

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

#include "ce_scenario_fixture.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/thing.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using scenario_test::CeScene;

namespace {

namespace ce = combat::ce;

// A scenario document on the pack set of the pack, with the map's members
// merged into a raid base of the generator and size.
Json raid_doc(const DataPack& pack, std::string_view generator, int size, std::string_view members = "{}") {
  Json doc = Json::parse(R"({"format": "rwsim-scenario-1", "name": "probe", "teams": [
    {"faction": "PlayerColony", "side": "defender", "squads": [{"pawns": [{"kind": "Colonist"}], "lord": "none"}]},
    {"faction": "Pirate", "side": "edge", "squads": [{"pawns": [{"kind": "Pirate"}], "lord": "assault_colony"}]}],
    "raid": {}})");
  if (pack.ruleset() == Ruleset::CombatExtended) {
    doc.set("ruleset", "combat_extended");
    doc.set("mod_packs", Json::parse(R"(["mods/combat_extended.json"])"));
  }
  Json map = Json::object();
  map.set("generator", std::string(generator));
  map.set("size", size);
  const Json parsed = Json::parse(members);
  for (const JsonMember& member : parsed.as_object()) map.set(member.key, member.value);
  doc.set("map", map);
  return doc;
}

MapSpec ce_map(std::string_view generator, int size, std::string_view members) {
  return ScenarioSpec::from_json(raid_doc(*scenario_test::ce_pack(), generator, size, members),
                                 *scenario_test::ce_pack())
      .map;
}

std::string refusal(const Json& doc, const DataPack& pack) {
  try {
    static_cast<void>(ScenarioSpec::from_json(doc, pack));
  } catch (const std::invalid_argument& error) {
    return error.what();
  }
  return {};
}

struct Built {
  std::unique_ptr<game::Simulation> sim;
  ArenaLayout layout;
  FactionId colony = kNoFaction;
};

// The arena on a Simulation of the Combat Extended pack set, whose listener
// runs Building_TurretGunCE.SpawnSetup as the turrets spawn.
Built build(const MapSpec& map, std::uint64_t seed) {
  Built built{std::make_unique<game::Simulation>(scenario_test::ce_pack(), seed), {}};
  World& world = built.sim->world();
  Faction& colony = world.make_faction(&world.pack().get<FactionDef>("PlayerColony"), "Colony");
  Faction& pirates = world.make_faction(&world.pack().get<FactionDef>("Pirate"), "Pirates");
  set_relation(colony, pirates, -100, FactionRelationKind::Hostile);
  built.colony = colony.id;
  Rand rand = world.rand(rng_purpose::kArena, ThingId{0});
  built.layout = generate_arena(world, map, {colony.id, pirates.id}, rand, scenario_test::data_dir());
  return built;
}

// Every turret is the defender's Building_TurretGunCE with a full magazine
// of its gun's selected round: the player's, which Building_TurretGunCE's
// first spawn leaves empty on the colony's map, loaded as a colony keeps it.
void check_loaded_turrets(const Built& built, std::size_t count) {
  World& world = built.sim->world();
  const std::vector<Thing*> turrets = scenario_test::things_of(world, "Turret_MiniTurret");
  CHECK_EQ(turrets.size(), count);
  for (Thing* thing : turrets) {
    Building& turret = *as_building(*thing);
    CHECK_EQ(turret.faction, built.colony);
    CHECK(ce::is_ce_ammo_turret(turret));
    CHECK(!turret.fuel.has_value());
    const Thing* gun = ce::turret_ammo_gun(turret);
    REQUIRE(gun != nullptr);
    // Gun_MiniTurret: a 100-round magazine of 5.56x45mm NATO, FMJ first.
    CHECK_EQ(ce::mag_size(world, *gun), 100);
    CHECK_EQ(ce::cur_mag_count(*gun), 100);
    CHECK_EQ(ce::current_ammo(*gun)->def_name, "Ammo_556x45mmNATO_FMJ");
  }
}

bool is_def(const Building* building, std::string_view name) {
  return building != nullptr && building->def->def_name == name;
}

}  // namespace

TEST_CASE("ce arena: the killbox's embrasures take its barricades' place in the firing line, its turrets loaded") {
  for (const int size : {40, 70, 100}) {
    const Built built = build(ce_map("killbox", size, R"({"embrasure": "CE_Embrasure"})"), 21);
    World& world = built.sim->world();
    const Map& map = world.map();
    const ArenaLayout& layout = built.layout;
    // The firing line: sandbags toward the entrance, embrasures of granite
    // toward the corners where the barricades stood.
    int sandbags = 0;
    int embrasures = 0;
    REQUIRE(!layout.features.firing_line.empty());
    for (const Cell c : layout.features.firing_line) {
      CHECK(gen_grid::standable(c, map));
      const Building* cover = gen_grid::get_first_building(c + Cell(-1, 0), map);
      REQUIRE(cover != nullptr);
      if (is_def(cover, "CE_Embrasure")) {
        ++embrasures;
        CHECK_EQ(cover->stuff->def_name, "BlocksGranite");
        CHECK_EQ(cover->faction, built.colony);
        CHECK(gen_grid::impassable(cover->position, map));
      } else {
        CHECK(is_def(cover, "Sandbags"));
        ++sandbags;
      }
    }
    CHECK(sandbags > 0);
    CHECK(embrasures > 0);
    CHECK(scenario_test::things_of(world, "Barricade").empty());
    // The middle of the line stays crossable: the raid reaches every
    // defender cell with the doors shut.
    const std::vector<Cell> edges = scenario_test::edge_cells(map, layout.attacker_edges);
    CHECK(scenario_test::all_reached(map, scenario_test::flood(map, edges, TraverseMode::NoPassClosedDoors),
                                     layout.defender_zone));
    check_loaded_turrets(built, static_cast<std::size_t>(std::clamp(size / 20, 2, 5)));
  }
}

TEST_CASE("ce arena: the bunker's embrasures sit in each room's exterior walls, its defenders right inside them") {
  for (const int size : {40, 60, 100}) {
    const Built built = build(ce_map("bunker_breach", size, R"({"embrasure": "CE_Embrasure", "turrets": 1})"), 13);
    World& world = built.sim->world();
    const Map& map = world.map();
    const ArenaLayout& layout = built.layout;
    // Two embrasures in the middle of each exterior wall of each room: a
    // corner room has two exterior walls and a middle room one, so 16 for
    // two columns of rooms and 20 for three (a compound 30 or more wide).
    const int width = std::clamp(size / 2, 20, 40);
    const std::size_t expected = width >= 30 ? 20u : 16u;
    const std::vector<Thing*> embrasures = scenario_test::things_of(world, "CE_Embrasure");
    CHECK_EQ(embrasures.size(), expected);
    for (const Thing* embrasure : embrasures) {
      CHECK_EQ(embrasure->faction, built.colony);
      CHECK(embrasure->def->passability == Traversability::Impassable);
      CHECK(embrasure->def->fillage() == FillCategory::Partial);
      // An exterior wall cell: open ground on one side, a roofed room on the
      // other.
      int outside = 0;
      int inside = 0;
      for (const Cell offset : gen_adj::kCardinalDirections) {
        const Cell c = embrasure->position + offset;
        if (!gen_grid::standable(c, map)) continue;
        (gen_grid::roofed(c, map) ? inside : outside) += 1;
      }
      CHECK_EQ(outside, 1);
      CHECK_EQ(inside, 1);
    }
    // The defenders stand right inside them, a cell each, under the roof,
    // and the raid reaches them through the held-open doors.
    CHECK_EQ(layout.defender_zone.size(), expected);
    for (const Cell c : layout.defender_zone) {
      CHECK(gen_grid::roofed(c, map));
      const bool behind = std::ranges::any_of(gen_adj::kCardinalDirections, [&](Cell offset) {
        return is_def(gen_grid::get_edifice(c + offset, map), "CE_Embrasure");
      });
      CHECK(behind);
    }
    const std::vector<Cell> edges = scenario_test::edge_cells(map, layout.attacker_edges);
    CHECK(scenario_test::all_reached(map, scenario_test::flood(map, edges, TraverseMode::NoPassClosedDoors),
                                     layout.defender_zone));
    // One turret, off the north-west corner of the compound, loaded.
    check_loaded_turrets(built, 1u);
    const Thing& turret = *scenario_test::things_of(world, "Turret_MiniTurret")[0];
    for (const Thing* embrasure : embrasures) {
      CHECK(turret.position.x < embrasure->position.x);
      CHECK(turret.position.z > embrasure->position.z);
    }
  }
  // Without an embrasure the bunker is the vanilla one: its rooms' cells for
  // the defenders and two turrets; four take every corner.
  const Built plain = build(ce_map("bunker_breach", 60, "{}"), 13);
  CHECK(scenario_test::things_of(plain.sim->world(), "CE_Embrasure").empty());
  CHECK(plain.layout.defender_zone.size() > 100u);
  check_loaded_turrets(plain, 2u);
  check_loaded_turrets(build(ce_map("bunker_breach", 60, R"({"turrets": 4})"), 13), 4u);
  check_loaded_turrets(build(ce_map("bunker_breach", 60, R"({"turrets": 0})"), 13), 0u);
}

TEST_CASE("ce arena: the embrasure and the turret count are the raid bases' parameters, written when not the default") {
  const DataPack& ce = *scenario_test::ce_pack();
  const DataPack& vanilla = *scenario_test::vanilla_pack();
  // Read and written back; the generator's own turret count reads as the
  // default and is not written.
  const ScenarioSpec killbox =
      ScenarioSpec::from_json(raid_doc(ce, "killbox", 70, R"({"embrasure": "CE_Embrasure", "turrets": 3})"), ce);
  CHECK_EQ(killbox.map.embrasure, "CE_Embrasure");
  CHECK(!killbox.map.turrets.has_value());
  CHECK(killbox.to_json().at("map") == Json::parse(R"({"generator": "killbox", "size": 70, "embrasure": "CE_Embrasure"})"));
  const ScenarioSpec two = ScenarioSpec::from_json(raid_doc(ce, "killbox", 70, R"({"turrets": 2})"), ce);
  CHECK(two.map.turrets == std::optional<int>(2));
  CHECK(two.to_json().at("map") == Json::parse(R"({"generator": "killbox", "size": 70, "turrets": 2})"));
  CHECK(ScenarioSpec::from_json(two.to_json(), ce) == two);
  CHECK_EQ(default_turret_count(ArenaGenerator::Killbox, 40), 2);
  CHECK_EQ(default_turret_count(ArenaGenerator::Killbox, 100), 5);
  CHECK_EQ(default_turret_count(ArenaGenerator::BunkerBreach, 60), 2);

  const auto refused = [](const Json& doc, const DataPack& pack, std::string_view path, std::string_view reason) {
    const std::string what = refusal(doc, pack);
    if (what.find(std::string(path) + ": " + std::string(reason)) == std::string::npos) {
      test::fail(__FILE__, __LINE__, "expected " + std::string(path) + ": " + std::string(reason) + ", got " + what);
    }
  };
  // A skirmish generator reads neither; the embrasure must stop movement and
  // let shots pass over (a wall stops both, sandbags neither); the counts
  // stay within the base's turret spots.
  refused(raid_doc(ce, "walls_and_doors", 60, R"({"embrasure": "CE_Embrasure"})"), ce, "map.embrasure",
          "walls_and_doors does not read it");
  refused(raid_doc(ce, "open", 60, R"({"turrets": 1})"), ce, "map.turrets", "open does not read it");
  refused(raid_doc(ce, "killbox", 70, R"({"embrasure": "Wall"})"), ce, "map.embrasure",
          "Wall is not a single-cell impassable building with partial cover");
  refused(raid_doc(ce, "killbox", 70, R"({"embrasure": "Sandbags"})"), ce, "map.embrasure",
          "Sandbags is not a single-cell impassable building with partial cover");
  refused(raid_doc(ce, "killbox", 70, R"({"turrets": 6})"), ce, "map.turrets", "turrets is 0 to 5");
  refused(raid_doc(ce, "bunker_breach", 60, R"({"turrets": 5})"), ce, "map.turrets", "turrets is 0 to 4");
  // The vanilla pack has no CE_Embrasure.
  refused(raid_doc(vanilla, "killbox", 70, R"({"embrasure": "CE_Embrasure"})"), vanilla, "map.embrasure",
          "unknown ThingDef \"CE_Embrasure\"");
}

TEST_CASE("ce map file: a Combat Extended turret's ammo_ratio loads its magazine as a save holds it") {
  const DataPack& ce = *scenario_test::ce_pack();
  const Json doc = Json::parse(R"({"format": "rwsim-map-1", "name": "turrets", "source": "test", "width": 20,
    "height": 12, "things": [
      {"def": "Turret_MiniTurret", "stuff": "Steel", "x": 3, "z": 3, "faction": "defender", "ammo_ratio": 0.5},
      {"def": "Turret_MiniTurret", "stuff": "Steel", "x": 6, "z": 3, "faction": "defender"},
      {"def": "Turret_MiniTurret", "stuff": "Steel", "x": 9, "z": 3, "faction": "attacker"},
      {"def": "Turret_MiniTurret", "stuff": "Steel", "x": 12, "z": 3, "faction": "attacker", "ammo_ratio": 0},
      {"def": "Turret_MiniTurret", "stuff": "Steel", "x": 15, "z": 3, "faction": "defender", "fuel_ratio": 1},
      {"def": "Turret_MiniTurret", "stuff": "Steel", "x": 18, "z": 3, "faction": "defender", "fuel_ratio": 1,
       "ammo_ratio": 0.25}]})");
  const MapPlan plan = map_plan_from_json(doc, ce);
  CHECK(plan.things[0].ammo_ratio == std::optional<float>(0.5f));
  CHECK(!plan.things[1].ammo_ratio.has_value());
  CHECK(map_plan_from_json(map_plan_to_json(plan), ce) == plan);
  CHECK_EQ(map_plan_to_json(plan).at("things").at(std::size_t{0}).at("ammo_ratio").as_float(), 0.5f);

  game::Simulation sim(scenario_test::ce_pack(), 3);
  World& world = sim.world();
  Faction& colony = world.make_faction(&ce.get<FactionDef>("PlayerColony"), "Colony");
  Faction& pirates = world.make_faction(&ce.get<FactionDef>("Pirate"), "Pirates");
  set_relation(colony, pirates, -100, FactionRelationKind::Hostile);
  const ArenaLayout layout = materialize_map(world, plan, {colony.id, pirates.id});
  const auto magazine = [&](std::size_t i) {
    return ce::cur_mag_count(*ce::turret_ammo_gun(*as_building(*world.find(layout.things[i]))));
  };
  // Half of the 100-round magazine; the player's turret without one stays
  // empty and the pirates' fills (Building_TurretGunCE.SpawnSetup on the
  // colony's map); the saved count holds for an enemy turret too.
  CHECK_EQ(magazine(0), 50);
  CHECK_EQ(magazine(1), 0);
  CHECK_EQ(magazine(2), 100);
  CHECK_EQ(magazine(3), 0);
  CHECK_EQ(magazine(4), 100);
  CHECK_EQ(magazine(5), 25);
  CHECK_EQ(ce::current_ammo(*ce::turret_ammo_gun(*as_building(*world.find(layout.things[0]))))->def_name,
           "Ammo_556x45mmNATO_FMJ");

  // Only a turret whose gun has CompAmmoUser takes it, a share in [0, 1].
  const auto with_thing = [&](std::string_view thing, const DataPack& pack) {
    Json bad = Json::parse(R"({"format": "rwsim-map-1", "name": "bad", "source": "test", "width": 20, "height": 12})");
    Json things = Json::array();
    things.push_back(Json::parse(thing));
    bad.set("things", things);
    try {
      static_cast<void>(map_plan_from_json(bad, pack));
    } catch (const std::invalid_argument& error) {
      return std::string(error.what());
    }
    return std::string();
  };
  const std::string reason = "ammo_ratio needs a turret whose gun has a CompAmmoUser and a value in [0, 1]";
  CHECK(with_thing(R"({"def": "Turret_MiniTurret", "stuff": "Steel", "x": 3, "z": 3, "faction": "defender",
    "ammo_ratio": 1.5})", ce).find(reason) != std::string::npos);
  CHECK(with_thing(R"({"def": "Wall", "stuff": "BlocksGranite", "x": 3, "z": 3, "faction": "defender",
    "ammo_ratio": 1})", ce).find(reason) != std::string::npos);
  // The vanilla mini-turret's gun has no magazine (its barrel is a
  // CompRefuelable).
  CHECK(with_thing(R"({"def": "Turret_MiniTurret", "stuff": "Steel", "x": 3, "z": 3, "faction": "defender",
    "ammo_ratio": 1})", *scenario_test::vanilla_pack()).find(reason) != std::string::npos);
  CHECK(turret_gun_uses_ammo(ce.get<ThingDef>("Turret_MiniTurret")));
  CHECK(!turret_gun_uses_ammo(scenario_test::vanilla_pack()->get<ThingDef>("Turret_MiniTurret")));
}
