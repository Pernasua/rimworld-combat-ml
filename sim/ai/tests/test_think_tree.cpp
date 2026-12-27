// Think tree machinery: building from specs, the registry, structural and
// conditional nodes, ThinkNode_SubtreesByTag inserts and ThinkNode_Duty.

#include <array>
#include <stdexcept>
#include <string>
#include <vector>

#include "ai_fixture.hpp"
#include "rwsim/ai/rng_purposes.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

// A job giver defined outside the ai area, as the env's external control
// insert defines its own: a Wait with a recognisable expiry, or nothing.
class TestGiver final : public ThinkNode_JobGiver {
 public:
  explicit TestGiver(int expiry) : expiry_(expiry) {}
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn&) const override {
    if (expiry_ <= 0) return std::nullopt;
    return make_job(ctx, world.pack().get<JobDef>("Wait"), expiry_);
  }

 private:
  int expiry_;
};

ThinkTreeInsert insert(std::string tag, float priority, int expiry) {
  return ThinkTreeInsert{std::move(tag), priority, std::make_shared<TestGiver>(expiry)};
}

ThinkResult issue(Scene& scene, const ThinkNode& root, Pawn& pawn) {
  return root.try_issue_job_package(scene.world, scene.ctx, pawn, JobIssueParams{});
}

}  // namespace

TEST_CASE("a tagged conditional tree issues its job with the tag, and invert flips the condition") {
  Scene scene;
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(8, 5));
  const auto root = ai_test::node(*scene.pack, R"({"@Class": "ThinkNode_Priority", "subNodes": [
    {"@Class": "ThinkNode_ConditionalColonist", "invert": "true", "subNodes": [
      {"@Class": "ThinkNode_Tagger", "tagToGive": "Escaping", "subNodes": [{"@Class": "JobGiver_Idle", "ticks": "7"}]}]},
    {"@Class": "ThinkNode_Tagger", "tagToGive": "Idle", "subNodes": [{"@Class": "JobGiver_IdleError"}]}]})");
  const ThinkResult for_pirate = issue(scene, *root, pirate);
  REQUIRE(for_pirate.is_valid());
  CHECK_EQ(for_pirate.job->expiry_interval, 7);
  CHECK(for_pirate.tag == JobTag::Escaping);
  CHECK_EQ(for_pirate.source_node->class_name, std::string("JobGiver_Idle"));
  CHECK_EQ(for_pirate.source_node->parent->class_name, std::string("ThinkNode_Tagger"));
  const ThinkResult for_colonist = issue(scene, *root, colonist);
  REQUIRE(for_colonist.is_valid());
  CHECK_EQ(for_colonist.job->expiry_interval, 100);
  CHECK(for_colonist.tag == JobTag::Idle);
}

TEST_CASE("the registry rejects an unknown class and an unknown field") {
  Scene scene;
  CHECK_THROWS_AS(ai_test::node(*scene.pack, R"({"@Class": "JobGiver_NoSuchGiver"})"), std::invalid_argument);
  CHECK_THROWS_AS(ai_test::node(*scene.pack, R"({"@Class": "JobGiver_Idle", "tick": "5"})"), std::invalid_argument);
  CHECK(think_node_class_registered("ThinkNode_SubtreesByTag"));
  CHECK(think_node_class_registered("JobGiver_GetFood"));
  CHECK(think_node_class_registered("JobGiver_AIFightEnemies"));
  CHECK(!think_node_class_registered("JobGiver_NoSuchGiver"));
}

TEST_CASE("an unmodeled class keeps its name, issues no job and has no priority in a sorter") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  const auto root = ai_test::node(*scene.pack, R"({"@Class": "ThinkNode_PrioritySorter", "subNodes": [
    {"@Class": "JobGiver_GetFood", "minCategory": "UrgentlyHungry"},
    {"@Class": "ThinkNode_Tagger", "priority": "2", "subNodes": [{"@Class": "JobGiver_Idle", "ticks": "9"}]}]})");
  CHECK_EQ(root->sub_nodes.front()->class_name, std::string("JobGiver_GetFood"));
  const ThinkResult result = issue(scene, *root, pawn);
  REQUIRE(result.is_valid());
  CHECK_EQ(result.job->expiry_interval, 9);
}

