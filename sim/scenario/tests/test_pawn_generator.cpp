// PawnGenerator.GeneratePawn's new-pawn path against the decompiled
// GenerateNewPawnInternal and TryGenerateNewPawnInternal. Draw parity with
// the game's whole PawnGenerator is not a goal (it shares Verse.Rand with the
// steps the sim skips); within each routine the draws follow the game's
// order, so these cases replay a copy of the caller's stream through the
// steps a try takes first and compare. The hediff operations draw from
// health's own streams.
#include <array>
#include <cstdint>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/pawn_age.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "scenario_fixture.hpp"

namespace rwsim::scenario_test {
namespace {

using scenario::PawnGenerationError;
using scenario::PawnGenerationRequest;

// The pawn things a scene holds, live or destroyed.
struct PawnCount {
  int live = 0;
  int destroyed = 0;
};

PawnCount pawns_made(const Scene& scene) {
  PawnCount count;
  for (const auto& thing : scene.world.things()) {
    if (as_pawn(*thing) == nullptr) continue;
    (thing->destroyed ? count.destroyed : count.live) += 1;
  }
  return count;
}

// The error a request ends in, or nothing when it makes a pawn.
std::optional<PawnGenerationError> generation_error(Scene& scene, const PawnGenerationRequest& request, ThingId n) {
  Rand rand = scene.pawn_rand(n);
  try {
    scenario::generate_pawn(scene.world, request, rand);
  } catch (const PawnGenerationError& error) {
    return error;
  }
  return std::nullopt;
}

// A kind copy that loses the parts in GenerateInitialHediffs' missingParts
// step on every attempt.
PawnKindDef kind_missing(const Scene& scene, std::string_view kind_name, const std::vector<std::string_view>& parts) {
  PawnKindDef kind = scene.kind(kind_name);
  for (const std::string_view part : parts) {
    kind.missing_parts.push_back(MissingPart{&scene.pack->get<BodyPartDef>(part), nullptr, std::nullopt});
  }
  return kind;
}

// Everything the generator's and health's draws decide about a pawn.
std::string fingerprint(const Pawn& pawn) {
  std::ostringstream out;
  out << static_cast<int>(pawn.gender) << ' ' << pawn.age_biological_ticks << ' '
      << (pawn.childhood != nullptr ? pawn.childhood->def_name : "-") << ' '
      << (pawn.adulthood != nullptr ? pawn.adulthood->def_name : "-") << ' '
      << (pawn.xenotype != nullptr ? pawn.xenotype->def_name : "-") << ' ' << pawn.dead();
  for (const TraitRecord& trait : pawn.traits) out << " t:" << trait.def->def_name << trait.degree;
  for (const SkillRecord& skill : pawn.skills) out << " s:" << skill.level << static_cast<int>(skill.passion);
  for (const GeneRecord& gene : pawn.genes) out << " g:" << gene.def->def_name << gene.xenogene << gene.overridden;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    out << " h:" << hediff.def->def_name << '@' << hediff.part_index << '=' << hediff.severity;
  }
  const auto append_gear = [&out](char tracker, const std::vector<Thing*>& gear) {
    for (const Thing* item : gear) {
      out << ' ' << tracker << ':' << item->def->def_name << ':'
          << (item->stuff != nullptr ? item->stuff->def_name : "-") << ':'
          << (item->quality.has_value() ? static_cast<int>(*item->quality) : -1) << ':' << item->hit_points << ':'
          << item->stack_count;
    }
  };
  append_gear('e', pawn.equipment);
  append_gear('a', pawn.apparel);
  append_gear('i', pawn.inventory);
  return out.str();
}

}  // namespace

TEST_CASE("generator: a try draws the gender first, Rand.Value < 0.5 for a male, then the age") {
  Scene scene;
  int males = 0;
  constexpr int kPawns = 40;
  for (int n = 0; n < kPawns; ++n) {
    int tries = 0;
    PawnGenerationRequest request = scene.request("Colonist", scene.colony);
    request.validator_pre_gear = [&tries](const Pawn&) {
      ++tries;
      return true;
    };
    Rand rand = scene.pawn_rand(n);
    Rand replay = rand;
    const bool male = replay.value() < 0.5f;
    const scenario::GeneratedAge age = scenario::generate_random_age(replay, request, scene.world.tick());
    const Pawn& pawn = scenario::generate_pawn(scene.world, request, rand);
    REQUIRE(tries == 1);
    CHECK(pawn.gender == (male ? Gender::Male : Gender::Female));
    CHECK(pawn.age_biological_ticks == age.biological_ticks);
    males += male ? 1 : 0;
  }
  CHECK(males > 0);
  CHECK(males < kPawns);
}

