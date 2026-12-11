#include "ce_env_fixture.hpp"
#include "env_fixture.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/power_trader.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

TEST_CASE("space observations expose room vacuum and powered life support and project onto power schemas") {
  for (const bool ce : {false, true}) {
    Scene scene({25, 19}, 7, ce ? ce_pack() : world_test::vanilla_pack());
    scene.map->enable_vacuum();
    Pawn& self = scene.spawn_human(scene.colony, {8, 8});
    Pawn& enemy = scene.spawn_human(scene.pirates, {13, 8});
    Building& pump = scene.spawn_building("OxygenPump", {9, 8});
    pump.faction = scene.pirates->id;
    scene.map->finalize_init();
    set_power_on(pump, true);
    const ObservationSchema& schema = ce ? ObservationSchema::v4_ce_space() : ObservationSchema::v4_space();
    const ObservationSchema& base = *schema.base;
    const EpisodeView episode = skirmish({&self}, {&enemy});
    Buffers buffer(schema);
    scene.builder.build(scene.world, episode, self, buffer.view(), nullptr, &schema);
    const auto field = [&](std::string_view family, std::string_view name, int row = 0) {
      const TokenFamily& tokens = schema.family(family);
      return buffer.features[static_cast<std::size_t>(tokens.feature_offset + row * tokens.width +
                                                       tokens.field(name).offset)];
    };
    CHECK_EQ(field("context", "in_vacuum"), 1.0f);
    CHECK_EQ(field("self", "vacuum"), 1.0f);
    CHECK_EQ(field("self", "vacuum_resistance"), 0.0f);
    CHECK_EQ(field("candidate", "vacuum"), 1.0f);
    CHECK_EQ(field("enemy", "vacuum"), 1.0f);
    const int row = structure_row(scene.builder, pump);
    REQUIRE(row >= 0);
    CHECK_EQ(field("structure", "oxygen_pump", row), 1.0f);
    CHECK_EQ(field("structure", "life_support_powered", row), 1.0f);
    Buffers projected(base);
    project_observation(schema, base, buffer.view(), projected.view());
    Buffers original(base);
    scene.builder.build(scene.world, episode, self, original.view(), nullptr, &base);
    CHECK(projected.features == original.features);
    CHECK(projected.token_mask == original.token_mask);
    CHECK(projected.action_mask == original.action_mask);
  }
}

TEST_CASE("space observations reserve a legal retreat into breathable air outside the cover radius") {
  Scene scene({46, 32}, 7);
  scene.map->enable_vacuum();
  Pawn& self = scene.spawn_human(scene.colony, {5, 16});
  Pawn& enemy = scene.spawn_human(scene.pirates, {11, 16});
  const auto* roof = scene.world.pack().find<RoofDef>("RoofConstructed");
  const CellRect room(35, 13, 7, 7);
  for (Cell cell : room.cells()) {
    scene.map->roof_grid().set_roof(cell, roof);
    if (cell.z == room.min_z || cell.z == room.max_z || cell.x == room.max_x ||
        (cell.x == room.min_x && cell.z != 16)) {
      scene.spawn_building("Wall", cell, "Steel");
    }
  }
  scene.spawn_building("Door", {35, 16}, "Steel");
  scene.map->finalize_init();
  health::adjust_severity(scene.world, self, scene.world.pack().get<HediffDef>("VacuumExposure"), 0.3f);
  const ObservationSchema& schema = ObservationSchema::v4_space();
  Buffers buffer(schema);
  scene.builder.build(scene.world, skirmish({&self}, {&enemy}), self, buffer.view(), nullptr, &schema);
  bool refuge_offered = false;
  const auto& candidates = scene.builder.candidates();
  for (std::size_t row = 0; row < candidates.size(); ++row) {
    if (candidates[row].cell.x > room.min_x && room.contains(candidates[row].cell) &&
        buffer.action_mask[static_cast<std::size_t>(schema.move_mask_offset) + row]) refuge_offered = true;
  }
  CHECK(refuge_offered);
}
