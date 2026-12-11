// The initial hediff steps against the decompiled PawnGenerator,
// AgeInjuryUtility and PawnTechHediffsGenerator. Draw parity with the game's
// whole PawnGenerator is not a goal; within each routine the draws follow the
// game's order, so these cases replay a copy of the generator's stream through
// the rule as the C# states it and compare the hediffs and the draw counts.
// The hediff operations draw from health's own streams, which the replays
// leave out.

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/pawn_hediffs.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "scenario_fixture.hpp"

namespace rwsim::scenario_test {
namespace {

using scenario::PawnGenerationRequest;

const BodyPartDef* part_def(const Pawn& pawn, const HediffRecord& hediff) {
  const BodyPartRecord* part = health::part_of(pawn, hediff);
  return part != nullptr ? part->def : nullptr;
}

std::vector<const HediffRecord*> hediffs_of(const Pawn& pawn, const HediffDef& def) {
  std::vector<const HediffRecord*> out;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def == &def) out.push_back(&hediff);
  }
  return out;
}

// The old age injuries among a pawn's hediffs: the permanent injuries and the
// missing parts.
std::vector<const HediffRecord*> old_age_injuries(const Scene& scene, const Pawn& pawn) {
  const HediffDef& missing = scene.pack->get<HediffDef>("MissingBodyPart");
  std::vector<const HediffRecord*> out;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def == &missing || health::is_permanent(hediff)) out.push_back(&hediff);
  }
  return out;
}

// A request that allows newborns skips the old age and tech steps of
// GenerateInitialHediffs, so the generator's stream reaches the missingParts
// and the fertility chances first.
PawnGenerationRequest skip_old_age_and_tech(const Scene& scene, std::string_view kind, const Faction* faction) {
  PawnGenerationRequest request = scene.request(kind, faction);
  request.allowed_developmental_stages = DevelopmentalStage::Newborn | DevelopmentalStage::Adult;
  return request;
}

TEST_CASE("tech hediffs: a required part installs through its recipe on the recipe's fixed part") {
  Scene scene;
  Pawn& pawn = scene.make_pawn("Mercenary_Gunner_Acidifier", scene.pirates, 30.0f);
  Rand rand = scene.pawn_rand(1);
  scenario::generate_tech_hediffs_for(rand, scene.world, pawn);
  // Range(700, 1200) for the budget, then InstallPart's RandomElement of the
  // one recipe that takes the part (InstallDeathAcidifier) and of the one part
  // it applies on. techHediffsMaxAmount 1 less the required part leaves no
  // slot to draw for.
  CHECK(rand.draws() == 3u);
  REQUIRE(pawn.health.hediffs.size() == 1u);
  const HediffRecord& acidifier = pawn.health.hediffs.front();
  CHECK(acidifier.def == &scene.pack->get<HediffDef>("DeathAcidifier"));
  CHECK(part_def(pawn, acidifier) == &scene.pack->get<BodyPartDef>("Torso"));
}

TEST_CASE("tech hediffs: a part no recipe takes installs through its use effect, the Mechlink on the brain") {
  Scene scene;
  Pawn& pawn = scene.make_pawn("Mechanitor_Basic", scene.colony, 30.0f);
  Rand rand = scene.pawn_rand(1);
  scenario::generate_tech_hediffs_for(rand, scene.world, pawn);
  // Range(1000, 2000), then the RandomElement of the brain; the kind has no
  // techHediffsChance, so no slot draws.
  CHECK(rand.draws() == 2u);
  REQUIRE(pawn.health.hediffs.size() == 1u);
  const HediffRecord& mechlink = pawn.health.hediffs.front();
  CHECK(mechlink.def == &scene.pack->get<HediffDef>("MechlinkImplant"));
  CHECK(part_def(pawn, mechlink) == &scene.pack->get<BodyPartDef>("Brain"));
}