TEST_CASE("generator: the request's fixed gender, then the kind's, replace the gender draw") {
  Scene scene;
  PawnKindDef male_kind = scene.kind("Colonist");
  male_kind.fixed_gender = Gender::Male;
  for (int n = 0; n < 10; ++n) {
    PawnGenerationRequest request = scene.request("Colonist", scene.colony);
    request.kind = &male_kind;
    if (n % 2 == 1) request.fixed_gender = Gender::Female;
    int tries = 0;
    request.validator_pre_gear = [&tries](const Pawn&) {
      ++tries;
      return true;
    };
    Rand rand = scene.pawn_rand(n);
    Rand replay = rand;
    const scenario::GeneratedAge age = scenario::generate_random_age(replay, request, scene.world.tick());
    const Pawn& pawn = scenario::generate_pawn(scene.world, request, rand);
    REQUIRE(tries == 1);
    CHECK(pawn.gender == (n % 2 == 1 ? Gender::Female : Gender::Male));
    CHECK(pawn.age_biological_ticks == age.biological_ticks);
  }
  // A race without genders (the mechanoids) is Gender.None.
  Rand rand = scene.pawn_rand(20);
  CHECK(scenario::generate_pawn(scene.world, scene.request("Mech_Scyther", nullptr), rand).gender == Gender::None);
}

TEST_CASE("generator: the validators are ignored from the 100th try, so an impossible one still gives a pawn") {
  for (const bool post_gear : {false, true}) {
    Scene scene;
    PawnGenerationRequest request = scene.request("Colonist", scene.colony);
    request.fixed_biological_age = 25.0f;
    int calls = 0;
    const auto refuse = [&calls](const Pawn&) {
      ++calls;
      return false;
    };
    (post_gear ? request.validator_post_gear : request.validator_pre_gear) = refuse;
    Rand rand = scene.pawn_rand(1);
    const Pawn& pawn = scenario::generate_pawn(scene.world, request, rand);
    CHECK(calls == 100);
    CHECK(!pawn.destroyed);
    // DiscardGeneratedPawn destroyed every pawn the validator refused.
    const PawnCount count = pawns_made(scene);
    CHECK(count.live == 1);
    CHECK(count.destroyed == 100);
  }
}

TEST_CASE("generator: 120 failed tries throw the game's failure with the last try's error") {
  Scene scene;
  // HasCorrectMinBestSkillLevel needs some skill at minBestSkillLevel; a
  // level never exceeds 20.
  PawnKindDef picky = scene.kind("Colonist");
  picky.min_best_skill_level = 21;
  PawnGenerationRequest request = scene.request("Colonist", scene.colony);
  request.kind = &picky;
  const std::optional<PawnGenerationError> error = generation_error(scene, request, 1);
  REQUIRE(error.has_value());
  CHECK(error->last_error() == "Generated pawn with too low best skill level.");
  CHECK(std::string(error->what()) ==
        "Pawn generation error: Generated pawn with too low best skill level. Too many tries (120), returning null. "
        "Generation request: Colonist");
  const PawnCount count = pawns_made(scene);
  CHECK(count.live == 0);
  CHECK(count.destroyed == 120);
}

