#include "rwsim/scenario/scenario_spec.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

#include "rwsim/core/json_fields.hpp"
#include "rwsim/core/io.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/arena.hpp"
#include "rwsim/scenario/loadout_legality.hpp"
#include "rwsim/scenario/pawn_royalty.hpp"

namespace rwsim::scenario {

namespace {

using json_fields::Field;

constexpr std::array<std::pair<ArenaGenerator, std::string_view>, 9> kGenerators{{
    {ArenaGenerator::Open, "open"},
    {ArenaGenerator::ScatteredCover, "scattered_cover"},
    {ArenaGenerator::WallsAndDoors, "walls_and_doors"},
    {ArenaGenerator::Rooms, "rooms"},
    {ArenaGenerator::Chokepoint, "chokepoint"},
    {ArenaGenerator::Trees, "trees"},
    {ArenaGenerator::Killbox, "killbox"},
    {ArenaGenerator::BunkerBreach, "bunker_breach"},
    {ArenaGenerator::CenterDrop, "center_drop"},
}};
constexpr std::array<std::pair<TeamSide, std::string_view>, 4> kSides{{
    {TeamSide::West, "west"},
    {TeamSide::East, "east"},
    {TeamSide::Defender, "defender"},
    {TeamSide::Edge, "edge"},
}};
constexpr std::array<std::pair<HostilityResponseMode, std::string_view>, 3> kHostilityResponses{{
    {HostilityResponseMode::Ignore, "ignore"},
    {HostilityResponseMode::Attack, "attack"},
    {HostilityResponseMode::Flee, "flee"},
}};
constexpr std::array<std::pair<SquadLord, std::string_view>, 6> kLords{{
    {SquadLord::None, "none"},
    {SquadLord::AssaultColony, "assault_colony"},
    {SquadLord::StageThenAttack, "stage_then_attack"},
    {SquadLord::DefendPoint, "defend_point"},
    {SquadLord::ExitMapBest, "exit_map_best"},
    {SquadLord::ManTurrets, "man_turrets"},
}};

template <class E, std::size_t N>
E parse_name(const Field& field, const std::array<std::pair<E, std::string_view>, N>& table, std::string_view what) {
  const std::string name = field.string();
  for (const auto& [value, text] : table) {
    if (text == name) return value;
  }
  std::string expected;
  for (const auto& [value, text] : table) expected += (expected.empty() ? "" : ", ") + std::string(text);
  field.fail("unknown " + std::string(what) + " \"" + name + "\"; expected one of " + expected);
}

template <class E, std::size_t N>
std::string_view name_of(E value, const std::array<std::pair<E, std::string_view>, N>& table) {
  for (const auto& [v, text] : table) {
    if (v == value) return text;
  }
  throw std::logic_error("unnamed enum value");
}

template <class T>
const T& lookup(const DataPack& pack, const Field& field) {
  const std::string name = field.string();
  const T* def = pack.find<T>(name);
  if (def == nullptr) field.fail("unknown " + std::string(T::kTypeName) + " \"" + name + "\"");
  return *def;
}

bool identifier(std::string_view text) {
  return !text.empty() && std::ranges::all_of(text, [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
}

// The generator parameters: which ones a generator reads and their defaults.
struct GeneratorDefaults {
  bool reads_cover_density = false;
  bool reads_room_count = false;
  bool reads_door_count = false;
  bool reads_tree_density = false;
  bool reads_defended = false;
  bool reads_base_defenses = false;
  float cover_density = 0.0f;
  int room_count = 0;
  int door_count = 0;
  float tree_density = 0.0f;
  bool mirror = true;
};

GeneratorDefaults defaults_for(ArenaGenerator generator) {
  GeneratorDefaults d;
  switch (generator) {
    case ArenaGenerator::Open:
    case ArenaGenerator::CenterDrop: break;
    case ArenaGenerator::ScatteredCover:
      d.reads_cover_density = true;
      d.cover_density = 0.05f;
      break;
    case ArenaGenerator::WallsAndDoors:
      d.reads_cover_density = true;
      d.reads_door_count = true;
      d.reads_defended = true;
      d.cover_density = 0.02f;
      d.door_count = 2;
      break;
    case ArenaGenerator::Rooms:
      d.reads_room_count = true;
      d.reads_door_count = true;
      d.room_count = 2;
      d.door_count = 1;
      break;
    case ArenaGenerator::Chokepoint:
      d.reads_cover_density = true;
      d.cover_density = 0.03f;
      break;
    case ArenaGenerator::Trees:
      d.reads_tree_density = true;
      d.tree_density = 0.08f;
      break;
    case ArenaGenerator::Killbox:
    case ArenaGenerator::BunkerBreach:
      d.reads_base_defenses = true;
      d.mirror = false;
      break;
  }
  return d;
}

void check_terrain_def(const Field& field, const TerrainDef& def) {
  if (def.temporary) field.fail(def.def_name + " is temporary");
}

TerrainSpec parse_terrain(const Field& field, const DataPack& pack) {
  field.expect_object({"base", "patches"});
  TerrainSpec terrain;
  if (field.has("base")) {
    check_terrain_def(field.at("base"), lookup<TerrainDef>(pack, field.at("base")));
    terrain.base = field.at("base").string();
  }
  if (field.has("patches")) {
    const Field list = field.at("patches");
    terrain.patches.clear();
    for (std::size_t i = 0; i < list.size(); ++i) {
      const Field entry = list[i];
      entry.expect_object({"def", "share"});
      check_terrain_def(entry.at("def"), lookup<TerrainDef>(pack, entry.at("def")));
      const float share = entry.at("share").number();
      if (!(share > 0.0f && share <= 1.0f)) entry.at("share").fail("a share is in (0, 1]");
      terrain.patches.push_back({entry.at("def").string(), share});
    }
  }
  return terrain;
}

// An embrasure: a single-cell building that blocks movement as a wall does
// and gives partial cover, so shots pass over it (ThingDef.Fillage Partial),
// that granite blocks can build when it is made from stuff.
void check_embrasure_def(const Field& field, const ThingDef& def, const DataPack& pack) {
  if (def.category != ThingCategory::Building || def.passability != Traversability::Impassable ||
      def.fillage() != FillCategory::Partial || def.size != IntVec2(1, 1)) {
    field.fail(def.def_name + " is not a single-cell impassable building with partial cover");
  }
  const ThingDef& granite = pack.get<ThingDef>("BlocksGranite");
  if (def.made_from_stuff() && !granite.stuff_props->can_make(def)) {
    field.fail(def.def_name + " cannot be built of " + granite.def_name);
  }
}

MapSpec parse_map(const Field& field, const DataPack& pack) {
  field.expect_object({"generator", "size", "cover_density", "room_count", "door_count", "tree_density", "defended",
                       "embrasure", "turrets", "mirror", "terrain", "map_file", "dihedral_transform"});
  MapSpec map;
  if (field.has("generator") == field.has("map_file")) field.fail("give either a generator or a map_file");
  if (field.has("map_file")) {
    for (const std::string_view key : {"size", "cover_density", "room_count", "door_count", "tree_density", "defended",
                                       "embrasure", "turrets", "mirror", "terrain"}) {
      if (field.has(key)) field.at(key).fail("a map file brings its own layout");
    }
    map.map_file = field.at("map_file").string();
    if (map.map_file.empty()) field.at("map_file").fail("empty path");
    if (field.has("dihedral_transform")) {
      map.dihedral_transform = field.at("dihedral_transform").integer();
      if (map.dihedral_transform < 0 || map.dihedral_transform >= kDihedralTransforms) {
        field.at("dihedral_transform").fail("a dihedral transform is 0 to 7");
      }
    }
    return map;
  }
  if (field.has("dihedral_transform")) field.at("dihedral_transform").fail("only a map file is transformed");
  const ArenaGenerator generator = parse_name(field.at("generator"), kGenerators, "generator");
  map.generator = generator;
  map.size = field.at("size").integer();
  if (map.size < kMinArenaSize || map.size > kMaxArenaSize) field.at("size").fail("an arena is 40 to 100 cells");
  const GeneratorDefaults d = defaults_for(generator);
  const auto param = [&](std::string_view key, bool reads) -> std::optional<Field> {
    if (!field.has(key)) return std::nullopt;
    if (!reads) field.at(key).fail(std::string(generator_name(generator)) + " does not read it");
    return field.at(key);
  };
  map.cover_density = d.cover_density;
  if (const auto f = param("cover_density", d.reads_cover_density)) {
    map.cover_density = f->number();
    if (!(map.cover_density >= 0.0f && map.cover_density <= 0.3f)) f->fail("cover_density is 0 to 0.3");
  }
  map.room_count = d.room_count;
  if (const auto f = param("room_count", d.reads_room_count)) {
    map.room_count = f->integer();
    const int max_rooms = max_room_count(map.size);
    if (map.room_count < 1 || map.room_count > max_rooms) {
      f->fail("room_count is 1 to " + std::to_string(max_rooms) + " at size " + std::to_string(map.size));
    }
  }
  map.door_count = d.door_count;
  if (const auto f = param("door_count", d.reads_door_count)) {
    map.door_count = f->integer();
    const int max_doors = generator == ArenaGenerator::Rooms ? 4 : 8;
    if (map.door_count < 1 || map.door_count > max_doors) f->fail("door_count is 1 to " + std::to_string(max_doors));
  }
  map.tree_density = d.tree_density;
  if (const auto f = param("tree_density", d.reads_tree_density)) {
    map.tree_density = f->number();
    if (!(map.tree_density >= 0.0f && map.tree_density <= 0.5f)) f->fail("tree_density is 0 to 0.5");
  }
  if (const auto f = param("defended", d.reads_defended)) map.defended = f->boolean();
  if (const auto f = param("embrasure", d.reads_base_defenses)) {
    const ThingDef& embrasure = lookup<ThingDef>(pack, *f);
    check_embrasure_def(*f, embrasure, pack);
    map.embrasure = embrasure.def_name;
  }
  if (const auto f = param("turrets", d.reads_base_defenses)) {
    const int turrets = f->integer();
    const int most = max_turret_count(generator);
    if (turrets < 0 || turrets > most) f->fail("turrets is 0 to " + std::to_string(most));
    // The generator's own count reads as the default.
    if (turrets != default_turret_count(generator, map.size)) map.turrets = turrets;
  }
  map.mirror = d.mirror;
  if (field.has("mirror")) {
    map.mirror = field.at("mirror").boolean();
    if (map.mirror && is_raid_generator(generator)) field.at("mirror").fail("a raid base is never mirrored");
  }
  if (field.has("terrain")) map.terrain = parse_terrain(field.at("terrain"), pack);
  return map;
}

// A def name: a non-empty string, which validate_ingame_loadout looks up.
std::string def_name(const Field& field) {
  std::string name = field.string();
  if (name.empty()) field.fail("expected a def name");
  return name;
}

std::vector<std::string> parse_genes(const Field& field) {
  std::vector<std::string> genes;
  for (std::size_t i = 0; i < field.size(); ++i) genes.push_back(def_name(field[i]));
  if (genes.empty()) field.fail("list at least one gene, or leave genes out");
  return genes;
}

PsycastsSpec parse_psycasts(const Field& field) {
  field.expect_object({"psylink_level", "psyfocus", "abilities"});
  PsycastsSpec psycasts;
  psycasts.psylink_level = field.at("psylink_level").integer();
  if (field.has("psyfocus")) psycasts.psyfocus = field.at("psyfocus").number();
  if (field.has("abilities")) {
    const Field list = field.at("abilities");
    std::vector<std::string> abilities;
    for (std::size_t i = 0; i < list.size(); ++i) abilities.push_back(def_name(list[i]));
    psycasts.abilities = std::move(abilities);
  }
  return psycasts;
}

// A ThingDef name, or {"def", "stuff"} for apparel made from stuff.
std::vector<ApparelSpec> parse_apparel(const Field& field) {
  std::vector<ApparelSpec> apparel;
  for (std::size_t i = 0; i < field.size(); ++i) {
    const Field entry = field[i];
    if (entry.json().is_object()) {
      entry.expect_object({"def", "stuff"});
      apparel.push_back({def_name(entry.at("def")), entry.has("stuff") ? def_name(entry.at("stuff")) : ""});
    } else {
      apparel.push_back({def_name(entry), ""});
    }
  }
  if (apparel.empty()) field.fail("list at least one apparel, or leave apparel out");
  return apparel;
}

// A weapon ThingDef name, or {"def", "stuff"} for a weapon made from stuff;
// an empty list carries no weapon.
std::vector<SidearmSpec> parse_sidearms(const Field& field) {
  std::vector<SidearmSpec> sidearms;
  for (std::size_t i = 0; i < field.size(); ++i) {
    const Field entry = field[i];
    if (entry.json().is_object()) {
      entry.expect_object({"def", "stuff"});
      sidearms.push_back({def_name(entry.at("def")), entry.has("stuff") ? def_name(entry.at("stuff")) : ""});
    } else {
      sidearms.push_back({def_name(entry), ""});
    }
  }
  return sidearms;
}

// [{"def", "count"}]: the stacks a pawn carries (medicine, drugs, rounds).
template <class Stack>
std::vector<Stack> parse_stacks(const Field& field) {
  std::vector<Stack> stacks;
  for (std::size_t i = 0; i < field.size(); ++i) {
    const Field entry = field[i];
    entry.expect_object({"def", "count"});
    stacks.push_back({def_name(entry.at("def")), entry.at("count").integer()});
  }
  return stacks;
}

// ["Painstopper", {"def": "BionicEye", "part": "left eye"}]: bionic/archotech
// parts and implants installed on the pawn.
std::vector<ImplantSpec> parse_implants(const Field& field) {
  std::vector<ImplantSpec> implants;
  for (std::size_t i = 0; i < field.size(); ++i) {
    const Field entry = field[i];
    if (entry.json().is_object()) {
      entry.expect_object({"def", "part"});
      implants.push_back({def_name(entry.at("def")), entry.has("part") ? entry.at("part").string() : ""});
    } else {
      implants.push_back({def_name(entry), ""});
    }
  }
  if (implants.empty()) field.fail("list at least one implant, or leave implants out");
  return implants;
}

// [{"def", "part", "severity"}]: the injuries a pawn starts with.
std::vector<InjurySpec> parse_injuries(const Field& field) {
  std::vector<InjurySpec> injuries;
  for (std::size_t i = 0; i < field.size(); ++i) {
    const Field entry = field[i];
    entry.expect_object({"def", "part", "severity"});
    injuries.push_back({def_name(entry.at("def")), entry.at("part").string(), entry.at("severity").number()});
  }
  if (injuries.empty()) field.fail("list at least one injury, or leave injuries out");
  return injuries;
}

// A listed pawn as the document spells it; whether the game lets a pawn have
// it is validate_ingame_loadout's, whose refusal the error names at its path.
PawnSpec parse_pawn(const Field& field, const DataPack& pack) {
  field.expect_object({"kind", "weapon", "weapon_stuff", "vip_value", "xenotype", "genes", "psycasts", "implants",
                       "apparel", "allow_blocked_shots", "medicine", "drugs", "sidearms", "ammo", "loaded_ammo",
                       "loaded_rounds", "start_cell", "injuries", "fire_size", "mood", "mood_offset"});
  PawnSpec pawn;
  pawn.kind = def_name(field.at("kind"));
  if (field.has("start_cell")) pawn.start_cell = field.at("start_cell").cell();
  if (field.has("weapon")) pawn.weapon = def_name(field.at("weapon"));
  if (field.has("weapon_stuff")) pawn.weapon_stuff = def_name(field.at("weapon_stuff"));
  if (field.has("vip_value")) {
    pawn.vip_value = field.at("vip_value").number();
    if (!(pawn.vip_value >= 0.0f)) field.at("vip_value").fail("vip_value is at least 0");
  }
  if (field.has("xenotype")) pawn.xenotype = def_name(field.at("xenotype"));
  if (field.has("genes")) pawn.genes = parse_genes(field.at("genes"));
  if (field.has("psycasts")) pawn.psycasts = parse_psycasts(field.at("psycasts"));
  if (field.has("implants")) pawn.implants = parse_implants(field.at("implants"));
  if (field.has("apparel")) pawn.apparel = parse_apparel(field.at("apparel"));
  if (field.has("allow_blocked_shots")) pawn.allow_blocked_shots = field.at("allow_blocked_shots").boolean();
  if (field.has("medicine")) pawn.medicine = parse_stacks<MedicineSpec>(field.at("medicine"));
  if (field.has("drugs")) pawn.drugs = parse_stacks<DrugSpec>(field.at("drugs"));
  if (field.has("sidearms")) pawn.sidearms = parse_sidearms(field.at("sidearms"));
  if (field.has("ammo")) pawn.ammo = parse_stacks<AmmoSpec>(field.at("ammo"));
  if (field.has("loaded_ammo")) pawn.loaded_ammo = def_name(field.at("loaded_ammo"));
  if (field.has("loaded_rounds")) pawn.loaded_rounds = field.at("loaded_rounds").integer();
  if (field.has("injuries")) pawn.injuries = parse_injuries(field.at("injuries"));
  if (field.has("fire_size")) {
    pawn.fire_size = field.at("fire_size").number();
    // 0 is the default, no fire: a document gives a fire or leaves it out.
    if (pawn.fire_size == 0.0f) field.at("fire_size").fail("give a fire's size, or leave fire_size out");
  }
  if (field.has("mood")) pawn.mood = field.at("mood").number();
  if (field.has("mood_offset")) pawn.mood_offset = field.at("mood_offset").number();
  try {
    validate_ingame_loadout(pack, pawn);
  } catch (const LoadoutRefusal& refusal) {
    if (refusal.path().empty()) field.fail(refusal.reason());
    json_fields::fail(kScenarioFormat, field.path() + "." + refusal.path(), refusal.reason());
  }
  return pawn;
}

SquadSpec parse_squad(const Field& field, const DataPack& pack, const FactionDef* faction, const MapSpec& map) {
  field.expect_object({"pawns", "points", "points_from_wealth", "wealth_min_points", "wealth_max_points", "lord",
                       "stage_cell", "control", "drafted", "hostility_response", "manhunter", "manhunter_kind",
                       "manhunter_max_count", "manhunter_exit_ticks"});
  SquadSpec squad;
  if (field.has("manhunter")) squad.manhunter = field.at("manhunter").boolean();
  if (field.has("points_from_wealth")) squad.points_from_wealth = field.at("points_from_wealth").boolean();
  const int sources = static_cast<int>(field.has("pawns")) + static_cast<int>(field.has("points")) +
                      static_cast<int>(squad.points_from_wealth);
  if (sources != 1) field.fail("give exactly one of pawns, points, or points_from_wealth: true");
  if (field.has("pawns")) {
    const Field list = field.at("pawns");
    if (list.size() == 0) list.fail("a squad has at least one pawn");
    for (std::size_t i = 0; i < list.size(); ++i) squad.pawns.push_back(parse_pawn(list[i], pack));
  } else if (field.has("points")) {
    squad.points = field.at("points").number();
    if (!(*squad.points > 0.0f)) field.at("points").fail("points must be positive");
  } else {
    if (faction != nullptr && faction->is_player) {
      field.at("points_from_wealth").fail("points_from_wealth is only for non-player squads");
    }
  }
  if (field.has("wealth_min_points")) {
    if (!squad.points_from_wealth) field.at("wealth_min_points").fail("wealth_min_points needs points_from_wealth: true");
    squad.wealth_min_points = field.at("wealth_min_points").number();
    if (!(*squad.wealth_min_points > 0.0f)) field.at("wealth_min_points").fail("wealth_min_points must be positive");
  }
  if (field.has("wealth_max_points")) {
    if (!squad.points_from_wealth) field.at("wealth_max_points").fail("wealth_max_points needs points_from_wealth: true");
    squad.wealth_max_points = field.at("wealth_max_points").number();
    if (!(*squad.wealth_max_points > 0.0f)) field.at("wealth_max_points").fail("wealth_max_points must be positive");
  }
  if (squad.wealth_min_points.has_value() && squad.wealth_max_points.has_value() &&
      *squad.wealth_min_points > *squad.wealth_max_points) {
    field.at("wealth_min_points").fail("wealth_min_points cannot exceed wealth_max_points");
  }
  if (field.has("manhunter_kind")) {
    if (!squad.manhunter) field.at("manhunter_kind").fail("manhunter_kind needs manhunter: true");
    if (!squad.points.has_value() && !squad.points_from_wealth) {
      field.at("manhunter_kind").fail("manhunter_kind needs points or points_from_wealth");
    }
    const PawnKindDef& kind = lookup<PawnKindDef>(pack, field.at("manhunter_kind"));
    if (kind.race_props() == nullptr || !kind.race_props()->animal() || !(kind.combat_power > 0.0f)) {
      field.at("manhunter_kind").fail(kind.def_name + " is not an animal with positive combatPower");
    }
    squad.manhunter_kind = kind.def_name;
  }
  if (field.has("manhunter_max_count")) {
    if (!squad.manhunter) field.at("manhunter_max_count").fail("manhunter_max_count needs manhunter: true");
    if (!squad.points.has_value() && !squad.points_from_wealth) {
      field.at("manhunter_max_count").fail("manhunter_max_count needs points or points_from_wealth");
    }
    squad.manhunter_max_count = field.at("manhunter_max_count").integer();
    if (*squad.manhunter_max_count < 2 || *squad.manhunter_max_count > 100) {
      field.at("manhunter_max_count").fail("manhunter_max_count is 2 to 100");
    }
  }
  if (field.has("manhunter_exit_ticks")) {
    if (!squad.manhunter) field.at("manhunter_exit_ticks").fail("manhunter_exit_ticks needs manhunter: true");
    squad.manhunter_exit_ticks = field.at("manhunter_exit_ticks").integer();
    if (*squad.manhunter_exit_ticks < 60) {
      field.at("manhunter_exit_ticks").fail("manhunter_exit_ticks must be at least 60");
    }
  }
  squad.lord = parse_name(field.at("lord"), kLords, "lord");
  if (squad.manhunter && squad.lord != SquadLord::None) {
    field.at("lord").fail("a manhunter squad has lord none");
  }
  if (squad.lord == SquadLord::StageThenAttack) {
    squad.stage_cell = field.at("stage_cell").cell();
    if (map.generator.has_value() && !squad.stage_cell->in_bounds(IntVec2(map.size, map.size))) {
      field.at("stage_cell").fail("the stage cell is off the map");
    }
  } else if (field.has("stage_cell")) {
    field.at("stage_cell").fail("only stage_then_attack has a stage cell");
  }
  if (field.has("control")) {
    squad.control = field.at("control").string();
    const bool bot = squad.control.starts_with("bot:") && identifier(std::string_view(squad.control).substr(4));
    if (squad.control != "vanilla" && squad.control != "policy" && !bot) {
      field.at("control").fail("expected vanilla, policy or bot:<name>");
    }
    if (squad.manhunter && squad.control != "vanilla") {
      field.at("control").fail("a manhunter squad uses vanilla control");
    }
  }
  if (field.has("drafted")) {
    squad.drafted = field.at("drafted").boolean();
    if (squad.drafted && (faction == nullptr || !faction->is_player)) {
      field.at("drafted").fail("only a player faction drafts");
    }
  }
  if (field.has("hostility_response")) {
    squad.hostility_response = parse_name(field.at("hostility_response"), kHostilityResponses, "hostility response");
    if (faction == nullptr || !faction->is_player) {
      field.at("hostility_response").fail("only a player faction's pawns have a hostility response");
    }
  }
  if (squad.manhunter && !squad.pawns.empty()) {
    for (std::size_t p = 0; p < squad.pawns.size(); ++p) {
      const PawnKindDef& kind = pack.get<PawnKindDef>(squad.pawns[p].kind);
      if (kind.race_props() == nullptr || !kind.race_props()->animal()) {
        field.at("pawns")[p].at("kind").fail(kind.def_name + " is not an animal");
      }
    }
  }
  return squad;
}

RaidSpec parse_raid(const Field& field) {
  field.expect_object({"groups", "can_timeout_or_flee", "points", "edges"});
  RaidSpec raid;
  if (field.has("groups")) {
    const std::string groups = field.at("groups").string();
    if (groups == "one") {
      raid.groups = RaidGroups::One;
    } else if (groups != "random") {
      field.at("groups").fail("expected one or random");
    }
  }
  if (field.has("can_timeout_or_flee")) raid.can_timeout_or_flee = field.at("can_timeout_or_flee").boolean();
  if (field.has("points")) {
    raid.points = field.at("points").number();
    if (!(*raid.points > 0.0f)) field.at("points").fail("points must be positive");
  }
  if (field.has("edges")) {
    const Field list = field.at("edges");
    for (std::size_t i = 0; i < list.size(); ++i) {
      const Rot4 edge = list[i].rot();
      if (std::ranges::find(raid.edges, edge) != raid.edges.end()) list[i].fail("an edge is listed twice");
      raid.edges.push_back(edge);
    }
    if (raid.edges.empty()) list.fail("list at least one edge, or leave edges out");
  }
  return raid;
}

// Whether some faction of the fight can hold a royal title the generator
// gives (FactionManager.RandomRoyalFaction: neither the player's nor hidden,
// with royal titles).
bool fight_has_royal_faction(const ScenarioSpec& spec, const DataPack& pack) {
  return std::ranges::any_of(spec.teams, [&](const TeamSpec& team) {
    if (team.faction.empty()) return false;
    const FactionDef& def = pack.get<FactionDef>(team.faction);
    return !def.is_player && !def.hidden && def.has_royal_titles();
  });
}

// The pawns' royal titles (pawn_royalty.hpp): a pawn the generator gives a
// title holds it in its own faction when that has royal titles, else in a
// random faction with royal titles, which the fight must have (the game's
// world always has the Empire).
void check_titles(const Field& teams, const ScenarioSpec& spec, const DataPack& pack) {
  const bool royal_faction = fight_has_royal_faction(spec, pack);
  const auto check_kind = [&](const PawnKindDef& kind, const FactionDef& faction, const Field& at) {
    if (titles_kind_can_hold(kind).empty()) return;
    if (!faction.has_royal_titles() && !royal_faction) {
      at.fail(kind.def_name + " is given a royal title, and no faction of the fight has royal titles to hold it "
              "(FactionManager.RandomRoyalFaction)");
    }
  };
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    if (spec.teams[t].faction.empty()) continue;
    const FactionDef& faction = pack.get<FactionDef>(spec.teams[t].faction);
    const Field squads = teams[t].at("squads");
    for (std::size_t s = 0; s < spec.teams[t].squads.size(); ++s) {
      const SquadSpec& squad = spec.teams[t].squads[s];
      if (squad.manhunter) continue;
      if (squad.points.has_value()) {
        for (const PawnGroupMaker& maker : faction.pawn_group_makers) {
          if (maker.kind_def == nullptr || maker.kind_def->def_name != "Combat") continue;
          for (const PawnGenOption& option : maker.options) check_kind(*option.kind, faction, squads[s].at("points"));
        }
        continue;
      }
      for (std::size_t p = 0; p < squad.pawns.size(); ++p) {
        check_kind(pack.get<PawnKindDef>(squad.pawns[p].kind), faction, squads[s].at("pawns")[p].at("kind"));
      }
    }
  }
}

// The teams' factions: a team makes its faction hostile only when the
// player's side counts on it (not the player's own, not a natural enemy or
// permanently hostile already, so a fight has one spelling), and the teams
// of one FactionDef, which share its faction, alike; then the titles.
void check_factions(const Field& teams, const ScenarioSpec& spec, const DataPack& pack) {
  const FactionDef& player = player_faction_def(spec, pack);
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    const TeamSpec& team = spec.teams[t];
    if (team.faction.empty()) continue;
    const FactionDef& def = pack.get<FactionDef>(team.faction);
    if (team.hostile) {
      if (def.is_player) teams[t].at("hostile").fail("the player's faction is never hostile to itself");
      if (!friendly_to_player(def, player)) {
        teams[t].at("hostile").fail(def.def_name + " is hostile to the player already (naturalEnemy or permanently "
                                    "hostile to " + player.def_name + ")");
      }
    }
    for (std::size_t u = 0; u < t; ++u) {
      if (spec.teams[u].faction == team.faction && spec.teams[u].hostile != team.hostile) {
        teams[t].fail("the teams of " + team.faction + " share its faction, so they give hostile alike");
      }
    }
  }
  check_titles(teams, spec, pack);
}

OptionsSpec parse_options(const Field& field, const DataPack& pack) {
  field.expect_object({"seed", "timeout_ticks", "update_rate_ticks", "difficulty", "threat_scale",
                       "simple_sidearms", "run_and_gun"});
  OptionsSpec options;
  if (field.has("seed")) {
    const std::int64_t seed = field.at("seed").int64();
    if (seed < 0) field.at("seed").fail("a seed is at least 0");
    options.seed = static_cast<std::uint64_t>(seed);
  }
  if (field.has("timeout_ticks")) {
    options.timeout_ticks = field.at("timeout_ticks").integer();
    if (options.timeout_ticks <= 0) field.at("timeout_ticks").fail("timeout_ticks must be positive");
  }
  if (field.has("update_rate_ticks")) {
    options.update_rate_ticks = field.at("update_rate_ticks").integer();
    if (options.update_rate_ticks < 1 || options.update_rate_ticks > 15) {
      field.at("update_rate_ticks").fail("update_rate_ticks is 1 to 15");
    }
  }
  if (field.has("difficulty")) {
    (void)lookup<DifficultyDef>(pack, field.at("difficulty"));
    options.difficulty = field.at("difficulty").string();
  }
  if (field.has("threat_scale")) {
    options.threat_scale = field.at("threat_scale").number();
    if (!(options.threat_scale > 0.0f)) field.at("threat_scale").fail("threat_scale must be positive");
  }
  if (field.has("simple_sidearms")) options.simple_sidearms = field.at("simple_sidearms").boolean();
  if (field.has("run_and_gun")) options.run_and_gun = field.at("run_and_gun").boolean();
  return options;
}

Json terrain_json(const TerrainSpec& terrain) {
  const TerrainSpec defaults;
  Json out = Json::object();
  if (terrain.base != defaults.base) out.set("base", terrain.base);
  if (terrain.patches != defaults.patches) {
    Json patches = Json::array();
    for (const TerrainPatch& patch : terrain.patches) {
      Json entry = Json::object();
      entry.set("def", patch.def);
      entry.set("share", patch.share);
      patches.push_back(std::move(entry));
    }
    out.set("patches", std::move(patches));
  }
  return out;
}

Json map_json(const MapSpec& map) {
  Json out = Json::object();
  if (!map.generator.has_value()) {
    out.set("map_file", map.map_file);
    if (map.dihedral_transform != 0) out.set("dihedral_transform", map.dihedral_transform);
    return out;
  }
  const GeneratorDefaults d = defaults_for(*map.generator);
  out.set("generator", generator_name(*map.generator));
  out.set("size", map.size);
  if (d.reads_cover_density && map.cover_density != d.cover_density) out.set("cover_density", map.cover_density);
  if (d.reads_room_count && map.room_count != d.room_count) out.set("room_count", map.room_count);
  if (d.reads_door_count && map.door_count != d.door_count) out.set("door_count", map.door_count);
  if (d.reads_tree_density && map.tree_density != d.tree_density) out.set("tree_density", map.tree_density);
  if (map.defended) out.set("defended", true);
  if (!map.embrasure.empty()) out.set("embrasure", map.embrasure);
  if (map.turrets.has_value()) out.set("turrets", *map.turrets);
  if (map.mirror != d.mirror) out.set("mirror", map.mirror);
  if (map.terrain != TerrainSpec{}) out.set("terrain", terrain_json(map.terrain));
  return out;
}

Json string_list(const std::vector<std::string>& values) {
  Json out = Json::array();
  for (const std::string& value : values) out.push_back(Json(value));
  return out;
}

template <class Stack>
Json stacks_json(const std::vector<Stack>& stacks) {
  Json out = Json::array();
  for (const Stack& stack : stacks) {
    Json object = Json::object();
    object.set("def", stack.def);
    object.set("count", stack.count);
    out.push_back(std::move(object));
  }
  return out;
}

Json psycasts_json(const PsycastsSpec& psycasts) {
  Json out = Json::object();
  out.set("psylink_level", psycasts.psylink_level);
  if (psycasts.psyfocus.has_value()) out.set("psyfocus", *psycasts.psyfocus);
  if (psycasts.abilities.has_value()) out.set("abilities", string_list(*psycasts.abilities));
  return out;
}

Json squad_json(const SquadSpec& squad) {
  Json out = Json::object();
  if (squad.points.has_value()) {
    out.set("points", *squad.points);
  } else if (squad.points_from_wealth) {
    out.set("points_from_wealth", true);
    if (squad.wealth_min_points.has_value()) out.set("wealth_min_points", *squad.wealth_min_points);
    if (squad.wealth_max_points.has_value()) out.set("wealth_max_points", *squad.wealth_max_points);
  } else {
    Json pawns = Json::array();
    for (const PawnSpec& pawn : squad.pawns) {
      Json entry = Json::object();
      entry.set("kind", pawn.kind);
      if (pawn.start_cell) entry.set("start_cell", json_fields::cell_json(*pawn.start_cell));
      if (!pawn.weapon.empty()) entry.set("weapon", pawn.weapon);
      if (!pawn.weapon_stuff.empty()) entry.set("weapon_stuff", pawn.weapon_stuff);
      if (pawn.vip_value != 0.0f) entry.set("vip_value", pawn.vip_value);
      if (!pawn.xenotype.empty()) entry.set("xenotype", pawn.xenotype);
      if (!pawn.genes.empty()) entry.set("genes", string_list(pawn.genes));
      if (pawn.psycasts.has_value()) entry.set("psycasts", psycasts_json(*pawn.psycasts));
      if (!pawn.implants.empty()) {
        Json implants = Json::array();
        for (const ImplantSpec& imp : pawn.implants) {
          if (imp.part.empty()) {
            implants.push_back(Json(imp.def));
          } else {
            Json object = Json::object();
            object.set("def", imp.def);
            object.set("part", imp.part);
            implants.push_back(std::move(object));
          }
        }
        entry.set("implants", std::move(implants));
      }
      if (!pawn.apparel.empty()) {
        Json apparel = Json::array();
        for (const ApparelSpec& item : pawn.apparel) {
          if (item.stuff.empty()) {
            apparel.push_back(Json(item.def));
          } else {
            Json object = Json::object();
            object.set("def", item.def);
            object.set("stuff", item.stuff);
            apparel.push_back(std::move(object));
          }
        }
        entry.set("apparel", std::move(apparel));
      }
      if (pawn.allow_blocked_shots) entry.set("allow_blocked_shots", true);
      if (pawn.medicine.has_value()) entry.set("medicine", stacks_json(*pawn.medicine));
      if (pawn.drugs.has_value()) entry.set("drugs", stacks_json(*pawn.drugs));
      if (pawn.sidearms.has_value()) {
        Json sidearms = Json::array();
        for (const SidearmSpec& item : *pawn.sidearms) {
          if (item.stuff.empty()) {
            sidearms.push_back(Json(item.def));
          } else {
            Json object = Json::object();
            object.set("def", item.def);
            object.set("stuff", item.stuff);
            sidearms.push_back(std::move(object));
          }
        }
        entry.set("sidearms", std::move(sidearms));
      }
      if (pawn.ammo.has_value()) entry.set("ammo", stacks_json(*pawn.ammo));
      if (!pawn.loaded_ammo.empty()) entry.set("loaded_ammo", pawn.loaded_ammo);
      if (pawn.loaded_rounds) entry.set("loaded_rounds", *pawn.loaded_rounds);
      if (!pawn.injuries.empty()) {
        Json injuries = Json::array();
        for (const InjurySpec& injury : pawn.injuries) {
          Json object = Json::object();
          object.set("def", injury.def);
          object.set("part", injury.part);
          object.set("severity", injury.severity);
          injuries.push_back(std::move(object));
        }
        entry.set("injuries", std::move(injuries));
      }
      if (pawn.fire_size != 0.0f) entry.set("fire_size", pawn.fire_size);
      if (pawn.mood.has_value()) entry.set("mood", *pawn.mood);
      if (pawn.mood_offset != 0.0f) entry.set("mood_offset", pawn.mood_offset);
      pawns.push_back(std::move(entry));
    }
    out.set("pawns", std::move(pawns));
  }
  out.set("lord", lord_name(squad.lord));
  if (squad.stage_cell.has_value()) out.set("stage_cell", json_fields::cell_json(*squad.stage_cell));
  if (squad.control != "vanilla") out.set("control", squad.control);
  if (squad.drafted) out.set("drafted", true);
  if (squad.hostility_response != HostilityResponseMode::Flee) {
    out.set("hostility_response", name_of(squad.hostility_response, kHostilityResponses));
  }
  if (squad.manhunter) out.set("manhunter", true);
  if (!squad.manhunter_kind.empty()) out.set("manhunter_kind", squad.manhunter_kind);
  if (squad.manhunter_max_count.has_value()) out.set("manhunter_max_count", *squad.manhunter_max_count);
  if (squad.manhunter_exit_ticks.has_value()) out.set("manhunter_exit_ticks", *squad.manhunter_exit_ticks);
  return out;
}

}  // namespace

std::string_view generator_name(ArenaGenerator generator) { return name_of(generator, kGenerators); }
std::string_view side_name(TeamSide side) { return name_of(side, kSides); }
std::string_view lord_name(SquadLord lord) { return name_of(lord, kLords); }

bool is_raid_generator(ArenaGenerator generator) {
  return generator == ArenaGenerator::Killbox || generator == ArenaGenerator::BunkerBreach;
}

bool has_defender_zone(const MapSpec& map) {
  if (!map.generator.has_value()) return true;
  return is_raid_generator(*map.generator) || (*map.generator == ArenaGenerator::WallsAndDoors && map.defended);
}

bool is_manhunter_team(const TeamSpec& team) {
  return !team.squads.empty() &&
         std::ranges::all_of(team.squads, [](const SquadSpec& squad) { return squad.manhunter; });
}

ScenarioSpec ScenarioSpec::from_json(const Json& json, const DataPack& pack) {
  const Field root(kScenarioFormat, "", json);
  root.expect_object({"format", "name", "ruleset", "mod_packs", "map", "teams", "raid", "chaos_kits", "options"});
  if (root.at("format").string() != kScenarioFormat) root.at("format").fail("expected \"rwsim-scenario-1\"");
  ScenarioSpec spec;
  spec.name = root.at("name").string();
  if (spec.name.empty()) root.at("name").fail("a scenario has a name");
  // The defs the document names are the pack set's it names, so the pack
  // must be that set before any name is looked up.
  spec.pack_set = read_pack_set(root);
  if (spec.pack_set != pack.pack_set()) {
    json_fields::fail(kScenarioFormat, spec.pack_set.mod_packs != pack.mod_packs() ? "mod_packs" : "ruleset",
                      "the scenario runs on the pack set " + describe_pack_set(spec.pack_set) + ", not the loaded " +
                          describe_pack_set(pack.pack_set()));
  }
  spec.map = parse_map(root.at("map"), pack);

  const Field teams = root.at("teams");
  if (teams.size() < 2) teams.fail("a fight has at least two teams");
  for (std::size_t t = 0; t < teams.size(); ++t) {
    const Field entry = teams[t];
    entry.expect_object({"faction", "hostile", "side", "squads"});
    TeamSpec team;
    const FactionDef* faction = nullptr;
    if (entry.has("faction")) {
      faction = &lookup<FactionDef>(pack, entry.at("faction"));
      team.faction = faction->def_name;
    }
    if (entry.has("hostile")) team.hostile = entry.at("hostile").boolean();
    team.side = parse_name(entry.at("side"), kSides, "side");
    const Field squads = entry.at("squads");
    if (squads.size() < 1 || squads.size() > 4) squads.fail("a team has one to four squads");
    for (std::size_t s = 0; s < squads.size(); ++s) {
      team.squads.push_back(parse_squad(squads[s], pack, faction, spec.map));
    }
    const bool any_manhunter = std::ranges::any_of(team.squads, [](const SquadSpec& s) { return s.manhunter; });
    const bool all_manhunter = is_manhunter_team(team);
    if (any_manhunter && !all_manhunter) {
      squads.fail("a team cannot mix manhunter and non-manhunter squads");
    }
    if (all_manhunter) {
      if (faction != nullptr) entry.at("faction").fail("a manhunter team is factionless");
      if (team.hostile) entry.at("hostile").fail("a manhunter team is always hostile");
    } else if (faction == nullptr) {
      entry.fail("missing faction");
    }
    if (team.side == TeamSide::Defender && !has_defender_zone(spec.map)) {
      entry.at("side").fail("the defender side needs a killbox, a bunker_breach, a defended walls_and_doors or a map file");
    }
    if (team.side == TeamSide::Edge) {
      for (std::size_t s = 0; s < team.squads.size(); ++s) {
        const SquadSpec& squad = team.squads[s];
        for (std::size_t p = 0; p < squad.pawns.size(); ++p) {
          if (squad.pawns[p].start_cell) {
            squads[s].at("pawns")[p].at("start_cell").fail("the raid arrival mode places edge teams");
          }
        }
        if (all_manhunter) continue;
        // A siege's crew starts at the raid's own emplacements, which a map
        // file places (a siege camp), and mans them.
        if (s > 0 && squad.lord == SquadLord::ManTurrets) {
          if (spec.map.map_file.empty()) {
            squads[s].at("lord").fail("a raid's man_turrets crew needs a map file with the raid's emplacements");
          }
          continue;
        }
        if (squad.lord != SquadLord::AssaultColony && squad.lord != SquadLord::StageThenAttack) {
          squads[s].at("lord").fail(
              "a raid's lords are assault_colony or stage_then_attack, and man_turrets for a crew after the first squad");
        }
        if (squad.lord != team.squads[0].lord || squad.stage_cell != team.squads[0].stage_cell) {
          squads[s].fail("every squad of a raid has the raid's lord and stage cell");
        }
      }
    }
    spec.teams.push_back(std::move(team));
  }
  check_factions(teams, spec, pack);
  const auto edge_teams = std::ranges::count_if(spec.teams, [](const TeamSpec& t) { return t.side == TeamSide::Edge; });
  if (edge_teams > 1) teams.fail("one team at most walks in from the edge");
  if (root.has("raid")) {
    if (edge_teams == 0) root.at("raid").fail("a raid needs a team on the edge side");
    spec.raid = parse_raid(root.at("raid"));
    const TeamSpec& raiders = spec.teams[static_cast<std::size_t>(raid_team(spec))];
    if (!spec.raid->can_timeout_or_flee && raiders.squads[0].lord == SquadLord::StageThenAttack) {
      root.at("raid").at("can_timeout_or_flee").fail("RaidStrategyWorker_StageThenAttack does not pass it");
    }
  } else if (edge_teams == 1) {
    teams.fail("the edge side needs a raid");
  }
  if (spec.map.generator.has_value() && is_raid_generator(*spec.map.generator) &&
      std::ranges::none_of(spec.teams, [](const TeamSpec& t) { return t.side == TeamSide::Defender; })) {
    teams.fail(std::string(generator_name(*spec.map.generator)) + " needs a team on the defender side");
  }
  if (root.has("chaos_kits")) {
    const Field chaos = root.at("chaos_kits");
    spec.chaos_kits = chaos.boolean();
    const auto template_squad = [&](const TeamSpec& team) {
      if (team.squads.size() != 1 || team.squads.front().pawns.size() != 1) return false;
      const PawnSpec& pawn = team.squads.front().pawns.front();
      PawnSpec kind_only;
      kind_only.kind = pawn.kind;
      return pawn == kind_only && pack.get<PawnKindDef>(pawn.kind).race->race->humanlike();
    };
    if (spec.teams.size() != 2 || !template_squad(spec.teams[0]) || !template_squad(spec.teams[1]) ||
        spec.teams[0].side != TeamSide::West || spec.teams[1].side != TeamSide::East ||
        spec.teams[0].faction == spec.teams[1].faction ||
        spec.teams[0].squads.front().pawns.front().kind != spec.teams[1].squads.front().pawns.front().kind) {
      chaos.fail("expected matching humanlike pawn kinds in west and east squads of different factions");
    }
    const FactionDef& player = player_faction_def(spec, pack);
    if (std::ranges::all_of(spec.teams, [&](const TeamSpec& team) {
          const auto& faction = pack.get<FactionDef>(team.faction);
          return faction.is_player || (friendly_to_player(faction, player) && !team.hostile);
        })) {
      chaos.fail("the west and east factions must be hostile to each other");
    }
  }
  if (root.has("options")) spec.options = parse_options(root.at("options"), pack);
  return spec;
}

Json ScenarioSpec::to_json() const {
  Json out = Json::object();
  out.set("format", std::string(kScenarioFormat));
  out.set("name", name);
  write_pack_set(out, pack_set);
  out.set("map", map_json(map));
  Json team_list = Json::array();
  for (const TeamSpec& team : teams) {
    Json entry = Json::object();
    if (!team.faction.empty()) entry.set("faction", team.faction);
    if (team.hostile) entry.set("hostile", true);
    entry.set("side", side_name(team.side));
    Json squads = Json::array();
    for (const SquadSpec& squad : team.squads) squads.push_back(squad_json(squad));
    entry.set("squads", std::move(squads));
    team_list.push_back(std::move(entry));
  }
  out.set("teams", std::move(team_list));
  if (raid.has_value()) {
    const RaidSpec defaults;
    Json entry = Json::object();
    if (raid->groups != defaults.groups) entry.set("groups", raid->groups == RaidGroups::One ? "one" : "random");
    if (raid->can_timeout_or_flee != defaults.can_timeout_or_flee) {
      entry.set("can_timeout_or_flee", raid->can_timeout_or_flee);
    }
    if (raid->points.has_value()) entry.set("points", *raid->points);
    if (!raid->edges.empty()) {
      Json edges = Json::array();
      for (const Rot4 edge : raid->edges) edges.push_back(json_fields::rot_name(edge));
      entry.set("edges", std::move(edges));
    }
    out.set("raid", std::move(entry));
  }
  if (chaos_kits.has_value()) out.set("chaos_kits", *chaos_kits);
  const OptionsSpec defaults;
  Json opts = Json::object();
  if (options.seed != defaults.seed) opts.set("seed", options.seed);
  if (options.timeout_ticks != defaults.timeout_ticks) opts.set("timeout_ticks", options.timeout_ticks);
  if (options.update_rate_ticks != defaults.update_rate_ticks) opts.set("update_rate_ticks", options.update_rate_ticks);
  if (options.difficulty != defaults.difficulty) opts.set("difficulty", options.difficulty);
  if (options.threat_scale != defaults.threat_scale) opts.set("threat_scale", options.threat_scale);
  if (options.simple_sidearms) opts.set("simple_sidearms", true);
  if (options.run_and_gun) opts.set("run_and_gun", true);
  if (opts.size() > 0) out.set("options", std::move(opts));
  return out;
}

std::vector<std::string_view> library_scenarios() {
  std::vector<std::string_view> names(std::begin(kLibraryScenarios), std::end(kLibraryScenarios));
  names.insert(names.end(), std::begin(kCeLibraryScenarios), std::end(kCeLibraryScenarios));
  return names;
}

ScenarioSpec load_scenario_file(const std::filesystem::path& path, const DataPack& pack) {
  try {
    return ScenarioSpec::from_json(Json::parse(io::read_file(path)), pack);
  } catch (const JsonParseError& error) {
    throw std::invalid_argument(path.string() + ": " + error.what());
  } catch (const std::invalid_argument& error) {
    throw std::invalid_argument(path.string() + ": " + error.what());
  }
}

PackSet scenario_file_pack_set(const std::filesystem::path& path) {
  try {
    return read_pack_set(Field(kScenarioFormat, "", Json::parse(io::read_file(path))));
  } catch (const JsonParseError& error) {
    throw std::invalid_argument(path.string() + ": " + error.what());
  } catch (const std::invalid_argument& error) {
    throw std::invalid_argument(path.string() + ": " + error.what());
  }
}

int defending_team(const ScenarioSpec& spec, const DataPack& pack) {
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    if (spec.teams[t].side == TeamSide::Defender) return static_cast<int>(t);
  }
  if (!spec.raid.has_value()) return -1;
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    if (spec.teams[t].side != TeamSide::Edge && !spec.teams[t].faction.empty() &&
        pack.get<FactionDef>(spec.teams[t].faction).is_player) {
      return static_cast<int>(t);
    }
  }
  return -1;
}

