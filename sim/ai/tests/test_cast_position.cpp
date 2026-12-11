// CastPositionFinder and JobGiver_AIFightEnemies' use of it: a shooter
// prefers a cell behind sandbags over open ground.
//
// The shooter (a pirate with an assault rifle, range 30.9) stands at (5, 10)
// and its target at (20, 10). CastPositionPreference: 0.3, plus 0.55 times the
// cell's cover from the target (wantCoverFromTarget: the range is above 5),
// times 0.967 per cell from the shooter, times 0.7 + 0.3 (1 - |d^2 - opt^2| /
// opt^2) with opt^2 = (30.9 * 0.8)^2 = 611.0784.
// - The shooter's own cell: 0.3 * (0.7 + 0.3 * (1 - 386.0784 / 611.0784)) =
//   0.3 * 0.81046 = 0.2431, below 1, so the search goes on.
// - (6, 10) behind sandbags at (7, 10): the sandbags (fillPercent 0.55) lie
//   straight on the line to the target, so the cover is 0.55 (CoverUtility,
//   angle difference 0); 0.3 + 0.55 * 0.55 = 0.6025, times 0.967 for the one
//   cell, times 0.7 + 0.3 * (1 - 415.0784 / 611.0784) = 0.79622: 0.4639,
//   above the 0.33 the first pass needs.
// - An open cell never beats the shooter's own: one cell back, (4, 10), is
//   0.3 * 0.967 * (0.7 + 0.3 * (1 - 355.0784 / 611.0784)) = 0.2393.
// The line through the target perpendicular to the shooter's is vertical
// (slope -1 / -0 = +inf), so CellLine.CellIsAbove is false everywhere and the
// first pass sees every cell.

#include <array>
#include <memory>
#include <string>

#include "ai_fixture.hpp"
#include "rwsim/ai/cast_position.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

struct Duel {
  Scene scene{IntVec2{30, 20}};
  Pawn* shooter = nullptr;
  Pawn* target = nullptr;

  Duel() {
    shooter = &scene.spawn_human(scene.pirates, Cell(5, 10));
    scene.equip(*shooter, "Gun_AssaultRifle");
    target = &scene.spawn_human(scene.colony, Cell(20, 10));
    scene.equip(*target, "Gun_AssaultRifle");
  }

  CastPositionRequest request() {
    CastPositionRequest req;
    req.caster = shooter;
    req.target = target;
    req.verb = *combat::current_effective_verb(scene.world, *shooter);
    req.max_range_from_target = 30.9f;
    req.want_cover_from_target = true;
    return req;
  }
};

}  // namespace

TEST_CASE("a shooter's cast position is the cell behind sandbags rather than open ground") {
  Duel duel;
  duel.scene.spawn_building("Sandbags", Cell(7, 10), "Cloth");
  Cell dest;
  REQUIRE(try_find_cast_position(duel.scene.world, duel.scene.ctx, duel.request(), dest));
  CHECK_EQ(dest, Cell(6, 10));
}

TEST_CASE("on open ground a shooter keeps its own cell") {
  Duel duel;
  Cell dest;
  REQUIRE(try_find_cast_position(duel.scene.world, duel.scene.ctx, duel.request(), dest));
  CHECK_EQ(dest, Cell(5, 10));
}

TEST_CASE("JobGiver_AIFightEnemies walks a raider to the sandbags before it shoots") {
  Duel duel;
  Scene& scene = duel.scene;
  scene.use_vanilla_trees();
  scene.spawn_building("Sandbags", Cell(7, 10), "Cloth");
  set_drafted(scene.world, scene.ctx, *duel.target, true);
  const std::array<Pawn*, 1> raid{duel.shooter};
  make_lord(scene.world, scene.ctx, *scene.pirates,
            std::make_unique<LordJob_AssaultColony>(scene.pirates, false, true, false, false, false), raid);
  scene.tick();
  // The AssaultColony duty: no drug to take, no ability, then
  // JobGiver_AIFightEnemies (acquire radius 65): the colonist in sight is the
  // target; the raider is neither in cover nor within 5 cells, so it goes
  // to the cast position, a Goto expiring in 450 to 550 ticks.
  REQUIRE(duel.shooter->ai.cur_job.has_value());
  const Job& job = *duel.shooter->ai.cur_job;
  CHECK_EQ(job.def->def_name, std::string("Goto"));
  CHECK_EQ(job.target_a.cell_of(), Cell(6, 10));
  CHECK(job.expiry_interval >= 450 && job.expiry_interval <= 550);
  CHECK(job.check_override_on_expire);
  CHECK_EQ(duel.shooter->ai.mind.enemy_target, static_cast<Thing*>(duel.target));
  // Once there, the raider is in cover and can hit: it holds the cell in
  // Wait_Combat and shoots from it.
  for (int i = 0; i < 300 && duel.shooter->position != Cell(6, 10); ++i) scene.tick();
  scene.tick(5);
  REQUIRE(duel.shooter->position == Cell(6, 10));
  CHECK_EQ(Scene::job_name(*duel.shooter), std::string("Wait_Combat"));
}
