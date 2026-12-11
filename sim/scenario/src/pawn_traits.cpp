#include "rwsim/scenario/pawn_traits.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <ranges>
#include <stdexcept>
#include <vector>

#include "rwsim/core/linq.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/scenario/pawn_traits_and_genes.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/stats/traits.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {

namespace {

// GrowthUtility.GrowthMomentAges.
constexpr std::array<int, 3> kGrowthMomentAges{7, 10, 13};
// PawnGenerator.TraitsCountRange.
constexpr int kTraitsCountMin = 1;
constexpr int kTraitsCountMax = 3;
// GenerateTraits asks for the sexuality trait from this age (Biotech active).
constexpr int kSexualityTraitAge = 13;

struct SexualityTraits {
  explicit SexualityTraits(const DataPack& pack)
      : gay(pack.get<TraitDef>("Gay")), bisexual(pack.get<TraitDef>("Bisexual")), asexual(pack.get<TraitDef>("Asexual")) {}

  bool is_one(const TraitDef& def) const { return &def == &gay || &def == &bisexual || &def == &asexual; }

  const TraitDef& gay;
  const TraitDef& bisexual;
  const TraitDef& asexual;
};

bool contains(const std::vector<const TraitDef*>& defs, const TraitDef& def) {
  return std::ranges::find(defs, &def) != defs.end();
}

// PawnKindDef.disallowedTraits, and a disallowedTraitsWithDegree entry without
// a degree, forbid the trait at every degree.
bool kind_disallows_every_degree(const PawnKindDef& kind, const TraitDef& def) {
  return contains(kind.disallowed_traits, def) ||
         std::ranges::any_of(kind.disallowed_traits_with_degree, [&](const TraitRequirement& requirement) {
           return requirement.def == &def && !requirement.degree.has_value();
         });
}

// BackstoryDef.DisallowsTrait.
bool backstory_disallows(const BackstoryDef* backstory, const TraitDef& def, int degree) {
  return backstory != nullptr && std::ranges::any_of(backstory->disallowed_traits, [&](const BackstoryTrait& trait) {
           return trait.def == &def && trait.degree == degree;
         });
}

// TraitRequirement.Matches.
bool requirement_matches(const TraitRequirement& requirement, const TraitDef& def, int degree) {
  return requirement.def == &def && (!requirement.degree.has_value() || *requirement.degree == degree);
}

// Pawn_StoryTracker.DisabledWorkTagsBackstoryTraitsAndGenes: the backstories,
// the unsuppressed traits and the active genes, without the kind and hediff
// tags Pawn.CombinedDisabledWorkTags adds.
WorkTags disabled_work_tags_backstory_traits_and_genes(const Pawn& pawn) {
  WorkTags tags = WorkTags::None;
  if (pawn.childhood != nullptr) tags |= pawn.childhood->work_disables;
  if (pawn.adulthood != nullptr) tags |= pawn.adulthood->work_disables;
  for (const TraitRecord& trait : pawn.traits) {
    if (!trait.suppressed) tags |= trait.def->disabled_work_tags;
  }
  for (const GeneRecord& gene : pawn.genes) {
    if (gene_active(pawn, gene)) tags |= gene.def->disabled_work_tags;
  }
  return tags;
}

// The request terms of GenerateTraitsFor, in its order.
bool request_forbids(const World& world, const PawnGenerationRequest& request, const SexualityTraits& sexuality,
                     const TraitDef& def) {
  const PawnKindDef& kind = *request.kind;
  if (kind_disallows_every_degree(kind, def)) return true;
  if (kind.required_work_tags != WorkTags::None && (def.disabled_work_tags & kind.required_work_tags) != WorkTags::None) {
    return true;
  }
  if (&def == &sexuality.gay && !request.allow_gay) return true;
  if (contains(request.prohibited_traits, def)) return true;
  const Faction* player = world.player_faction();
  return request.faction != nullptr && player != nullptr && hostile_to(request.faction, player) &&
         !def.allow_on_hostile_spawn;
}

// The pawn terms of GenerateTraitsFor: a conflict with any trait the pawn
// holds (suppressed ones included), a required work type or work tag the pawn
// has disabled, or a forced passion on a skill its backstories, traits and
// genes disable for good. Pawn.workSettings exists for every humanlike.
bool pawn_forbids(const DataPack& pack, const TraitsAndGenes& story, const TraitDef& def) {
  const Pawn& pawn = story.pawn();
  if (std::ranges::any_of(story.traits(),
                          [&](const TraitsAndGenes::Trait& held) { return traits_conflict(def, *held.def); })) {
    return true;
  }
  if (std::ranges::any_of(def.required_work_types,
                          [&](const WorkTypeDef* work_type) { return stats::work_type_disabled(pawn, *work_type); })) {
    return true;
  }
  if (work_tag_is_disabled(pawn, def.required_work_tags)) return true;
  return std::ranges::any_of(def.forced_passions, [&](const SkillDef* skill) {
    return stats::skill_disabled_by(pack, *skill, disabled_work_tags_backstory_traits_and_genes(pawn), pawn, true);
  });
}

}  // namespace

