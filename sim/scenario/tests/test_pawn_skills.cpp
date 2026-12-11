// The skill steps against the decompiled PawnGenerator. Draw parity with the
// game's whole PawnGenerator is not a goal; within each routine the draws
// follow the game's order, so these cases replay a copy of the stream through
// the rule as the C# states it and compare levels, passions and draw counts.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <string_view>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/scenario/pawn_skills.hpp"
#include "scenario_fixture.hpp"

namespace rwsim::scenario_test {
namespace {

using scenario::PawnGenerationRequest;

// PawnGenerator.LevelFinalAdjustmentCurve: (0,0)(10,10)(20,16)(27,20).
float final_adjustment(float x) {
  if (x <= 0.0f) return 0.0f;
  if (x <= 10.0f) return x;
  if (x <= 20.0f) return 10.0f + (x - 10.0f) * 0.6f;
  if (x <= 27.0f) return 16.0f + (x - 20.0f) * (4.0f / 7.0f);
  return 20.0f;
}

// PawnGenerator.LevelRandomCurve, the base of a skill not usually defined in
// backstories (Animals).
const SimpleCurve& level_random_curve() {
  static const SimpleCurve curve(
      {{0.0f, 0.0f}, {0.5f, 150.0f}, {4.0f, 150.0f}, {5.0f, 25.0f}, {10.0f, 5.0f}, {15.0f, 0.0f}});
  return curve;
}

// A level whose rounding the curve's float steps could flip.
bool near_half(float x) { return std::abs(x - std::floor(x) - 0.5f) < 1e-3f; }

struct SkillScene : Scene {
  explicit SkillScene(std::string_view kind_name = "Colonist", float years = 30.0f)
      : pawn(make_pawn(kind_name, colony, years)), kind_request(request(kind_name, colony)) {
    for (const SkillDef& skill : pack->defs<SkillDef>()) pawn.skills.push_back(SkillRecord{&skill});
  }

  const SkillDef& skill(std::string_view name) const { return pack->get<SkillDef>(name); }
  void add_trait(std::string_view name) { pawn.traits.push_back(TraitRecord{&pack->get<TraitDef>(name), 0, false}); }

  std::vector<int> levels() const {
    std::vector<int> out;
    for (const SkillRecord& record : pawn.skills) out.push_back(record.level);
    return out;
  }
  std::vector<Passion> passions() const {
    std::vector<Passion> out;
    for (const SkillRecord& record : pawn.skills) out.push_back(record.passion);
    return out;
  }