TEST_CASE("tech hediffs: a slot on its chance picks an affordable part of the kind's tags by market value") {
  Scene scene;
  const PawnKindDef& kind = scene.kind("Mercenary_Gunner");
  const StatDef& market_value = scene.pack->get<StatDef>("MarketValue");
  const HediffDef& missing = scene.pack->get<HediffDef>("MissingBodyPart");
  int installed = 0;
  for (ThingId seed = 1; seed <= 100; ++seed) {
    Pawn& pawn = scene.make_pawn("Mercenary_Gunner", scene.pirates, 30.0f);
    Rand rand = scene.pawn_rand(seed);
    Rand replay = rand;
    const float money = replay.range(700.0f, 1200.0f);
    const bool slot = !(replay.value() > 0.15f);
    scenario::generate_tech_hediffs_for(rand, scene.world, pawn);
    if (!slot) {
      CHECK(pawn.health.hediffs.empty());
      CHECK(rand.draws() == 2u);
      continue;
    }
    struct Candidate {
      const ThingDef* def;
      float value;
    };
    std::vector<Candidate> candidates;
    for (const ThingDef& def : scene.pack->defs<ThingDef>()) {
      if (!def.is_tech_hediff) continue;
      const float value = scene.world.stats->stat_value_abstract(def, market_value, nullptr);
      bool tagged = false;
      bool disallowed = false;
      for (const std::string& tag : def.tech_hediffs_tags) {
        for (const std::string& wanted : kind.tech_hediffs_tags) tagged = tagged || tag == wanted;
        for (const std::string& banned : kind.tech_hediffs_disallow_tags) disallowed = disallowed || tag == banned;
      }
      if (value <= money && tagged && !disallowed) candidates.push_back({&def, value});
    }
    REQUIRE(!candidates.empty());
    const Candidate* pick = replay.random_element_by_weight(candidates, [](const Candidate& c) { return c.value; });
    REQUIRE(pick != nullptr);
    std::vector<const HediffDef*> installs;
    for (const RecipeDef* recipe : pawn.def->all_recipes) {
      if (recipe->is_ingredient(*pick->def)) installs.push_back(recipe->adds_hediff);
    }
    // An added part also marks the parts below it missing (Hediff_AddedPart.PostAdd).
    std::vector<const HediffRecord*> added;
    for (const HediffRecord& hediff : pawn.health.hediffs) {
      if (hediff.def != &missing) added.push_back(&hediff);
    }
    REQUIRE(added.size() == 1u);
    bool from_pick = false;
    for (const HediffDef* def : installs) from_pick = from_pick || def == added.front()->def;
    CHECK(from_pick);
    ++installed;
  }
  CHECK(installed > 5);
}

// AgeInjuryUtility.GenerateRandomOldAgeInjuries up to the first injury, for a
// Human (lifeExpectancy 80) of an unhurt body: one Chance(0.15) per 10 years
// below the age, the AmputationChanceFromAgeCurve chance, then the part by
// coverage, the damage type and the amputation chance or the severity.
TEST_CASE("tech hediffs: each slot picks among the parts no earlier slot installed") {
  // Four certain slots with money for anything Advanced: without the game's
  // exclusion of the parts already given, a second bionic eye or arm would
  // often follow the first.
  Scene scene;
  PawnKindDef kind = scene.kind("Colonist");
  kind.tech_hediffs_money = FloatRange(100000.0f, 100000.0f);
  kind.tech_hediffs_tags = {"Advanced"};
  kind.tech_hediffs_chance = 1.0f;
  kind.tech_hediffs_max_amount = 4;
  const HediffDef& missing = scene.pack->get<HediffDef>("MissingBodyPart");
  int installed = 0;
  for (ThingId seed = 1; seed <= 30; ++seed) {
    Pawn& pawn = scene.make_pawn("Colonist", scene.colony, 30.0f);
    pawn.kind_def = &kind;
    Rand rand = scene.pawn_rand(seed);
    scenario::generate_tech_hediffs_for(rand, scene.world, pawn);
    std::vector<const HediffDef*> defs;
    for (const HediffRecord& hediff : pawn.health.hediffs) {
      if (hediff.def == &missing) continue;
      CHECK(std::ranges::find(defs, hediff.def) == defs.end());
      defs.push_back(hediff.def);
    }
    installed += static_cast<int>(defs.size());
  }
  CHECK(installed > 60);
}

struct FirstInjury {
  int injuries = 0;
  const BodyPartRecord* part = nullptr;
  const HediffDef* def = nullptr;
  bool amputated = false;
  int severity = 0;
};

