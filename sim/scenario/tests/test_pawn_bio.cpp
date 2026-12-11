// PawnBioAndNameGenerator's shuffled backstories and
// BackstoryCategoryFilter.Matches on the vanilla pack.

#include <cmath>
#include <string>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/pawn_bio.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/pawn.hpp"
#include "scenario_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

bool has_category(const BackstoryDef& backstory, const std::string& category) {
  for (const std::string& c : backstory.spawn_categories) {
    if (c == category) return true;
  }
  return false;
}

}  // namespace

TEST_CASE("category filters read excludes, slot lists and required categories") {
  Scene scene;
  const BackstoryDef& child = scene.pack->get<BackstoryDef>("MedievalSlave49");
  REQUIRE(child.slot == BackstorySlot::Childhood);
  BackstoryCategoryFilter filter;
  // No list at all matches any backstory that needs no category.
  CHECK_EQ(filter_matches(filter, child), !child.requires_spawn_category);
  filter.categories = child.spawn_categories;
  CHECK(filter_matches(filter, child));
  filter.exclude = {child.spawn_categories.front()};
  CHECK(!filter_matches(filter, child));
  filter.exclude.clear();
  // An adulthood exclude list leaves a childhood alone; a childhood list that
  // misses its categories rejects it.
  filter.exclude_adulthood = {child.spawn_categories.front()};
  CHECK(filter_matches(filter, child));
  filter.categories_childhood = {"NoSuchCategory"};
  CHECK(!filter_matches(filter, child));
}

TEST_CASE("pirates take backstories from the pirate faction's category, weighted by disabled work") {
  Scene scene;
  PawnGenerationRequest request = scene.request("Pirate", scene.pirates);
  // The Pirate kind has no filters, so the faction's single filter (category
  // Pirate) is picked without a draw. The pack's shuffleable Pirate
  // childhoods are 20: 12 disable no work (weight 1), the other 8 weigh 0.8,
  // 0.8, 0.7, 0.5, 0.4, 0.56, 0.4 and 0.4 (SelectionWeightFactorFromWorkTags
  // Disabled). TakeRandom(20) picks 20 with replacement and the reservoir
  // takes one of those in proportion to weight, so a childhood disables
  // nothing with probability E[n_1 / sum of the picked weights] over the
  // multinomial of picks: 0.71994 by summing the 53130 compositions (the
  // plain weight share is 0.7246, the unweighted one 0.6).
  constexpr int kPawns = 2000;
  int plain = 0;
  for (int i = 0; i < kPawns; ++i) {
    Pawn& pawn = scene.make_pawn("Pirate", scene.pirates, 30.0f);
    Rand rand = scene.pawn_rand(i);
    give_appropriate_bio(rand, scene.world, pawn, scene.pirates->def, request);
    REQUIRE(pawn.childhood != nullptr);
    REQUIRE(pawn.adulthood != nullptr);
    REQUIRE(pawn.childhood->shuffleable);
    REQUIRE(has_category(*pawn.childhood, "Pirate"));
    REQUIRE(has_category(*pawn.adulthood, "Pirate"));
    REQUIRE(!overlaps_with_on_any_work_type(*scene.pack, pawn.adulthood->required_work_tags,
                                            pawn.childhood->work_disables));
    if (pawn.childhood->work_disables == WorkTags::None) ++plain;
  }
  CHECK_NEAR(static_cast<double>(plain) / kPawns, 0.7199, 4 * std::sqrt(0.72 * 0.28 / kPawns));
}

TEST_CASE("young pawns get no adulthood and children take the child categories") {
  Scene scene;
  PawnGenerationRequest request = scene.request("Pirate", scene.pirates);
  Pawn& teen = scene.make_pawn("Pirate", scene.pirates, 19.5f);
  Rand rand = scene.pawn_rand(0);
  give_appropriate_bio(rand, scene.world, teen, scene.pirates->def, request);
  CHECK(teen.childhood != nullptr);
  CHECK(teen.adulthood == nullptr);
  // An 8-year-old is a HumanlikeChild (Child stage): ChildCategoryGroup, or
  // ChildTribal for the PlayerTribe faction def. A baby takes Newborn.
  Pawn& child = scene.make_pawn("Pirate", scene.pirates, 8.0f);
  give_appropriate_bio(rand, scene.world, child, scene.pirates->def, request);
  REQUIRE(child.childhood != nullptr);
  CHECK(has_category(*child.childhood, "Child"));
  Pawn& tribal = scene.make_pawn("Pirate", scene.pirates, 8.0f);
  give_appropriate_bio(rand, scene.world, tribal, &scene.pack->get<FactionDef>("PlayerTribe"), request);
  REQUIRE(tribal.childhood != nullptr);
  CHECK(has_category(*tribal.childhood, "ChildTribal"));
  Pawn& baby = scene.make_pawn("Pirate", scene.pirates, 1.0f);
  give_appropriate_bio(rand, scene.world, baby, scene.pirates->def, request);
  REQUIRE(baby.childhood != nullptr);
  CHECK(has_category(*baby.childhood, "Newborn"));
  // ForceNoBackstory leaves both slots empty.
  request.force_no_backstory = true;
  Pawn& none = scene.make_pawn("Pirate", scene.pirates, 30.0f);
  give_appropriate_bio(rand, scene.world, none, scene.pirates->def, request);
  CHECK(none.childhood == nullptr);
  CHECK(none.adulthood == nullptr);
}

TEST_CASE("a factionless pawn's bio comes from a random humanlike non-player faction") {
  Scene scene;
  PawnGenerationRequest request = scene.request("Pirate", nullptr);
  // The colony is the player's; Pirates is the only other faction, so it is
  // the provisional pick and nothing is drawn.
  Rand rand = scene.pawn_rand(0);
  CHECK(bio_faction_def(rand, scene.world, request) == scene.pirates->def);
  CHECK_EQ(rand.draws(), 0u);
  // With a second eligible faction the reservoir draws Range(0, 2) once and
  // takes the second when it reaches 1, half of the time.
  scene.world.make_faction(&scene.pack->get<FactionDef>("OutlanderCivil"), "Outlanders");
  int outlanders = 0;
  for (int i = 0; i < 400; ++i) {
    Rand r = scene.pawn_rand(i);
    if (bio_faction_def(r, scene.world, request)->def_name == "OutlanderCivil") ++outlanders;
  }
  CHECK_NEAR(outlanders / 400.0, 0.5, 4 * 0.025);
  // A temporary faction is skipped; with none eligible, the Ancients def.
  Scene empty;
  empty.pirates->temporary = true;
  Rand r = empty.pawn_rand(0);
  CHECK_EQ(bio_faction_def(r, empty.world, request)->def_name, std::string("Ancients"));
}
