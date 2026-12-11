#pragma once

// Shared setup for the health tests on the vanilla pack: unspawned adult pawns
// (no map) in a world with the player colony and a hostile pirate faction, a
// StatSource that answers each stat's base value, and a listener that records
// the downed, undowned and death hooks in order.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/core/ticks.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::health_test {

// Loaded once for every case of the health test binary.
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

// GetStatValue as the stat's base on the pawn's def. A human has no statBases
// entry for the stats health reads, so they take StatDef.defaultBaseValue:
// PainShockThreshold 0.8 and InjuryHealingFactor 1.
struct BaseStats : StatSource {
  float stat_value(const Thing& thing, const StatDef& stat, bool) const override { return thing.def->stat_base(stat); }
  float stat_value_abstract(const ThingDef& def, const StatDef& stat, const ThingDef*) const override {
    return def.stat_base(stat);
  }
};

struct HookLog : WorldListener {
  std::vector<std::string> events;

  void pawn_downed(World&, Pawn& pawn, const DamageInfo*) override { record("downed", pawn); }
  void pawn_undowned(World&, Pawn& pawn) override { record("undowned", pawn); }
  void pawn_died(World&, Pawn& pawn, const DamageInfo*) override { record("died", pawn); }

  void record(std::string_view hook, const Pawn& pawn) {
    events.push_back(std::string(hook) + " " + std::to_string(pawn.id));
  }
};

struct Scene {
  std::shared_ptr<const DataPack> pack = vanilla_pack();
  World world;
  BaseStats stats;
  HookLog hooks;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;

  explicit Scene(std::uint64_t seed = 7) : Scene(vanilla_pack(), seed) {}
  // A scene on another pack set (the Combat Extended tests').
  Scene(std::shared_ptr<const DataPack> pack_set, std::uint64_t seed) : pack(std::move(pack_set)), world(pack, seed) {
    world.stats = &stats;
    world.listener = &hooks;
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
  }

  // An unspawned 30-year-old of the kind. An adult human's HealthScale is the
  // race's baseHealthScale 1 times the HumanlikeAdult healthScaleFactor 1.
  Pawn& make_pawn(std::string_view kind, const Faction* faction) {
    const PawnKindDef& kind_def = pack->get<PawnKindDef>(kind);
    Pawn& pawn = *as_pawn(make_thing(world, kind_def.race));
    pawn.kind_def = &kind_def;
    pawn.faction = faction != nullptr ? faction->id : kNoFaction;
    pawn.age_biological_ticks = static_cast<std::int64_t>(30.0 * ticks::kPerYear);
    return pawn;
  }
  Pawn& colonist() { return make_pawn("Colonist", colony); }
  Pawn& raider() { return make_pawn("Mercenary_Gunner", pirates); }

  const HediffDef& hediff(std::string_view name) const { return pack->get<HediffDef>(name); }
  const PawnCapacityDef& capacity(std::string_view name) const { return pack->get<PawnCapacityDef>(name); }

  // The record with the custom label ("left arm"), or the first of the part
  // def when the label is empty ("Torso").
  static const BodyPartRecord& part(const Pawn& pawn, std::string_view def_or_label) {
    for (const BodyPartRecord* record : health::body(pawn).all_parts) {
      if (record->custom_label == def_or_label) return *record;
    }
    for (const BodyPartRecord* record : health::body(pawn).all_parts) {
      if (record->def->def_name == def_or_label) return *record;
    }
    throw std::invalid_argument("no body part " + std::string(def_or_label));
  }

  // An injury of the def on the part at the severity, made and added through
  // the public entry points; returns its load id.
  int injure(Pawn& pawn, std::string_view def, std::string_view part_name, float severity) {
    const BodyPartRecord& target = part(pawn, part_name);
    HediffRecord injury = health::make_hediff(world, pawn, hediff(def), &target);
    health::hediff_severity_set(world, pawn, injury, severity);
    const int load_id = injury.load_id;
    health::add_hediff(world, pawn, std::move(injury), &target);
    return load_id;
  }

  // Runs the health interval once per tick from the current tick up to and
  // including last, as the pawn ticker does with a delta of 1.
  void run_intervals(Pawn& pawn, int last) {
    for (int t = world.tick() + 1; t <= last; ++t) {
      world.set_tick(t);
      health::health_tick_interval(world, pawn, 1);
    }
  }
};

// The load ids of the pawn's hediffs in list order, space separated.
inline std::string load_ids(const Pawn& pawn) {
  std::string text;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (!text.empty()) text += ' ';
    text += std::to_string(hediff.load_id);
  }
  return text;
}

// The part labels of the pawn's hediffs in list order, with the def name.
inline std::string hediff_parts(const Pawn& pawn) {
  std::string text;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (!text.empty()) text += ", ";
    const BodyPartRecord* part = health::part_of(pawn, hediff);
    text += hediff.def->def_name + "@" + (part == nullptr ? std::string("body") : part->custom_label.empty()
                                                                                       ? part->def->def_name
                                                                                       : part->custom_label);
  }
  return text;
}

}  // namespace rwsim::health_test
