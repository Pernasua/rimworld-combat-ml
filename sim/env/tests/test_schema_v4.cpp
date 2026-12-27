// Observation schemas v4 (rwsim-obs-schema-4) and v4_ce (rwsim-obs-schema-5):
// the opt-in schemas an env observes when its config names them, v2 and
// v3_ce with the healing and weapon order fields appended (since_version 4).
// Their JSON is the
// contract with the trainer, so the golden files sim/env/tests/data/
// schema_v4.json and schema_v4_ce.json pin it. Each keeps every field of the
// schema it extends first in each family, at its column with its width,
// transform, scale and labels (the JSON's v2_offset in v4, v3_ce_offset in
// v4_ce), then the healing fields: the weight surgery warm-starts from the
// base's columns. Each version number names one layout: v4 is version 4, v4_ce
// version 5, and the fields they append carry since_version 4 in both.

#include <string>
#include <utility>
#include <vector>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/env/ability_cells.hpp"
#include "rwsim/env/observation.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;

namespace {

void check_golden(const ObservationSchema& schema, const char* file, const char* format, int version) {
  const std::string text = io::read_file(test::source_path(std::string("sim/env/tests/data/") + file));
  const Json json = schema_json(schema);
  CHECK(json == Json::parse(text));
  CHECK_EQ(json.dump(2) + "\n", text);
  CHECK_EQ(json.at("format").as_string(), format);
  CHECK_EQ(json.at("version").as_int(), version);
}

using Widths = std::vector<std::pair<std::string, std::pair<int, int>>>;

void check_widths(const ObservationSchema& schema, const Widths& families) {
  REQUIRE(schema.families.size() == families.size());
  for (std::size_t i = 0; i < families.size(); ++i) {
    CHECK_EQ(schema.families[i].name, families[i].first);
    CHECK_EQ(schema.families[i].max_rows, families[i].second.first);
    CHECK_EQ(schema.families[i].width, families[i].second.second);
  }
}

// Every field of the base first in its family, at its column, as the base
// has it; then the v4 fields, since_version 4, each after the last.
void check_extends(const ObservationSchema& base, const ObservationSchema& schema) {
  for (const TokenFamily& old : base.families) {
    const TokenFamily& now = schema.family(old.name);
    CHECK_EQ(now.max_rows, old.max_rows);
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
      CHECK_EQ(now.fields[i].since_version, 4);
      CHECK_EQ(now.fields[i].offset,
               i == old.fields.size() ? old.width : now.fields[i - 1].offset + now.fields[i - 1].width);
    }
  }
  CHECK_EQ(schema.families.size(), base.families.size());
  // The action layout is the base's: the healing and weapon usables are Use
  // ability rows.
  CHECK_EQ(schema.verb_slots, base.verb_slots);
  CHECK_EQ(schema.attack_mask_offset, base.attack_mask_offset);
  CHECK_EQ(schema.ability_mask_offset, base.ability_mask_offset);
  CHECK_EQ(schema.ability_target1_mask_offset, base.ability_target1_mask_offset);
  CHECK_EQ(schema.ability_target2_mask_offset, base.ability_target2_mask_offset);
  CHECK_EQ(schema.action_mask_size, base.action_mask_size);
  CHECK_EQ(schema.token_mask_size, base.token_mask_size);
  // The JSON's base sizes, layouts and columns, which the weight surgery reads.
  const Json json = schema_json(schema);
  const std::string key = base.name;
  CHECK_EQ(json.at(key).at("feature_size").as_int(), base.feature_size);
  CHECK_EQ(json.at(key).at("token_mask_size").as_int(), base.token_mask_size);
  CHECK_EQ(json.at(key).at("action_mask_size").as_int(), base.action_mask_size);
  for (const Json& family : json.at("families").as_array()) {
    const TokenFamily& old = base.family(family.at("name").as_string());
    CHECK_EQ(family.at(key).at("width").as_int(), old.width);
    CHECK_EQ(family.at(key).at("feature_offset").as_int(), old.feature_offset);
    CHECK_EQ(family.at(key).at("mask_offset").as_int(), old.mask_offset);
    for (const Json& field : family.at("fields").as_array()) {
      const int offset = field.at(key + "_offset").as_int();
      if (field.at("since_version").as_int() < 4) {
        CHECK_EQ(offset, old.field(field.at("name").as_string()).offset);
      } else {
        CHECK_EQ(offset, -1);
      }
    }
  }
}

std::vector<std::string> v4_fields(const ObservationSchema& schema, std::string_view family) {
  std::vector<std::string> names;
  for (const FeatureField& field : schema.family(family).fields) {
    if (field.since_version == 4) names.push_back(field.name);
  }
  return names;
}

}  // namespace

