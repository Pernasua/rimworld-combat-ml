#include "rwsim/scenario/pawn_skills.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/world/pawn.hpp"

namespace rwsim::scenario {
namespace {

// PawnGenerator.LevelRandomCurve, AgeSkillMaxFactorCurve, AgeSkillFactor and
// LevelFinalAdjustmentCurve.
const SimpleCurve& level_random_curve() {
  static const SimpleCurve curve(
      {{0.0f, 0.0f}, {0.5f, 150.0f}, {4.0f, 150.0f}, {5.0f, 25.0f}, {10.0f, 5.0f}, {15.0f, 0.0f}});
  return curve;
}

const SimpleCurve& age_skill_max_factor_curve() {
  static const SimpleCurve curve({{0.0f, 0.0f}, {10.0f, 0.7f}, {35.0f, 1.0f}, {60.0f, 1.6f}});
  return curve;
}

const SimpleCurve& age_skill_factor() {
  static const SimpleCurve curve({{3.0f, 0.2f}, {18.0f, 1.0f}});
  return curve;
}

const SimpleCurve& level_final_adjustment_curve() {
  static const SimpleCurve curve({{0.0f, 0.0f}, {10.0f, 10.0f}, {20.0f, 16.0f}, {27.0f, 20.0f}});
  return curve;
}

// GrowthUtility.GrowthMomentAges.
constexpr std::array<int, 3> kGrowthMomentAges{7, 10, 13};

// Pawn_SkillTracker.GetSkill.
SkillRecord& record_for(Pawn& pawn, const SkillDef& skill) {
  for (SkillRecord& record : pawn.skills) {
    if (record.def == &skill) return record;
  }
  throw std::logic_error("generate_skills: pawn has no skill record for " + skill.def_name);
}

template <class Range, class T>
bool contains(const Range& range, const T& value) {
  return std::ranges::find(range, value) != std::ranges::end(range);
}

// An active gene's passionMod drops every passion for the skill.
bool gene_drops_passion(const Pawn& pawn, const SkillDef& skill) {
  return std::ranges::any_of(pawn.genes, [&](const GeneRecord& gene) {
    return gene_active(pawn, gene) && gene.def->passion_mod.has_value() &&
           gene.def->passion_mod->mod_type == PassionModType::DropAll && gene.def->passion_mod->skill == &skill;
  });
}

// PassionExtension.IncrementPassion.
Passion increment_passion(Passion passion) {
  switch (passion) {
    case Passion::None:
      return Passion::Minor;
    case Passion::Minor:
      return Passion::Major;
    default:
      return passion;
  }
}

// ChoiceLetter_GrowthMoment.IsValidGrowthPassionOption with checkGenes.
bool valid_growth_passion_option(const DataPack& pack, const Pawn& pawn, const SkillRecord& record) {
  if (gene_drops_passion(pawn, *record.def)) return false;
  return !stats::skill_permanently_disabled(pack, pawn, *record.def) && record.passion != Passion::Major;
}

}  // namespace

int final_level_of_skill(Rand& rand, const DataPack& pack, const Pawn& pawn, const SkillDef& skill,
                         const PawnGenerationRequest& request) {
  if ((request.allowed_developmental_stages & DevelopmentalStage::Newborn) != DevelopmentalStage::None) return 0;
  float level = skill.usually_defined_in_backstories ? static_cast<float>(rand.range_inclusive(0, 4))
                                                     : rand.by_curve(level_random_curve());
  for (const BackstoryDef* backstory : {pawn.childhood, pawn.adulthood}) {
    if (backstory == nullptr) continue;
    for (const SkillGain& gain : backstory->skill_gains) {
      if (gain.skill == &skill) level += static_cast<float>(gain.amount) * rand.range(1.0f, 1.4f);
    }
  }
  for (const TraitRecord& trait : pawn.traits) {
    if (trait.suppressed) continue;
    const TraitDegreeData* data = trait.def->data_at_degree(trait.degree);
    for (const SkillGain& gain : data->skill_gains) {
      if (gain.skill == &skill) {
        level += static_cast<float>(gain.amount);
        break;
      }
    }
  }
  const float age = static_cast<float>(age_biological_years(pawn));
  level *= rand.range(1.0f, age_skill_max_factor_curve().evaluate(age));
  level *= age_skill_factor().evaluate(age);
  level = level_final_adjustment_curve().evaluate(level);
  if (level > 0.0f) level += static_cast<float>(pawn.kind_def->extra_skill_levels);
  for (const SkillRange& range : pawn.kind_def->skills) {
    if (range.skill != &skill) continue;
    if (level < static_cast<float>(range.range.min) || level > static_cast<float>(range.range.max)) {
      level = static_cast<float>(range.range.random_in_range(rand));
    }
    break;
  }
  return mathf::clamp(mathf::round_to_int(level), 0, 20);
}

void generate_skills(Rand& rand, const DataPack& pack, Pawn& pawn, const PawnGenerationRequest& request) {
  for (const SkillDef& skill : pack.defs<SkillDef>()) {
    // SkillRecord.Level's setter clamps to 0..20.
    record_for(pawn, skill).level = mathf::clamp(final_level_of_skill(rand, pack, pawn, skill, request), 0, 20);
  }
  int minor_passions = 0;
  int major_passions = 0;
  float budget = 5.0f + mathf::clamp(rand.gaussian(), -4.0f, 4.0f);
  while (budget >= 1.0f) {
    if (budget >= 1.5f && rand.boolean()) {
      ++major_passions;
      budget -= 1.5f;
    } else {
      ++minor_passions;
      budget -= 1.0f;
    }
  }
  // The local CreatePassion: a forced passion is at least minor even with the
  // minors spent, which leaves the minor count negative.
  const auto create_passion = [&](SkillRecord& record, bool force) {
    if (major_passions > 0) {
      record.passion = Passion::Major;
      --major_passions;
    } else if (minor_passions > 0 || force) {
      record.passion = Passion::Minor;
      --minor_passions;
    }
  };
  // TraitDef.RequiresPassion reads every trait, suppressed ones too.
  for (SkillRecord& record : pawn.skills) {
    if (stats::skill_totally_disabled(pack, pawn, *record.def)) continue;
    for (const TraitRecord& trait : pawn.traits) {
      if (contains(trait.def->forced_passions, record.def)) create_passion(record, true);
    }
  }
  const int age = age_biological_years(pawn);
  if (age < 13) {
    for (int year = 3; year <= age; ++year) {
      if (!contains(kGrowthMomentAges, year)) continue;
      const int passions = rand.range_inclusive(0, 3);
      for (int k = 0; k < passions; ++k) {
        // PassionOptions(pawn, 1, checkGenes: true): the valid skills in
        // database order, InRandomOrder().Take(1), whose first step is one
        // Range(0, count) when any skill is valid.
        std::vector<SkillRecord*> options;
        for (const SkillDef& skill : pack.defs<SkillDef>()) {
          SkillRecord& record = record_for(pawn, skill);
          if (valid_growth_passion_option(pack, pawn, record)) options.push_back(&record);
        }
        if (options.empty()) continue;
        SkillRecord& chosen = *options[static_cast<std::size_t>(rand.range(0, static_cast<int>(options.size())))];
        chosen.passion = increment_passion(chosen.passion);
      }
    }
    // Pawn_AgeTracker.TrySimulateGrowthPoints draws the learning level of the
    // last growth moment age reached (3, 7, 10 or 13).
    if (age >= 3) static_cast<void>(rand.range(0.2f, 0.5f));
    return;
  }
  // OrderByDescending(GetLevel(includeAptitudes: false)) is a stable sort.
  std::vector<std::pair<int, SkillRecord*>> by_level;
  for (SkillRecord& record : pawn.skills) {
    by_level.emplace_back(stats::skill_level(pack, pawn, *record.def, false), &record);
  }
  std::ranges::stable_sort(by_level, [](const auto& a, const auto& b) { return a.first > b.first; });
  for (const auto& entry : by_level) {
    SkillRecord& record = *entry.second;
    if (stats::skill_totally_disabled(pack, pawn, *record.def)) continue;
    const bool conflicts = std::ranges::any_of(pawn.traits, [&](const TraitRecord& trait) {
      return contains(trait.def->conflicting_passions, record.def);
    });
    if (!conflicts && !gene_drops_passion(pawn, *record.def)) create_passion(record, false);
  }
}

bool has_correct_min_best_skill_level(const DataPack& pack, const Pawn& pawn, const PawnKindDef& kind) {
  if (kind.min_best_skill_level <= 0) return true;
  int best = 0;
  for (const SkillRecord& record : pawn.skills) {
    best = std::max(best, stats::skill_level(pack, pawn, *record.def));
    if (best >= kind.min_best_skill_level) return true;
  }
  return false;
}

bool has_correct_min_total_skill_levels(const DataPack& pack, const Pawn& pawn, const PawnKindDef& kind) {
  if (kind.min_total_skill_levels <= 0) return true;
  int total = 0;
  for (const SkillRecord& record : pawn.skills) {
    total += stats::skill_level(pack, pawn, *record.def);
    if (total >= kind.min_total_skill_levels) return true;
  }
  return false;
}

}  // namespace rwsim::scenario
