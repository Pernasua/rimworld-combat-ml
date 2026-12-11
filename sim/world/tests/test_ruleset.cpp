// World::ruleset: the ruleset of the pack set the World is made with
// (DataPack::ruleset), which a rule that differs under Combat Extended asks.

#include <memory>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/ruleset.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/world.hpp"

using namespace rwsim;

TEST_CASE("world: the ruleset is the pack set's, and vanilla without a pack") {
  const Json base = Json::parse(R"({"format": "rwsim-defs-1", "source_hash": "base", "defs": {}})");
  const Json overlay = Json::parse(R"({"format": "rwsim-mod-pack-1", "mod_id": "ce", "ruleset": "combat_extended",
    "mods": ["ceteam.combatextended"], "base_source_hash": "base", "source_hash": "ce", "defs": {}})");
  const World bare(nullptr, 1);
  CHECK(bare.ruleset() == Ruleset::Vanilla);
  const World vanilla(DataPack::load(base), 1);
  CHECK(vanilla.ruleset() == Ruleset::Vanilla);
  const std::vector<ModPack> mods{{"mods/combat_extended.json", overlay}};
  const World ce(DataPack::load(base, mods), 1);
  CHECK(ce.ruleset() == Ruleset::CombatExtended);
  CHECK(ce.pack().ruleset() == Ruleset::CombatExtended);
}
