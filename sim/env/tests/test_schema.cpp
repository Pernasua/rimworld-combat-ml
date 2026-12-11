// Observation schemas v1 and v2: their JSON is the contract with the
// trainer, so a change to a family, a field, an offset or a scale must be
// deliberate. The golden files sim/env/tests/data/schema_v1.json and
// schema_v2.json are the published layouts; v2 keeps every v1 field first in
// its family, in v1 order, adds its fields after them and its families after
// v1's, and v1 is v2 without them (the zero-loss migration the trainer's
// weight surgery reads from the v2 JSON's v1 columns).

#include <set>
#include <string>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/env/observation.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;

TEST_CASE("schema: the v1 JSON matches the golden file") {
  const Json golden = Json::parse(io::read_file(test::source_path("sim/env/tests/data/schema_v1.json")));
  const Json schema = schema_json(ObservationSchema::v1());
  CHECK(schema == golden);
  // The same document member for member, so its text is stable too.
  CHECK_EQ(schema.dump(2) + "\n", io::read_file(test::source_path("sim/env/tests/data/schema_v1.json")));
}

TEST_CASE("schema: the v2 JSON matches the golden file") {
  const Json golden = Json::parse(io::read_file(test::source_path("sim/env/tests/data/schema_v2.json")));
  const Json schema = schema_json(ObservationSchema::v2());
  CHECK(schema == golden);
  CHECK_EQ(schema.dump(2) + "\n", io::read_file(test::source_path("sim/env/tests/data/schema_v2.json")));
}

TEST_CASE("schema: v2 keeps every v1 field first in its family, and v1 is v2 without what v2 added") {
  const ObservationSchema& v1 = ObservationSchema::v1();
  const ObservationSchema& v2 = ObservationSchema::v2();
  CHECK_EQ(v2.version, 2);
  CHECK_EQ(v1.version, 1);
  CHECK_EQ((std::vector<int>{v2.feature_size, v2.token_mask_size, v2.action_mask_size}),
           (std::vector<int>{6256, 139, 893}));
  CHECK_EQ((std::vector<int>{v1.feature_size, v1.token_mask_size, v1.action_mask_size}),
           (std::vector<int>{4430, 99, 117}));
  for (const TokenFamily& old : v1.families) {
    const TokenFamily& now = v2.family(old.name);
    CHECK_EQ(now.max_rows, old.name == "ability" ? kMaxAbilities : old.max_rows);
    for (std::size_t i = 0; i < old.fields.size(); ++i) {
      CHECK_EQ(now.fields[i].name, old.fields[i].name);
      CHECK_EQ(now.fields[i].offset, old.fields[i].offset);
      CHECK_EQ(now.fields[i].width, old.fields[i].width);
      CHECK_EQ(now.fields[i].since_version, 1);
    }
    for (std::size_t i = old.fields.size(); i < now.fields.size(); ++i) CHECK_EQ(now.fields[i].since_version, 2);
  }
  CHECK_EQ(v2.family("ability").since_version, 2);
  CHECK_EQ(v2.family("ability_cell").since_version, 2);
  CHECK(v1.find_family("ability_cell") == nullptr);
  CHECK_EQ(v2.families.back().name, "ability_cell");
  // The action mask: v1's parts, then the ability rows, their first targets
  // (8 rows of 64 slots) and their destinations (8 rows of 32 cells).
  CHECK_EQ(v2.attack_mask_offset, v1.attack_mask_offset);
  CHECK_EQ(v2.ability_mask_offset, v1.action_mask_size);
  CHECK_EQ(v2.ability_target1_mask_offset, v2.ability_mask_offset + kMaxAbilities);
  CHECK_EQ(v2.ability_target2_mask_offset, v2.ability_target1_mask_offset + kMaxAbilities * kAbilityTargets);
  CHECK_EQ(v2.action_mask_size, v2.ability_target2_mask_offset + kMaxAbilities * kMaxAbilityCells);
  CHECK(!v1.has_abilities());
  // The JSON's v1 columns.
  const Json json = schema_json(v2);
  CHECK_EQ(json.at("format").as_string(), "rwsim-obs-schema-2");
  for (const Json& family : json.at("families").as_array()) {
    const TokenFamily* old = v1.find_family(family.at("name").as_string());
    CHECK_EQ(family.at("v1").is_null(), old == nullptr);
    for (const Json& field : family.at("fields").as_array()) {
      const int v1_offset = field.at("v1_offset").as_int();
      if (field.at("since_version").as_int() == 1) {
        REQUIRE(old != nullptr);
        CHECK_EQ(v1_offset, old->field(field.at("name").as_string()).offset);
      } else {
        CHECK_EQ(v1_offset, -1);
      }
    }
  }
}

