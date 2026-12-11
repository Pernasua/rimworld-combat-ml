#pragma once

// Shared setup for the world tests that run on the vanilla pack: a world with
// the player colony and a hostile pirate faction, a map, a fake StatSource
// and a listener that records the spawn and despawn hooks in order.

#include <algorithm>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/color.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

// Failure messages show colours as (r, g, b, a).
inline std::ostream& operator<<(std::ostream& os, Color32 c) {
  return os << '(' << int(c.r) << ", " << int(c.g) << ", " << int(c.b) << ", " << int(c.a) << ')';
}

}  // namespace rwsim

namespace rwsim::world_test {

// Loaded once for every case of the world test binary.
inline std::shared_ptr<const DataPack> vanilla_pack() {
  static const std::shared_ptr<const DataPack> pack = [] {
    const std::string path = test::source_path("data/packs/vanilla.json");
    if (!std::filesystem::exists(path)) {
      throw std::runtime_error(path +
                               " is missing: run RWSIM_JOBS=2 scripts/check.sh, which builds the vanilla pack "
                               "before the tests");
    }
    return DataPack::load_file(path);
  }();
  return pack;
}

inline const ThingDef* thing_def(std::string_view name) { return &vanilla_pack()->get<ThingDef>(name); }

// GetStatValue as the def's base value times factor; the stats area applies
// stuff, quality and the rest. Counts the calls and whether one saw a quality.
struct FakeStats : StatSource {
  float factor = 1.0f;
  mutable int calls = 0;
  mutable bool saw_quality = false;
  float stat_value(const Thing& thing, const StatDef& stat, bool) const override {
    ++calls;
    saw_quality = saw_quality || thing.quality.has_value();
    return thing.def->stat_base(stat) * factor;
  }
  float stat_value_abstract(const ThingDef& def, const StatDef& stat, const ThingDef*) const override {
    return def.stat_base(stat);
  }
};

// The spawn and despawn hooks in arrival order, each with what the map shows
// at that moment: whether the thing grid holds a thing at its position, and
// whether MapPawns lists a pawn.
struct RecordingListener : WorldListener {
  std::vector<std::string> events;

  static bool in_grid(const World& world, const Thing& thing) {
    const std::vector<Thing*>& things = world.map().thing_grid().things_at(thing.position);
    return std::ranges::find(things, &thing) != things.end();
  }
  static bool in_map_pawns(const World& world, const Pawn& pawn) {
    const std::vector<Pawn*>& pawns = world.map().map_pawns().all_pawns_spawned();
    return std::ranges::find(pawns, &pawn) != pawns.end();
  }
  void record_thing(const World& world, std::string_view hook, const Thing& thing) {
    events.push_back(std::string(hook) + " " + std::to_string(thing.id) +
                     (in_grid(world, thing) ? " in grid" : " off grid"));
  }
  void record_pawn(const World& world, std::string_view hook, const Pawn& pawn) {
    events.push_back(std::string(hook) + " " + std::to_string(pawn.id) +
                     (in_map_pawns(world, pawn) ? " listed" : " unlisted"));
  }

  void thing_spawned(World& world, Thing& thing) override { record_thing(world, "thing_spawned", thing); }
  void thing_despawned(World& world, Thing& thing) override { record_thing(world, "thing_despawned", thing); }
  void pawn_spawned(World& world, Pawn& pawn) override { record_pawn(world, "pawn_spawned", pawn); }
  void pawn_despawning(World& world, Pawn& pawn) override { record_pawn(world, "pawn_despawning", pawn); }
  void pawn_despawned(World& world, Pawn& pawn) override { record_pawn(world, "pawn_despawned", pawn); }
  void pawn_teleported(World& world, Pawn& pawn) override { record_pawn(world, "pawn_teleported", pawn); }
};

// The ids of a list of things, space separated, for readable comparisons of
// list order.
template <class Range>
std::string ids(const Range& things) {
  std::string text;
  for (const auto* thing : things) {
    if (!text.empty()) text += ' ';
    text += std::to_string(thing->id);
  }
  return text;
}
inline std::string ids(std::initializer_list<const Thing*> things) {
  return ids<std::initializer_list<const Thing*>>(things);
}

struct Scene {
  std::shared_ptr<const DataPack> pack = vanilla_pack();
  World world{pack, 7};
  FakeStats stats;
  RecordingListener listener;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;
  Map* map = nullptr;

  explicit Scene(IntVec2 size = {20, 20}) {
    world.stats = &stats;
    world.listener = &listener;
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
    map = &world.create_map(size);
  }

  Thing& make(std::string_view def, std::string_view stuff = {}) {
    return make_thing(world, thing_def(def), stuff.empty() ? nullptr : thing_def(stuff));
  }
  Thing& spawn_new(std::string_view def, Cell c, const Faction* faction = nullptr, std::string_view stuff = {},
                   Rot4 rot = Rot4::north()) {
    Thing& thing = make(def, stuff);
    thing.faction = faction != nullptr ? faction->id : kNoFaction;
    spawn(world, thing, c, rot);
    return thing;
  }
  Building& spawn_building(std::string_view def, Cell c, const Faction* faction = nullptr,
                           std::string_view stuff = {}, Rot4 rot = Rot4::north()) {
    return *as_building(spawn_new(def, c, faction, stuff, rot));
  }
  // A pawn of the kind's race, not yet spawned.
  Pawn& make_pawn(std::string_view kind, const Faction* faction, int join_tick = 0) {
    const PawnKindDef& kind_def = pack->get<PawnKindDef>(kind);
    Pawn& pawn = *as_pawn(make_thing(world, kind_def.race));
    pawn.kind_def = &kind_def;
    pawn.faction = faction != nullptr ? faction->id : kNoFaction;
    pawn.join_tick = join_tick;
    return pawn;
  }
  Pawn& spawn_pawn(std::string_view kind, const Faction* faction, Cell c, int join_tick = 0) {
    Pawn& pawn = make_pawn(kind, faction, join_tick);
    spawn(world, pawn, c);
    return pawn;
  }
};

inline constexpr Color32 kBlack{};

// A 32 x 32 map at night (sky glow 0), so cells show only the lights.
struct GlowScene : Scene {
  GlowScene() : Scene({32, 32}) { map->conditions.sky_glow = 0.0f; }

  GlowGrid& glow() { return map->glow_grid(); }
  Color32 at(Cell c, bool ignore_cave_plants = false) const {
    return map->glow_grid().accumulated_glow_at(c, ignore_cave_plants);
  }
};

}  // namespace rwsim::world_test
