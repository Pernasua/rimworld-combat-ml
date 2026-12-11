#include "rwsim/combat/combat.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "../../world/tests/world_fixture.hpp"

using namespace rwsim;

TEST_CASE("attack verb selection takes the primary weapon before melee") {
  world_test::Scene scene;
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  Thing& gun = scene.make("Gun_Revolver");
  pawn.equipment.push_back(&gun);
  Pawn& target = scene.make_pawn("Colonist", scene.pirates);

  const std::vector<VerbRef> verbs = combat::available_verbs(scene.world, pawn);
  const auto selected = combat::try_get_attack_verb(scene.world, pawn, &target);

  REQUIRE(selected.has_value());
  CHECK_EQ(selected->source, VerbSource::Equipment);
  CHECK_EQ(selected->owner, gun.id);
  CHECK(std::ranges::find(verbs, *selected) != verbs.end());
  CHECK(!combat::verb_is_melee(pawn, *selected));
}

TEST_CASE("unarmed melee verbs use the pawn's body tools and stats selection source") {
  world_test::Scene scene;
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  Pawn& target = scene.make_pawn("Colonist", scene.pirates);
  const std::vector<VerbRef> verbs = combat::available_verbs(scene.world, pawn);

  std::size_t melee_count = 0;
  for (VerbRef ref : verbs) {
    if (combat::verb_is_melee(pawn, ref)) ++melee_count;
  }
  CHECK(melee_count > 0);

  const auto selected = combat::try_get_attack_verb(scene.world, pawn, &target);
  REQUIRE(selected.has_value());
  CHECK(combat::verb_is_melee(pawn, *selected));

  combat::CombatMeleeVerbSource source(scene.world);
  const std::vector<stats::MeleeVerbEntry> stat_entries = source.available_melee_verbs(pawn);
  CHECK_EQ(stat_entries.size(), melee_count);
  float total_weight = 0.0f;
  for (const stats::MeleeVerbEntry& entry : stat_entries) total_weight += entry.selection_weight;
  // Human's two fists are in the Best category and contribute 0.75 total;
  // the head and teeth tools are below 0.25 of the best and get zero, per
  // Verse.VerbUtility.GetSelectionCategory and FinalSelectionWeight.
  CHECK_NEAR(total_weight, 0.75f, 1e-6f);
}

TEST_CASE("ranged verb info and shot legality raise minimum range against a standing hostile") {
  world_test::Scene scene;
  Pawn& shooter = scene.spawn_pawn("Colonist", scene.colony, {5, 5});
  Pawn& target = scene.spawn_pawn("Colonist", scene.pirates, {6, 5});
  Thing& gun = scene.make("Gun_Revolver");
  shooter.equipment.push_back(&gun);
  const std::vector<VerbRef> verbs = combat::available_verbs(scene.world, shooter);
  const auto selected = combat::try_get_attack_verb(scene.world, shooter, &target);
  REQUIRE(selected.has_value());
  REQUIRE(std::ranges::find(verbs, *selected) != verbs.end());

  const auto standing = combat::verb_info(scene.world, shooter, *selected, LocalTarget(&target));
  REQUIRE(standing.has_value());
  CHECK_NEAR(standing->effective_min_range, 1.421f, 1e-6f);
  CHECK(!combat::can_hit_target_from(scene.world, shooter, *selected, shooter.position, LocalTarget(&target)));

  target.health.state = PawnHealthState::Down;
  const auto downed = combat::verb_info(scene.world, shooter, *selected, LocalTarget(&target));
  REQUIRE(downed.has_value());
  CHECK_NEAR(downed->effective_min_range, 0.0f, 1e-6f);
  CHECK(combat::can_hit_target_from(scene.world, shooter, *selected, shooter.position, LocalTarget(&target)));
}

TEST_CASE("a verb ref resolves to its own source's verb and to none for another owner, hediff or index") {
  world_test::Scene scene;
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  Thing& knife = scene.make("MeleeWeapon_Knife", "Steel");
  pawn.equipment.push_back(&knife);
  // A power claw on a hand: its HediffComp_VerbGiver gives the claw tool.
  const BodyPartRecord* hand = nullptr;
  for (const BodyPartRecord* part : health::body(pawn).all_parts) {
    if (part->def->def_name == "Hand") hand = part;
  }
  REQUIRE(hand != nullptr);
  pawn.health.hediffs.push_back(health::make_hediff(scene.world, pawn, scene.pack->get<HediffDef>("PowerClaw"), hand));
  const int claw_load_id = pawn.health.hediffs.back().load_id;

  // Every verb VerbTracker lists resolves to its source: the body's tools
  // with no equipment, the knife's tools with the knife, the claw's tool
  // with no equipment.
  const std::vector<VerbRef> verbs = combat::available_verbs(scene.world, pawn);
  int native = 0;
  int equipment = 0;
  int hediff = 0;
  for (const VerbRef ref : verbs) {
    const std::optional<combat::VerbInfo> info = combat::verb_info(scene.world, pawn, ref, LocalTarget::invalid());
    REQUIRE(info.has_value());
    CHECK(info->tool != nullptr);
    if (ref.source == VerbSource::Native) {
      ++native;
      CHECK_EQ(ref.owner, pawn.id);
      CHECK(info->equipment_source == nullptr);
    } else if (ref.source == VerbSource::Equipment) {
      ++equipment;
      CHECK_EQ(ref.owner, knife.id);
      CHECK(info->equipment_source == &knife);
    } else if (ref.source == VerbSource::Hediff) {
      ++hediff;
      CHECK_EQ(ref.hediff_load_id, claw_load_id);
      CHECK(info->equipment_source == nullptr);
      CHECK_EQ(info->tool->label, "claw");
    }
  }
  CHECK(native > 0);
  CHECK(equipment > 0);
  CHECK_EQ(hediff, 1);

  // A ref past its source's verbs, of another owner, of another hediff or of
  // the terrain resolves to none.
  const auto resolves = [&](VerbRef ref) {
    return combat::verb_info(scene.world, pawn, ref, LocalTarget::invalid()).has_value();
  };
  CHECK(!resolves(VerbRef{knife.id, VerbSource::Equipment, 50, -1}));
  CHECK(!resolves(VerbRef{pawn.id, VerbSource::Equipment, 0, -1}));
  CHECK(!resolves(VerbRef{knife.id, VerbSource::Native, 0, -1}));
  CHECK(!resolves(VerbRef{pawn.id, VerbSource::Native, 0, claw_load_id}));
  CHECK(!resolves(VerbRef{pawn.id, VerbSource::Hediff, 0, claw_load_id + 1}));
  CHECK(!resolves(VerbRef{pawn.id, VerbSource::Hediff, 1, claw_load_id}));
  CHECK(!resolves(VerbRef{pawn.id, VerbSource::Terrain, 0, -1}));
  CHECK(resolves(VerbRef{pawn.id, VerbSource::Hediff, 0, claw_load_id}));
}
