#include <set>
#include <string>

#include "ce_scenario_fixture.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

TEST_CASE("chaos kits: a seed mirrors gear and combat skill and samples more than one squad size") {
  for (const bool ce : {false, true}) {
    const ScenarioSpec spec = ce ? ce_library_spec("chaos_crucible_ce") : library_spec("chaos_crucible_vanilla");
    std::set<std::size_t> sizes;
    std::set<std::string> weapons;
    std::set<int> shooting;
    bool multi_ammo = false;
    for (std::uint64_t seed = 1; seed <= 12; ++seed) {
      BuiltScenario made = ce ? ce_build(spec, seed) : build(spec, seed);
      const auto& west = made.instance.teams[0].squads.front().pawns;
      const auto& east = made.instance.teams[1].squads.front().pawns;
      REQUIRE(west.size() == east.size());
      CHECK(west.size() >= 4u);
      CHECK(west.size() <= 8u);
      sizes.insert(west.size());
      for (std::size_t i = 0; i < west.size(); ++i) {
        const Pawn& a = pawn_of(*made.sim, west[i].pawn);
        const Pawn& b = pawn_of(*made.sim, east[i].pawn);
        REQUIRE(primary(a) != nullptr);
        REQUIRE(primary(b) != nullptr);
        CHECK(primary(a)->def == primary(b)->def);
        weapons.insert(primary(a)->def->def_name);
        REQUIRE(a.skills.size() == b.skills.size());
        for (std::size_t skill = 0; skill < a.skills.size(); ++skill) {
          const SkillRecord& record = a.skills[skill];
          if (record.def->def_name == "Shooting") shooting.insert(record.level);
          if (record.def->def_name == "Shooting" || record.def->def_name == "Melee") {
            CHECK_EQ(record.level, b.skills[skill].level);
          }
        }
        std::set<const ThingDef*> ammo;
        for (const Thing* item : a.inventory) {
          if (item->def->ammo != nullptr) ammo.insert(item->def);
        }
        multi_ammo |= ammo.size() > 1;
      }
    }
    CHECK(sizes.size() > 1u);
    CHECK(weapons.size() > 8u);
    CHECK(shooting.size() > 4u);
    CHECK(multi_ammo == ce);
  }
}

TEST_CASE("chaos kits: DLC off removes expansion apparel, genes and psycasts from generated pawns") {
  for (const bool ce : {false, true}) {
    ScenarioSpec spec = ce ? ce_library_spec("chaos_crucible_ce") : library_spec("chaos_crucible_vanilla");
    spec.chaos_kits = false;
    for (std::uint64_t seed = 1; seed <= 12; ++seed) {
      BuiltScenario made = ce ? ce_build(spec, seed) : build(spec, seed);
      for (const ThingId id : made.instance.pawns()) {
        const Pawn& pawn = pawn_of(*made.sim, id);
        CHECK(pawn.genes.empty());
        CHECK(pawn.combat.abilities.abilities.empty());
        REQUIRE(primary(pawn) != nullptr);
        const auto& core = *vanilla_pack();
        const auto check_core = [&](const ThingDef& def) {
          const ThingDef* base = core.find<ThingDef>(def.def_name);
          REQUIRE(base != nullptr);
          CHECK(base->source.starts_with("Core/"));
        };
        check_core(*primary(pawn)->def);
        for (const Thing* apparel : pawn.apparel) check_core(*apparel->def);
      }
    }
  }
}
