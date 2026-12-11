// The trait steps against the decompiled PawnGenerator. Draw-sequence parity
// with the game's whole PawnGenerator is not a goal (it draws cosmetic and
// naming values the sim skips); within each step the draws follow the game's
// order, so the distributions match, and these cases predict single draws by
// reading the stream ahead on a copy.

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <set>
#include <string_view>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/scenario/pawn_traits.hpp"
#include "rwsim/scenario/pawn_traits_and_genes.hpp"
#include "scenario_fixture.hpp"

namespace rwsim::scenario_test {
namespace {

using scenario::BreakThresholdMemo;
using scenario::GenesInOrder;
using scenario::NewTrait;
using scenario::PawnGenerationRequest;
using scenario::TraitsAndGenes;

struct TraitScene : Scene {
  explicit TraitScene(std::string_view kind_name = "Colonist", float years = 30.0f)
      : pawn(make_pawn(kind_name, colony, years)), story(order, pawn) {}

  const TraitDef& trait(std::string_view name) const { return pack->get<TraitDef>(name); }

  // A request for the pawn that prohibits every TraitDef but the allowed ones.
  PawnGenerationRequest request_allowing(std::initializer_list<std::string_view> allowed) const {
    PawnGenerationRequest r = request(pawn.kind_def->def_name, colony);
    for (const TraitDef& def : pack->defs<TraitDef>()) {
      if (std::ranges::find(allowed, def.def_name) == allowed.end()) r.prohibited_traits.push_back(&def);
    }
    return r;
  }

  // The degrees generate_traits_for(count 1) returns over the first n streams,
  // every pick being a trait of the def.
  std::set<int> degrees_over_streams(const PawnGenerationRequest& r, const TraitDef& def, const BreakThresholdMemo& memo,
                                     int streams = 64) {
    std::set<int> degrees;
    for (ThingId n = 0; n < streams; ++n) {
      Rand rand = pawn_rand(n);
      BreakThresholdMemo held = memo;
      const std::vector<NewTrait> traits = scenario::generate_traits_for(rand, world, story, 1, &r, false, held);
      REQUIRE(traits.size() == 1);
      CHECK(traits[0].def == &def);
      degrees.insert(traits[0].degree);
    }
    return degrees;
  }