TEST_CASE("SubtreesByTag runs the inserted trees by insertPriority, ties in insertion order") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  const std::string spec = R"({"@Class": "ThinkNode_SubtreesByTag", "insertTag": "Humanlike_PostMentalState"})";
  {
    const std::array inserts{insert("Humanlike_PostMentalState", 1.0f, 10),
                             insert("Humanlike_PostMentalState", 5.0f, 20),
                             insert("Humanlike_PostMentalState", 5.0f, 30), insert("Other_Tag", 9.0f, 40)};
    const auto root = make_think_node(*scene.pack, think_node_spec_from_json(spec), inserts);
    const ThinkResult result = issue(scene, *root, pawn);
    REQUIRE(result.is_valid());
    CHECK_EQ(result.job->expiry_interval, 20);
  }
  {
    // A tree that issues nothing passes to the next.
    const std::array inserts{insert("Humanlike_PostMentalState", 1.0f, 10),
                             insert("Humanlike_PostMentalState", 5.0f, 0),
                             insert("Humanlike_PostMentalState", 5.0f, 30)};
    const auto root = make_think_node(*scene.pack, think_node_spec_from_json(spec), inserts);
    const ThinkResult result = issue(scene, *root, pawn);
    REQUIRE(result.is_valid());
    CHECK_EQ(result.job->expiry_interval, 30);
  }
}

TEST_CASE("ThinkNode_Duty runs the node of the pawn's duty and marks the job with the lord") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.pirates, Cell(5, 5));
  const std::array<Pawn*, 1> members{&pawn};
  const LordId lord =
      make_lord(scene.world, scene.ctx, *scene.pirates, std::make_unique<LordJob_DefendPoint>(Cell(5, 5)), members);
  pawn.ai.mind.duty->def = &scene.pack->get<DutyDef>("Idle");
  pawn.ai.mind.duty->tag = "watch";
  const std::array duties{&scene.pack->get<DutyDef>("Idle")};
  const auto root = make_think_node(*scene.pack, think_node_spec_from_json(R"({"@Class": "ThinkNode_ConditionalHasLordDuty",
      "subNodes": [{"@Class": "ThinkNode_Duty"}]})"), {}, duties);
  const ThinkResult result = issue(scene, *root, pawn);
  REQUIRE(result.is_valid());
  // The Idle duty's node is JobGiver_Idle with its default 50 ticks.
  CHECK_EQ(result.job->expiry_interval, 50);
  CHECK_EQ(result.job->lord, lord);
  CHECK_EQ(result.job->duty_tag, std::string("watch"));
  // A duty the tree did not resolve is a defect.
  pawn.ai.mind.duty->def = &scene.pack->get<DutyDef>("AssaultColony");
  CHECK_THROWS_AS(issue(scene, *root, pawn), std::logic_error);
}