  Pawn& pawn;
  PawnGenerationRequest kind_request;
};

TEST_CASE("FinalLevelOfSkill replays the base, backstory, trait, age and kind range draws") {
  // A 50 year old Mercenary_Gunner with VatgrownSoldier8 and Bodyguard58
  // (Shooting 4 and Melee 4 each) and Brawler (Melee +4, Shooting -10), whose
  // gains count only while it is not suppressed.
  // AgeSkillMaxFactorCurve(50) = 1 + 0.6 * 15 / 25 = 1.36, AgeSkillFactor(50) = 1.
  // Shooting outside Mercenary_Gunner's 4~14 is redrawn by RangeInclusive.
  SkillScene scene("Mercenary_Gunner", 50.0f);
  scene.pawn.childhood = &scene.pack->get<BackstoryDef>("VatgrownSoldier8");
  scene.pawn.adulthood = &scene.pack->get<BackstoryDef>("Bodyguard58");
  scene.add_trait("Brawler");
  const auto gains = [](Rand& probe, float trait_gain) {
    float level = static_cast<float>(probe.range_inclusive(0, 4));
    level += 4.0f * probe.range(1.0f, 1.4f);
    level += 4.0f * probe.range(1.0f, 1.4f);
    level += trait_gain;
    return final_adjustment(level * probe.range(1.0f, 1.36f));
  };
  for (const bool suppressed : {false, true}) {
    scene.pawn.traits.front().suppressed = suppressed;
    int redrawn = 0;
    int kept = 0;
    for (ThingId n = 0; n < 300; ++n) {
      Rand rand = scene.pawn_rand(n);
      Rand probe = rand;
      float shooting = gains(probe, suppressed ? 0.0f : -10.0f);
      const bool redraw = shooting < 4.0f || shooting > 14.0f;
      if (redraw) shooting = static_cast<float>(probe.range_inclusive(4, 14));
      const std::size_t shooting_draws = probe.draws();
      const float melee = gains(probe, suppressed ? 0.0f : 4.0f);
      if (near_half(shooting) || near_half(melee) || std::abs(shooting - 4.0f) < 1e-3f) continue;
      CHECK_EQ(scenario::final_level_of_skill(rand, *scene.pack, scene.pawn, scene.skill("Shooting"), scene.kind_request),
               mathf::round_to_int(shooting));
      CHECK_EQ(rand.draws(), shooting_draws);
      CHECK_EQ(scenario::final_level_of_skill(rand, *scene.pack, scene.pawn, scene.skill("Melee"), scene.kind_request),
               mathf::round_to_int(melee));
      CHECK_EQ(rand.draws(), probe.draws());
      redrawn += redraw;
      kept += !redraw;
    }
    CHECK(redrawn > 0);
    CHECK(kept > 0);
  }
}

TEST_CASE("FinalLevelOfSkill skips the age draw below 35 and scales children by AgeSkillFactor") {
  // At 30 AgeSkillMaxFactorCurve gives 0.94, and Range(1, 0.94) returns 1
  // without a draw; AgeSkillFactor(30) = 1, so with no gains a level is its
  // base. At 10 the factor is 0.2 + 0.8 * 7 / 15. Animals is not usually
  // defined in backstories: its base is Rand.ByCurve(LevelRandomCurve).
  for (const float years : {30.0f, 10.0f}) {
    SkillScene scene("Colonist", years);
    const float factor = years == 30.0f ? 1.0f : 0.2f + 0.8f * (7.0f / 15.0f);
    for (ThingId n = 0; n < 40; ++n) {
      Rand rand = scene.pawn_rand(n);
      for (const SkillDef& skill : scene.pack->defs<SkillDef>()) {
        Rand probe = rand;
        const float base = skill.def_name == "Animals" ? probe.by_curve(level_random_curve())
                                                       : static_cast<float>(probe.range_inclusive(0, 4));
        const float level = final_adjustment(base * factor);
        if (near_half(level)) {
          rand = probe;
          continue;
        }
        CHECK_EQ(scenario::final_level_of_skill(rand, *scene.pack, scene.pawn, skill, scene.kind_request),
                 mathf::round_to_int(level));
        CHECK_EQ(rand.draws(), probe.draws());
      }
    }
  }
}

TEST_CASE("FinalLevelOfSkill gives a newborn 0 without drawing") {
  SkillScene scene("Colonist", 0.0f);
  scene.kind_request.allowed_developmental_stages = DevelopmentalStage::Newborn;
  Rand rand = scene.pawn_rand(1);
  for (const SkillDef& skill : scene.pack->defs<SkillDef>()) {
    CHECK_EQ(scenario::final_level_of_skill(rand, *scene.pack, scene.pawn, skill, scene.kind_request), 0);
  }
  CHECK_EQ(rand.draws(), 0u);
}

// GenerateSkills' adult passions restated: 5 + Clamp(Gaussian, -4, 4) split
// into majors (1.5, on a coin flip while 1.5 remains) and minors (1), the
// forced passions in skill order, then every skill that is not blocked from
// the highest level down, with CreatePassion's majors first.
std::vector<Passion> replay_adult_passions(Rand& probe, const std::vector<int>& levels,
                                           const std::vector<bool>& forced, const std::vector<bool>& blocked) {
  int minors = 0;
  int majors = 0;
  float budget = 5.0f + std::clamp(probe.gaussian(), -4.0f, 4.0f);
  while (budget >= 1.0f) {
    if (budget >= 1.5f && probe.boolean()) {
      ++majors;
      budget -= 1.5f;
    } else {
      ++minors;
      budget -= 1.0f;
    }
  }
  std::vector<Passion> passions(levels.size(), Passion::None);
  const auto create = [&](std::size_t i, bool force) {
    if (majors > 0) {
      passions[i] = Passion::Major;
      --majors;
    } else if (minors > 0 || force) {
      passions[i] = Passion::Minor;
      --minors;
    }
  };
  for (std::size_t i = 0; i < levels.size(); ++i) {
    if (forced[i]) create(i, true);
  }
  std::vector<std::size_t> order(levels.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return levels[a] > levels[b]; });
  for (const std::size_t i : order) {
    if (!blocked[i]) create(i, false);
  }
  return passions;
}

TEST_CASE("GenerateSkills hands an adult's passions out by level after the forced ones") {
  // Four pawns: plain; TorturedArtist (forcedPassions Artistic); Brawler
  // (conflictingPassions Shooting); and AptitudeTerrible_Shooting, an active
  // gene whose passionMod drops every Shooting passion.
  enum class Setup { Plain, ForcedArtistic, ConflictingShooting, DroppedShooting };
  for (const Setup setup : {Setup::Plain, Setup::ForcedArtistic, Setup::ConflictingShooting, Setup::DroppedShooting}) {
    SkillScene scene;
    if (setup == Setup::ForcedArtistic) scene.add_trait("TorturedArtist");
    if (setup == Setup::ConflictingShooting) scene.add_trait("Brawler");
    if (setup == Setup::DroppedShooting) {
      scene.pawn.genes.push_back(GeneRecord{&scene.pack->get<GeneDef>("AptitudeTerrible_Shooting"), true, false});
    }
    const std::size_t skills = scene.pawn.skills.size();
    std::vector<bool> forced(skills, false);
    std::vector<bool> blocked(skills, false);
    for (std::size_t i = 0; i < skills; ++i) {
      const std::string_view name = scene.pawn.skills[i].def->def_name;
      forced[i] = setup == Setup::ForcedArtistic && name == "Artistic";
      blocked[i] = setup >= Setup::ConflictingShooting && name == "Shooting";
    }
    for (ThingId n = 0; n < 150; ++n) {
      for (SkillRecord& record : scene.pawn.skills) record = SkillRecord{record.def};
      Rand rand = scene.pawn_rand(n);
      Rand probe = rand;
      std::vector<int> levels;
      for (const SkillRecord& record : scene.pawn.skills) {
        levels.push_back(scenario::final_level_of_skill(probe, *scene.pack, scene.pawn, *record.def, scene.kind_request));
      }
      const std::vector<Passion> passions = replay_adult_passions(probe, levels, forced, blocked);
      scenario::generate_skills(rand, *scene.pack, scene.pawn, scene.kind_request);
      CHECK(scene.levels() == levels);
      CHECK(scene.passions() == passions);
      CHECK_EQ(rand.draws(), probe.draws());
    }
  }
}

TEST_CASE("GenerateSkills gives a child passions only at its growth birthdays") {
  // Under 13 the budget is drawn and spent only on forced passions; each growth
  // birthday reached (7 and 10 at age 10, none at age 5) draws RangeInclusive(0, 3)
  // passions, each one step up on a skill PassionOptions picks with one
  // Range(0, count) among those not yet major; then TrySimulateGrowthPoints
  // draws Range(0.2, 0.5) from age 3.
  for (const float years : {10.0f, 5.0f}) {
    SkillScene scene("Colonist", years);
    for (ThingId n = 0; n < 100; ++n) {
      for (SkillRecord& record : scene.pawn.skills) record = SkillRecord{record.def};
      Rand rand = scene.pawn_rand(n);
      Rand probe = rand;
      for (const SkillRecord& record : scene.pawn.skills) {
        static_cast<void>(scenario::final_level_of_skill(probe, *scene.pack, scene.pawn, *record.def, scene.kind_request));
      }
      float budget = 5.0f + std::clamp(probe.gaussian(), -4.0f, 4.0f);
      while (budget >= 1.0f) budget -= budget >= 1.5f && probe.boolean() ? 1.5f : 1.0f;
      std::vector<Passion> passions(scene.pawn.skills.size(), Passion::None);
      for (int birthday = 7; birthday <= static_cast<int>(years); birthday += 3) {
        const int count = probe.range_inclusive(0, 3);
        for (int k = 0; k < count; ++k) {
          std::vector<std::size_t> options;
          for (std::size_t i = 0; i < passions.size(); ++i) {
            if (passions[i] != Passion::Major) options.push_back(i);
          }
          Passion& chosen = passions[options[static_cast<std::size_t>(probe.range(0, static_cast<int>(options.size())))]];
          chosen = chosen == Passion::None ? Passion::Minor : Passion::Major;
        }
      }
      static_cast<void>(probe.range(0.2f, 0.5f));
      scenario::generate_skills(rand, *scene.pack, scene.pawn, scene.kind_request);
      CHECK(scene.passions() == passions);
      CHECK_EQ(rand.draws(), probe.draws());
    }
  }
}

TEST_CASE("the kind's skill minimums read levels with aptitudes") {
  // HasCorrectMinBestSkillLevel and HasCorrectMinTotalSkillLevels read
  // SkillRecord.Level, which adds aptitudes: AptitudeTerrible_Shooting's -8
  // turns Shooting 10 into 2.
  SkillScene scene;
  PawnKindDef kind;
  CHECK(scenario::has_correct_min_best_skill_level(*scene.pack, scene.pawn, kind));
  CHECK(scenario::has_correct_min_total_skill_levels(*scene.pack, scene.pawn, kind));
  kind.min_best_skill_level = 8;
  kind.min_total_skill_levels = 14;
  for (SkillRecord& record : scene.pawn.skills) record.level = 1;
  scene.pawn.skills.front().level = 10;
  CHECK(scenario::has_correct_min_best_skill_level(*scene.pack, scene.pawn, kind));
  CHECK(scenario::has_correct_min_total_skill_levels(*scene.pack, scene.pawn, kind));
  scene.pawn.genes.push_back(GeneRecord{&scene.pack->get<GeneDef>("AptitudeTerrible_Shooting"), true, false});
  // Best 2, total 2 + 11 = 13.
  CHECK(!scenario::has_correct_min_best_skill_level(*scene.pack, scene.pawn, kind));
  CHECK(!scenario::has_correct_min_total_skill_levels(*scene.pack, scene.pawn, kind));
  kind.min_total_skill_levels = 13;
  CHECK(scenario::has_correct_min_total_skill_levels(*scene.pack, scene.pawn, kind));
}

}  // namespace
}  // namespace rwsim::scenario_test