FirstInjury replay_first_injury(const Scene& scene, const Pawn& pawn, Rand& replay, int age) {
  FirstInjury out;
  for (float years = 10.0f; years < static_cast<float>(age); years += 10.0f) {
    if (replay.chance(0.15f)) ++out.injuries;
  }
  const float amputation_chance = age <= 13 ? 0.0f : age >= 25 ? 1.0f : (static_cast<float>(age) - 13.0f) / 12.0f;
  const bool may_amputate = replay.chance(amputation_chance);
  if (out.injuries == 0) return out;
  std::vector<const BodyPartRecord*> parts;
  for (const BodyPartRecord* part : health::body(pawn).all_parts) {
    if (part->depth == BodyPartDepth::Outside &&
        (part->def->permanent_injury_chance_factor != 0.0f || part->def->pawn_generator_can_amputate)) {
      parts.push_back(part);
    }
  }
  out.part = *replay.random_element_by_weight(parts, [](const BodyPartRecord* p) { return p->coverage_abs; });
  static constexpr std::string_view kDamages[] = {"Bullet", "Scratch", "Bite", "Stab", "Frostbite"};
  const int damage = replay.range_inclusive(0, out.part->def->frostbite_vulnerability > 0.0f ? 4 : 3);
  out.def = health::hediff_def_from_damage(pawn, scene.pack->get<DamageDef>(kDamages[damage]), out.part);
  out.amputated = out.part->def->pawn_generator_can_amputate && may_amputate && replay.chance(0.3f);
  if (!out.amputated) out.severity = replay.range_inclusive(2, 6);
  return out;
}

void check_old_age_injuries(int age) {
  Scene scene;
  const HediffDef& missing = scene.pack->get<HediffDef>("MissingBodyPart");
  int single = 0;
  for (ThingId seed = 1; seed <= 300; ++seed) {
    Pawn& pawn = scene.make_pawn("Colonist", scene.colony, static_cast<float>(age));
    Rand rand = scene.pawn_rand(seed);
    Rand replay = rand;
    const FirstInjury expected = replay_first_injury(scene, pawn, replay, age);
    scenario::generate_random_old_age_injuries(rand, scene.world, pawn, true);
    const std::vector<const HediffRecord*> injuries = old_age_injuries(scene, pawn);
    // A later injury may merge into an earlier one or lose its part to an
    // amputation, so only a lone injury is compared whole.
    CHECK(static_cast<int>(injuries.size()) <= expected.injuries);
    if (expected.injuries != 1) continue;
    ++single;
    REQUIRE(injuries.size() == 1u);
    const HediffRecord& injury = *injuries.front();
    CHECK(health::part_of(pawn, injury) == expected.part);
    if (expected.amputated) {
      CHECK(injury.def == &missing);
      CHECK(injury.last_injury == expected.def);
      CHECK(!injury.is_fresh);
    } else {
      CHECK(injury.def == expected.def);
      CHECK(injury.severity == static_cast<float>(expected.severity));
    }
  }
  CHECK(single > 30);
}

TEST_CASE("old age injuries: at 50, four Chance(0.15) draws count them and the amputation chance is certain") {
  check_old_age_injuries(50);
}

TEST_CASE("old age injuries: at 20, one draw counts them and the amputation curve draws its chance") {
  check_old_age_injuries(20);
}

TEST_CASE("old age injuries: a finger or toe comes off on Chance(0.3) only when the age curve allows it") {
  // Fingers and toes are the human parts the generator may amputate. At 20
  // the curve allows amputation 7 times in 12; the replay picks the seeds
  // whose lone injury lands on one.
  Scene scene;
  const HediffDef& missing = scene.pack->get<HediffDef>("MissingBodyPart");
  const Pawn& reference = scene.make_pawn("Colonist", scene.colony, 20.0f);
  int amputated = 0;
  int kept = 0;
  for (ThingId seed = 1; seed <= 20000 && (amputated < 5 || kept < 5); ++seed) {
    Rand rand = scene.pawn_rand(seed);
    Rand replay = rand;
    const FirstInjury expected = replay_first_injury(scene, reference, replay, 20);
    if (expected.injuries != 1 || !expected.part->def->pawn_generator_can_amputate) continue;
    Pawn& pawn = scene.make_pawn("Colonist", scene.colony, 20.0f);
    scenario::generate_random_old_age_injuries(rand, scene.world, pawn, true);
    const std::vector<const HediffRecord*> injuries = old_age_injuries(scene, pawn);
    REQUIRE(injuries.size() == 1u);
    const HediffRecord& injury = *injuries.front();
    CHECK(health::part_of(pawn, injury) == expected.part);
    if (expected.amputated) {
      ++amputated;
      CHECK(injury.def == &missing);
      CHECK(injury.last_injury == expected.def);
    } else {
      ++kept;
      CHECK(injury.def == expected.def);
      CHECK(injury.severity == static_cast<float>(expected.severity));
    }
  }
  CHECK(amputated >= 5);
  CHECK(kept >= 5);
}

