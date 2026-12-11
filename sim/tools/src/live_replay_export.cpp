#include "rwsim/tools/live_replay.hpp"

#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/combat/ability.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::tools {
namespace {

std::string_view role_name(scenario::TeamRole role) {
  switch (role) {
    case scenario::TeamRole::Attacker: return "Attacker";
    case scenario::TeamRole::Defender: return "Defender";
    case scenario::TeamRole::Skirmisher: return "Skirmisher";
  }
  return "Skirmisher";
}

std::string_view seat_name(scenario::TeamSeat seat) {
  switch (seat) {
    case scenario::TeamSeat::Raider: return "raider";
    case scenario::TeamSeat::Ally: return "ally";
    case scenario::TeamSeat::Colonist: return "colonist";
  }
  return "raider";
}

Json export_item(const Thing& thing) {
  Json row = Json::object();
  row.set("def", thing.def->def_name);
  if (thing.stuff != nullptr) row.set("stuff", thing.stuff->def_name);
  if (thing.def->use_hit_points) row.set("hp", thing.hit_points);
  row.set("count", thing.stack_count);
  if (thing.quality.has_value()) row.set("quality", std::string(enum_name(*thing.quality)));
  if (thing.apparel_charges.has_value()) row.set("charges", thing.apparel_charges->remaining_charges);
  return row;
}

}  // namespace

