// The world's side of the utility packs: the charges ThingMaker gives charged
// apparel (CompApparelVerbOwner_Charged.PostPostMake), CompMechPowerCell's
// battery (the tactical turret a turret pack deploys), Thing.SetFaction (the
// deployed turret takes its launcher's faction) and a PawnFlyer's
// innerContainer giving up a pawn destroyed in flight.

#include "rwsim/test/test.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/lister_buildings.hpp"
#include "rwsim/world/mech_power_cell.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using world_test::Scene;

TEST_CASE("charged apparel starts with its maxCharges and other things carry no charges") {
  Scene s;
  // Apparel_Packs.xml: smokepop 3, jump 5, low-shield 1, turret pack 1, firefoam pop 1.
  CHECK_EQ(s.make("Apparel_SmokepopBelt").apparel_charges->remaining_charges, 3);
  CHECK_EQ(s.make("Apparel_PackJump").apparel_charges->remaining_charges, 5);
  CHECK_EQ(s.make("Apparel_PackBroadshield").apparel_charges->remaining_charges, 1);
  CHECK_EQ(s.make("Apparel_PackTurret").apparel_charges->remaining_charges, 1);
  CHECK_EQ(s.make("Apparel_FirefoampopPack").apparel_charges->remaining_charges, 1);
  CHECK_EQ(s.make("Apparel_PackJump").apparel_charges->replenish_in_ticks, -1);
  CHECK(!s.make("Apparel_ShieldBelt").apparel_charges.has_value());
}

TEST_CASE("CompMechPowerCell fills at spawn, runs down a tick per CompTick, then disables the turret's threat") {
  Scene s;
  Thing& made = s.make("Turret_TacticalTurret");
  REQUIRE(made.mech_power_cell.has_value());
  CHECK_EQ(made.mech_power_cell->power_ticks_left, 0);
  spawn(s.world, made, {5, 5});
  Building& turret = *as_building(made);
  // totalPowerTicks 12500, killWhenDepleted false.
  CHECK_EQ(turret.mech_power_cell->power_ticks_left, 12500);
  CHECK(!threat_disabled(s.world, turret, nullptr));
  turret.mech_power_cell->power_ticks_left = 2;
  mech_power_cell_comp_tick(s.world, turret);
  CHECK_EQ(turret.mech_power_cell->power_ticks_left, 1);
  CHECK(!mech_power_cell_depleted(turret));
  mech_power_cell_comp_tick(s.world, turret);
  CHECK_EQ(turret.mech_power_cell->power_ticks_left, 0);
  CHECK(mech_power_cell_depleted(turret));
  // Building_Turret.ThreatDisabled: a depleted cell.
  CHECK(threat_disabled(s.world, turret, nullptr));
  mech_power_cell_comp_tick(s.world, turret);
  CHECK_EQ(turret.mech_power_cell->power_ticks_left, 0);
  CHECK(!mech_power_cell_depleted(s.make("Wall", "Steel")));
  CHECK_THROWS_AS(mech_power_cell_comp_tick(s.world, s.make("Wall", "Steel")), std::logic_error);
}

TEST_CASE("Thing.SetFaction moves a spawned building between the lister's sides and re-registers its target") {
  Scene s;
  Building& turret = s.spawn_building("Turret_TacticalTurret", {5, 5});
  const ListerBuildings& lister = s.map->lister_buildings();
  CHECK(std::ranges::find(lister.all_buildings_non_colonist(), &turret) != lister.all_buildings_non_colonist().end());
  CHECK(!s.map->attack_targets_cache().targets_hostile_to_faction(s.pirates->id).contains(&turret));
  set_faction(s.world, turret, s.colony->id);
  CHECK_EQ(turret.faction, s.colony->id);
  CHECK(std::ranges::find(lister.all_buildings_colonist(), &turret) != lister.all_buildings_colonist().end());
  CHECK(std::ranges::find(lister.all_buildings_non_colonist(), &turret) == lister.all_buildings_non_colonist().end());
  CHECK(s.map->attack_targets_cache().targets_hostile_to_faction(s.pirates->id).contains(&turret));
  // ThingDef.CanHaveFaction: an item cannot; Pawn.SetFaction is deferred.
  CHECK_THROWS_AS(set_faction(s.world, s.make("Steel"), s.colony->id), std::logic_error);
  CHECK_THROWS_AS(set_faction(s.world, s.make_pawn("Colonist", s.colony), s.pirates->id), std::logic_error);
}

TEST_CASE("a pawn destroyed in a PawnFlyer leaves its innerContainer") {
  Scene s;
  Thing& flyer = s.make("PawnFlyer");
  Pawn& pawn = s.make_pawn("Colonist", s.colony);
  flyer.pawn_flyer.emplace();
  flyer.pawn_flyer->flying_thing = &pawn;
  pawn.holder = &flyer;
  destroy(s.world, pawn);
  CHECK(flyer.pawn_flyer->flying_thing == nullptr);
  CHECK(pawn.holder == nullptr);
}