TEST_CASE("old age injuries: birthday hediffs stop short of their first life-threatening stage") {
  // HeartArteryBlockage (OrganicStandard): its stage at 0.9 is the first
  // life-threatening one, so trying not to kill caps it at (0.6 + 0.9) / 2.
  // A Carcinoma past severity 1 still takes its part's whole efficiency with
  // no life-threatening stage, and on the brain or the torso that kills
  // (Pawn_HealthTracker.ShouldBeDead), as in the game, whose
  // TryGenerateNewPawnInternal then discards the pawn.
  Scene scene;
  const HediffDef& blockage = scene.pack->get<HediffDef>("HeartArteryBlockage");
  int blocked = 0;
  int capped = 0;
  int dead = 0;
  for (ThingId seed = 1; seed <= 400; ++seed) {
    Pawn& pawn = scene.make_pawn("Colonist", scene.colony, 80.0f);
    Rand rand = scene.pawn_rand(seed);
    scenario::generate_random_old_age_injuries(rand, scene.world, pawn, true);
    dead += pawn.dead() ? 1 : 0;
    for (const HediffRecord& hediff : pawn.health.hediffs) {
      const HediffStage* stage = health::hediff_stage(hediff);
      CHECK((stage == nullptr || !stage->life_threatening));
    }
    for (const HediffRecord* hediff : hediffs_of(pawn, blockage)) {
      ++blocked;
      CHECK(hediff->severity <= 0.75f);
      if (hediff->severity == 0.75f) ++capped;
    }
  }
  CHECK(blocked > 10);
  CHECK(capped > 0);
  CHECK(dead < 10);
}

TEST_CASE("initial hediffs: the missingParts take a random part of their def each, in order") {
  Scene scene;
  const PawnGenerationRequest request = skip_old_age_and_tech(scene, "Blindhealer", scene.colony);
  const HediffDef& missing = scene.pack->get<HediffDef>("MissingBodyPart");
  for (ThingId seed = 1; seed <= 12; ++seed) {
    Pawn& pawn = scene.make_pawn("Blindhealer", scene.colony, 60.0f);
    pawn.gender = Gender::Female;
    const std::vector<const BodyPartRecord*> eyes =
        health::body(pawn).parts_with_def(&scene.pack->get<BodyPartDef>("Eye"));
    REQUIRE(eyes.size() == 2u);
    Rand rand = scene.pawn_rand(seed);
    Rand replay = rand;
    const int first = replay.range(0, 2);
    replay.range(0, 1);
    if (!replay.chance(0.005f)) replay.chance(0.005f);
    scenario::generate_initial_hediffs(rand, scene.world, pawn, request);
    CHECK(rand.draws() == replay.draws());
    const std::vector<const HediffRecord*> lost = hediffs_of(pawn, missing);
    REQUIRE(lost.size() == 2u);
    const HediffRecord& earlier = lost[0]->load_id < lost[1]->load_id ? *lost[0] : *lost[1];
    CHECK(health::part_of(pawn, earlier) == eyes[static_cast<std::size_t>(first)]);
    CHECK(!pawn.downed());
    CHECK(!pawn.health.generating);
  }
}