TEST_CASE("schema: families tile the buffers and fields tile the rows") {
  const ObservationSchema& schema = ObservationSchema::v1();
  CHECK_EQ(schema.version, 1);
  const std::vector<std::string> order{"self",      "context", "verb",        "teammate",  "enemy",
                                       "structure", "hazard",  "cell_target", "candidate", "ability"};
  REQUIRE(schema.families.size() == order.size());
  int features = 0;
  int masks = 0;
  for (std::size_t i = 0; i < order.size(); ++i) {
    const TokenFamily& family = schema.families[i];
    CHECK_EQ(family.name, order[i]);
    CHECK_EQ(family.since_version, 1);
    CHECK_EQ(family.feature_offset, features);
    CHECK_EQ(family.mask_offset, masks);
    features += family.max_rows * family.width;
    masks += family.max_rows;
    int column = 0;
    std::set<std::string> names;
    for (const FeatureField& field : family.fields) {
      CHECK_EQ(field.offset, column);
      CHECK(names.insert(field.name).second);
      const int expected_width = field.transform == FieldTransform::Ticks    ? 2
                                 : field.transform == FieldTransform::RelPos ? 5
                                 : field.transform == FieldTransform::OneHot || field.transform == FieldTransform::MultiHot
                                     ? static_cast<int>(field.labels.size())
                                     : 1;
      CHECK_EQ(field.width, expected_width);
      column += field.width;
    }
    CHECK_EQ(column, family.width);
  }
  CHECK_EQ(schema.feature_size, features);
  CHECK_EQ(schema.token_mask_size, masks);
  // The caps of limits.hpp.
  CHECK_EQ(schema.family("teammate").max_rows, kMaxTeammates);
  CHECK_EQ(schema.family("enemy").max_rows, kMaxEnemies);
  CHECK_EQ(schema.family("structure").max_rows, kMaxStructureTargets);
  CHECK_EQ(schema.family("structure").max_rows, 16);
  CHECK_EQ(schema.family("hazard").max_rows, kMaxHazards);
  CHECK_EQ(schema.family("cell_target").max_rows, kMaxCellTargets);
  CHECK_EQ(schema.family("candidate").max_rows, kMaxCandidates);
  CHECK_EQ(schema.family("candidate").max_rows, 32);
  CHECK_EQ(schema.family("verb").max_rows, kMaxVerbSlots);
  CHECK_EQ(schema.family("ability").max_rows, 0);
  // The action mask: five kinds, a Move per candidate, an Attack per option.
  CHECK_EQ(schema.kind_mask_offset, 0);
  CHECK_EQ(schema.move_mask_offset, kActionKinds);
  CHECK_EQ(schema.attack_mask_offset, kActionKinds + kMaxCandidates);
  CHECK_EQ(schema.action_mask_size, kActionKinds + kMaxCandidates + kMaxAttackOptions);
  CHECK_EQ(kMaxAttackOptions, 80);
  CHECK_EQ(schema.family("candidate").field("generators").labels.size(), static_cast<std::size_t>(kCandidateGenerators));
  CHECK_EQ(schema.family("candidate").field("generators").labels[7], std::string(generator_name(Generator::Breach)));
}

TEST_CASE("schema: the Override 3 enemy timing and structure fields are present") {
  const ObservationSchema& schema = ObservationSchema::v1();
  const TokenFamily& enemy = schema.family("enemy");
  for (const char* name : {"pos", "summary_health", "pain", "moving", "consciousness", "downed", "fleeing",
                           "weapon_range", "armor_sharp", "stance", "warmup_ticks_left", "cooldown_ticks_left",
                           "burst_shots_left", "stun_ticks_left", "stagger_ticks_left", "stagger_move_speed_factor",
                           "my_hit_chance", "their_hit_chance"}) {
    CHECK(enemy.field(name).width > 0);
  }
  CHECK_EQ(enemy.field("stance").labels, (std::vector<std::string>{"mobile", "warmup", "cooldown"}));
  const TokenFamily& structure = schema.family("structure");
  CHECK_EQ(structure.field("relation").labels, (std::vector<std::string>{"friendly", "hostile", "neutral"}));
  for (const char* name : {"hp_fraction", "turret", "door", "wall", "cover", "power_or_explosive", "flammable",
                           "high_value", "fill_percent", "impassable", "door_open", "ticks_to_open", "can_open_door",
                           "can_shoot_now"}) {
    CHECK(structure.field(name).width > 0);
  }
  const TokenFamily& teammate = schema.family("teammate");
  for (const char* name : {"vip_value", "is_carrying_objective", "intent", "intent_known", "intent_target", "stance",
                           "shield_energy", "combat_drugs", "controller"}) {
    CHECK(teammate.field(name).width > 0);
  }
  const TokenFamily& candidate = schema.family("candidate");
  for (const char* name : {"generators", "travel_ticks", "cover", "my_hit_chance", "their_hit_chance", "enemy_los",
                           "nearest_teammate_distance", "reserved", "in_friendly_turret_arc", "in_hostile_turret_arc",
                           "adjacent_to_friendly_door", "adjacent_to_hostile_door"}) {
    CHECK(candidate.field(name).width > 0);
  }
  CHECK_THROWS_AS(candidate.field("no_such_field"), std::out_of_range);
  CHECK_THROWS_AS(schema.family("no_such_family"), std::out_of_range);
}
