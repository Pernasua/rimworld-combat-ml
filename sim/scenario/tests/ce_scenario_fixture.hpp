#pragma once

// The scenario tests on the Combat Extended pack set: the vanilla pack with
// the Combat Extended overlay (data/packs/mods/combat_extended.json, built by
// scripts/check.sh), a scene on it with the colony and the pirates, and the
// Combat Extended library's scenarios read and built on it.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "../../world/tests/ce_pack_fixture.hpp"
#include "arena_fixture.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario_test {

inline std::shared_ptr<const DataPack> ce_pack() { return world_test::combat_extended_pack(); }

// Scene on the Combat Extended pack set.
struct CeScene {
  std::shared_ptr<const DataPack> pack = ce_pack();
  World world;
  stats::StatWorkerSource stats;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;

  explicit CeScene(std::uint64_t seed = 11) : world(pack, seed), stats(world) {
    world.stats = &stats;
    world.difficulty = &pack->get<DifficultyDef>("Medium");
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
  }

  Pawn& generate(std::string_view kind, ThingId n) {
    scenario::PawnGenerationRequest request;
    request.kind = &pack->get<PawnKindDef>(kind);
    request.faction = pirates;
    request.must_be_capable_of_violence = true;
    Rand rand = world.rand(rng_purpose::kPawnGen, n);
    return scenario::generate_pawn(world, request, rand);
  }
};

// The owners of a CE scene's maps: the colony defends, the pirates attack.
inline scenario::ArenaOwners owners_of(const CeScene& scene) { return {scene.colony->id, scene.pirates->id}; }

// A Combat Extended library scenario read on its pack set.
inline scenario::ScenarioSpec ce_library_spec(std::string_view name) {
  return scenario::load_scenario_file(test::source_path("data/scenarios/" + std::string(name) + ".json"), *ce_pack());
}

inline scenario::BuiltScenario ce_build(const scenario::ScenarioSpec& spec, std::uint64_t seed) {
  return scenario::make_simulation(ce_pack(), spec, seed, data_dir());
}

}  // namespace rwsim::scenario_test