float gender_specific_commonality(const TraitDef& def, Gender gender) {
  return gender == Gender::Female && def.commonality_female >= 0.0f ? def.commonality_female : def.commonality;
}

int random_trait_degree(Rand& rand, const TraitDef& def) {
  if (def.degree_datas.size() == 1) return def.degree_datas.front().degree;
  const TraitDegreeData* data =
      rand.random_element_by_weight(def.degree_datas, [](const TraitDegreeData& d) { return d.commonality; });
  if (data == nullptr) throw std::logic_error("TraitDef " + def.def_name + " has no degree with a positive commonality");
  return data->degree;
}

std::vector<NewTrait> generate_traits_for(Rand& rand, const World& world, const TraitsAndGenes& story, int trait_count,
                                          const PawnGenerationRequest* request, bool growth_moment_trait,
                                          BreakThresholdMemo& break_threshold_minor) {
  const DataPack& pack = world.pack();
  const Pawn& pawn = story.pawn();
  const SexualityTraits sexuality(pack);
  const StatDef& mental_break_threshold = pack.get<StatDef>("MentalBreakThreshold");
  const auto& all_traits = pack.defs<TraitDef>();
  std::vector<NewTrait> list;
  int tries = 0;
  while (std::ssize(list) < trait_count && ++tries < trait_count + 500) {
    const TraitDef* picked = rand.random_element_by_weight(
        all_traits, [&](const TraitDef& def) { return gender_specific_commonality(def, pawn.gender); });
    if (picked == nullptr) throw std::logic_error("no TraitDef has a positive commonality");
    const TraitDef& def = *picked;
    if (story.has_trait(def) ||
        std::ranges::any_of(list, [&](const NewTrait& trait) { return trait.def == &def; }) ||
        (growth_moment_trait && sexuality.is_one(def))) {
      continue;
    }
    if (request != nullptr && request_forbids(world, *request, sexuality, def)) continue;
    if (pawn_forbids(pack, story, def)) continue;
    const int degree = random_trait_degree(rand, def);
    if (backstory_disallows(pawn.childhood, def, degree) || backstory_disallows(pawn.adulthood, def, degree)) continue;
    if (std::ranges::any_of(pawn.kind_def->disallowed_traits_with_degree,
                            [&](const TraitRequirement& requirement) {
                              return requirement_matches(requirement, def, degree);
                            })) {
      continue;
    }
    if (!break_threshold_minor.has_value()) {
      break_threshold_minor = world.stats->stat_value(pawn, mental_break_threshold, true);
    }
    const TraitRecord trait{&def, degree, false};
    if ((*break_threshold_minor + stats::trait_offset_of_stat(trait, mental_break_threshold)) *
            stats::trait_multiplier_of_stat(trait, mental_break_threshold) >
        0.5f) {
      continue;
    }
    list.push_back(NewTrait{&def, degree});
  }
  return list;
}