TEST_CASE("schema v4: the JSON matches the golden file") {
  check_golden(ObservationSchema::v4(), "schema_v4.json", "rwsim-obs-schema-4", 4);
}

TEST_CASE("schema v4_ce: the JSON matches the golden file") {
  check_golden(ObservationSchema::v4_ce(), "schema_v4_ce.json", "rwsim-obs-schema-5", 5);
}

TEST_CASE("schema v4_power: the JSON matches the golden file") {
  check_golden(ObservationSchema::v4_power(), "schema_v4_power.json", "rwsim-obs-schema-6", 6);
}

TEST_CASE("schema v4_ce_power: the JSON matches the golden file") {
  check_golden(ObservationSchema::v4_ce_power(), "schema_v4_ce_power.json", "rwsim-obs-schema-7", 7);
}

TEST_CASE("schema v4: v2's sizes and layout with the v4 fields appended") {
  const ObservationSchema& v4 = ObservationSchema::v4();
  // v2's 6256 floats, plus 5 self, 1 per teammate row, 11 per ability row and
  // 6 per ability cell row.
  CHECK_EQ((std::vector<int>{v4.feature_size, v4.token_mask_size, v4.action_mask_size}),
           (std::vector<int>{6256 + 5 + 15 + 8 * 11 + 32 * 6, 139, 893}));
  check_widths(v4, {{"self", {1, 75}},        {"context", {1, 36}},    {"verb", {2, 23}},    {"teammate", {15, 89}},
                    {"enemy", {16, 86}},      {"structure", {16, 34}}, {"hazard", {8, 27}},  {"cell_target", {8, 9}},
                    {"candidate", {32, 41}},  {"ability", {8, 45}},    {"ability_cell", {32, 37}}});
  check_extends(ObservationSchema::v2(), v4);
  CHECK_EQ(v4.name, "v4");
  CHECK(v4.ruleset == Ruleset::Vanilla);
  CHECK(v4.base == &ObservationSchema::v2());
  CHECK(v4.holds(4));
  CHECK(!v4.holds(3));
  CHECK(v4.usables() == UsableSet::V4);
  CHECK(ObservationSchema::v2().usables() == UsableSet::Base);
}

TEST_CASE("schema v4_ce: v3_ce's sizes and layout with the same v4 fields appended") {
  const ObservationSchema& v4 = ObservationSchema::v4_ce();
  CHECK_EQ((std::vector<int>{v4.feature_size, v4.token_mask_size, v4.action_mask_size}),
           (std::vector<int>{6858 + 5 + 15 + 8 * 11 + 32 * 6, 141, 973}));
  check_widths(v4, {{"self", {1, 86}},        {"context", {1, 36}},    {"verb", {4, 37}},    {"teammate", {15, 96}},
                    {"enemy", {16, 97}},      {"structure", {16, 37}}, {"hazard", {8, 27}},  {"cell_target", {8, 9}},
                    {"candidate", {32, 45}},  {"ability", {8, 49}},    {"ability_cell", {32, 37}}});
  check_extends(ObservationSchema::v3_ce(), v4);
  CHECK_EQ(v4.name, "v4_ce");
  CHECK(v4.ruleset == Ruleset::CombatExtended);
  CHECK(v4.base == &ObservationSchema::v3_ce());
  CHECK(v4.holds(3));
  CHECK(v4.holds(4));
}

TEST_CASE("schema v4: the v4 fields of both schemas, in order, and the new effect family and generator fields") {
  for (const ObservationSchema* schema : {&ObservationSchema::v4(), &ObservationSchema::v4_ce()}) {
    CHECK(v4_fields(*schema, "self") == (std::vector<std::string>{"medicine_count", "medicine_potency",
                                                                  "medical_tend_skill", "is_on_fire", "hemogen"}));
    CHECK(v4_fields(*schema, "teammate") == (std::vector<std::string>{"is_on_fire"}));
    CHECK(v4_fields(*schema, "ability") ==
          (std::vector<std::string>{"effects_v4", "hemogen_cost", "is_weapon_switch", "is_weapon_pickup",
                                    "is_pickup_to_inventory", "weapon_ranged", "weapon_range", "weapon_dps",
                                    "weapon_armor_penetration"}));
    CHECK(v4_fields(*schema, "ability_cell") ==
          (std::vector<std::string>{"generators_v4", "has_weapon", "weapon_ranged", "weapon_range", "weapon_dps",
                                    "weapon_armor_penetration"}));
    for (const char* family : {"context", "verb", "enemy", "structure", "hazard", "cell_target", "candidate"}) {
      CHECK(v4_fields(*schema, family).empty());
    }
    const FeatureField& effects = schema->family("ability").field("effects_v4");
    CHECK(effects.transform == FieldTransform::MultiHot);
    CHECK(effects.labels == (std::vector<std::string>{"heal_or_tend", "extinguish_fire", "carry_downed"}));
    // v2's effects field keeps its twelve columns, and its generators field
    // its ten.
    CHECK_EQ(schema->family("ability").field("effects").width, kV2EffectFamilies);
    const FeatureField& generators = schema->family("ability_cell").field("generators_v4");
    CHECK(generators.transform == FieldTransform::MultiHot);
    CHECK(generators.labels == (std::vector<std::string>{"weapon"}));
    CHECK_EQ(schema->family("ability_cell").field("generators").width, kV2AbilityCellGenerators);
    CHECK_EQ(schema->family("self").field("medicine_count").scale, 0.2f);
    CHECK_EQ(schema->family("self").field("medical_tend_skill").scale, 1.0f / 20.0f);
  }
}

