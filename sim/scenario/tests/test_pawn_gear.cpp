#include <algorithm>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/world/pawn.hpp"
#include "scenario_fixture.hpp"

namespace rwsim::scenario_test {

TEST_CASE("Simple Sidearms: generated gunners get at most two progressively cheaper backups") {
  Scene scene(47);
  scene.world.simple_sidearms = true;
  PawnKindDef kind = scene.kind("Mercenary_Gunner");
  kind.fixed_inventory.clear();
  kind.inventory_options.reset();
  kind.weapon_tags = {"Gun"};
  kind.weapon_money = {2000, 2000};
  scenario::PawnGenerationRequest request = scene.request("Mercenary_Gunner", scene.pirates);
  request.kind = &kind;
  request.must_be_capable_of_violence = true;
  const auto& market = scene.pack->get<StatDef>("MarketValue");
  const auto price = [&](const Thing& item) { return scene.stats.stat_value_abstract(*item.def, market, item.stuff); };
  bool saw_two = false;
  for (int i = 0; i < 24; ++i) {
    Rand rand = scene.pawn_rand(i);
    const Pawn& pawn = generate_pawn(scene.world, request, rand);
    REQUIRE(primary(pawn));
    const float roll = scene.world.rand(rng_purpose::kPawnSeededChance, pawn.id ^ 28554824).value();
    int count = 0;
    for (const Thing* item : pawn.inventory) {
      if (!item->def->is_weapon()) continue;
      // PawnSidearmsGenerator reuses the same seeded roll at 50% and 25%.
      // With the kind's money above every primary's value, price sets the budget.
      const float fraction = count == 0 ? 0.5f : 0.25f;
      CHECK(roll < fraction);
      CHECK(price(*item) <= price(*primary(pawn)) * fraction);
      CHECK(item->holder == &pawn);
      ++count;
    }
    CHECK(count <= 2);
    if (count == 2) saw_two = true;
  }
  CHECK(saw_two);
}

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