TEST_CASE("the vanilla humanlike trees build with the unmodeled classes pinned") {
  Scene scene;
  // Every class reached from Humanlike, HumanlikeConstant and the modelled
  // duties is registered; the unmodeled ones (needs, work, joy, social life,
  // prisoners, caravans, the other mental states and the combat
  // givers whose state the sim never has) are pinned so a change shows.
  ThinkTreeBuildOptions options;
  options.trees = {"Humanlike", "HumanlikeConstant"};
  const ThinkTrees trees = build_think_trees(*scene.pack, {}, options);
  const std::vector<std::string> unmodeled{
      "JobGiver_AIFollowEscortee", "JobGiver_AISapper", "JobGiver_AIWaitAmbush", "JobGiver_Autofeed",
      "JobGiver_Berserk_Warcall",
      "JobGiver_BingeDrug",
      "JobGiver_BingeFood", "JobGiver_BoardOrLeaveGravship", "JobGiver_BringBabyToSafety",
      "JobGiver_CubeSculpting", "JobGiver_DoLovin", "JobGiver_DropRandomGearOrApparel",
      "JobGiver_DropUnusedInventory", "JobGiver_DyeHair", "JobGiver_ExitMapNearDutyTarget",
      "JobGiver_FireStartingSpree", "JobGiver_FleeAllPawns", "JobGiver_FleeFire",
      "JobGiver_FollowRoper", "JobGiver_GetAgeReversal", "JobGiver_GetDeathrest", "JobGiver_GetFood",
      "JobGiver_GetHemogen", "JobGiver_GetJoy", "JobGiver_GetJoyInBed", "JobGiver_GetNeuralSupercharge",
      "JobGiver_GetRest", "JobGiver_GotoTravelDestination", "JobGiver_HaulCorpseToPublicPlace", "JobGiver_IdleJoy",
      "JobGiver_InducePrisonerToEscape", "JobGiver_InduceSlaveToRebel", "JobGiver_InsultingSpree",
      "JobGiver_KeepLyingDown", "JobGiver_Learn", "JobGiver_Meditate",
      "JobGiver_MeditateInBed", "JobGiver_MoveDrugsToInventory", "JobGiver_MurderousRage",
      "JobGiver_OptimizeApparel", "JobGiver_PackFood", "JobGiver_PatientGoToBed",
      "JobGiver_PlayWithGoldenCube",
      "JobGiver_PrisonerEscape", "JobGiver_PrisonerGetDressed", "JobGiver_PrisonerWaitInsteadOfEscaping",
      "JobGiver_ReachOutside", "JobGiver_ReleaseEntity", "JobGiver_Reload", "JobGiver_SatifyChemicalDependency",
      "JobGiver_SatisfyChemicalNeed", "JobGiver_SeekAllowedArea", "JobGiver_SeekSafeTemperature",
      "JobGiver_SelfTend", "JobGiver_SlaughterEntity", "JobGiver_SlaughterRandomAnimal", "JobGiver_SocialFighting",
      "JobGiver_TakeDrugsForDrugPolicy", "JobGiver_TakeForInventoryStock", "JobGiver_Tantrum",
      "JobGiver_UnloadYourInventory", "JobGiver_UseStylingStationAutomatic", "JobGiver_WanderColony",
      "JobGiver_WanderCurrentRoom", "JobGiver_WanderMapEdge", "JobGiver_WanderNearRoamingExit",
      "JobGiver_WanderOwnRoom", "JobGiver_WanderRoped", "JobGiver_Work", "ThinkNode_ChancePerHour_Constant",
      "ThinkNode_ChancePerHour_Lovin", "ThinkNode_ConditionalAnyAutoJoinableCaravan",
      "ThinkNode_ConditionalAnyColonistTryingToExitMap", "ThinkNode_ConditionalExhausted",
      "ThinkNode_ConditionalMustKeepLyingDown", "ThinkNode_ConditionalNPCCanSelfTendNow", "ThinkNode_ConditionalNeedPercentageAbove",
      "ThinkNode_ConditionalRoped", "ThinkNode_ConditionalShouldFollowMaster", "ThinkNode_ConditionalStarving",
      "ThinkNode_ConditionalWantsLookChange", "ThinkNode_Priority_GetJoy", "ThinkNode_Priority_Learn",
      "ThinkNode_TraitBehaviors"};
  CHECK(trees.unmodeled_classes() == unmodeled);
  CHECK(trees.find_root(scene.pack->get<ThinkTreeDef>("Humanlike")) != nullptr);
  CHECK(trees.find_root(scene.pack->get<ThinkTreeDef>("HumanlikeConstant")) != nullptr);
}