TEST_CASE("initial hediffs: a missing part draws its chance before its part, and its injury is the last injury") {
  Scene scene;
  PawnKindDef kind = scene.kind("Colonist");
  const BodyPartDef& eye = scene.pack->get<BodyPartDef>("Eye");
  const HediffDef& cut = scene.pack->get<HediffDef>("Cut");
  kind.missing_parts = {MissingPart{&eye, &cut, 0.5f}, MissingPart{&eye, nullptr, 0.5f}};
  const PawnGenerationRequest request = skip_old_age_and_tech(scene, "Colonist", scene.colony);
  const HediffDef& missing = scene.pack->get<HediffDef>("MissingBodyPart");
  int outcomes[4] = {};
  for (ThingId seed = 1; seed <= 40; ++seed) {
    Pawn& pawn = scene.make_pawn("Colonist", scene.colony, 18.0f);
    pawn.kind_def = &kind;
    Rand rand = scene.pawn_rand(seed);
    Rand replay = rand;
    const bool first = replay.chance(0.5f);
    if (first) replay.range(0, 2);
    const bool second = replay.chance(0.5f);
    if (second) replay.range(0, first ? 1 : 2);
    scenario::generate_initial_hediffs(rand, scene.world, pawn, request);
    CHECK(rand.draws() == replay.draws());
    const std::vector<const HediffRecord*> lost = hediffs_of(pawn, missing);
    REQUIRE(lost.size() == static_cast<std::size_t>(first) + static_cast<std::size_t>(second));
    const HediffRecord* earliest = nullptr;
    for (const HediffRecord* hediff : lost) {
      if (earliest == nullptr || hediff->load_id < earliest->load_id) earliest = hediff;
    }
    if (earliest != nullptr) CHECK(earliest->last_injury == (first ? &cut : nullptr));
    ++outcomes[(first ? 2 : 0) + (second ? 1 : 0)];
  }
  for (const int count : outcomes) CHECK(count > 0);
}

TEST_CASE("initial hediffs: a pawn of 20 or more may be sterilized, or take an IUD or a vasectomy") {
  Scene scene;
  const PawnGenerationRequest request = skip_old_age_and_tech(scene, "Colonist", scene.colony);
  const HediffDef& sterilized = scene.pack->get<HediffDef>("Sterilized");
  const HediffDef& iud = scene.pack->get<HediffDef>("ImplantedIUD");
  const HediffDef& vasectomy = scene.pack->get<HediffDef>("Vasectomy");
  int first_hits = 0;
  int second_hits = 0;
  for (ThingId seed = 1; seed <= 4000; ++seed) {
    const Rand stream = scene.pawn_rand(seed);
    Rand replay = stream;
    const bool first = replay.chance(0.005f);
    const bool second = !first && replay.chance(0.005f);
    if (!first && !second && seed > 10) continue;
    first_hits += first ? 1 : 0;
    second_hits += second ? 1 : 0;
    for (const Gender gender : {Gender::Female, Gender::Male}) {
      Pawn& pawn = scene.make_pawn("Colonist", scene.colony, 30.0f);
      pawn.gender = gender;
      Rand rand = stream;
      scenario::generate_initial_hediffs(rand, scene.world, pawn, request);
      CHECK(rand.draws() == replay.draws());
      CHECK(hediffs_of(pawn, sterilized).size() == (first ? 1u : 0u));
      CHECK(hediffs_of(pawn, iud).size() == (second && gender == Gender::Female ? 1u : 0u));
      CHECK(hediffs_of(pawn, vasectomy).size() == (second && gender == Gender::Male ? 1u : 0u));
    }
  }
  CHECK(first_hits > 5);
  CHECK(second_hits > 5);
}

TEST_CASE("initial hediffs: no fertility chance under 20, for a tribal adulthood, or for a male without children") {
  Scene scene;
  const PawnGenerationRequest request = skip_old_age_and_tech(scene, "Colonist", scene.colony);
  const auto draws_for = [&](Gender gender, float years, const BackstoryDef* adulthood) {
    Pawn& pawn = scene.make_pawn("Colonist", scene.colony, years);
    pawn.gender = gender;
    pawn.adulthood = adulthood;
    Rand rand = scene.pawn_rand(1);
    scenario::generate_initial_hediffs(rand, scene.world, pawn, request);
    return rand.draws();
  };
  const BackstoryDef& hunter = scene.pack->get<BackstoryDef>("Hunter74");
  CHECK(draws_for(Gender::Female, 19.9f, nullptr) == 0u);
  CHECK(draws_for(Gender::Male, 19.9f, nullptr) == 0u);
  CHECK(draws_for(Gender::Female, 30.0f, &hunter) == 0u);
  CHECK(draws_for(Gender::Male, 30.0f, &hunter) == 0u);
  CHECK(draws_for(Gender::Male, 30.0f, nullptr) >= 1u);
  // Difficulty.ChildrenAllowed gates the male's chances only.
  DifficultyDef no_children = scene.pack->get<DifficultyDef>("Medium");
  no_children.no_babies_or_children = true;
  scene.world.difficulty = &no_children;
  CHECK(draws_for(Gender::Male, 30.0f, nullptr) == 0u);
  CHECK(draws_for(Gender::Female, 30.0f, nullptr) >= 1u);
  scene.world.difficulty = nullptr;
  CHECK_THROWS_AS(draws_for(Gender::Female, 30.0f, nullptr), std::logic_error);
}

