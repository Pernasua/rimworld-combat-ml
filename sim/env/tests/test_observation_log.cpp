// rwsim-obs-2 (observation_log.hpp) recorded by the Env: one record per
// policy decision holding exactly the buffers the policy saw and the action
// it gave, written and read back equal, the same fight giving the same
// bytes; read under a schema that adds a token family, the old families keep
// their rows and the new one is absent in every decision (DESIGN.md "Growing
// inputs"); an rwsim-obs-1 log of the v1 layout reads onto v2 with each v1
// field in its v2 columns and the v2 fields zero.

#include <regex>
#include <stdexcept>

#include "env_fixture.hpp"
#include "env_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

struct Seen {
  std::vector<float> features;
  std::vector<std::uint8_t> token_mask;
  std::vector<std::uint8_t> action_mask;
  Action action;
};

struct Recorded {
  ObservationLog log;
  std::string text;
  std::vector<Seen> seen;
};

Recorded record(std::uint64_t seed) {
  Env env(world_test::vanilla_pack(), config_for(library_spec("duel_cover"), {"policy", "bot:rush"}));
  env.set_recording(false, true);
  Recorded out;
  const ObservationSchema& schema = env.schema();
  const Policy policy = [&](Env& e, const DecisionRequest& d, SlotBuffers& buffers) {
    const auto slice = [&](const auto& all, int size) {
      const auto begin = all.begin() + static_cast<std::ptrdiff_t>(d.slot) * size;
      return std::vector(begin, begin + size);
    };
    Seen seen{slice(buffers.features, schema.feature_size), slice(buffers.token_mask, schema.token_mask_size),
              slice(buffers.action_mask, schema.action_mask_size), scripted_policy(e, d, buffers)};
    out.seen.push_back(seen);
    return seen.action;
  };
  const RunLog log = run_episode(env, seed, policy);
  REQUIRE(log.outcome.state == EpisodeState::Terminated);
  REQUIRE(env.observation_log() != nullptr);
  CHECK(env.replay() == nullptr);
  out.log = *env.observation_log();
  out.text = write_observation_log(out.log);
  return out;
}

// The v2 schema with a family inserted at the index, offsets recomputed.
ObservationSchema grown(int index) {
  ObservationSchema schema = ObservationSchema::v2();
  TokenFamily family;
  family.name = "growth_test";
  family.since_version = 2;
  family.max_rows = 3;
  family.width = 4;
  family.fields.push_back(FeatureField{"value", 0, 4, FieldTransform::Linear, 1.0f, {}, 2});
  schema.families.insert(schema.families.begin() + index, family);
  int features = 0;
  int rows = 0;
  for (TokenFamily& f : schema.families) {
    f.feature_offset = features;
    f.mask_offset = rows;
    features += f.max_rows * f.width;
    rows += f.max_rows;
  }
  schema.feature_size = features;
  schema.token_mask_size = rows;
  return schema;
}

// The run's log as the v1 build wrote it: each record's observation
// projected onto v1 and the rwsim-obs-1 action of a kind and an argument.
std::string as_v1_log(const Recorded& run) {
  const ObservationSchema& v1 = ObservationSchema::v1();
  const ObservationSchema& v2 = ObservationSchema::v2();
  ObservationLog log;
  log.schema = schema_json(v1);
  for (std::size_t i = 0; i < run.seen.size(); ++i) {
    std::vector<float> features = run.seen[i].features;
    std::vector<std::uint8_t> token_mask = run.seen[i].token_mask;
    std::vector<std::uint8_t> action_mask = run.seen[i].action_mask;
    Buffers projected(v1);
    project_observation(v2, v1, ObservationBuffers{features, token_mask, action_mask}, projected.view());
    ObservationRecord record = observation_record(v1, run.log.records[i].tick, run.log.records[i].pawn,
                                                  run.log.records[i].team, projected.view());
    record.action = run.log.records[i].action;
    record.executed = run.log.records[i].executed;
    log.records.push_back(std::move(record));
  }
  std::string text = write_observation_log(log);
  text.replace(text.find("rwsim-obs-2"), 11, "rwsim-obs-1");
  return std::regex_replace(text, std::regex(R"(,"target":-1,"destination":-1)"), "");
}

}  // namespace