TEST_CASE("generator: a pawn incapable of violence fails a request that needs violence") {
  Scene scene;
  // The ViolenceDisabled gene disables the Violent work tag of the story.
  PawnGenerationRequest request = scene.request("Colonist", scene.colony);
  request.forced_xenogenes = {&scene.pack->get<GeneDef>("ViolenceDisabled")};
  {
    Rand rand = scene.pawn_rand(1);
    CHECK(work_tag_is_disabled(scenario::generate_pawn(scene.world, request, rand), WorkTags::Violent));
  }
  request.must_be_capable_of_violence = true;
  std::optional<PawnGenerationError> error = generation_error(scene, request, 2);
  REQUIRE(error.has_value());
  CHECK(error->last_error() == "Generated pawn incapable of violence.");

  // An alwaysViolent race (RaceProperties, not the kind) skips the check.
  ThingDef violent_human = scene.pack->get<ThingDef>("Human");
  violent_human.race->always_violent = true;
  PawnKindDef violent = scene.kind("Colonist");
  violent.race = &violent_human;
  request.kind = &violent;
  {
    Rand rand = scene.pawn_rand(3);
    CHECK(work_tag_is_disabled(scenario::generate_pawn(scene.world, request, rand), WorkTags::Violent));
  }

  // A tool user without Manipulation fails it too: without arms, the
  // ManipulationLimbCore parts, the capacity is 0. With no tech hediffs no
  // arm keeps an added part, which the missingParts step would spare.
  PawnKindDef armless = kind_missing(scene, "Colonist", {"Arm", "Arm"});
  armless.tech_hediffs_chance = 0.0f;
  request = scene.request("Colonist", scene.colony);
  request.kind = &armless;
  {
    Rand rand = scene.pawn_rand(4);
    const Pawn& pawn = scenario::generate_pawn(scene.world, request, rand);
    CHECK(!health::capable_of(scene.world, pawn, scene.pack->get<PawnCapacityDef>("Manipulation")));
  }
  request.must_be_capable_of_violence = true;
  error = generation_error(scene, request, 5);
  REQUIRE(error.has_value());
  CHECK(error->last_error() == "Generated pawn incapable of violence.");
}

TEST_CASE("generator: the kind's skills, work tags and skill minimums each end in their own error") {
  Scene scene;
  const GeneDef& no_violence = scene.pack->get<GeneDef>("ViolenceDisabled");
  const auto last_error = [&](const PawnKindDef& kind, bool violence_disabled, ThingId n) {
    PawnGenerationRequest request = scene.request("Colonist", scene.colony);
    request.kind = &kind;
    if (violence_disabled) request.forced_xenogenes = {&no_violence};
    const std::optional<PawnGenerationError> error = generation_error(scene, request, n);
    return error.has_value() ? error->last_error() : std::string("no error");
  };
  // Mercenary_Gunner's skills name Shooting, which Violent disables.
  CHECK(last_error(scene.kind("Mercenary_Gunner"), true, 1) == "Generated pawn incapable of required skill: Shooting");
  PawnKindDef needs_violence = scene.kind("Colonist");
  needs_violence.required_work_tags = WorkTags::Violent;
  CHECK(last_error(needs_violence, true, 2) == "Generated pawn with disabled requiredWorkTags.");
  CHECK(last_error(needs_violence, false, 3) == "no error");
  // Twelve skills of at most 20 total at most 240.
  PawnKindDef unskilled = scene.kind("Colonist");
  unskilled.min_total_skill_levels = 241;
  CHECK(last_error(unskilled, false, 4) == "Generated pawn with bad skills.");
}

TEST_CASE("generator: a dead pawn is refused unless the request allows death") {
  Scene scene;
  // Without its head a human has no brain, so no Consciousness: dead.
  const PawnKindDef headless = kind_missing(scene, "Colonist", {"Head"});
  PawnGenerationRequest request = scene.request("Colonist", scene.colony);
  request.kind = &headless;
  request.fixed_biological_age = 25.0f;
  const std::optional<PawnGenerationError> error = generation_error(scene, request, 1);
  REQUIRE(error.has_value());
  CHECK(error->last_error() == "Generated dead pawn.");
  request.allow_dead = true;
  Rand rand = scene.pawn_rand(2);
  CHECK(scenario::generate_pawn(scene.world, request, rand).dead());
}

TEST_CASE("generator: a downed pawn never reaches the downed check, which GenerateInitialHediffs' retries guard") {
  Scene scene;
  // Without legs a human is downed, so GenerateInitialHediffs resets the
  // health after each attempt and keeps the reset pawn after the 81st: the
  // downed check then finds a pawn standing, with no hediffs.
  const PawnKindDef legless = kind_missing(scene, "Colonist", {"Leg", "Leg"});
  PawnGenerationRequest request = scene.request("Colonist", scene.colony);
  request.kind = &legless;
  request.fixed_biological_age = 25.0f;
  {
    Rand rand = scene.pawn_rand(1);
    const Pawn& pawn = scenario::generate_pawn(scene.world, request, rand);
    CHECK(!pawn.downed());
    CHECK(pawn.health.hediffs.empty());
  }
  request.allow_downed = true;
  Rand rand = scene.pawn_rand(2);
  const Pawn& downed = scenario::generate_pawn(scene.world, request, rand);
  CHECK(downed.downed());
  const HediffDef& missing = scene.pack->get<HediffDef>("MissingBodyPart");
  int legs_lost = 0;
  for (const HediffRecord& hediff : downed.health.hediffs) {
    const BodyPartRecord* part = health::part_of(downed, hediff);
    legs_lost += hediff.def == &missing && part != nullptr && part->def->def_name == "Leg" ? 1 : 0;
  }
  CHECK(legs_lost == 2);
}

