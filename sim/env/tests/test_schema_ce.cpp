// Observation schema v3_ce (rwsim-obs-schema-3): the layout an env of the
// Combat Extended ruleset observes. Its JSON is the contract with the
// trainer, so the golden file sim/env/tests/data/schema_v3_ce.json pins it.
// v3_ce keeps every field of v2 first in each family, at its v2 column with
// its v2 width, transform and scale, and appends Combat Extended's fields
// after them (SIM-COMBAT-EXTENDED-PLAYBOOK Milestone D): the zero-loss weight
// surgery reads the v2 columns from the JSON's v2_offset and each family's v2
// layout, the new columns starting at zero weight.

#include <string>
#include <vector>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/env/observation.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;

TEST_CASE("schema v3_ce: the JSON matches the golden file") {
  const std::string text = io::read_file(test::source_path("sim/env/tests/data/schema_v3_ce.json"));
  const Json schema = schema_json(ObservationSchema::v3_ce());
  CHECK(schema == Json::parse(text));
  CHECK_EQ(schema.dump(2) + "\n", text);
  CHECK_EQ(schema.at("format").as_string(), "rwsim-obs-schema-3");
  CHECK_EQ(schema.at("version").as_int(), 3);
}

TEST_CASE("schema v3_ce: the playbook's sizes, widths and action mask offsets") {
  const ObservationSchema& v3 = ObservationSchema::v3_ce();
  CHECK_EQ((std::vector<int>{v3.feature_size, v3.token_mask_size, v3.action_mask_size}),
           (std::vector<int>{6858, 141, 973}));
  const std::vector<std::pair<std::string, std::pair<int, int>>> families{
      {"self", {1, 81}},        {"context", {1, 36}},    {"verb", {4, 37}},     {"teammate", {15, 95}},
      {"enemy", {16, 97}},      {"structure", {16, 37}}, {"hazard", {8, 27}},   {"cell_target", {8, 9}},
      {"candidate", {32, 45}},  {"ability", {8, 38}},    {"ability_cell", {32, 31}}};
  REQUIRE(v3.families.size() == families.size());
  for (std::size_t i = 0; i < families.size(); ++i) {
    CHECK_EQ(v3.families[i].name, families[i].first);
    CHECK_EQ(v3.families[i].max_rows, families[i].second.first);
    CHECK_EQ(v3.families[i].width, families[i].second.second);
  }
  // kind (0, 5), move (5, 32), attack (37, 160: target slot * 4 + verb
  // slot), ability (197, 8), ability_target1 (205, 512), ability_target2
  // (717, 256).
  CHECK_EQ(v3.verb_slots, kCeVerbSlots);
  CHECK_EQ(v3.kind_mask_offset, 0);
  CHECK_EQ(v3.move_mask_offset, 5);
  CHECK_EQ(v3.attack_mask_offset, 37);
  CHECK_EQ(v3.attack_options(), 160);
  CHECK_EQ(v3.ability_mask_offset, 197);
  CHECK_EQ(v3.ability_target1_mask_offset, 205);
  CHECK_EQ(v3.ability_target2_mask_offset, 717);
  CHECK_EQ(v3.action_mask_size, 717 + 256);
  const Json json = schema_json(v3);
  const Json& actions = json.at("actions");
  CHECK_EQ(actions.at("attack_size").as_int(), 160);
  CHECK(actions.at("verb_slots") == Json::parse(R"(["aimed_shot", "snapshot", "suppress_fire", "melee"])"));
  CHECK(v3.family("verb").field("aim_mode").labels ==
        (std::vector<std::string>{"aimed_shot", "snapshot", "suppress_fire", "melee"}));
  // The schema of each ruleset.
  CHECK(&ObservationSchema::of(Ruleset::CombatExtended) == &v3);
  CHECK(&ObservationSchema::of(Ruleset::Vanilla) == &ObservationSchema::v2());
}

