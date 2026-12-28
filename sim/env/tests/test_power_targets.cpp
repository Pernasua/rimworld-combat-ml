#include <algorithm>
#include <cmath>

#include "ce_env_fixture.hpp"
#include "env_fixture.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/power_trader.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// Power alone does not make a turret a threat. These tests use a live
// defense, with barrel life in Core or a loaded magazine in CE.
void arm_turret(World& world, Building& turret) {
  set_power_on(turret, true);
  if (Thing* gun = combat::ce::turret_ammo_gun(turret)) {
    combat::ce::reset_ammo_count(world, *gun);
  } else {
    turret.fuel = turret.def->comp_properties<CompProperties_Refuelable>()->fuel_capacity;
  }
}

}  // namespace

TEST_CASE("power targets: v4 and CE offer a powered hostile conduit to melee and grenade actions") {
  for (const bool ce : {false, true}) {
    Scene scene({40, 25}, 7, ce ? ce_pack() : world_test::vanilla_pack());
    Pawn& me = scene.spawn_human(scene.colony, {10, 6});
    scene.equip(me, "Weapon_GrenadeFrag");
    Pawn& enemy = scene.spawn_human(scene.pirates, {17, 14});
    const auto put = [&](std::string_view def, Cell cell, std::string_view stuff = {}) -> Building& {
      Building& building = scene.spawn_building(def, cell, stuff);
      building.faction = scene.pirates->id;
      return building;
    };
    Building& generator = put("ChemfuelPoweredGenerator", {5, 10});
    Building& battery = put("Battery", {11, 11});
    Building* exposed = nullptr;
    for (int x = 7; x <= 17; ++x) {
      Building& conduit = put(x == 12 ? "HiddenConduit" : "PowerConduit", {x, 10});
      if (x == 10) exposed = &conduit;
    }
    Building& turret = put("Turret_MiniTurret", {20, 10}, "Steel");
    Building& door = put("Door", {10, 2}, "Steel");
    scene.map->map_update();
    arm_turret(scene.world, turret);

    REQUIRE(exposed != nullptr);
    const PowerGrid& grid = scene.map->power_grid();
    const PowerNet* net = grid.net_for(turret);
    REQUIRE(net != nullptr);
    REQUIRE(grid.net_for(generator) == net);
    REQUIRE(grid.net_for(battery) == net);
    REQUIRE(grid.net_for(*exposed) == net);
    const ObservationSchema& base = ce ? ObservationSchema::v4_ce() : ObservationSchema::v4();
    const ObservationSchema& schema = ce ? ObservationSchema::v4_ce_power() : ObservationSchema::v4_power();
    const int ranged = ce ? kCeVerbSlotSnapshot : kVerbSlotPrimary;
    const int melee = ce ? kCeVerbSlotMelee : kVerbSlotMelee;
    const EpisodeView episode = skirmish({&me}, {&enemy});
    Buffers legacy(base);
    scene.builder.build(scene.world, episode, me, legacy.view(), nullptr, &base);
    const int row = structure_row(scene.builder, *exposed);
    REQUIRE(row >= 0);
    CHECK_EQ(structure_row(scene.builder, turret), 0);
    CHECK(structure_row(scene.builder, door) > row);
    const int structure_melee = attack_option(kStructureSlotBase + row, melee, base.verb_slots);
    CHECK_EQ(legacy.action_mask[static_cast<std::size_t>(base.attack_mask_offset + structure_melee)], 1);
    CHECK(scene.builder.resolve({ActionKind::Attack, structure_melee}).target.thing == exposed);
    const auto& cells = scene.builder.targets().cells;
    const auto cell = std::ranges::find(cells, exposed->position, &CellTarget::cell);
    REQUIRE(cell != cells.end());
    CHECK_EQ(cells.front().cell, enemy.position);
    CHECK(std::ranges::find(cells, Cell(12, 10), &CellTarget::cell) == cells.end());
    const int grenade = attack_option(kCellSlotBase + static_cast<int>(cell - cells.begin()), ranged, base.verb_slots);
    CHECK_EQ(legacy.action_mask[static_cast<std::size_t>(base.attack_mask_offset + grenade)], 1);
    CHECK_EQ(scene.builder.resolve({ActionKind::Attack, grenade}).target, LocalTarget(exposed->position));

    Buffers power(schema);
    scene.builder.build(scene.world, episode, me, power.view(), nullptr, &schema);
    const TokenFamily& family = schema.family("structure");
    for (const auto& [building, role] : {std::pair{&generator, 0}, std::pair{&battery, 1}, std::pair{exposed, 2}}) {
      const int index = structure_row(scene.builder, *building);
      REQUIRE(index >= 0);
      const int start = family.feature_offset + index * family.width;
      const int first_role = start + family.field("power_role").offset;
      for (int column = 0; column < 3; ++column) {
        CHECK_EQ(power.features[static_cast<std::size_t>(first_role + column)], column == role ? 1.0f : 0.0f);
      }
      const int count = start + family.field("powered_defenses").offset;
      CHECK_NEAR(power.features[static_cast<std::size_t>(count)], std::log(2.0f), 1e-6f);
    }
    Buffers projected(base);
    project_observation(schema, base, power.view(), projected.view());
    CHECK(projected.features == legacy.features);
    CHECK(projected.token_mask == legacy.token_mask);
    CHECK(projected.action_mask == legacy.action_mask);

    if (ce) {
      combat::ce::set_turret_reloading(turret, true);
      scene.builder.build(scene.world, episode, me, legacy.view(), nullptr, &base);
      CHECK_EQ(structure_row(scene.builder, *exposed), -1);
      CHECK(combat::ce::turret_reloading(turret));
      combat::ce::set_turret_reloading(turret, false);
    }
    set_power_on(turret, false);
    scene.builder.build(scene.world, episode, me, legacy.view(), nullptr, &base);
    CHECK_EQ(structure_row(scene.builder, *exposed), -1);
    CHECK(std::ranges::find(scene.builder.targets().cells, exposed->position, &CellTarget::cell) ==
          scene.builder.targets().cells.end());
  }
}

