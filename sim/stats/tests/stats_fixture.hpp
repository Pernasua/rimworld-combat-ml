#pragma once

// Shared setup for the stats tests on the vanilla pack: a world whose
// World::stats is the StatWorkerSource, a 13x13 soil map in daylight (sky glow
// 1, no roof), the player colony, and helpers that build 30-year-old
// colonists, things of a stuff and quality, gear and hediffs.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "rwsim/core/ticks.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::stats_test {

// Loaded once for every case of the stats test binary.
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

struct Scene {
  std::shared_ptr<const DataPack> pack = vanilla_pack();
  World world{pack, 7};
  stats::StatWorkerSource stats{world};
  Faction* colony = nullptr;
  Map* map = nullptr;

  Scene() : Scene(vanilla_pack()) {}
  // A scene on another pack set (the Combat Extended tests').
  explicit Scene(std::shared_ptr<const DataPack> pack_set) : pack(std::move(pack_set)) {
    world.stats = &stats;
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    map = &world.create_map({13, 13});
    map->map_update();
  }

  const StatDef& stat(std::string_view name) const { return pack->get<StatDef>(name); }
  const ThingDef& thing_def(std::string_view name) const { return pack->get<ThingDef>(name); }
  const HediffDef& hediff(std::string_view name) const { return pack->get<HediffDef>(name); }
  const PawnCapacityDef& capacity(std::string_view name) const { return pack->get<PawnCapacityDef>(name); }

  // GetStatValue on the thing.
  float value(const Thing& thing, std::string_view stat_name) const {
    return stats.stat_value(thing, stat(stat_name), true);
  }
  // GetStatValueAbstract on the def made of the stuff.
  float abstract(std::string_view def, std::string_view stat_name, std::string_view stuff = {}) const {
    return stats.stat_value_abstract(thing_def(def), stat(stat_name), stuff.empty() ? nullptr : &thing_def(stuff));
  }

  // An unspawned thing; quality replaces the Normal that CompQuality starts
  // with.
  Thing& make(std::string_view def, std::string_view stuff = {},
              std::optional<QualityCategory> quality = std::nullopt) {
    Thing& thing = make_thing(world, &thing_def(def), stuff.empty() ? nullptr : &thing_def(stuff));
    if (quality.has_value()) {
      if (!thing.quality.has_value()) throw std::invalid_argument(std::string(def) + " has no CompQuality");
      thing.quality = quality;
    }
    return thing;
  }

  // An unspawned 30-year-old colonist without traits, genes, backstories or
  // skill records; an adult human is in the HumanlikeAdult life stage.
  Pawn& colonist() {
    const PawnKindDef& kind_def = pack->get<PawnKindDef>("Colonist");
    Pawn& pawn = *as_pawn(make_thing(world, kind_def.race));
    pawn.kind_def = &kind_def;
    pawn.faction = colony->id;
    pawn.age_biological_ticks = static_cast<std::int64_t>(30.0 * ticks::kPerYear);
    return pawn;
  }
  Pawn& spawned_colonist(Cell cell = Cell(6, 6)) {
    Pawn& pawn = colonist();
    spawn(world, pawn, cell);
    return pawn;
  }

  void set_skill(Pawn& pawn, std::string_view skill, int level) const {
    const SkillDef& def = pack->get<SkillDef>(skill);
    for (SkillRecord& record : pawn.skills) {
      if (record.def == &def) {
        record.level = level;
        return;
      }
    }
    pawn.skills.push_back(SkillRecord{&def, level});
  }
  void add_trait(Pawn& pawn, std::string_view trait, int degree = 0) const {
    pawn.traits.push_back(TraitRecord{&pack->get<TraitDef>(trait), degree});
  }
  void add_gene(Pawn& pawn, std::string_view gene) const {
    pawn.genes.push_back(GeneRecord{&pack->get<GeneDef>(gene), true});
  }
  // Pawn_ApparelTracker.Wear and Pawn_EquipmentTracker.AddEquipment without
  // their side effects, which no stat reads.
  static void wear(Pawn& pawn, Thing& apparel) {
    pawn.apparel.push_back(&apparel);
    apparel.holder = &pawn;
  }
  static void equip(Pawn& pawn, Thing& weapon) {
    pawn.equipment.push_back(&weapon);
    weapon.holder = &pawn;
  }

  // The record with the custom label ("left leg"), or the first of the part
  // def when no label matches ("Brain").
  static const BodyPartRecord& part(const Pawn& pawn, std::string_view def_or_label) {
    for (const BodyPartRecord* record : health::body(pawn).all_parts) {
      if (record->custom_label == def_or_label) return *record;
    }
    for (const BodyPartRecord* record : health::body(pawn).all_parts) {
      if (record->def->def_name == def_or_label) return *record;
    }
    throw std::invalid_argument("no body part " + std::string(def_or_label));
  }
  void add_hediff(Pawn& pawn, std::string_view def, std::string_view part_name = {}) {
    health::add_hediff(world, pawn, hediff(def), part_name.empty() ? nullptr : &part(pawn, part_name));
  }
  // An injury of the def on the part at the severity.
  void injure(Pawn& pawn, std::string_view def, std::string_view part_name, float severity) {
    const BodyPartRecord& target = part(pawn, part_name);
    HediffRecord injury = health::make_hediff(world, pawn, hediff(def), &target);
    health::hediff_severity_set(world, pawn, injury, severity);
    health::add_hediff(world, pawn, std::move(injury), &target);
  }
  float capacity_level(const Pawn& pawn, std::string_view name) const {
    return health::capacity_level(world, pawn, capacity(name));
  }
};

}  // namespace rwsim::stats_test