TEST_CASE("ThinkNode_ConditionalRandom and ThinkNode_PrioritySorter draw from the pawn's stream") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  const auto root = ai_test::node(*scene.pack, R"({"@Class": "ThinkNode_ConditionalRandom", "chance": "0.5",
    "subNodes": [{"@Class": "JobGiver_Idle"}]})");
  // Rand.Value < chance on the pawn's stream for the tick; the same tick and
  // seed give the same answer, and the stream continues within a tick.
  scene.world.set_tick(40);
  Rand expected = scene.world.rand(rng_purpose::kAiPawn, pawn.id, 0);
  const bool first = expected.value() < 0.5f;
  const bool second = expected.value() < 0.5f;
  CHECK_EQ(issue(scene, *root, pawn).is_valid(), first);
  CHECK_EQ(issue(scene, *root, pawn).is_valid(), second);
}

TEST_CASE("unlinked dryads leave by the map edge and a fleshmass nucleus stays put") {
  Scene scene;
  const auto trees = build_think_trees(*scene.pack, {});
  const auto spawn_kind = [&](std::string_view name) -> Pawn& {
    const auto& kind = scene.pack->get<PawnKindDef>(name);
    Pawn& pawn = *as_pawn(make_thing(scene.world, kind.race));
    pawn.kind_def = &kind;
    spawn(scene.world, pawn, Cell(10, 10));
    return pawn;
  };
  const auto* dryad = trees.find_root(scene.pack->get<ThinkTreeDef>("Dryad"));
  REQUIRE(dryad != nullptr);
  const auto leave = issue(scene, *dryad, spawn_kind("Dryad_Clawer"));
  REQUIRE(leave.is_valid());
  CHECK(leave.job->exit_map_on_arrival);
  CHECK_EQ(leave.job->locomotion_urgency, LocomotionUrgency::Walk);

  const auto* nucleus = trees.find_root(scene.pack->get<ThinkTreeDef>("FleshmassNucleus"));
  REQUIRE(nucleus != nullptr);
  const auto wait = issue(scene, *nucleus, spawn_kind("FleshmassNucleus"));
  REQUIRE(wait.is_valid());
  CHECK_EQ(wait.job->def->def_name, "Wait");
}

TEST_CASE("an airborne wanderer skips the wait between moves") {
  Scene scene;
  const auto& kind = scene.pack->get<PawnKindDef>("Drone_Wasp");
  Pawn& wasp = *as_pawn(make_thing(scene.world, kind.race));
  wasp.kind_def = &kind;
  spawn(scene.world, wasp, Cell(10, 10));
  const auto root = ai_test::node(*scene.pack, R"({"@Class":"JobGiver_WanderAnywhere"})");
  wasp.ai.mind.next_move_order_is_wait = true;
  const auto grounded = issue(scene, *root, wasp);
  REQUIRE(grounded.is_valid());
  CHECK_EQ(grounded.job->def->def_name, "Wait_Wander");

  wasp.flight.start();
  wasp.ai.mind.next_move_order_is_wait = true;
  const auto flying = issue(scene, *root, wasp);
  REQUIRE(flying.is_valid());
  CHECK_EQ(flying.job->def->def_name, "GotoWander");
}