  Pawn& pawn;
  GenesInOrder order{*pack};
  TraitsAndGenes story;
};

int count_of(const Pawn& pawn, const TraitDef& def) {
  return static_cast<int>(std::ranges::count_if(pawn.traits, [&](const TraitRecord& t) { return t.def == &def; }));
}

TEST_CASE("RandomTraitDegree draws only for a trait with several degrees") {
  TraitScene scene;
  Rand rand = scene.pawn_rand(1);
  // Tough has one degree data: its degree, without a draw.
  CHECK_EQ(scenario::random_trait_degree(rand, scene.trait("Tough")), 0);
  CHECK_EQ(rand.draws(), 0u);
  // Nerves lists degrees 2, 1, -1, -2 at commonality 1: RandomElementByWeight
  // picks the first whose running sum reaches Value * 4.
  constexpr std::array<int, 4> kNerves{2, 1, -1, -2};
  for (ThingId n = 0; n < 32; ++n) {
    Rand stream = scene.pawn_rand(n);
    Rand probe = stream;
    const float threshold = probe.value() * 4.0f;
    int index = 0;
    while (static_cast<float>(index + 1) < threshold) ++index;
    CHECK_EQ(scenario::random_trait_degree(stream, scene.trait("Nerves")), kNerves[static_cast<std::size_t>(index)]);
  }
}

TEST_CASE("GenerateTraitsFor's mental break guard rejects nervous and volatile at a 0.49 threshold") {
  // MentalBreakThreshold has base 0.35 (Stats_Pawns_General.xml) and very
  // neurotic (Neurotic 2) offsets it by 0.14, so BreakThresholdMinor is 0.49.
  // Nerves offsets it by -0.18 (iron-willed, 2), -0.09 (steadfast, 1), 0.08
  // (nervous, -1) and 0.15 (volatile, -2) without factors: 0.31 and 0.40 pass,
  // 0.57 and 0.64 are above 0.5 and rejected, and the loop draws again.
  TraitScene scene;
  scene.story.gain_trait(scene.trait("Neurotic"), 2);
  const PawnGenerationRequest request = scene.request_allowing({"Nerves"});
  BreakThresholdMemo memo;
  Rand rand = scene.pawn_rand(500);
  REQUIRE(scenario::generate_traits_for(rand, scene.world, scene.story, 1, &request, false, memo).size() == 1);
  REQUIRE(memo.has_value());
  CHECK_NEAR(*memo, 0.49f, 1e-6f);
  CHECK(scene.degrees_over_streams(request, scene.trait("Nerves"), BreakThresholdMemo{}) == (std::set<int>{1, 2}));
}

TEST_CASE("BreakThresholdMinor keeps its first value for the rest of the pawn's generation") {
  // StatWorker.GetValue caches the cacheable MentalBreakThreshold for 5 ticks,
  // so a trait gained after the first read does not move the guard. Read at
  // 0.35 before very neurotic, volatile gives 0.35 + 0.15, exactly 0.5 in
  // float and so not above it, and every Nerves degree passes.
  TraitScene scene;
  const PawnGenerationRequest neurotic_only = scene.request_allowing({"Neurotic"});
  BreakThresholdMemo memo;
  Rand rand = scene.pawn_rand(500);
  REQUIRE(scenario::generate_traits_for(rand, scene.world, scene.story, 1, &neurotic_only, false, memo).size() == 1);
  REQUIRE(memo.has_value());
  CHECK_NEAR(*memo, 0.35f, 1e-6f);
  scene.story.gain_trait(scene.trait("Neurotic"), 2);
  CHECK(0.35f + 0.15f == 0.5f);
  const PawnGenerationRequest nerves_only = scene.request_allowing({"Nerves"});
  CHECK(scene.degrees_over_streams(nerves_only, scene.trait("Nerves"), memo) == (std::set<int>{-2, -1, 1, 2}));
}

TEST_CASE("GenerateTraitsFor applies the kind's degree-specific disallowed traits after the degree draw") {
  // Mechanitor's disallowedTraitsWithDegree (PawnKinds_Special.xml) names
  // PsychicSensitivity -1 and -2 (psychically dull and deaf): only the
  // sensitive degrees pass.
  TraitScene scene("Mechanitor");
  const PawnGenerationRequest request = scene.request_allowing({"PsychicSensitivity"});
  CHECK(scene.degrees_over_streams(request, scene.trait("PsychicSensitivity"), BreakThresholdMemo{}) ==
        (std::set<int>{1, 2}));
}

TEST_CASE("GenerateTraitsFor skips traits the pawn's disabled work rules out") {
  TraitScene scene;
  const PawnGenerationRequest request = scene.request_allowing({"Abrasive", "TorturedArtist", "Nerves"});
  // With no backstory both appear.
  std::set<const TraitDef*> seen;
  for (ThingId n = 0; n < 64; ++n) {
    Rand rand = scene.pawn_rand(n);
    BreakThresholdMemo memo;
    for (const NewTrait& t : scenario::generate_traits_for(rand, scene.world, scene.story, 1, &request, false, memo)) {
      seen.insert(t.def);
    }
  }
  CHECK(seen.contains(&scene.trait("Abrasive")));
  CHECK(seen.contains(&scene.trait("TorturedArtist")));
  // Abrasive requires the Social work tag, which Torturer37 (adulthood)
  // disables; TorturedArtist forces the Artistic passion, which Defector78
  // (adulthood) disables. Either way only Nerves is left.
  for (std::string_view adulthood : {"Torturer37", "Defector78"}) {
    scene.pawn.adulthood = &scene.pack->get<BackstoryDef>(adulthood);
    for (ThingId n = 0; n < 64; ++n) {
      Rand rand = scene.pawn_rand(n);
      BreakThresholdMemo memo;
      for (const NewTrait& t : scenario::generate_traits_for(rand, scene.world, scene.story, 1, &request, false, memo)) {
        CHECK(t.def != (adulthood == "Torturer37" ? &scene.trait("Abrasive") : &scene.trait("TorturedArtist")));
      }
    }
  }
}

TEST_CASE("GenerateTraits keeps the kind's disallowed traits and allowOnHostileSpawn") {
  // Wimp is the one TraitDef with allowOnHostileSpawn false and
  // Mercenary_Gunner disallows Brawler: a pirate gunner (hostile to the
  // player) never has either, a colonist sometimes has both.
  Scene scene;
  const GenesInOrder order(*scene.pack);
  const TraitDef& wimp = scene.pack->get<TraitDef>("Wimp");
  const TraitDef& brawler = scene.pack->get<TraitDef>("Brawler");
  for (const bool pirate : {false, true}) {
    int wimps = 0;
    int brawlers = 0;
    for (ThingId n = 0; n < 400; ++n) {
      const char* kind = pirate ? "Mercenary_Gunner" : "Colonist";
      const Faction* faction = pirate ? scene.pirates : scene.colony;
      Pawn& pawn = scene.make_pawn(kind, faction, 30.0f);
      TraitsAndGenes story(order, pawn);
      Rand rand = scene.pawn_rand(n);
      scenario::generate_traits(rand, scene.world, story, scene.request(kind, faction));
      wimps += count_of(pawn, wimp);
      brawlers += count_of(pawn, brawler);
    }
    if (pirate) {
      CHECK_EQ(wimps, 0);
      CHECK_EQ(brawlers, 0);
    } else {
      CHECK(wimps > 0);
      CHECK(brawlers > 0);
    }
  }
}

TEST_CASE("GenerateTraits gives one trait per growth moment passed, up to the drawn count") {
  // The first draw is TraitsCountRange.RandomInRange, RangeInclusive(1, 3),
  // capped at the three growth moment ages (7, 10, 13); growth moment traits
  // are never sexuality traits, which come only from 13.
  Scene scene;
  const GenesInOrder order(*scene.pack);
  const auto sexuality = [&](const TraitRecord& t) {
    return t.def->def_name == "Gay" || t.def->def_name == "Bisexual" || t.def->def_name == "Asexual";
  };
  struct Case {
    float years;
    int min_traits;
    int max_traits;
  };
  for (const Case c : {Case{30.0f, 0, -1}, Case{12.0f, 0, -1}, Case{9.0f, 0, -1}, Case{30.0f, 3, -1}, Case{30.0f, 0, 0}}) {
    std::set<int> counts;
    for (ThingId n = 0; n < 60; ++n) {
      Pawn& pawn = scene.make_pawn("Colonist", scene.colony, c.years);
      TraitsAndGenes story(order, pawn);
      PawnGenerationRequest request = scene.request("Colonist", scene.colony);
      request.minimum_age_traits = c.min_traits;
      request.maximum_age_traits = c.max_traits;
      Rand rand = scene.pawn_rand(n);
      Rand probe = rand;
      int wanted = std::max(probe.range_inclusive(1, 3), c.min_traits);
      if (c.max_traits >= 0) wanted = std::min(wanted, c.max_traits);
      const int moments = c.years >= 13.0f ? 3 : c.years >= 10.0f ? 2 : c.years >= 7.0f ? 1 : 0;
      scenario::generate_traits(rand, scene.world, story, request);
      const int random_traits = static_cast<int>(std::ranges::count_if(pawn.traits, std::not_fn(sexuality)));
      CHECK_EQ(random_traits, std::min(wanted, moments));
      if (c.years < 13.0f) CHECK_EQ(std::ranges::count_if(pawn.traits, sexuality), 0);
      counts.insert(random_traits);
    }
    if (c.years == 30.0f && c.min_traits == 0 && c.max_traits < 0) CHECK(counts == (std::set<int>{1, 2, 3}));
  }
}

TEST_CASE("GenerateTraits gains the forced traits first and none for a newborn") {
  Scene scene;
  const GenesInOrder order(*scene.pack);
  const auto trait = [&](std::string_view name) { return &scene.pack->get<TraitDef>(name); };
  {
    // LoneGenius forces TooSmart and Abrasive (no degree: 0).
    Pawn& pawn = scene.make_pawn("LoneGenius", scene.colony, 30.0f);
    TraitsAndGenes story(order, pawn);
    Rand rand = scene.pawn_rand(1);
    scenario::generate_traits(rand, scene.world, story, scene.request("LoneGenius", scene.colony));
    REQUIRE(pawn.traits.size() >= 2);
    CHECK(pawn.traits[0].def == trait("TooSmart"));
    CHECK(pawn.traits[1].def == trait("Abrasive"));
  }
  {
    // DealMaker forces Beauty 2; the request's forced Tough follows at 0;
    // Pyromaniac18 (childhood) then Torturer37 (adulthood) force Pyromaniac
    // and Psychopath unless the request prohibits them.
    for (const bool prohibit : {false, true}) {
      Pawn& pawn = scene.make_pawn("DealMaker", scene.colony, 30.0f);
      pawn.childhood = &scene.pack->get<BackstoryDef>("Pyromaniac18");
      pawn.adulthood = &scene.pack->get<BackstoryDef>("Torturer37");
      TraitsAndGenes story(order, pawn);
      PawnGenerationRequest request = scene.request("DealMaker", scene.colony);
      request.forced_traits = {trait("Tough")};
      if (prohibit) request.prohibited_traits = {trait("Pyromaniac")};
      request.maximum_age_traits = 0;
      Rand rand = scene.pawn_rand(2);
      scenario::generate_traits(rand, scene.world, story, request);
      std::vector<const TraitDef*> expected{trait("Beauty"), trait("Tough")};
      if (!prohibit) expected.push_back(trait("Pyromaniac"));
      expected.push_back(trait("Psychopath"));
      REQUIRE(pawn.traits.size() >= expected.size());
      for (std::size_t i = 0; i < expected.size(); ++i) CHECK(pawn.traits[i].def == expected[i]);
      CHECK_EQ(pawn.traits[0].degree, 2);
    }
  }
  {
    Pawn& pawn = scene.make_pawn("LoneGenius", scene.colony, 0.0f);
    TraitsAndGenes story(order, pawn);
    PawnGenerationRequest request = scene.request("LoneGenius", scene.colony);
    request.allowed_developmental_stages = DevelopmentalStage::Newborn;
    Rand rand = scene.pawn_rand(3);
    scenario::generate_traits(rand, scene.world, story, request);
    CHECK(pawn.traits.empty());
    CHECK_EQ(rand.draws(), 0u);
  }
}

TEST_CASE("TryGenerateSexualityTraitFor weighs no trait against Gay, Bisexual and Asexual") {
  // The no-trait weight is the gender commonality summed over every TraitDef
  // the pawn lacks but the three: the 48 others are 15 at 1, eight at 2
  // (Kind, SpeedOffset, NaturalMood, Nerves, Industriousness,
  // PsychicSensitivity, ShootingAccuracy, Beauty), DrugDesire at 3, NightOwl
  // 1.3, GreatMemory and Tough 1.1, Transhumanist 0.9, Bloodlust and
  // Pyromaniac 0.8, Nudist, Ascetic and BodyPurist 0.7, Cannibal and
  // TorturedArtist 0.6, Masochist, AnnoyingVoice, CreepyBreathing and Recluse
  // 0.5, Undergrounder 0.2, DislikesMen and DislikesWomen 0.3 and 1.7 (1.7
  // and 0.3 for a woman), and six at 0: 47.5. Gay is 0.3, Bisexual and
  // Asexual 0.2. The IList TryRandomElementByWeight subtracts the weights in
  // that order from total * Value and picks where the rest reaches 0.
  Scene scene;
  const GenesInOrder order(*scene.pack);
  const TraitDef& gay = scene.pack->get<TraitDef>("Gay");
  const TraitDef& bisexual = scene.pack->get<TraitDef>("Bisexual");
  const TraitDef& asexual = scene.pack->get<TraitDef>("Asexual");
  const TraitDef& tough = scene.pack->get<TraitDef>("Tough");
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony, 30.0f);
  struct Case {
    Gender gender;
    bool allow_gay;
    bool tough;
  };
  for (const Case c : {Case{Gender::Male, true, false}, Case{Gender::Female, true, false},
                       Case{Gender::Male, false, false}, Case{Gender::Male, true, true}}) {
    pawn.gender = c.gender;
    // Holding Tough takes its 1.1 out of the no-trait weight.
    const float none = c.tough ? 46.4f : 47.5f;
    const float gay_weight = c.allow_gay ? 0.3f : 0.0f;
    const float total = none + gay_weight + 0.2f + 0.2f;
    std::array<int, 4> seen{};
    for (ThingId n = 0; n < 4000; ++n) {
      TraitsAndGenes story(order, pawn);
      if (c.tough) story.gain_trait(tough, 0);
      Rand rand = scene.pawn_rand(n);
      Rand probe = rand;
      const float point = probe.value() * total;
      const float edges[] = {none, none + gay_weight, none + gay_weight + 0.2f};
      // Leave out draws too close to an edge for the float subtraction order to matter.
      if (std::ranges::any_of(edges, [&](float edge) { return std::abs(point - edge) < 1e-3f; })) continue;
      const int expected = point < edges[0] ? 0 : point < edges[1] ? 1 : point < edges[2] ? 2 : 3;
      scenario::try_generate_sexuality_trait(rand, scene.world, story, c.allow_gay);
      CHECK_EQ(rand.draws(), 1u);
      const TraitDef* got = nullptr;
      for (const TraitsAndGenes::Trait& t : story.traits()) {
        if (t.def == &gay || t.def == &bisexual || t.def == &asexual) got = t.def;
      }
      const std::array<const TraitDef*, 4> outcomes{nullptr, &gay, &bisexual, &asexual};
      CHECK(got == outcomes[static_cast<std::size_t>(expected)]);
      ++seen[static_cast<std::size_t>(expected)];
    }
    CHECK(seen[0] > 0);
    CHECK(seen[2] > 0);
    CHECK(seen[3] > 0);
    CHECK((seen[1] > 0) == c.allow_gay);
  }
  // A pawn that already has one draws nothing.
  TraitsAndGenes story(order, pawn);
  story.gain_trait(bisexual, 0);
  Rand rand = scene.pawn_rand(1);
  scenario::try_generate_sexuality_trait(rand, scene.world, story, true);
  CHECK_EQ(rand.draws(), 0u);
  CHECK_EQ(story.traits().size(), 1u);
}

}  // namespace
}  // namespace rwsim::scenario_test
