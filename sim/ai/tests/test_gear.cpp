// The player's gear orders (ai/gear.hpp): the Wear order on apparel lying on
// the map and an outfit stand's Swap outfit order, their refusals and the
// JobDriver_Wear and JobDriver_UseOutfitStand they start; and the stand as a
// haul destination GenPlace asks before it places a dropped thing.

#include <algorithm>
#include <string>

#include "ai_fixture.hpp"
#include "rwsim/ai/gear.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/outfit_stand.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

int equip_delay_ticks(Scene& scene, const Thing& apparel) {
  return static_cast<int>(scene.world.stats->stat_value(apparel, scene.pack->get<StatDef>("EquipDelay"), true) * 60.0f);
}

Thing& spawn_item(Scene& scene, std::string_view name, Cell cell, std::string_view stuff = {}) {
  Thing& thing = make_thing(scene.world, &scene.def(name), stuff.empty() ? nullptr : &scene.def(stuff));
  spawn(scene.world, thing, cell);
  return thing;
}

Thing& wear_now(Scene& scene, Pawn& pawn, std::string_view name, std::string_view stuff = {}) {
  Thing& apparel = make_thing(scene.world, &scene.def(name), stuff.empty() ? nullptr : &scene.def(stuff));
  pawn.apparel.push_back(&apparel);
  apparel.holder = &pawn;
  return apparel;
}

bool wears(const Pawn& pawn, const Thing& apparel) {
  return std::ranges::find(pawn.apparel, &apparel) != pawn.apparel.end();
}

}  // namespace

TEST_CASE("order_wear walks to the apparel, drops what it replaces once its delay passes, then wears it") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  scene.tick();
  Thing& old_helmet = wear_now(scene, pawn, "Apparel_SimpleHelmet", "Steel");
  Thing& vest = wear_now(scene, pawn, "Apparel_FlakVest");
  Thing& helmet = spawn_item(scene, "Apparel_PowerArmorHelmet", Cell(9, 5));
  set_forbidden(helmet, true);

  // JobDriver_Wear.Notify_Starting: the apparel's delay plus the replaced
  // helmet's; the vest is worn with it.
  const int duration = equip_delay_ticks(scene, helmet) + equip_delay_ticks(scene, old_helmet);
  CHECK_EQ(wear_duration_ticks(scene.world, pawn, helmet), duration);
  CHECK(apparel_replaced_by(scene.world, pawn, *helmet.def) == std::vector<Thing*>{&old_helmet});
  REQUIRE(order_wear(scene.world, scene.ctx, pawn, helmet) == GearOrderRefusal::None);
  // The option unforbids the apparel before the job.
  CHECK(!thing_is_forbidden(scene.world, helmet, pawn));
  REQUIRE(Scene::job_name(pawn) == std::string("Wear"));
  CHECK(on_gear_job(pawn));

  // The wait toil starts on arrival, in the pather's step of a tick whose
  // DriverTick already counts it down once: the wear comes duration - 1
  // ticks after that tick.
  int wait_started = -1;
  int worn_at = -1;
  bool dropped_mid_wait = false;
  for (int i = 0; i < 2000 && !wears(pawn, helmet); ++i) {
    scene.tick();
    if (wait_started < 0 && pawn.ai.driver.cur_toil_index == 1) wait_started = i;
    if (!wears(pawn, old_helmet) && !wears(pawn, helmet)) dropped_mid_wait = true;
    if (wears(pawn, helmet)) worn_at = i;
  }
  REQUIRE(wears(pawn, helmet));
  CHECK(wears(pawn, vest));
  CHECK(!wears(pawn, old_helmet));
  CHECK(dropped_mid_wait);
  // The replaced helmet lies near the pawn, unforbidden for a colonist.
  CHECK(old_helmet.spawned);
  CHECK(!thing_is_forbidden(scene.world, old_helmet, pawn));
  CHECK_EQ(worn_at - wait_started, duration - 1);
  CHECK(!helmet.spawned);
  CHECK_EQ(helmet.holder, static_cast<Thing*>(&pawn));
}

TEST_CASE("wear_refusal follows the Wear option's checks and the apparel's reservation") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& ally = scene.spawn_human(scene.colony, Cell(5, 8));
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(20, 15));
  Thing& vest = spawn_item(scene, "Apparel_FlakVest", Cell(10, 5));
  Thing& rifle = spawn_item(scene, "Gun_AssaultRifle", Cell(11, 5));
  CHECK_EQ(wear_refusal(scene.world, pawn, rifle), GearOrderRefusal::InvalidTarget);
  CHECK_EQ(wear_refusal(scene.world, pawn, vest), GearOrderRefusal::None);

  // Another colonist's Wear job holds the vest; a hostile pawn does not
  // respect that reservation.
  REQUIRE(order_wear(scene.world, scene.ctx, ally, vest) == GearOrderRefusal::None);
  CHECK_EQ(wear_refusal(scene.world, pawn, vest), GearOrderRefusal::Reserved);
  CHECK_EQ(wear_refusal(scene.world, raider, vest), GearOrderRefusal::None);

  // Biocoded for another pawn: EquipmentUtility.CanEquip refuses.
  Thing& coded = spawn_item(scene, "Apparel_FlakVest", Cell(10, 7));
  coded.biocoded_for = &ally;
  CHECK_EQ(wear_refusal(scene.world, pawn, coded), GearOrderRefusal::CannotEquip);

  // Walled off: no path.
  Thing& walled = spawn_item(scene, "Apparel_FlakVest", Cell(25, 5));
  for (const Cell offset : gen_adj::kAdjacentCells) scene.spawn_building("Wall", Cell(25, 5) + offset, "Steel");
  CHECK_EQ(wear_refusal(scene.world, pawn, walled), GearOrderRefusal::NoPath);
}

