#include <algorithm>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/world/pawn.hpp"
#include "scenario_fixture.hpp"

namespace rwsim::scenario_test {

TEST_CASE("pawn generation equips its required apparel, weapon, and fixed inventory before post-gear validation") {
  Scene scene(147);
  PawnKindDef kind = scene.kind("Mercenary_Gunner");
  kind.weapon_tags = {"Gun"};
  kind.weapon_money = {0.0f, 2000.0f};
  kind.apparel_money = {0.0f, 0.0f};
  kind.apparel_required = {&scene.pack->get<ThingDef>("Apparel_BasicShirt")};
  kind.fixed_inventory.emplace_back();
  kind.fixed_inventory.back().thing_def = &scene.pack->get<ThingDef>("MedicineIndustrial");

  scenario::PawnGenerationRequest request = scene.request("Mercenary_Gunner", scene.pirates);
  request.kind = &kind;
  request.validator_post_gear = [](const Pawn& pawn) {
    const bool has_medicine = std::ranges::any_of(pawn.inventory, [](const Thing* item) {
      return item->def->def_name == "MedicineIndustrial";
    });
    return primary(pawn) != nullptr && pawn.apparel.size() == 1 && has_medicine;
  };
  Rand rand = scene.pawn_rand(10);

  const Pawn& pawn = generate_pawn(scene.world, request, rand);

  REQUIRE(primary(pawn) != nullptr);
  CHECK(primary(pawn)->def->is_ranged_weapon());
  REQUIRE(pawn.apparel.size() == 1u);
  CHECK_EQ(pawn.apparel.front()->def->def_name, "Apparel_BasicShirt");
  REQUIRE(std::ranges::any_of(pawn.inventory, [](const Thing* item) {
    return item->def->def_name == "MedicineIndustrial";
  }));
  for (const Thing* item : pawn.equipment) CHECK(item->holder == &pawn);
  for (const Thing* item : pawn.apparel) CHECK(item->holder == &pawn);
  for (const Thing* item : pawn.inventory) CHECK(item->holder == &pawn);
}

TEST_CASE("force-no-gear skips all three generated loadout trackers") {
  Scene scene(155);
  PawnKindDef kind = scene.kind("Mercenary_Gunner");
  kind.weapon_tags = {"Gun"};
  kind.weapon_money = {0.0f, 2000.0f};
  kind.apparel_required = {&scene.pack->get<ThingDef>("Apparel_BasicShirt")};
  kind.fixed_inventory.emplace_back();
  kind.fixed_inventory.back().thing_def = &scene.pack->get<ThingDef>("MedicineIndustrial");

  scenario::PawnGenerationRequest request = scene.request("Mercenary_Gunner", scene.pirates);
  request.kind = &kind;
  request.force_no_gear = true;
  Rand rand = scene.pawn_rand(11);

  const Pawn& pawn = generate_pawn(scene.world, request, rand);

  CHECK(pawn.equipment.empty());
  CHECK(pawn.apparel.empty());
  CHECK(pawn.inventory.empty());
}

TEST_CASE("combat drug loadouts select items from their drug comps and faction tech") {
  Scene scene(231);
  PawnKindDef kind = scene.kind("Colonist");
  kind.weapon_tags.clear();
  kind.apparel_money = {0.0f, 0.0f};
  kind.apparel_required.clear();
  kind.apparel_tags.clear();
  kind.fixed_inventory.clear();
  kind.inventory_options.reset();
  kind.inv_nutrition = 0.0f;
  kind.combat_enhancing_drugs_chance = 1.0f;
  kind.combat_enhancing_drugs_count = {1, 1};
  kind.disallowed_traits.push_back(&scene.pack->get<TraitDef>("DrugDesire"));

  scenario::PawnGenerationRequest request = scene.request("Colonist", scene.pirates);
  request.kind = &kind;
  request.allow_food = false;
  Rand rand = scene.pawn_rand(12);

  const Pawn& pawn = generate_pawn(scene.world, request, rand);

  REQUIRE(pawn.inventory.size() == 1u);
  const CompProperties_Drug* drug = pawn.inventory.front()->def->comp_properties<CompProperties_Drug>();
  REQUIRE(drug != nullptr);
  CHECK(drug->is_combat_enhancing_drug);
  CHECK(static_cast<int>(pawn.inventory.front()->def->tech_level) <= static_cast<int>(scene.pirates->def->tech_level));
}

}  // namespace rwsim::scenario_test