TEST_CASE("Animal and AnimalConstant think trees build and JobGiver_Manhunter attacks reachable colonists") {
  Scene scene;
  const ThinkTrees trees = build_think_trees(*scene.pack, {});
  const ThinkNode* animal_root = trees.find_root(scene.pack->get<ThinkTreeDef>("Animal"));
  REQUIRE(animal_root != nullptr);
  CHECK(trees.find_root(scene.pack->get<ThinkTreeDef>("AnimalConstant")) != nullptr);

  Pawn& colonist = scene.spawn_human(scene.colony, Cell(10, 5));
  const PawnKindDef& warg_kind = scene.pack->get<PawnKindDef>("Warg");
  Pawn& warg = *as_pawn(make_thing(scene.world, warg_kind.race));
  warg.kind_def = &warg_kind;
  warg.faction = kNoFaction;
  warg.age_biological_ticks = static_cast<std::int64_t>(4.0 * ticks::kPerYear);
  spawn(scene.world, warg, Cell(5, 5));
  REQUIRE(try_start_mental_state(scene.world, scene.ctx, warg, scene.pack->get<MentalStateDef>("ManhunterPermanent"),
                                 MentalStateStart{.forced = true, .force_wake = true}));
  const ThinkResult result = issue(scene, *animal_root, warg);
  REQUIRE(result.is_valid());
  CHECK_EQ(result.job->def->def_name, std::string("AttackMelee"));
  CHECK(result.job->target_a.thing == &colonist);
  CHECK(!result.job->can_bash_doors);
  CHECK(result.job->attack_door_if_target_lost);
}

TEST_CASE("JobGiver_Manhunter waits outside closed doors and exits map after exit_map_after_tick") {
  Scene scene(IntVec2{30, 20});
  const ThinkTrees trees = build_think_trees(*scene.pack, {});
  const ThinkNode* animal_root = trees.find_root(scene.pack->get<ThinkTreeDef>("Animal"));
  REQUIRE(animal_root != nullptr);

  // Build an enclosed 5x5 colony shelter around (20, 10) with a closed steel door at (18, 10).
  const ThingDef& wall_def = scene.pack->get<ThingDef>("Wall");
  const ThingDef& granite = scene.pack->get<ThingDef>("BlocksGranite");
  const ThingDef& door_def = scene.pack->get<ThingDef>("Door");
  const ThingDef& steel = scene.pack->get<ThingDef>("Steel");
  for (int x = 18; x <= 22; ++x) {
    for (int z = 8; z <= 12; ++z) {
      if (x > 18 && x < 22 && z > 8 && z < 12) continue;
      if (x == 18 && z == 10) {
        Thing& door = make_thing(scene.world, &door_def, &steel);
        door.faction = scene.colony->id;
        spawn(scene.world, door, Cell(x, z));
      } else {
        Thing& wall = make_thing(scene.world, &wall_def, &granite);
        wall.faction = scene.colony->id;
        spawn(scene.world, wall, Cell(x, z));
      }
    }
  }

  scene.spawn_human(scene.colony, Cell(20, 10));
  const PawnKindDef& warg_kind = scene.pack->get<PawnKindDef>("Warg");
  Pawn& warg = *as_pawn(make_thing(scene.world, warg_kind.race));
  warg.kind_def = &warg_kind;
  warg.faction = kNoFaction;
  warg.age_biological_ticks = static_cast<std::int64_t>(4.0 * ticks::kPerYear);
  spawn(scene.world, warg, Cell(10, 10));
  REQUIRE(try_start_mental_state(scene.world, scene.ctx, warg, scene.pack->get<MentalStateDef>("ManhunterPermanent"),
                                 MentalStateStart{.forced = true, .force_wake = true}));
  warg.ai.mind.exit_map_after_tick = scene.world.tick() + 200;

  // Before exit timeout: colonist is behind a closed door, so warg wanders/waits outside instead of bashing.
  const ThinkResult blocked = issue(scene, *animal_root, warg);
  REQUIRE(blocked.is_valid());
  CHECK(blocked.job->def->def_name == "Goto" || blocked.job->def->def_name == "Wait");
  CHECK(!blocked.job->can_bash_doors);

  // After exit timeout: ThinkNode_ConditionalExitTimedOut preempts Manhunter and exits the map.
  scene.world.set_tick(warg.ai.mind.exit_map_after_tick + 1);
  const ThinkResult leaving = issue(scene, *animal_root, warg);
  REQUIRE(leaving.is_valid());
  CHECK_EQ(leaving.job->def->def_name, std::string("Goto"));
  CHECK(leaving.job->exit_map_on_arrival);
}
