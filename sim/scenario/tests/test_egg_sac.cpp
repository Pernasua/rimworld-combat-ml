// A hive queen's EggSpew leaves an EggSac. CompSpawnLarva.PostDestroy
// releases one larva on a kill, including when the sac belongs to the player.
#include <string>

#include "ce_scenario_fixture.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "scenario_run_fixture.hpp"

namespace rwsim::scenario_test {

TEST_CASE("egg sac: destruction releases a jumping larva with its faction's duty") {
  for (bool ce : {false, true}) {
    for (bool player : {false, true}) {
      auto pack = ce ? ce_pack() : vanilla_pack();
      std::string text = R"({
        "format":"rwsim-scenario-1", "name":"egg_sac", "map":{"generator":"open","size":40},
        "teams":[
          {"faction":"PlayerColony","side":"west",
           "squads":[{"pawns":[{"kind":"Colonist"}],"drafted":true,"lord":"none"}]},
          {"faction":"Insect","side":"east","squads":[{"lord":"assault_colony","pawns":[{"kind":"HiveQueen"}]}]}
        ])";
      if (ce) text += R"(,"ruleset":"combat_extended","mod_packs":["mods/combat_extended.json"])";
      text += "}";
      auto spec = scenario::ScenarioSpec::from_json(Json::parse(text), *pack);
      auto fight = scenario::make_simulation(pack, spec, 42, data_dir());
      auto& sim = *fight.sim;
      World& world = sim.world();
      const auto before = world.pawns().size();
      const Cell cell{20, 14};
      const auto& egg = pack->get<ThingDef>("EggSac");
      auto& removed = make_thing(world, &egg);
      spawn(world, removed, cell);
      destroy(world, removed, DestroyMode::Vanish);
      CHECK_EQ(world.pawns().size(), before);

      Pawn& queen = *world.pawns().back();
      REQUIRE(queen.kind_def->def_name == "HiveQueen");
      set_position(queen, cell + Cell(10, 0));
      auto* spew = combat::get_ability(queen, pack->get<AbilityDef>("EggSpew"));
      REQUIRE(spew != nullptr);
      REQUIRE(combat::activate(world, queen, *spew, LocalTarget(cell), LocalTarget::invalid()));
      Building* sac = nullptr;
      for (int i = 0; i < 120 && !sac; ++i) {
        sim.tick();
        sac = gen_grid::get_first_building(cell, world.map());
      }
      REQUIRE(sac != nullptr);
      CHECK_EQ(sac->def, &egg);
      CHECK_EQ(sac->faction, queen.faction);
      if (player) set_faction(world, *sac, world.player_faction()->id);
      const auto side = sac->faction;
      destroy(world, *sac, DestroyMode::KillFinalize);
      REQUIRE(world.pawns().size() == before + 1);
      const Pawn& larva = *world.pawns().back();
      CHECK_EQ(larva.kind_def->def_name, "Larva");
      CHECK_EQ(larva.age_biological_ticks, 0);
      CHECK_EQ(larva.faction, side);
      CHECK((larva.ai.lord == kNoLord) == player);
      const auto* flyer = combat::flyer_of(larva);
      REQUIRE(flyer != nullptr);
      CHECK_EQ(flyer->def->def_name, "PawnFlyer_Stun");
      CHECK(flyer->position != cell);
      CHECK(cell.in_hor_dist_of(flyer->position, 5));
      // A five-cell leap at 8 cells per second uses the 0.75 s minimum.
      // PawnFlyer lands the tick after those 45 flight ticks elapse.
      sim.run(45);
      CHECK(!larva.spawned);
      sim.tick();
      REQUIRE(larva.spawned);
      CHECK(larva.combat.stunner.stun_ticks_left >= 60);
      CHECK(larva.combat.stunner.stun_ticks_left <= 180);
      if (player) {
        CHECK(larva.ai.lord == kNoLord);
      } else {
        REQUIRE(larva.ai.mind.duty);
        CHECK_EQ(larva.ai.mind.duty->def->def_name, "WanderNest");
      }
      sim.run(240);
    }
  }
}

}  // namespace rwsim::scenario_test