TEST_CASE("schema: the named schemas an env may observe in, and the format of each version") {
  CHECK(ObservationSchema::named("v2") == &ObservationSchema::v2());
  CHECK(ObservationSchema::named("v3_ce") == &ObservationSchema::v3_ce());
  CHECK(ObservationSchema::named("v4") == &ObservationSchema::v4());
  CHECK(ObservationSchema::named("v4_ce") == &ObservationSchema::v4_ce());
  CHECK(ObservationSchema::named("v1") == nullptr);
  CHECK(ObservationSchema::named("v5") == nullptr);
  CHECK_EQ(schema_format(4), "rwsim-obs-schema-4");
  CHECK_EQ(schema_format(5), "rwsim-obs-schema-5");
  CHECK(ObservationSchema::named("v4_space") == &ObservationSchema::v4_space());
  CHECK(ObservationSchema::named("v4_ce_space") == &ObservationSchema::v4_ce_space());
  CHECK_EQ(schema_format(8), "rwsim-obs-schema-8");
  CHECK_EQ(schema_format(9), "rwsim-obs-schema-9");
  CHECK_EQ(schema_format(14), "rwsim-obs-schema-14");
  CHECK_EQ(schema_format(15), "rwsim-obs-schema-15");
  CHECK_THROWS_AS(schema_format(16), std::invalid_argument);
  // The schemas before v4 name their bases as they always did.
  CHECK(ObservationSchema::v2().base == &ObservationSchema::v1());
  CHECK(ObservationSchema::v3_ce().base == &ObservationSchema::v2());
  CHECK(ObservationSchema::v1().base == nullptr);
  CHECK_EQ(ObservationSchema::v1().name, "v1");
}

TEST_CASE("schema: the power schemas append four structure columns and preserve the slots") {
  for (const ObservationSchema* schema : {&ObservationSchema::v4_power(), &ObservationSchema::v4_ce_power()}) {
    const bool ce = schema->ruleset == Ruleset::CombatExtended;
    const ObservationSchema& base = ce ? ObservationSchema::v4_ce() : ObservationSchema::v4();
    CHECK(schema->base == &base);
    CHECK(ObservationSchema::named(ce ? "v4_ce_power" : "v4_power") == schema);
    CHECK_EQ(schema_format(schema->version), ce ? "rwsim-obs-schema-7" : "rwsim-obs-schema-6");
    CHECK_EQ(schema->feature_size, base.feature_size + 4 * kMaxStructureTargets);
    CHECK_EQ(schema->token_mask_size, base.token_mask_size);
    CHECK_EQ(schema->action_mask_size, base.action_mask_size);
    CHECK_EQ(schema->verb_slots, base.verb_slots);
    for (const TokenFamily& family : base.families) {
      const TokenFamily& extended = schema->family(family.name);
      CHECK_EQ(extended.max_rows, family.max_rows);
      CHECK_EQ(extended.width, family.width + (family.name == "structure" ? 4 : 0));
      for (const FeatureField& field : family.fields) {
        CHECK_EQ(extended.field(field.name).offset, field.offset);
      }
    }
    const TokenFamily& power = schema->family("structure");
    CHECK(power.field("power_role").labels == (std::vector<std::string>{"producer", "battery", "transmitter"}));
    CHECK(power.field("power_role").transform == FieldTransform::OneHot);
    CHECK(power.field("powered_defenses").transform == FieldTransform::Log1p);
    CHECK_EQ(power.field("powered_defenses").scale, 1.0f);
  }
}
