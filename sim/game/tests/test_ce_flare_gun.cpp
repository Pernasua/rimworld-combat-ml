// A raider of the game's AI armed with Combat Extended's flare gun, through
// the Simulation on the vanilla pack with the Combat Extended overlay: its AI
// shoots the colonist it holds against with the gun, a flare round arcing
// overhead and leaving a burning Flare, a bioferrite round leaving a
// disruptor flare (CE's spawn hook runs CompDisruptorFlare.PostSpawnSetup).
// The numbers come from CE's C# (CombatExtended 1.6.7.4.0), the game's and
// the CE pack.

#include <algorithm>
#include <memory>
#include <string_view>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/glower.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

namespace ce = combat::ce;

// A pirate with a flare gun loaded with the round, held where it stands by a
// defend point, against a drafted colonist 12 cells east.
struct FlareGunFight {
  Fight fight{game_test::ce_pack(), {40, 21}, 9};
  Pawn* raider = nullptr;
  Pawn* colonist = nullptr;

  explicit FlareGunFight(std::string_view round) {
    raider = &fight.make_human(fight.pirates);
    Thing& gun = fight.equip(*raider, "CE_FlareGun");
    ce::reset_ammo_count(fight.world, gun, &fight.def(round));
    fight.sim.spawn(*raider, Cell(8, 10));
    colonist = &fight.make_human(fight.colony);
    fight.sim.spawn(*colonist, Cell(20, 10));
    fight.sim.start();
    const std::vector<Pawn*> held{raider};
    make_lord(fight.world, fight.sim.ai(), *fight.pirates, std::make_unique<LordJob_DefendPoint>(Cell(8, 10)), held);
    set_drafted(fight.world, fight.sim.ai(), *colonist, true);
  }

  // Ticks until a thing of the def exists, at most the limit.
  Thing* run_until_made(std::string_view def_name, int limit) {
    for (int i = 0; i < limit; ++i) {
      fight.sim.tick();
      for (const auto& thing : fight.world.things()) {
        if (thing->def->def_name == def_name) return thing.get();
      }
    }
    return nullptr;
  }
};

}  // namespace

TEST_CASE("ce flare gun: the AI's shot with a flare round arcs overhead and leaves a burning Flare") {
  FlareGunFight f("Ammo_Flare");
  // The flight is the high arc of a 60 cells a second charge, over 10
  // seconds for 12 cells; the flare burns where it flared.
  Thing* flare = f.run_until_made("Flare", 2000);
  REQUIRE(flare != nullptr);
  CHECK(flare->spawned);
  CHECK(glows(*flare));
  CHECK(flare->position.distance_to(f.colonist->position) < 10.0f);
}

TEST_CASE("ce flare gun: a bioferrite round leaves a disruptor flare whose spawn hook raises its light") {
  FlareGunFight f("Ammo_FlareBioferrite");
  // Bullet_FlareBioferrite flies low (no flyOverhead) and spawns
  // CE_DisruptorFlareSmall where it ends; CE's spawn hook runs
  // CompDisruptorFlare.PostSpawnSetup (its stun and flash are combat's tests),
  // whose light reaches 3.5 cells where the def's reaches 2.5.
  Thing* flare = f.run_until_made("CE_DisruptorFlareSmall", 1000);
  REQUIRE(flare != nullptr);
  CHECK(flare->spawned);
  CHECK(glows(*flare));
  CHECK_EQ(glow_radius(*flare), 3.5f);
}