Json export_scenario_blueprint(const std::filesystem::path& scenario_path, std::uint64_t seed,
                               std::shared_ptr<const DataPack> pack, const std::filesystem::path& data_dir) {
  const scenario::ScenarioSpec spec = scenario::load_scenario_file(scenario_path, *pack);
  scenario::BuiltScenario built = scenario::make_simulation(pack, spec, seed, data_dir);
  const World& world = built.sim->world();
  const Map& map = world.map();
  const IntVec2 size = map.size();

  Json root = Json::object();
  root.set("format", "rwsim-live-blueprint-1");
  root.set("name", built.instance.name);
  root.set("seed", static_cast<std::int64_t>(seed));
  root.set("ruleset", std::string(ruleset_name(world.ruleset())));
  root.set("difficulty", world.difficulty != nullptr ? world.difficulty->def_name : std::string("Rough"));
  root.set("timeoutTicks", built.instance.timeout_ticks);

  // Map cells: default terrain + sparse overrides for non-default terrain or roofs.
  Json map_json = Json::object();
  map_json.set("width", size.x);
  map_json.set("height", size.z);
  const bool orbital = map.vacuum() != nullptr;
  const std::string_view default_terrain = orbital ? "Space" : "Soil";
  map_json.set("defaultTerrain", std::string(default_terrain));
  if (orbital) map_json.set("inVacuum", true);
  Json terrain_overrides = Json::array();
  Json roof_overrides = Json::array();
  for (int z = 0; z < size.z; ++z) {
    for (int x = 0; x < size.x; ++x) {
      const Cell c{x, z};
      const TerrainDef* terrain = map.terrain_grid().terrain_at(c);
      if (terrain != nullptr && terrain->def_name != default_terrain) {
        Json row = Json::object();
        row.set("x", x);
        row.set("z", z);
        row.set("terrain", terrain->def_name);
        if (orbital) {
          if (const auto* foundation = map.terrain_grid().foundation_at(c)) {
            row.set("foundation", foundation->def_name);
          }
        }
        terrain_overrides.push_back(std::move(row));
      }
      if (const RoofDef* roof = map.roof_grid().roof_at(c)) {
        Json row = Json::object();
        row.set("x", x);
        row.set("z", z);
        row.set("roof", roof->def_name);
        roof_overrides.push_back(std::move(row));
      }
    }
  }
  map_json.set("terrainOverrides", std::move(terrain_overrides));
  map_json.set("roofOverrides", std::move(roof_overrides));

  // Factions and pairwise hostilities.
  Json factions = Json::array();
  for (const Faction& f : world.factions()) {
    Json row = Json::object();
    row.set("id", static_cast<int>(f.id));
    row.set("def", f.def->def_name);
    row.set("isPlayer", f.def->is_player);
    Json hostile = Json::array();
    for (const Faction& other : world.factions()) {
      if (other.id != f.id && hostile_to(&f, &other)) hostile.push_back(static_cast<int>(other.id));
    }
    row.set("hostileTo", std::move(hostile));
    factions.push_back(std::move(row));
  }
  map_json.set("factions", std::move(factions));

  // Spawned buildings, solid plants, and ground items.
  Json buildings = Json::array();
  Json ground_items = Json::array();
  for (const auto& entry : world.things()) {
    const Thing& thing = *entry;
    if (!thing.spawned || thing.destroyed) continue;
    if (const Building* b = as_building(thing)) {
      Json row = Json::object();
      row.set("def", b->def->def_name);
      if (b->stuff != nullptr) row.set("stuff", b->stuff->def_name);
      row.set("x", b->position.x);
      row.set("z", b->position.z);
      row.set("rotation", b->rotation.as_int());
      if (b->faction != kNoFaction) {
        row.set("factionId", static_cast<int>(b->faction));
        if (const Faction* f = world.find_faction(b->faction)) row.set("faction", f->def->def_name);
      }
      if (b->def->use_hit_points) row.set("hp", b->hit_points);
      if (b->door.has_value()) {
        row.set("open", b->door->open);
        row.set("holdOpen", b->door->hold_open);
      }
      if (b->power_on.has_value()) row.set("powerOn", *b->power_on);
      if (b->power.has_value() && b->power->properties->is_battery()) {
        row.set("storedEnergy", b->power->stored_energy);
      }
      if (b->fuel.has_value()) row.set("fuel", *b->fuel);
      buildings.push_back(std::move(row));
    } else if (thing.def->category == ThingCategory::Plant && thing.def->fillage() != FillCategory::None) {
      Json row = Json::object();
      row.set("def", thing.def->def_name);
      row.set("x", thing.position.x);
      row.set("z", thing.position.z);
      row.set("rotation", thing.rotation.as_int());
      row.set("isPlant", true);
      buildings.push_back(std::move(row));
    } else if (thing.def->category == ThingCategory::Item && thing.holder == nullptr) {
      Json row = Json::object();
      row.set("x", thing.position.x);
      row.set("z", thing.position.z);
      row.set("item", export_item(thing));
      ground_items.push_back(std::move(row));
    }
  }
  map_json.set("buildings", std::move(buildings));
  map_json.set("groundItems", std::move(ground_items));
  if (built.instance.layout.colony_center.is_valid()) {
    Json center = Json::object();
    center.set("x", built.instance.layout.colony_center.x);
    center.set("z", built.instance.layout.colony_center.z);
    map_json.set("colonyCenter", std::move(center));
  }
  root.set("map", std::move(map_json));

  // Map pawn ThingId -> (team_index, squad_index, lord, defend_point).
  struct PawnMeta {
    int team_index = 0;
    int squad_index = 0;
    std::string control;
    std::string lord;
    std::optional<Cell> defend_point;
  };
  std::map<ThingId, PawnMeta> meta_by_pawn;
  Json teams = Json::array();
  for (std::size_t ti = 0; ti < built.instance.teams.size(); ++ti) {
    const auto& team = built.instance.teams[ti];
    Json t = Json::object();
    t.set("index", static_cast<int>(ti));
    t.set("faction", team.faction_def);
    t.set("factionId", static_cast<int>(team.faction));
    t.set("role", std::string(role_name(team.role)));
    t.set("seat", std::string(seat_name(team.seat)));
    Json objectives = Json::array();
    for (const Cell c : team.objectives) {
      Json o = Json::object();
      o.set("x", c.x);
      o.set("z", c.z);
      objectives.push_back(std::move(o));
    }
    t.set("objectives", std::move(objectives));
    Json squads = Json::array();
    for (std::size_t si = 0; si < team.squads.size(); ++si) {
      const auto& squad = team.squads[si];
      Json s = Json::object();
      s.set("control", squad.control);
      s.set("lord", std::string(scenario::lord_name(squad.lord)));
      s.set("drafted", squad.drafted);
      if (squad.defend_point.has_value()) {
        Json dp = Json::object();
        dp.set("x", squad.defend_point->x);
        dp.set("z", squad.defend_point->z);
        s.set("defendPoint", std::move(dp));
      }
      squads.push_back(std::move(s));
      for (const auto& pi : squad.pawns) {
        meta_by_pawn[pi.pawn] = {static_cast<int>(ti), static_cast<int>(si), squad.control,
                                 std::string(scenario::lord_name(squad.lord)), squad.defend_point};
      }
    }
    t.set("squads", std::move(squads));
    teams.push_back(std::move(t));
  }
  root.set("teams", std::move(teams));

  Json pawns = Json::array();
  for (const Pawn* pawn : world.pawns()) {
    if (!pawn->spawned || pawn->destroyed) continue;
    Json row = Json::object();
    row.set("def", pawn->def->def_name);
    if (pawn->kind_def != nullptr) row.set("kind", pawn->kind_def->def_name);
    row.set("factionId", static_cast<int>(pawn->faction));
    if (const Faction* f = world.find_faction(pawn->faction)) row.set("faction", f->def->def_name);
    if (const auto it = meta_by_pawn.find(pawn->id); it != meta_by_pawn.end()) {
      row.set("teamIndex", it->second.team_index);
      row.set("squadIndex", it->second.squad_index);
      row.set("control", it->second.control);
      row.set("lord", it->second.lord);
      if (it->second.defend_point.has_value()) {
        Json dp = Json::object();
        dp.set("x", it->second.defend_point->x);
        dp.set("z", it->second.defend_point->z);
        row.set("defendPoint", std::move(dp));
      }
    }
    row.set("x", pawn->position.x);
    row.set("z", pawn->position.z);
    row.set("rotation", pawn->rotation.as_int());
    row.set("drafted", pawn->drafted);
    row.set("fireAtWill", pawn->fire_at_will);
    row.set("gender", std::string(enum_name(pawn->gender)));
    row.set("ageBiologicalTicks", pawn->age_biological_ticks);
    row.set("psyfocus", pawn->health.psychic_entropy.current_psyfocus);
    row.set("entropy", pawn->health.psychic_entropy.current_entropy);

    Json skills = Json::array();
    for (const auto& s : pawn->skills) {
      Json sr = Json::object();
      sr.set("def", s.def->def_name);
      sr.set("level", s.level);
      skills.push_back(std::move(sr));
    }
    row.set("skills", std::move(skills));

    Json traits = Json::array();
    for (const auto& tr : pawn->traits) {
      Json t = Json::object();
      t.set("def", tr.def->def_name);
      t.set("degree", tr.degree);
      traits.push_back(std::move(t));
    }
    row.set("traits", std::move(traits));

    Json equipment = Json::array();
    for (const Thing* eq : pawn->equipment) equipment.push_back(export_item(*eq));
    row.set("equipment", std::move(equipment));

    Json apparel = Json::array();
    for (const Thing* ap : pawn->apparel) apparel.push_back(export_item(*ap));
    row.set("apparel", std::move(apparel));

    Json inventory = Json::array();
    for (const Thing* inv : pawn->inventory) inventory.push_back(export_item(*inv));
    row.set("inventory", std::move(inventory));

    Json abilities = Json::array();
    for (const AbilityState* ab : combat::all_abilities_for_reading(*pawn)) {
      if (ab != nullptr && ab->def != nullptr) abilities.push_back(ab->def->def_name);
    }
    row.set("abilities", std::move(abilities));

    Json genes = Json::array();
    for (const auto& g : pawn->genes) {
      Json gr = Json::object();
      gr.set("def", g.def->def_name);
      gr.set("xenogene", g.xenogene);
      genes.push_back(std::move(gr));
    }
    row.set("genes", std::move(genes));
    if (map.vacuum() != nullptr && pawn->xenotype != nullptr) row.set("xenotype", pawn->xenotype->def_name);

    Json hediffs = Json::array();
    for (const auto& h : pawn->health.hediffs) {
      Json hr = Json::object();
      hr.set("def", h.def->def_name);
      if (h.part_index >= 0) hr.set("partIndex", h.part_index);
      hr.set("severity", h.severity);
      if (h.level != 0) hr.set("level", h.level);
      hediffs.push_back(std::move(hr));
    }
    row.set("hediffs", std::move(hediffs));

    pawns.push_back(std::move(row));
  }
  root.set("pawns", std::move(pawns));
  return root;
}

}  // namespace rwsim::tools