TEST_CASE("power targets: CE masks non-explosive ranged shots on zero-fill conduits and wall-covered conduits stay masked") {
  // 1. CE rifle (non-explosive) cannot hit FillCategory::None PowerConduit, while melee stays legal.
  {
    Scene scene({40, 25}, 11, ce_pack());
    Pawn& me = scene.spawn_human(scene.colony, {10, 6});
    scene.equip(me, "Gun_AssaultRifle");
    Pawn& enemy = scene.spawn_human(scene.pirates, {17, 14});
    const auto put = [&](std::string_view def, Cell cell, std::string_view stuff = {}) -> Building& {
      Building& b = scene.spawn_building(def, cell, stuff);
      b.faction = scene.pirates->id;
      return b;
    };
    put("ChemfuelPoweredGenerator", {5, 10});
    Building* exposed = nullptr;
    for (int x = 7; x <= 17; ++x) {
      Building& conduit = put("PowerConduit", {x, 10});
      if (x == 10) exposed = &conduit;
    }
    Building& turret = put("Turret_MiniTurret", {20, 10}, "Steel");
    scene.map->map_update();
    arm_turret(scene.world, turret);
    REQUIRE(exposed != nullptr);
    const ObservationSchema& schema = ObservationSchema::v4_ce_power();
    Buffers bufs(schema);
    scene.builder.build(scene.world, skirmish({&me}, {&enemy}), me, bufs.view(), nullptr, &schema);
    const int row = structure_row(scene.builder, *exposed);
    REQUIRE(row >= 0);
    for (int v : {kCeVerbSlotAimedShot, kCeVerbSlotSnapshot, kCeVerbSlotSuppressFire}) {
      const int opt = attack_option(kStructureSlotBase + row, v, schema.verb_slots);
      CHECK_EQ(bufs.action_mask[static_cast<std::size_t>(schema.attack_mask_offset + opt)], 0);
    }
    const int melee_opt = attack_option(kStructureSlotBase + row, kCeVerbSlotMelee, schema.verb_slots);
    CHECK_EQ(bufs.action_mask[static_cast<std::size_t>(schema.attack_mask_offset + melee_opt)], 1);
  }
  // 2. Vanilla rifle masks a wall-covered conduit, and a burning battery wick appears in hazard rows.
  {
    Scene scene({40, 25}, 12, world_test::vanilla_pack());
    Pawn& me = scene.spawn_human(scene.colony, {10, 6});
    scene.equip(me, "Gun_AssaultRifle");
    Pawn& enemy = scene.spawn_human(scene.pirates, {17, 14});
    const auto put = [&](std::string_view def, Cell cell, std::string_view stuff = {}) -> Building& {
      Building& b = scene.spawn_building(def, cell, stuff);
      b.faction = scene.pirates->id;
      return b;
    };
    put("ChemfuelPoweredGenerator", {5, 10});
    Building& battery = put("Battery", {11, 11});
    Building* covered = nullptr;
    for (int x = 7; x <= 17; ++x) {
      Building& conduit = put("PowerConduit", {x, 10});
      if (x == 10) {
        covered = &conduit;
        put("Wall", {x, 10}, "Steel");
      }
    }
    Building& turret = put("Turret_MiniTurret", {20, 10}, "Steel");
    scene.map->map_update();
    arm_turret(scene.world, turret);
    battery.power->battery_wick_ticks = 90;
    REQUIRE(covered != nullptr);
    const ObservationSchema& schema = ObservationSchema::v4_power();
    Buffers bufs(schema);
    scene.builder.build(scene.world, skirmish({&me}, {&enemy}), me, bufs.view(), nullptr, &schema);
    const int row = structure_row(scene.builder, *covered);
    REQUIRE(row >= 0);
    const int ranged_opt = attack_option(kStructureSlotBase + row, kVerbSlotPrimary, schema.verb_slots);
    CHECK_EQ(bufs.action_mask[static_cast<std::size_t>(schema.attack_mask_offset + ranged_opt)], 0);

    const TokenFamily& haz = schema.family("hazard");
    const int kind_off = haz.field("kind").offset;
    const int ticks_off = haz.field("ticks_to_blast").offset;
    bool found_battery_wick = false;
    for (int r = 0; r < haz.max_rows; ++r) {
      if (bufs.token_mask[static_cast<std::size_t>(haz.mask_offset + r)] == 0) continue;
      const int base = haz.feature_offset + r * haz.width;
      if (bufs.features[static_cast<std::size_t>(base + kind_off + 1)] > 0.5f &&
          std::abs(bufs.features[static_cast<std::size_t>(base + ticks_off)] - std::log1p(90.0f / 60.0f)) < 1e-4f) {
        found_battery_wick = true;
      }
    }
    CHECK(found_battery_wick);
  }
}