TEST_CASE("observation log: each record holds the policy's buffers and action, and reads back equal") {
  const Recorded run = record(3);
  const ObservationSchema& v2 = ObservationSchema::v2();
  REQUIRE(!run.seen.empty());
  REQUIRE(run.log.records.size() == run.seen.size());
  CHECK(run.log.schema == schema_json(v2));
  CHECK(run.text.starts_with(R"({"format":"rwsim-obs-2",)"));
  std::vector<float> features(static_cast<std::size_t>(v2.feature_size));
  std::vector<std::uint8_t> token_mask(static_cast<std::size_t>(v2.token_mask_size));
  std::vector<std::uint8_t> action_mask(static_cast<std::size_t>(v2.action_mask_size));
  int with_enemy = 0;
  for (std::size_t i = 0; i < run.seen.size(); ++i) {
    const ObservationRecord& record = run.log.records[i];
    fill_observation(v2, record, ObservationBuffers{features, token_mask, action_mask});
    CHECK(features == run.seen[i].features);
    CHECK(token_mask == run.seen[i].token_mask);
    CHECK(action_mask == run.seen[i].action_mask);
    REQUIRE(record.action.has_value());
    CHECK(*record.action == run.seen[i].action);
    // The unshackled tier has no execution noise.
    CHECK(record.executed == record.action);
    CHECK_EQ(record.team, 0);
    with_enemy += record.families[static_cast<std::size_t>(4)].rows > 0 ? 1 : 0;
  }
  CHECK_EQ(run.log.records[0].families[4].name, "enemy");
  CHECK(with_enemy > 0);
  CHECK(read_observation_log(run.text, v2) == run.log);
  // The same fight gives the same text.
  CHECK(record(3).text == run.text);
}

TEST_CASE("observation log: a schema that adds a family reads the old records with the new family absent") {
  const Recorded run = record(3);
  const ObservationSchema& v1 = ObservationSchema::v2();
  for (const int index : {1, static_cast<int>(v1.families.size())}) {
    const ObservationSchema v2 = grown(index);
    const ObservationLog migrated = read_observation_log(run.text, v2);
    REQUIRE(migrated.records.size() == run.log.records.size());
    CHECK(migrated.schema == schema_json(v2));
    std::vector<float> features(static_cast<std::size_t>(v2.feature_size));
    std::vector<std::uint8_t> token_mask(static_cast<std::size_t>(v2.token_mask_size));
    std::vector<std::uint8_t> action_mask(static_cast<std::size_t>(v2.action_mask_size));
    for (std::size_t r = 0; r < migrated.records.size(); ++r) {
      const ObservationRecord& record = migrated.records[r];
      const ObservationRecord& old = run.log.records[r];
      REQUIRE(record.families.size() == v2.families.size());
      CHECK_EQ(record.families[static_cast<std::size_t>(index)].name, "growth_test");
      CHECK_EQ(record.families[static_cast<std::size_t>(index)].rows, 0);
      for (const ObservedFamily& family : old.families) {
        const auto it = std::ranges::find_if(record.families, [&](const ObservedFamily& f) { return f.name == family.name; });
        REQUIRE(it != record.families.end());
        CHECK(*it == family);
      }
      CHECK(record.action == old.action);
      CHECK(record.action_mask == old.action_mask);
      // In the new layout the old rows sit at their families' new offsets.
      fill_observation(v2, record, ObservationBuffers{features, token_mask, action_mask});
      for (const TokenFamily& family : v1.families) {
        const TokenFamily& moved = v2.family(family.name);
        const std::size_t size = static_cast<std::size_t>(family.max_rows * family.width);
        CHECK(std::equal(features.begin() + moved.feature_offset, features.begin() + moved.feature_offset + size,
                         run.seen[r].features.begin() + family.feature_offset));
        CHECK(std::equal(token_mask.begin() + moved.mask_offset, token_mask.begin() + moved.mask_offset + family.max_rows,
                         run.seen[r].token_mask.begin() + family.mask_offset));
      }
      const TokenFamily& added = v2.family("growth_test");
      CHECK(std::all_of(token_mask.begin() + added.mask_offset, token_mask.begin() + added.mask_offset + added.max_rows,
                        [](std::uint8_t b) { return b == 0; }));
    }
  }
}

TEST_CASE("observation log: an rwsim-obs-1 log of the v1 layout reads onto v2, each v1 field in its columns") {
  const Recorded run = record(3);
  const ObservationSchema& v1 = ObservationSchema::v1();
  const ObservationSchema& v2 = ObservationSchema::v2();
  const std::string text = as_v1_log(run);
  REQUIRE(text.starts_with(R"({"format":"rwsim-obs-1",)"));
  const ObservationLog migrated = read_observation_log(text, v2);
  REQUIRE(migrated.records.size() == run.seen.size());
  CHECK(migrated.schema == schema_json(v2));
  Buffers filled(v2);
  Buffers expected(v2);
  Buffers projected(v1);
  for (std::size_t i = 0; i < run.seen.size(); ++i) {
    fill_observation(v2, migrated.records[i], filled.view());
    // What the v1 policy saw, laid out in v2: the v1 columns at their v2
    // offsets and every v2 field and family zero.
    std::vector<float> features = run.seen[i].features;
    std::vector<std::uint8_t> token_mask = run.seen[i].token_mask;
    std::vector<std::uint8_t> action_mask = run.seen[i].action_mask;
    project_observation(v2, v1, ObservationBuffers{features, token_mask, action_mask}, projected.view());
    project_observation(v1, v2, projected.view(), expected.view());
    CHECK(filled.features == expected.features);
    CHECK(filled.token_mask == expected.token_mask);
    CHECK(filled.action_mask == expected.action_mask);
    CHECK(migrated.records[i].action == run.log.records[i].action);
  }
  // A v1 field keeps its v1 column within the row: v2 appends.
  const TokenFamily& self = v2.family("self");
  CHECK_EQ(self.field("body_size").offset, v1.family("self").field("body_size").offset);
  CHECK(self.field("psyfocus").offset >= v1.family("self").width);
}