TEST_CASE("order_use_outfit_stand swaps the outfit and the weapon at the stand") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  scene.tick();
  Thing& revolver = scene.equip(pawn, "Gun_Revolver");
  Thing& old_helmet = wear_now(scene, pawn, "Apparel_SimpleHelmet", "Steel");
  Building& stand = scene.spawn_building("Building_OutfitStand", Cell(10, 5), "WoodLog");
  REQUIRE(stand.outfit_stand.has_value());
  stand.outfit_stand->allowed_categories = {"Weapons"};
  Thing& vest = make_thing(scene.world, &scene.def("Apparel_FlakVest"));
  Thing& helmet = make_thing(scene.world, &scene.def("Apparel_PowerArmorHelmet"));
  Thing& rifle = make_thing(scene.world, &scene.def("Gun_ChargeRifle"));
  stand_add(stand, vest);
  stand_add(stand, helmet);
  stand_add(stand, rifle);
  CHECK_EQ(stand_held_weapon(stand), &rifle);

  const OutfitSwapPlan plan = plan_outfit_swap(scene.world, pawn, stand);
  CHECK((plan.stand_to_pawn == std::vector<Thing*>{&vest, &helmet}));
  CHECK(plan.worn_to_stand == std::vector<Thing*>{&old_helmet});
  CHECK_EQ(plan.weapon, &rifle);
  CHECK_EQ(plan.duration_ticks,
           equip_delay_ticks(scene, vest) + equip_delay_ticks(scene, old_helmet) + equip_delay_ticks(scene, helmet));

  REQUIRE(order_use_outfit_stand(scene.world, scene.ctx, pawn, stand) == GearOrderRefusal::None);
  REQUIRE(Scene::job_name(pawn) == std::string("UseOutfitStand"));
  Pawn& ally = scene.spawn_human(scene.colony, Cell(5, 9));
  CHECK_EQ(use_outfit_stand_refusal(scene.world, ally, stand), GearOrderRefusal::Reserved);
  for (int i = 0; i < 3000 && !wears(pawn, helmet); ++i) scene.tick();
  REQUIRE(wears(pawn, helmet));
  CHECK(wears(pawn, vest));
  CHECK(!wears(pawn, old_helmet));
  CHECK_EQ(primary(pawn), &rifle);
  // The replaced helmet and the revolver go onto the stand in their place.
  CHECK_EQ(old_helmet.holder, static_cast<Thing*>(&stand));
  CHECK_EQ(revolver.holder, static_cast<Thing*>(&stand));
  CHECK(!revolver.spawned);
  CHECK_EQ(stand_held_weapon(stand), &revolver);
  CHECK_EQ(stand.outfit_stand->held.size(), std::size_t{2});
  scene.tick(5);
  CHECK(!on_gear_job(pawn));

  // An emptied stand refuses the order.
  Building& empty = scene.spawn_building("Building_OutfitStand", Cell(14, 9), "WoodLog");
  CHECK_EQ(use_outfit_stand_refusal(scene.world, pawn, empty), GearOrderRefusal::StandEmpty);

  // Non-colonists lack an outfit tracker (JobDriver_UseOutfitStand.DoTransfer
  // would throw in RimWorld), and colonists cannot swap at an enemy stand.
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(10, 8));
  CHECK_EQ(use_outfit_stand_refusal(scene.world, raider, stand), GearOrderRefusal::CasterUnable);
  CHECK(!can_swap_at_outfit_stand(scene.world, raider, stand));

  Building& pirate_stand = scene.spawn_building("Building_OutfitStand", Cell(12, 9), "WoodLog");
  pirate_stand.faction = scene.pirates->id;
  stand_add(pirate_stand, make_thing(scene.world, &scene.def("Apparel_FlakVest")));
  CHECK_EQ(use_outfit_stand_refusal(scene.world, pawn, pirate_stand), GearOrderRefusal::InvalidTarget);
  CHECK(!can_swap_at_outfit_stand(scene.world, pawn, pirate_stand));
}

TEST_CASE("a weapon dropped beside an outfit stand asks the stand whether it accepts it") {
  Scene scene;
  // The stand's default settings take apparel only: a dropped rifle is not
  // placed on its cell, and the drop no longer stops at the question.
  Building& stand = scene.spawn_building("Building_OutfitStand", Cell(10, 10), "WoodLog");
  Thing& rifle = make_thing(scene.world, &scene.def("Gun_ChargeRifle"));
  Thing* placed = nullptr;
  REQUIRE(try_drop_spawn(scene.world, rifle, Cell(10, 10), ThingPlaceMode::Near, &placed));
  REQUIRE(placed != nullptr);
  CHECK(placed->position != stand.position);
  CHECK(stand_accepts(scene.world.pack(), stand, *placed) == false);

  // Apparel it has room for is accepted; a second helmet is not.
  Thing& helmet = make_thing(scene.world, &scene.def("Apparel_SimpleHelmet"), &scene.def("Steel"));
  CHECK(stand_accepts(scene.world.pack(), stand, helmet));
  stand_add(stand, helmet);
  Thing& other = make_thing(scene.world, &scene.def("Apparel_PowerArmorHelmet"));
  CHECK(!stand_accepts(scene.world.pack(), stand, other));
  // With weapons allowed it accepts one weapon.
  stand.outfit_stand->allowed_categories = {"Weapons"};
  Thing& pistol = make_thing(scene.world, &scene.def("Gun_Revolver"));
  CHECK(stand_accepts(scene.world.pack(), stand, pistol));

  // Destroying the stand drops what it holds near its cell.
  destroy(scene.world, stand, DestroyMode::KillFinalize);
  CHECK(helmet.spawned);
  CHECK(helmet.holder == nullptr);
}
