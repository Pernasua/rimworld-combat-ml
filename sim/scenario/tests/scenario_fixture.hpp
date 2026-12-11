#pragma once

// Shared setup for the scenario tests on the vanilla pack: a world on the
// Medium difficulty with the player colony and a hostile pirate faction, and
// the stat workers installed as its StatSource, as the game installs them.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario_test {

// Loaded once for every case of the scenario test binary.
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
  World world;
  stats::StatWorkerSource stats;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;

  explicit Scene(std::uint64_t seed = 11) : world(pack, seed), stats(world) {
    world.stats = &stats;
    world.difficulty = &pack->get<DifficultyDef>("Medium");
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
  }

  const PawnKindDef& kind(std::string_view name) const { return pack->get<PawnKindDef>(name); }

  scenario::PawnGenerationRequest request(std::string_view kind_name, const Faction* faction) const {
    scenario::PawnGenerationRequest request;
    request.kind = &kind(kind_name);
    request.faction = faction;
    return request;
  }

  // An unspawned pawn of the kind at the age, with nothing else generated.
  Pawn& make_pawn(std::string_view kind_name, const Faction* faction, float years) {
    const PawnKindDef& kind_def = kind(kind_name);
    Pawn& pawn = *as_pawn(make_thing(world, kind_def.race));
    pawn.kind_def = &kind_def;
    pawn.faction = faction != nullptr ? faction->id : kNoFaction;
    pawn.age_biological_ticks = static_cast<std::int64_t>(years * 3600000.0f);
    return pawn;
  }

  // The stream a caller opens for the nth pawn it generates.
  Rand pawn_rand(ThingId n) const { return world.rand(rng_purpose::kPawnGen, n); }
};

}  // namespace rwsim::scenario_test