TEST_CASE("initial hediffs: a downed attempt resets the health and retries, 81 attempts in all") {
  Scene scene;
  // A kind that loses both legs, with a request that skips the old age and
  // tech steps: each attempt draws the two legs' RandomElement and nothing
  // else for a pawn under 20.
  PawnKindDef legless = scene.kind("Colonist");
  const BodyPartDef& leg = scene.pack->get<BodyPartDef>("Leg");
  legless.missing_parts = {MissingPart{&leg, nullptr, std::nullopt}, MissingPart{&leg, nullptr, std::nullopt}};
  const auto generate = [&](PawnGenerationRequest request) -> Pawn& {
    request.allowed_developmental_stages = DevelopmentalStage::Newborn | DevelopmentalStage::Adult;
    Pawn& pawn = scene.make_pawn("Colonist", scene.colony, 18.0f);
    pawn.kind_def = &legless;
    Rand rand = scene.pawn_rand(1);
    scenario::generate_initial_hediffs(rand, scene.world, pawn, request);
    CHECK(rand.draws() == (request.allow_downed ? 2u : 162u));
    return pawn;
  };
  PawnGenerationRequest request = scene.request("Colonist", scene.colony);
  const Pawn& retried = generate(request);
  CHECK(retried.health.hediffs.empty());
  CHECK(!retried.downed());
  // Allowing death alone does not keep a living downed pawn.
  request.allow_dead = true;
  CHECK(generate(request).health.hediffs.empty());
  request.allow_dead = false;
  request.allow_downed = true;
  const Pawn& kept = generate(request);
  int legs_lost = 0;
  for (const HediffRecord* lost : hediffs_of(kept, scene.pack->get<HediffDef>("MissingBodyPart"))) {
    legs_lost += part_def(kept, *lost) == &leg ? 1 : 0;
  }
  CHECK(legs_lost == 2);
  CHECK(kept.downed());
}

TEST_CASE("initial hediffs: a pawn of another faction leaves generation with nothing to tend") {
  Scene scene;
  int tended = 0;
  int untended_colonists = 0;
  for (ThingId seed = 1; seed <= 40; ++seed) {
    const PawnGenerationRequest request = scene.request("Colonist", scene.pirates);
    Pawn& pirate = scene.make_pawn("Colonist", scene.pirates, 80.0f);
    Rand rand = scene.pawn_rand(seed);
    scenario::generate_initial_hediffs(rand, scene.world, pirate, request);
    // A dead pawn is not tended; the generator discards it.
    if (!pirate.dead()) CHECK(!health::has_hediffs_needing_tend(pirate));
    for (const HediffRecord& hediff : pirate.health.hediffs) tended += health::is_tended(hediff) ? 1 : 0;

    const PawnGenerationRequest colony_request = scene.request("Colonist", scene.colony);
    Pawn& colonist = scene.make_pawn("Colonist", scene.colony, 80.0f);
    Rand colony_rand = scene.pawn_rand(seed);
    scenario::generate_initial_hediffs(colony_rand, scene.world, colonist, colony_request);
    untended_colonists += health::has_hediffs_needing_tend(colonist) ? 1 : 0;
  }
  CHECK(tended > 0);
  CHECK(untended_colonists > 0);
}

TEST_CASE("tech hediffs: generation skips implants whose hediff grants deferred abilities") {
  Scene scene;
  const PawnKindDef& cataphract = scene.kind("Empire_Fighter_Cataphract");
  for (ThingId seed = 1; seed <= 120; ++seed) {
    Pawn& pawn = scene.make_pawn("Empire_Fighter_Cataphract", scene.colony, 35.0f);
    pawn.kind_def = &cataphract;
    Rand rand = scene.pawn_rand(seed);
    scenario::generate_tech_hediffs_for(rand, scene.world, pawn);
    for (const HediffRecord& hediff : pawn.health.hediffs) {
      CHECK(hediff.def->abilities.empty());
    }
  }
}

}  // namespace
}  // namespace rwsim::scenario_test
