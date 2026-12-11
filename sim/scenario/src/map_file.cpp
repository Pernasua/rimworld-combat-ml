#include "rwsim/scenario/map_file.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>

#include "rwsim/core/json_fields.hpp"
#include "rwsim/core/io.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/apparel_utility.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/outfit_stand.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::scenario {

namespace {

using json_fields::Field;

const char* owner_name(MapOwner owner) {
  switch (owner) {
    case MapOwner::Defender: return "defender";
    case MapOwner::Attacker: return "attacker";
    default: return "neutral";
  }
}

std::string describe_thing(const MapPlan& plan, std::size_t index) {
  const PlannedThing& thing = plan.things[index];
  return "things[" + std::to_string(index) + "] (" + (thing.def != nullptr ? thing.def->def_name : "null") + " at " +
         to_string(thing.position) + ")";
}

[[noreturn]] void invalid(const MapPlan& plan, const std::string& message) {
  throw std::invalid_argument(std::string(kMapFormat) + " map \"" + plan.name + "\": " + message);
}

bool valid_tag(std::string_view tag) {
  return !tag.empty() && std::ranges::all_of(tag, [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
}

// A def that keeps defaultPlacingRot whatever the transform
// (Gravship.GetPlacementValues): it cannot rotate and is square or not a building.
bool keeps_placing_rot(const ThingDef& def) {
  return !def.rotatable && (def.size.x == def.size.z || def.category != ThingCategory::Building);
}

template <class T>
const T& lookup(const DataPack& pack, const Field& field) {
  const std::string name = field.string();
  const T* def = pack.find<T>(name);
  if (def == nullptr) field.fail("unknown " + std::string(T::kTypeName) + " \"" + name + "\"");
  return *def;
}

// A thing's stuff: one that can make it for a def made from stuff, none
// otherwise.
void check_stuff(const MapPlan& plan, const std::string& where, const ThingDef& def, const ThingDef* stuff) {
  if (def.made_from_stuff()) {
    if (stuff == nullptr) invalid(plan, where + ": " + def.def_name + " is made from stuff and needs one");
    if (!stuff->is_stuff() || !stuff->stuff_props->can_make(def)) {
      invalid(plan, where + ": " + stuff->def_name + " cannot make " + def.def_name);
    }
  } else if (stuff != nullptr) {
    invalid(plan, where + ": " + def.def_name + " is not made from stuff");
  }
}

}  // namespace

bool on_map_edge(Cell c, IntVec2 size, Rot4 edge) {
  switch (edge.as_int()) {
    case 0: return c.z == size.z - 1;
    case 1: return c.x == size.x - 1;
    case 2: return c.z == 0;
    default: return c.x == 0;
  }
}

MapPlan make_empty_plan(IntVec2 size, const TerrainDef& default_terrain) {
  if (size.x <= 0 || size.z <= 0) throw std::invalid_argument("a map needs a positive size");
  MapPlan plan;
  plan.size = size;
  plan.default_terrain = &default_terrain;
  const std::size_t cells = static_cast<std::size_t>(size.x) * static_cast<std::size_t>(size.z);
  plan.terrain.assign(cells, &default_terrain);
  plan.roofs.assign(cells, nullptr);
  return plan;
}

bool turret_gun_uses_ammo(const ThingDef& def) {
  const ThingDef* gun = def.building.has_value() ? def.building->turret_gun_def : nullptr;
  return gun != nullptr && gun->comp_properties<CompProperties_AmmoUser>() != nullptr;
}

CellRect occupied_rect(const PlannedThing& thing) {
  return gen_adj::occupied_rect(thing.position, thing.rotation, thing.def->size);
}

void validate_map_plan(const MapPlan& plan) {
  if (plan.size.x <= 0 || plan.size.z <= 0) invalid(plan, "the size must be positive");
  const std::size_t cells = static_cast<std::size_t>(plan.size.x) * static_cast<std::size_t>(plan.size.z);
  if (plan.terrain.size() != cells || plan.roofs.size() != cells ||
      (!plan.foundations.empty() && plan.foundations.size() != cells)) invalid(plan, "the grids do not match the size");
  if (plan.default_terrain == nullptr) invalid(plan, "no default terrain");
  if (plan.default_terrain->temporary) invalid(plan, "default terrain is temporary");
  for (std::size_t i = 0; i < cells; ++i) {
    const TerrainDef* terrain = plan.terrain[i];
    if (terrain == nullptr) invalid(plan, "a cell has no terrain");
    if (terrain->temporary) invalid(plan, "terrain " + terrain->def_name + " is temporary");
    const TerrainDef* foundation = plan.foundations.empty() ? nullptr : plan.foundations[i];
    if (foundation != nullptr && (!foundation->is_foundation || foundation->temporary)) {
      invalid(plan, "foundation " + foundation->def_name + " is not a permanent foundation");
    }
  }

  std::vector<std::array<int, 2>> occupants(cells, {-1, -1});
  for (std::size_t i = 0; i < plan.things.size(); ++i) {
    const PlannedThing& thing = plan.things[i];
    if (thing.def == nullptr) invalid(plan, "things[" + std::to_string(i) + "] has no def");
    const ThingDef& def = *thing.def;
    const std::string where = describe_thing(plan, i);
    if (def.category != ThingCategory::Building && def.category != ThingCategory::Plant &&
        def.category != ThingCategory::Item) {
      invalid(plan, where + ": only buildings, plants and items belong to a map");
    }
    check_stuff(plan, where, def, thing.stuff);
    if (keeps_placing_rot(def) && thing.rotation != def.default_placing_rot) {
      invalid(plan, where + ": " + def.def_name + " cannot rotate and must face " +
                        json_fields::rot_name(def.default_placing_rot));
    }
    const CellRect rect = occupied_rect(thing);
    if (!rect.in_bounds(plan.size)) invalid(plan, where + ": the footprint leaves the map");
    const bool conduit = def.building && def.building->is_power_conduit;
    for (const Cell c : rect.cells()) {
      auto& occupants_at_cell = occupants[static_cast<std::size_t>(plan.index_of(c))];
      int& slot = occupants_at_cell[conduit ? 1 : 0];
      if (slot >= 0) {
        invalid(plan, where + " overlaps " + describe_thing(plan, static_cast<std::size_t>(slot)) + " at " +
                          to_string(c));
      }
      const int under_or_over = occupants_at_cell[conduit ? 0 : 1];
      if (under_or_over >= 0) {
        const ThingDef& other = *plan.things[static_cast<std::size_t>(under_or_over)].def;
        const ThingDef& surface = conduit ? other : def;
        if (surface.category != ThingCategory::Building || surface.ever_transmits_power() ||
            spawning_wipes(def, other, true) || spawning_wipes(other, def, true)) {
          invalid(plan, where + " overlaps " + describe_thing(plan, static_cast<std::size_t>(under_or_over)) + " at " +
                            to_string(c));
        }
      }
      slot = static_cast<int>(i);
    }
    if (thing.hp_ratio.has_value() &&
        (!def.use_hit_points || !(*thing.hp_ratio > 0.0f && *thing.hp_ratio <= 1.0f))) {
      invalid(plan, where + ": hp_ratio needs a def with hit points and a value in (0, 1]");
    }
    if (thing.power_on.has_value() && !has_power_trader(def)) {
      invalid(plan, where + ": power_on needs a def with a CompPowerTrader");
    }
    if (thing.fuel_ratio.has_value() &&
        ((def.comp_properties<CompProperties_Refuelable>() == nullptr && !turret_gun_uses_ammo(def)) ||
         !(*thing.fuel_ratio >= 0.0f && *thing.fuel_ratio <= 1.0f))) {
      invalid(plan, where + ": fuel_ratio needs a refuelable def or a CE ammo turret and a value in [0, 1]");
    }
    if (thing.ammo_ratio.has_value() &&
        (!turret_gun_uses_ammo(def) || !(*thing.ammo_ratio >= 0.0f && *thing.ammo_ratio <= 1.0f))) {
      invalid(plan, where + ": ammo_ratio needs a turret whose gun has a CompAmmoUser and a value in [0, 1]");
    }
    if (thing.open.has_value() && !def.is_door()) invalid(plan, where + ": open needs a door");
    if (thing.hold_open.has_value() && !def.is_door()) invalid(plan, where + ": hold_open needs a door");
    if (!thing.value_tag.empty() && !valid_tag(thing.value_tag)) {
      invalid(plan, where + ": a value tag is lowercase letters, digits and underscores");
    }
    if ((!thing.contents.empty() || !thing.storage_allow.empty()) && !is_a(def.thing_class, "Building_OutfitStand")) {
      invalid(plan, where + ": contents and storage_allow need an outfit stand");
    }
    for (std::size_t c = 0; c < thing.contents.size(); ++c) {
      const PlannedContent& content = thing.contents[c];
      const std::string held = where + " contents[" + std::to_string(c) + "]";
      if (content.def == nullptr) invalid(plan, held + " has no def");
      if (content.def->category != ThingCategory::Item || !(content.def->is_apparel() || content.def->is_weapon())) {
        invalid(plan, held + ": " + content.def->def_name + " is neither apparel nor a weapon");
      }
      check_stuff(plan, held, *content.def, content.stuff);
    }
  }

  if (plan.zones.defender_cells.has_value()) {
    for (const Cell c : *plan.zones.defender_cells) {
      if (!c.in_bounds(plan.size)) invalid(plan, "the defender cell " + to_string(c) + " is off the map");
    }
  }
  if (plan.zones.attacker_edges.has_value()) {
    const std::vector<Rot4>& edges = *plan.zones.attacker_edges;
    for (std::size_t i = 0; i < edges.size(); ++i) {
      for (std::size_t j = 0; j < i; ++j) {
        if (edges[i] == edges[j]) invalid(plan, "an attacker edge is listed twice");
      }
    }
  }
  if (plan.zones.colony_center.has_value() && !plan.zones.colony_center->in_bounds(plan.size)) {
    invalid(plan, "the colony center is off the map");
  }
}

void validate_outfit_stands(const MapPlan& plan, const DataPack& pack) {
  const BodyDef& human = pack.get<BodyDef>("Human");
  for (std::size_t i = 0; i < plan.things.size(); ++i) {
    const PlannedThing& thing = plan.things[i];
    if (thing.contents.empty() && thing.storage_allow.empty()) continue;
    const std::string where = describe_thing(plan, i);
    for (const std::string& category : thing.storage_allow) {
      if (pack.find<ThingCategoryDef>(category) == nullptr) {
        invalid(plan, where + ": storage_allow names no ThingCategoryDef " + category);
      }
    }
    bool weapon = false;
    for (std::size_t c = 0; c < thing.contents.size(); ++c) {
      const ThingDef& held = *thing.contents[c].def;
      const std::string at = where + " contents[" + std::to_string(c) + "] " + held.def_name;
      if (!stand_settings_allow(pack, *thing.def, thing.storage_allow, held)) {
        invalid(plan, at + ": the stand's storage settings do not allow it");
      }
      if (!held.is_apparel()) {
        if (weapon) invalid(plan, at + ": the stand holds one weapon");
        weapon = true;
        continue;
      }
      for (std::size_t o = 0; o < c; ++o) {
        const ThingDef& other = *thing.contents[o].def;
        if (other.is_apparel() && !can_wear_together(pack, held, other, human)) {
          invalid(plan, at + ": it cannot be worn with " + other.def_name);
        }
      }
    }
  }
}

MapPlan map_plan_from_json(const Json& json, const DataPack& pack) {
  const Field root(kMapFormat, "", json);
  root.expect_object(
      {"format", "name", "source", "width", "height", "default_terrain", "in_vacuum", "terrain", "foundations", "roofs",
       "things", "zones"});
  if (root.at("format").string() != kMapFormat) root.at("format").fail("expected \"rwsim-map-1\"");
  const IntVec2 size(root.at("width").integer(), root.at("height").integer());
  if (size.x <= 0 || size.z <= 0) root.fail("width and height must be positive");
  const TerrainDef& default_terrain =
      root.has("default_terrain") ? lookup<TerrainDef>(pack, root.at("default_terrain"))
                                  : pack.get<TerrainDef>("Soil");
  MapPlan plan = make_empty_plan(size, default_terrain);
  plan.in_vacuum = root.has("in_vacuum") && root.at("in_vacuum").boolean();
  plan.name = root.at("name").string();
  plan.source = root.at("source").string();

  const auto read_cell = [&](const Field& entry) {
    const Cell c(entry.at("x").integer(), entry.at("z").integer());
    if (!c.in_bounds(size)) entry.fail("the cell " + to_string(c) + " is off the map");
    return c;
  };
  const auto read_terrain = [&](std::string_view key, std::vector<const TerrainDef*>& grid) {
    if (!root.has(key)) return;
    const Field list = root.at(key);
    grid.resize(plan.terrain.size());
    std::vector<bool> seen(grid.size(), false);
    for (std::size_t i = 0; i < list.size(); ++i) {
      const Field entry = list[i];
      entry.expect_object({"x", "z", "def"});
      const Cell c = read_cell(entry);
      const std::size_t index = static_cast<std::size_t>(plan.index_of(c));
      if (seen[index]) entry.fail("the cell " + to_string(c) + " is listed twice");
      seen[index] = true;
      grid[index] = &lookup<TerrainDef>(pack, entry.at("def"));
    }
  };
  read_terrain("terrain", plan.terrain);
  read_terrain("foundations", plan.foundations);
  if (root.has("roofs")) {
    const Field list = root.at("roofs");
    std::vector<bool> seen(plan.roofs.size(), false);
    for (std::size_t i = 0; i < list.size(); ++i) {
      const Field entry = list[i];
      entry.expect_object({"x", "z", "def"});
      const Cell c = read_cell(entry);
      const std::size_t index = static_cast<std::size_t>(plan.index_of(c));
      if (seen[index]) entry.fail("the cell " + to_string(c) + " is listed twice");
      seen[index] = true;
      plan.roofs[index] = &lookup<RoofDef>(pack, entry.at("def"));
    }
  }
  if (root.has("things")) {
    const Field list = root.at("things");
    for (std::size_t i = 0; i < list.size(); ++i) {
      const Field entry = list[i];
      entry.expect_object({"def", "stuff", "x", "z", "rot", "faction", "hp_ratio", "power_on", "fuel_ratio",
                           "ammo_ratio", "open", "hold_open", "value_tag", "contents", "storage_allow"});
      PlannedThing thing;
      thing.def = &lookup<ThingDef>(pack, entry.at("def"));
      if (entry.has("stuff")) thing.stuff = &lookup<ThingDef>(pack, entry.at("stuff"));
      thing.position = Cell(entry.at("x").integer(), entry.at("z").integer());
      if (entry.has("rot")) thing.rotation = entry.at("rot").rot();
      const std::string faction = entry.at("faction").string();
      if (faction == "defender") {
        thing.owner = MapOwner::Defender;
      } else if (faction == "attacker") {
        thing.owner = MapOwner::Attacker;
      } else if (faction != "neutral") {
        entry.at("faction").fail("expected defender, attacker or neutral");
      }
      if (entry.has("hp_ratio")) thing.hp_ratio = entry.at("hp_ratio").number();
      if (entry.has("power_on")) thing.power_on = entry.at("power_on").boolean();
      if (entry.has("fuel_ratio")) thing.fuel_ratio = entry.at("fuel_ratio").number();
      if (entry.has("ammo_ratio")) thing.ammo_ratio = entry.at("ammo_ratio").number();
      if (entry.has("open")) thing.open = entry.at("open").boolean();
      if (entry.has("hold_open")) thing.hold_open = entry.at("hold_open").boolean();
      if (entry.has("value_tag")) thing.value_tag = entry.at("value_tag").string();
      if (entry.has("contents")) {
        const Field contents = entry.at("contents");
        for (std::size_t c = 0; c < contents.size(); ++c) {
          const Field held = contents[c];
          held.expect_object({"def", "stuff"});
          PlannedContent content;
          content.def = &lookup<ThingDef>(pack, held.at("def"));
          if (held.has("stuff")) content.stuff = &lookup<ThingDef>(pack, held.at("stuff"));
          thing.contents.push_back(content);
        }
      }
      if (entry.has("storage_allow")) {
        const Field allow = entry.at("storage_allow");
        for (std::size_t c = 0; c < allow.size(); ++c) thing.storage_allow.push_back(allow[c].string());
      }
      plan.things.push_back(std::move(thing));
    }
  }
  if (root.has("zones")) {
    const Field zones = root.at("zones");
    zones.expect_object({"defender_cells", "attacker_edges", "colony_center"});
    if (zones.has("defender_cells")) {
      const Field list = zones.at("defender_cells");
      std::vector<Cell> cells;
      for (std::size_t i = 0; i < list.size(); ++i) cells.push_back(list[i].cell());
      plan.zones.defender_cells = std::move(cells);
    }
    if (zones.has("attacker_edges")) {
      const Field list = zones.at("attacker_edges");
      std::vector<Rot4> edges;
      for (std::size_t i = 0; i < list.size(); ++i) edges.push_back(list[i].rot());
      if (edges.empty()) list.fail("list at least one edge, or leave attacker_edges out for all four");
      plan.zones.attacker_edges = std::move(edges);
    }
    if (zones.has("colony_center")) plan.zones.colony_center = zones.at("colony_center").cell();
  }
  validate_map_plan(plan);
  validate_outfit_stands(plan, pack);
  return plan;
}

Json map_plan_to_json(const MapPlan& plan) {
  Json out = Json::object();
  out.set("format", std::string(kMapFormat));
  out.set("name", plan.name);
  out.set("source", plan.source);
  out.set("width", plan.size.x);
  out.set("height", plan.size.z);
  if (plan.in_vacuum) out.set("in_vacuum", true);
  if (plan.default_terrain->def_name != "Soil") out.set("default_terrain", plan.default_terrain->def_name);
  Json terrain = Json::array();
  Json foundations = Json::array();
  Json roofs = Json::array();
  for (int z = 0; z < plan.size.z; ++z) {
    for (int x = 0; x < plan.size.x; ++x) {
      const Cell c(x, z);
      if (plan.terrain_at(c) != plan.default_terrain) {
        Json entry = json_fields::cell_json(c);
        entry.set("def", plan.terrain_at(c)->def_name);
        terrain.push_back(std::move(entry));
      }
      if (const TerrainDef* foundation = plan.foundation_at(c)) {
        Json entry = json_fields::cell_json(c);
        entry.set("def", foundation->def_name);
        foundations.push_back(std::move(entry));
      }
      if (plan.roof_at(c) != nullptr) {
        Json entry = json_fields::cell_json(c);
        entry.set("def", plan.roof_at(c)->def_name);
        roofs.push_back(std::move(entry));
      }
    }
  }
  if (terrain.size() > 0) out.set("terrain", std::move(terrain));
  if (foundations.size() > 0) out.set("foundations", std::move(foundations));
  if (roofs.size() > 0) out.set("roofs", std::move(roofs));
  Json things = Json::array();
  for (const PlannedThing& thing : plan.things) {
    Json entry = Json::object();
    entry.set("def", thing.def->def_name);
    if (thing.stuff != nullptr) entry.set("stuff", thing.stuff->def_name);
    entry.set("x", thing.position.x);
    entry.set("z", thing.position.z);
    if (thing.rotation != Rot4::north()) entry.set("rot", json_fields::rot_name(thing.rotation));
    entry.set("faction", owner_name(thing.owner));
    if (thing.hp_ratio.has_value()) entry.set("hp_ratio", *thing.hp_ratio);
    if (thing.power_on.has_value()) entry.set("power_on", *thing.power_on);
    if (thing.fuel_ratio.has_value()) entry.set("fuel_ratio", *thing.fuel_ratio);
    if (thing.ammo_ratio.has_value()) entry.set("ammo_ratio", *thing.ammo_ratio);
    if (thing.open.has_value()) entry.set("open", *thing.open);
    if (thing.hold_open.has_value()) entry.set("hold_open", *thing.hold_open);
    if (!thing.value_tag.empty()) entry.set("value_tag", thing.value_tag);
    if (!thing.contents.empty()) {
      Json contents = Json::array();
      for (const PlannedContent& content : thing.contents) {
        Json held = Json::object();
        held.set("def", content.def->def_name);
        if (content.stuff != nullptr) held.set("stuff", content.stuff->def_name);
        contents.push_back(std::move(held));
      }
      entry.set("contents", std::move(contents));
    }
    if (!thing.storage_allow.empty()) {
      Json allow = Json::array();
      for (const std::string& category : thing.storage_allow) allow.push_back(category);
      entry.set("storage_allow", std::move(allow));
    }
    things.push_back(std::move(entry));
  }
  if (things.size() > 0) out.set("things", std::move(things));
  Json zones = Json::object();
  if (plan.zones.defender_cells.has_value()) {
    Json cells = Json::array();
    for (const Cell c : *plan.zones.defender_cells) cells.push_back(json_fields::cell_json(c));
    zones.set("defender_cells", std::move(cells));
  }
  if (plan.zones.attacker_edges.has_value()) {
    Json edges = Json::array();
    for (const Rot4 edge : *plan.zones.attacker_edges) edges.push_back(json_fields::rot_name(edge));
    zones.set("attacker_edges", std::move(edges));
  }
  if (plan.zones.colony_center.has_value()) {
    zones.set("colony_center", json_fields::cell_json(*plan.zones.colony_center));
  }
  if (zones.size() > 0) out.set("zones", std::move(zones));
  return out;
}

MapPlan load_map_file(const std::filesystem::path& path, const DataPack& pack) {
  try {
    return map_plan_from_json(Json::parse(io::read_file(path)), pack);
  } catch (const JsonParseError& error) {
    throw std::invalid_argument(path.string() + ": " + error.what());
  } catch (const std::invalid_argument& error) {
    throw std::invalid_argument(path.string() + ": " + error.what());
  }
}

std::filesystem::path resolve_map_path(std::string_view map_file, const std::filesystem::path& data_dir) {
  const std::filesystem::path path(map_file);
  return path.is_absolute() ? path : data_dir / path;
}

IntVec2 transformed_size(IntVec2 size, int transform) {
  if (transform < 0 || transform >= kDihedralTransforms) throw std::invalid_argument("a dihedral transform is 0 to 7");
  return transform % 2 == 1 ? IntVec2(size.z, size.x) : size;
}

Cell transform_cell(Cell c, IntVec2 size, int transform) {
  if (transform < 0 || transform >= kDihedralTransforms) throw std::invalid_argument("a dihedral transform is 0 to 7");
  if (transform >= 4) c.x = size.x - 1 - c.x;
  for (int turn = 0; turn < transform % 4; ++turn) {
    c = Cell(c.z, size.x - 1 - c.x);
    size = IntVec2(size.z, size.x);
  }
  return c;
}

Rot4 transform_rot(Rot4 rot, int transform) {
  if (transform < 0 || transform >= kDihedralTransforms) throw std::invalid_argument("a dihedral transform is 0 to 7");
  if (transform >= 4) rot = Rot4(4 - rot.as_int());
  return Rot4(rot.as_int() + transform % 4);
}

int inverse_dihedral_transform(int transform) {
  if (transform < 0 || transform >= kDihedralTransforms) throw std::invalid_argument("a dihedral transform is 0 to 7");
  return transform >= 4 ? transform : (4 - transform) % 4;
}

MapPlan transform_map_plan(const MapPlan& plan, int transform) {
  const IntVec2 size = transformed_size(plan.size, transform);
  MapPlan out = make_empty_plan(size, *plan.default_terrain);
  out.in_vacuum = plan.in_vacuum;
  out.name = plan.name;
  out.source = plan.source;
  out.foundations.resize(plan.foundations.size());
  for (int z = 0; z < plan.size.z; ++z) {
    for (int x = 0; x < plan.size.x; ++x) {
      const Cell c(x, z);
      const std::size_t to = static_cast<std::size_t>(out.index_of(transform_cell(c, plan.size, transform)));
      out.terrain[to] = plan.terrain_at(c);
      if (!out.foundations.empty()) out.foundations[to] = plan.foundation_at(c);
      out.roofs[to] = plan.roof_at(c);
    }
  }
  const auto map_cell = [&](Cell c) { return transform_cell(c, plan.size, transform); };
  for (const PlannedThing& thing : plan.things) {
    PlannedThing moved = thing;
    const CellRect rect = occupied_rect(thing);
    const Cell a = map_cell(rect.min());
    const Cell b = map_cell(rect.max());
    const CellRect target = CellRect::from_limits(a, b);
    moved.rotation =
        keeps_placing_rot(*thing.def) ? thing.def->default_placing_rot : transform_rot(thing.rotation, transform);
    // Solve GenAdj.OccupiedRect for the centre: the adjusted centre sits
    // (size - 1) / 2 cells in from the minimum corner, and AdjustForRotation
    // moved it by the rotation's offset along each even side.
    const IntVec2 footprint =
        moved.rotation.is_horizontal() ? IntVec2(thing.def->size.z, thing.def->size.x) : thing.def->size;
    if (footprint.x != target.width() || footprint.z != target.height()) {
      throw std::logic_error(thing.def->def_name + " cannot face " + json_fields::rot_name(moved.rotation) +
                             " over its transformed footprint");
    }
    Cell offset(0, 0);
    switch (moved.rotation.as_int()) {
      case 1: offset = Cell(0, -1); break;
      case 2: offset = Cell(-1, -1); break;
      case 3: offset = Cell(-1, 0); break;
      default: break;
    }
    Cell center(target.min_x + (footprint.x - 1) / 2, target.min_z + (footprint.z - 1) / 2);
    if (footprint.x % 2 == 0) center.x -= offset.x;
    if (footprint.z % 2 == 0) center.z -= offset.z;
    moved.position = center;
    if (occupied_rect(moved) != target) {
      throw std::logic_error(thing.def->def_name + " does not land on its transformed footprint");
    }
    out.things.push_back(std::move(moved));
  }
  if (plan.zones.defender_cells.has_value()) {
    std::vector<Cell> cells;
    for (const Cell c : *plan.zones.defender_cells) cells.push_back(map_cell(c));
    out.zones.defender_cells = std::move(cells);
  }
  if (plan.zones.attacker_edges.has_value()) {
    std::vector<Rot4> edges;
    for (const Rot4 edge : *plan.zones.attacker_edges) edges.push_back(transform_rot(edge, transform));
    out.zones.attacker_edges = std::move(edges);
  }
  if (plan.zones.colony_center.has_value()) out.zones.colony_center = map_cell(*plan.zones.colony_center);
  const auto map_cells = [&](const std::vector<Cell>& cells) {
    std::vector<Cell> mapped;
    for (const Cell c : cells) mapped.push_back(map_cell(c));
    return mapped;
  };
  out.features.funnel = map_cells(plan.features.funnel);
  out.features.chokes = map_cells(plan.features.chokes);
  out.features.firing_line = map_cells(plan.features.firing_line);
  out.features.breach_points = map_cells(plan.features.breach_points);
  return out;
}

}  // namespace rwsim::scenario