int attacking_team(const ScenarioSpec& spec, const DataPack& pack) {
  if (const int raid = raid_team(spec); raid >= 0) return raid;
  const int defender = defending_team(spec, pack);
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    if (static_cast<int>(t) != defender && spec.teams[t].side != TeamSide::Defender) return static_cast<int>(t);
  }
  return -1;
}

const FactionDef& player_faction_def(const ScenarioSpec& spec, const DataPack& pack) {
  for (const TeamSpec& team : spec.teams) {
    if (team.faction.empty()) continue;
    const FactionDef& def = pack.get<FactionDef>(team.faction);
    if (def.is_player) return def;
  }
  return pack.get<FactionDef>(kPlayerFactionDef);
}

bool friendly_to_player(const FactionDef& def, const FactionDef& player) {
  return !def.natural_enemy && !def.permanently_hostile_to(player);
}

bool made_hostile(const ScenarioSpec& spec, const FactionDef& def) {
  return std::ranges::any_of(spec.teams,
                             [&](const TeamSpec& team) { return team.hostile && team.faction == def.def_name; });
}

int raid_team(const ScenarioSpec& spec) {
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    if (spec.teams[t].side == TeamSide::Edge) return static_cast<int>(t);
  }
  return -1;
}

const BodyPartRecord* find_body_part(const BodyDef& body, std::string_view name) {
  for (const BodyPartRecord* record : body.all_parts) {
    if (record->custom_label == name || (record->custom_label.empty() && record->def->def_name == name)) return record;
  }
  return nullptr;
}

}  // namespace rwsim::scenario
