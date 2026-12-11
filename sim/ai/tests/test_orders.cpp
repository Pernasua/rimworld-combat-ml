// Player orders on drafted pawns: order_goto and order_attack, accepted and
// refused as the game's float menu would.

#include <string>

#include "ai_fixture.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

// A backstory that disables Violent work, for a pawn incapable of violence.
const BackstoryDef* violence_disabling_backstory(const DataPack& pack) {
  for (const BackstoryDef& backstory : pack.defs<BackstoryDef>()) {
    if (backstory.slot == BackstorySlot::Adulthood &&
        (backstory.work_disables & WorkTags::Violent) != WorkTags::None) {
      return &backstory;
    }
  }
  return nullptr;
}

}  // namespace

TEST_CASE("order_goto moves a drafted colonist and refuses the undrafted, its own cell and an enclosed cell") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  CHECK(!order_goto(scene.world, scene.ctx, pawn, Cell(12, 5)));
  set_drafted(scene.world, scene.ctx, pawn, true);
  scene.tick();
  // CellFinder.StandableCellNear(click, 2.9) is the click itself here;
  // the pawn's own cell gives no option.
  CHECK(!order_goto(scene.world, scene.ctx, pawn, Cell(5, 5)));
  const Cell enclosed(20, 10);
  for (const Cell offset : gen_adj::kAdjacentCells) scene.spawn_building("Wall", enclosed + offset, "Steel");
  // PawnCanGoto refuses a cell the pawn cannot reach.
  CHECK(!order_goto(scene.world, scene.ctx, pawn, enclosed));
  REQUIRE(order_goto(scene.world, scene.ctx, pawn, Cell(12, 5)));
  REQUIRE(Scene::job_name(pawn) == std::string("Goto"));
  CHECK_EQ(pawn.ai.cur_job->target_a.cell, Cell(12, 5));
  CHECK(pawn.ai.cur_job->player_forced);
  for (int i = 0; i < 300 && pawn.position != Cell(12, 5); ++i) scene.tick();
  CHECK_EQ(pawn.position, Cell(12, 5));
  scene.tick(3);
  // At the destination the tree gives Wait_Combat again.
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait_Combat"));
}

TEST_CASE("order_goto onto a drafted ally's cell picks the best covered cell nearby") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& ally = scene.spawn_human(scene.colony, Cell(12, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  set_drafted(scene.world, scene.ctx, ally, true);
  scene.tick();
  // RCellFinder.BestOrderedGotoDestNear: the ally's cell is not a good
  // destination (a humanlike of the player's faction stands there), so the
  // good cells among the first radial cells compete by
  // CoverUtility.TotalSurroundingCoverScore (strictly greater wins); with no
  // cover all score 0 and the first, RadialPattern[1] from the click, wins.
  REQUIRE(order_goto(scene.world, scene.ctx, pawn, Cell(12, 5)));
  CHECK_EQ(pawn.ai.cur_job->target_a.cell, Cell(12, 5) + gen_radial::radial_pattern()[1]);
}

TEST_CASE("orders: a hidden conduit cannot receive a directed weapon job") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.equip(pawn, "Gun_Revolver");
  Building& hidden = scene.spawn_building("HiddenConduit", Cell(10, 5));
  hidden.faction = scene.pirates->id;
  set_drafted(scene.world, scene.ctx, pawn, true);
  const auto verb = combat::try_get_attack_verb(scene.world, pawn, &hidden, true);
  REQUIRE(verb.has_value());
  CHECK(!force_target_job(scene.world, scene.ctx, pawn, *verb, LocalTarget(&hidden)).has_value());
  CHECK(!order_attack(scene.world, scene.ctx, pawn, hidden));
  CHECK(!combat::start_attack(scene.world, pawn, *verb, LocalTarget(&hidden)));
}

TEST_CASE("order_attack shoots with a ranged primary and refuses targets out of range") {
  Scene scene({40, 20});
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(2, 5));
  scene.equip(pawn, "Gun_Revolver");
  Pawn& near = scene.spawn_human(scene.pirates, Cell(12, 5));
  Pawn& far = scene.spawn_human(scene.pirates, Cell(38, 5));
  // Not drafted: refused.
  CHECK(!order_attack(scene.world, scene.ctx, pawn, near));
  set_drafted(scene.world, scene.ctx, pawn, true);
  scene.tick();
  // The revolver's range (25.9) does not reach 36 cells.
  CHECK(!order_attack(scene.world, scene.ctx, pawn, far));
  CHECK(order_attack(scene.world, scene.ctx, pawn, near));
  REQUIRE(Scene::job_name(pawn) == std::string("AttackStatic"));
  CHECK_EQ(pawn.ai.cur_job->target_a.thing, &near);
  CHECK(pawn.ai.cur_job->player_forced);
  scene.tick();
  CHECK(pawn.combat.stance.kind == StanceKind::Warmup);
}

TEST_CASE("order_attack melees without a ranged weapon and refuses the unreachable and the pacifist") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& reachable = scene.spawn_human(scene.pirates, Cell(10, 5));
  Pawn& walled = scene.spawn_human(scene.pirates, Cell(20, 10));
  for (const Cell offset : gen_adj::kAdjacentCells) scene.spawn_building("Wall", walled.position + offset, "Steel");
  set_drafted(scene.world, scene.ctx, pawn, true);
  scene.tick();
  CHECK(!order_attack(scene.world, scene.ctx, pawn, walled));
  CHECK(!order_attack(scene.world, scene.ctx, pawn, pawn));
  REQUIRE(order_attack(scene.world, scene.ctx, pawn, reachable));
  CHECK_EQ(Scene::job_name(pawn), std::string("AttackMelee"));

  Pawn& pacifist = scene.spawn_human(scene.colony, Cell(5, 8));
  const BackstoryDef* backstory = violence_disabling_backstory(*scene.pack);
  REQUIRE(backstory != nullptr);
  pacifist.adulthood = backstory;
  set_drafted(scene.world, scene.ctx, pacifist, true);
  CHECK(!order_attack(scene.world, scene.ctx, pacifist, reachable));
}

TEST_CASE("a pawn the player does not control takes no player order") {
  Scene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(5, 5));
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(10, 5));
  pirate.drafted = true;
  CHECK(!order_goto(scene.world, scene.ctx, pirate, Cell(12, 5)));
  CHECK(!order_attack(scene.world, scene.ctx, pirate, colonist));
}