TEST_CASE("generator: a forced death kills the generated pawn, which passes the downed and dead checks") {
  Scene scene;
  const PawnKindDef legless = kind_missing(scene, "Colonist", {"Leg", "Leg"});
  PawnGenerationRequest request = scene.request("Colonist", scene.colony);
  request.kind = &legless;
  request.force_dead = true;
  int tries = 0;
  request.validator_pre_gear = [&tries](const Pawn&) {
    ++tries;
    return true;
  };
  Rand rand = scene.pawn_rand(1);
  const Pawn& pawn = scenario::generate_pawn(scene.world, request, rand);
  CHECK(tries == 1);
  CHECK(pawn.dead());
}

TEST_CASE("generator: creepjoiners require an explicit request") {
  Scene scene;
  Rand rand = scene.pawn_rand(1);
  try {
    scenario::generate_pawn(scene.world, scene.request("LoneGenius", nullptr), rand);
    CHECK(false);
  } catch (const PawnGenerationError& error) {
    CHECK(error.last_error() ==
          "Attempted to generate creepjoiner kindDef (LoneGenius) when request didn't enable creepjoiners");
  }
  CHECK(rand.draws() == 0);
  CHECK(pawns_made(scene).live == 0);

  auto request = scene.request("LoneGenius", scene.pirates);
  request.is_creep_joiner = true;
  const Pawn& pawn = scenario::generate_pawn(scene.world, request, rand);
  CHECK(pawn.kind_def == request.kind);
  CHECK(!pawn.dead());
}

TEST_CASE("generator: a mutant uses its replacement jobs, attacks and health condition") {
  Scene scene;
  Rand rand = scene.pawn_rand(1);
  for (const char* kind : {"ShamblerSwarmer", "ShamblerGorehulk", "Ghoul"}) {
    Pawn& pawn = scenario::generate_pawn(scene.world, scene.request(kind, scene.pirates), rand);
    REQUIRE(pawn.mutant != nullptr);
    CHECK(&pawn_tools(pawn) == &pawn.mutant->tools);
    CHECK(can_attack_while_crawling(pawn) == (pawn.mutant->def_name == "Shambler"));
    CHECK(std::ranges::any_of(pawn.health.hediffs, [&](const auto& h) { return h.def == pawn.mutant->hediff; }));
  }
}

TEST_CASE("generator: the same seeds give the same pawns, other seeds other pawns") {
  // Four requests in turn: pirates of two kinds, a colonist and a factionless
  // colonist (whose bio comes from a random faction and whose Baseliner may
  // be adjusted). Every Pirate is an adult inside its generation ages.
  const auto generate_all = [](std::uint64_t seed) {
    Scene scene(seed);
    const std::array<PawnGenerationRequest, 4> requests = {
        scene.request("Pirate", scene.pirates), scene.request("Mercenary_Gunner", scene.pirates),
        scene.request("Colonist", scene.colony), scene.request("Colonist", nullptr)};
    const RaceProperties& human = *scene.kind("Pirate").race->race;
    std::vector<std::string> pawns;
    for (int n = 0; n < 1000; ++n) {
      Rand rand = scene.pawn_rand(n);
      const Pawn& pawn = scenario::generate_pawn(scene.world, requests[n % 4], rand);
      if (n % 4 == 0) {
        const float years = static_cast<float>(pawn.age_biological_ticks) / ticks::kPerYear;
        REQUIRE(years > 13.0f);
        REQUIRE(years <= 65.0f);
        REQUIRE(scenario::developmental_stage_for_age(human, years) == DevelopmentalStage::Adult);
      }
      pawns.push_back(fingerprint(pawn));
    }
    return pawns;
  };
  const std::vector<std::string> first = generate_all(11);
  CHECK(generate_all(11) == first);
  const std::vector<std::string> other = generate_all(12);
  int same = 0;
  for (std::size_t i = 0; i < first.size(); ++i) same += first[i] == other[i] ? 1 : 0;
  CHECK(same == 0);
}

}  // namespace rwsim::scenario_test