TEST_CASE("schema v3_ce: every v2 field first in its family at its v2 column, then Combat Extended's") {
  const ObservationSchema& v2 = ObservationSchema::v2();
  const ObservationSchema& v3 = ObservationSchema::v3_ce();
  for (const TokenFamily& old : v2.families) {
    const TokenFamily& now = v3.family(old.name);
    CHECK_EQ(now.since_version, old.since_version);
    REQUIRE(now.fields.size() >= old.fields.size());
    for (std::size_t i = 0; i < old.fields.size(); ++i) {
      const FeatureField& was = old.fields[i];
      const FeatureField& is = now.fields[i];
      CHECK_EQ(is.name, was.name);
      CHECK_EQ(is.offset, was.offset);
      CHECK_EQ(is.width, was.width);
      CHECK(is.transform == was.transform);
      CHECK_EQ(is.scale, was.scale);
      CHECK(is.labels == was.labels);
      CHECK_EQ(is.since_version, was.since_version);
    }
    for (std::size_t i = old.fields.size(); i < now.fields.size(); ++i) {
      CHECK_EQ(now.fields[i].since_version, 3);
      CHECK_EQ(now.fields[i].offset, i == old.fields.size() ? old.width : now.fields[i - 1].offset + now.fields[i - 1].width);
    }
  }
  // The JSON's v2 columns and layouts, which the weight surgery reads.
  const Json json = schema_json(v3);
  CHECK(json.at("v2") ==
        Json::parse(R"({"feature_size": 6256, "token_mask_size": 139, "action_mask_size": 893})"));
  for (const Json& family : json.at("families").as_array()) {
    const TokenFamily& old = v2.family(family.at("name").as_string());
    CHECK_EQ(family.at("v2").at("width").as_int(), old.width);
    CHECK_EQ(family.at("v2").at("feature_offset").as_int(), old.feature_offset);
    CHECK_EQ(family.at("v2").at("mask_offset").as_int(), old.mask_offset);
    for (const Json& field : family.at("fields").as_array()) {
      const int v2_offset = field.at("v2_offset").as_int();
      if (field.at("since_version").as_int() < 3) {
        CHECK_EQ(v2_offset, old.field(field.at("name").as_string()).offset);
      } else {
        CHECK_EQ(v2_offset, -1);
      }
      CHECK(field.find("v1_offset") == nullptr);
    }
  }
  // The Combat Extended fields, in the playbook's order.
  const auto ce_fields = [&](std::string_view family) {
    std::vector<std::string> names;
    for (const FeatureField& field : v3.family(family).fields) {
      if (field.since_version == 3) names.push_back(field.name);
    }
    return names;
  };
  CHECK(ce_fields("self") ==
        (std::vector<std::string>{"suppression_frac", "is_crouching", "is_hunkered", "mag_frac", "reserve_ammo_frac",
                                  "is_reloading", "reload_ticks_left", "carry_bulk_frac", "aim_sway", "armor_sharp_rha",
                                  "armor_blunt_mpa"}));
  CHECK(ce_fields("verb") ==
        (std::vector<std::string>{"aim_mode", "penetration_rha", "penetration_mpa", "suppression_power",
                                  "ammo_cost_per_burst", "recoil_per_shot", "pellet_count_log", "shrapnel_flag",
                                  "emp_flag", "incendiary_flag", "has_ammo_for_burst"}));
  const std::vector<std::string> pawn{"suppression_frac", "is_crouching", "is_hunkered", "mag_frac",
                                      "is_reloading",     "armor_sharp_rha", "armor_blunt_mpa"};
  CHECK(ce_fields("teammate") == pawn);
  std::vector<std::string> enemy = pawn;
  for (const char* name : {"can_penetrate_them_sharp", "can_penetrate_them_blunt", "they_can_penetrate_me_sharp",
                           "they_can_penetrate_me_blunt"}) {
    enemy.emplace_back(name);
  }
  CHECK(ce_fields("enemy") == enemy);
  CHECK(ce_fields("structure") == (std::vector<std::string>{"cover_height", "is_embrasure", "blocks_standing_only"}));
  CHECK(ce_fields("candidate") == (std::vector<std::string>{"crouch_cover_height", "embrasure_fire_flag",
                                                            "suppression_exposure", "safe_reload_cell_flag"}));
  CHECK(ce_fields("ability") ==
        (std::vector<std::string>{"is_reload", "is_ammo_switch", "alt_penetration_rha", "alt_penetration_mpa"}));
  for (const char* family : {"context", "hazard", "cell_target", "ability_cell"}) CHECK(ce_fields(family).empty());
}