TEST_CASE("observation log: the reader refuses changes that need a migration of their own and broken lines") {
  const Recorded run = record(3);
  const auto refuses = [&](const ObservationSchema& target, const std::string& text) {
    CHECK_THROWS_AS(read_observation_log(text, target), std::invalid_argument);
  };
  const ObservationSchema& v2 = ObservationSchema::v2();
  ObservationSchema lacking = v2;
  std::erase_if(lacking.families, [](const TokenFamily& f) { return f.name == "hazard"; });
  refuses(lacking, run.text);
  ObservationSchema lacking_field = v2;
  for (TokenFamily& f : lacking_field.families) {
    if (f.name == "enemy") std::erase_if(f.fields, [](const FeatureField& field) { return field.name == "sees_me"; });
  }
  refuses(lacking_field, run.text);
  ObservationSchema narrower = v2;
  for (TokenFamily& f : narrower.families) {
    for (FeatureField& field : f.fields) field.width -= f.name == "enemy" && field.name == "stance" ? 1 : 0;
  }
  refuses(narrower, run.text);
  // A v1 log onto the v1 layout reads; onto a target without the ability
  // parts a v2 log does not.
  CHECK(read_observation_log(as_v1_log(run), ObservationSchema::v1()).records.size() == run.seen.size());
  refuses(ObservationSchema::v1(), run.text);
  std::string other_moves = run.text;
  other_moves.replace(other_moves.find(R"("move_size":32)"), 14, R"("move_size":31)");
  refuses(v2, other_moves);
  std::string wrong_format = run.text;
  wrong_format.replace(wrong_format.find("rwsim-obs-2"), 11, "rwsim-obs-9");
  refuses(v2, wrong_format);
  std::string v1_actions = run.text;
  v1_actions.replace(v1_actions.find("rwsim-obs-2"), 11, "rwsim-obs-1");
  refuses(v2, v1_actions);
  std::string broken = run.text;
  const std::size_t mask = broken.find("\"action_mask\":\"") + 15;
  broken[mask] = '*';
  refuses(v2, broken);
  CHECK_THROWS(read_observation_log("", v2));
}

TEST_CASE("observation log: a pawn without a primary verb logs its melee row at its slot and reads back equal") {
  // The killbox raid's raiders under the policy, among them a longsword
  // raider: its verb row 0 (the primary verb) is absent and row 1 (melee)
  // present, which the log keeps as rows 2 with row 0 absent.
  Env env(world_test::vanilla_pack(), config_for(library_spec("raid_killbox_8v5"), {"vanilla", "policy"}));
  env.set_recording(false, true);
  const ObservationSchema& v2 = env.schema();
  std::vector<std::vector<std::uint8_t>> token_masks;
  std::vector<std::vector<float>> features;
  SeededRand rand(3);
  const Policy policy = [&](Env& e, const DecisionRequest& d, SlotBuffers& buffers) {
    const auto begin = buffers.token_mask.begin() + static_cast<std::ptrdiff_t>(d.slot) * v2.token_mask_size;
    token_masks.emplace_back(begin, begin + v2.token_mask_size);
    const auto first = buffers.features.begin() + static_cast<std::ptrdiff_t>(d.slot) * v2.feature_size;
    features.emplace_back(first, first + v2.feature_size);
    return sample_legal_action(rand, buffers.mask(e, d.slot), v2);
  };
  run_episode(env, 3, policy, 300);
  REQUIRE(env.observation_log() != nullptr);
  const ObservationLog& log = *env.observation_log();
  // The decisions the step limit left unanswered are recorded too.
  REQUIRE(log.records.size() >= token_masks.size());
  const ObservationLog read = read_observation_log(write_observation_log(log), v2);
  CHECK(read == log);
  const TokenFamily& verb = v2.family("verb");
  Buffers buffers(v2);
  int melee_only = 0;
  for (std::size_t i = 0; i < token_masks.size(); ++i) {
    fill_observation(v2, read.records[i], buffers.view());
    CHECK(buffers.token_mask == token_masks[i]);
    CHECK(buffers.features == features[i]);
    const bool primary = token_masks[i][static_cast<std::size_t>(verb.mask_offset + kVerbSlotPrimary)] != 0;
    const bool melee = token_masks[i][static_cast<std::size_t>(verb.mask_offset + kVerbSlotMelee)] != 0;
    if (!primary && melee) {
      ++melee_only;
      const ObservedFamily& rows = log.records[i].families[static_cast<std::size_t>(2)];
      CHECK_EQ(rows.name, "verb");
      CHECK_EQ(rows.rows, 2);
      CHECK(rows.absent == std::vector<int>{kVerbSlotPrimary});
    }
  }
  CHECK(melee_only > 0);
}