void try_generate_sexuality_trait(Rand& rand, const World& world, TraitsAndGenes& story, bool allow_gay) {
  const DataPack& pack = world.pack();
  const SexualityTraits sexuality(pack);
  if (story.has_trait(sexuality.gay) || story.has_trait(sexuality.bisexual) || story.has_trait(sexuality.asexual)) {
    return;
  }
  const Gender gender = story.pawn().gender;
  struct Chance {
    const TraitDef* def;
    float weight;
  };
  auto others = pack.defs<TraitDef>() | std::views::filter([&](const TraitDef& def) {
                  return !story.has_trait(def) && !sexuality.is_one(def);
                });
  std::vector<Chance> chances;
  chances.push_back(
      Chance{nullptr, linq::sum(others, [&](const TraitDef& def) { return gender_specific_commonality(def, gender); })});
  if (allow_gay) chances.push_back(Chance{&sexuality.gay, gender_specific_commonality(sexuality.gay, gender)});
  chances.push_back(Chance{&sexuality.bisexual, gender_specific_commonality(sexuality.bisexual, gender)});
  chances.push_back(Chance{&sexuality.asexual, gender_specific_commonality(sexuality.asexual, gender)});
  const Chance* picked = rand.try_random_element_by_weight(chances, [](const Chance& chance) { return chance.weight; });
  if (picked == nullptr || picked->def == nullptr) return;
  story.gain_trait(*picked->def, random_trait_degree(rand, *picked->def));
}

void generate_traits(Rand& rand, const World& world, TraitsAndGenes& story, const PawnGenerationRequest& request) {
  if ((request.allowed_developmental_stages & DevelopmentalStage::Newborn) != DevelopmentalStage::None) return;
  const Pawn& pawn = story.pawn();
  for (const TraitRequirement& forced : pawn.kind_def->forced_traits) {
    story.gain_trait(*forced.def, forced.degree.value_or(0));
  }
  for (const TraitDef* forced : request.forced_traits) {
    if (forced != nullptr && !story.has_trait(*forced)) story.gain_trait(*forced, 0);
  }
  for (const BackstoryDef* backstory : {pawn.childhood, pawn.adulthood}) {
    if (backstory == nullptr) continue;
    for (const BackstoryTrait& forced : backstory->forced_traits) {
      // The game logs an error for a forced trait without a def and skips it.
      if (forced.def == nullptr) continue;
      if (kind_disallows_every_degree(*request.kind, *forced.def) || story.has_trait(*forced.def) ||
          contains(request.prohibited_traits, *forced.def)) {
        continue;
      }
      story.gain_trait(*forced.def, forced.degree);
    }
  }
  const int count = static_cast<int>(story.traits().size());
  int wanted = std::min(static_cast<int>(kGrowthMomentAges.size()), rand.range_inclusive(kTraitsCountMin, kTraitsCountMax));
  if (request.minimum_age_traits > 0) wanted = std::max(wanted, count + request.minimum_age_traits);
  if (request.maximum_age_traits >= 0) wanted = std::min(wanted, count + request.maximum_age_traits);
  const int age = age_biological_years(pawn);
  BreakThresholdMemo break_threshold_minor;
  for (int year = 3; year <= age; ++year) {
    if (std::ssize(story.traits()) >= wanted) break;
    if (std::ranges::find(kGrowthMomentAges, year) == kGrowthMomentAges.end()) continue;
    const std::vector<NewTrait> picked = generate_traits_for(rand, world, story, 1, &request, true, break_threshold_minor);
    if (!picked.empty()) story.gain_trait(*picked.front().def, picked.front().degree);
  }
  if (age >= kSexualityTraitAge) try_generate_sexuality_trait(rand, world, story, request.allow_gay);
}

}  // namespace rwsim::scenario
