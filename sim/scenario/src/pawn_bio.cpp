#include "rwsim/scenario/pawn_bio.hpp"

#include <optional>
#include <string>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {

namespace {

BackstoryCategoryFilter category_filter(std::string category) {
  BackstoryCategoryFilter filter;
  filter.categories.push_back(std::move(category));
  return filter;
}

// PawnBioAndNameGenerator.NewbornCategoryGroup, ChildCategoryGroup and
// FallbackCategoryGroup, and LifeStageWorker_HumanlikeChild's
// ChildTribalBackstoryFilters.
const BackstoryCategoryFilter& newborn_filter() {
  static const BackstoryCategoryFilter filter = category_filter("Newborn");
  return filter;
}
const BackstoryCategoryFilter& child_filter() {
  static const BackstoryCategoryFilter filter = category_filter("Child");
  return filter;
}
const BackstoryCategoryFilter& child_tribal_filter() {
  static const BackstoryCategoryFilter filter = category_filter("ChildTribal");
  return filter;
}
const BackstoryCategoryFilter& fallback_filter() {
  static const BackstoryCategoryFilter filter = category_filter("Civil");
  return filter;
}

bool any_shared(const std::vector<std::string>& a, const std::vector<std::string>& b) {
  for (const std::string& x : a) {
    for (const std::string& y : b) {
      if (x == y) return true;
    }
  }
  return false;
}

// PawnBioAndNameGenerator.GetBackstoryCategoryFiltersFor. The game drops a
// faction filter the kind's list already holds by reference; the two defs
// never share filter objects, so the lists are joined whole.
std::vector<const BackstoryCategoryFilter*> backstory_filters_for(const World& world, const Pawn& pawn,
                                                                  const FactionDef* faction) {
  const DevelopmentalStage stage = developmental_stage(pawn);
  if ((stage & DevelopmentalStage::Baby) != DevelopmentalStage::None) return {&newborn_filter()};
  if ((stage & DevelopmentalStage::Child) != DevelopmentalStage::None) {
    if (faction != nullptr && faction == world.pack().find<FactionDef>("PlayerTribe")) return {&child_tribal_filter()};
    return {&child_filter()};
  }
  const PawnKindDef& kind = *pawn.kind_def;
  std::vector<const BackstoryCategoryFilter*> filters;
  if (!kind.backstory_filters_override.empty()) {
    for (const BackstoryCategoryFilter& filter : kind.backstory_filters_override) filters.push_back(&filter);
    return filters;
  }
  for (const BackstoryCategoryFilter& filter : kind.backstory_filters) filters.push_back(&filter);
  if (faction != nullptr) {
    for (const BackstoryCategoryFilter& filter : faction->backstory_filters) filters.push_back(&filter);
  }
  if (filters.empty()) filters.push_back(&fallback_filter());
  return filters;
}

// PawnBioAndNameGenerator.SelectionWeightFactorFromWorkTagsDisabled, as
// BackstorySelectionWeight reads it.
float backstory_selection_weight(const BackstoryDef& backstory) {
  const WorkTags tags = backstory.work_disables;
  float weight = 1.0f;
  if ((tags & WorkTags::ManualDumb) != WorkTags::None) weight *= 0.5f;
  if ((tags & WorkTags::ManualSkilled) != WorkTags::None) weight *= 1.0f;
  if ((tags & WorkTags::Violent) != WorkTags::None) weight *= 0.6f;
  if ((tags & WorkTags::Social) != WorkTags::None) weight *= 0.7f;
  if ((tags & WorkTags::Intellectual) != WorkTags::None) weight *= 0.4f;
  if ((tags & WorkTags::Firefighting) != WorkTags::None) weight *= 0.8f;
  return weight;
}

// PawnBioAndNameGenerator.FillBackstorySlotShuffled.
const BackstoryDef* fill_backstory_slot_shuffled(Rand& rand, const DataPack& pack, const Pawn& pawn,
                                                 BackstorySlot slot,
                                                 const std::vector<const BackstoryCategoryFilter*>& filters,
                                                 std::optional<BackstorySlot> must_be_compatible_to) {
  const BackstoryCategoryFilter* const* chosen =
      rand.random_element_by_weight(filters, [](const BackstoryCategoryFilter* f) { return f->commonality; });
  const BackstoryCategoryFilter& filter = chosen != nullptr ? **chosen : fallback_filter();
  std::vector<const BackstoryDef*> source;
  for (const BackstoryDef& backstory : pack.defs<BackstoryDef>()) {
    if (backstory.shuffleable && filter_matches(filter, backstory)) source.push_back(&backstory);
  }
  std::vector<const BackstoryDef*> candidates;
  for (const BackstoryDef* backstory : source) {
    if (backstory->slot != slot) continue;
    if (must_be_compatible_to.has_value()) {
      bool compatible = false;
      for (const BackstoryDef* other : source) {
        if (other->slot == *must_be_compatible_to &&
            !overlaps_with_on_any_work_type(pack, other->required_work_tags, backstory->work_disables)) {
          compatible = true;
          break;
        }
      }
      if (!compatible) continue;
    }
    candidates.push_back(backstory);
  }
  // TakeRandom(20) yields 20 picks with replacement, each drawing its index
  // as the enumeration reaches it, through a Where into the one-pass
  // reservoir of TryRandomElementByWeight; so each pick's index draw comes
  // before its reservoir draw.
  const BackstoryDef* result = nullptr;
  float total = 0.0f;
  if (!candidates.empty()) {
    for (int i = 0; i < 20; ++i) {
      const BackstoryDef* backstory = candidates[static_cast<std::size_t>(rand.range(0, static_cast<int>(candidates.size())))];
      if (slot == BackstorySlot::Adulthood && backstory->required_work_tags != WorkTags::None &&
          overlaps_with_on_any_work_type(pack, backstory->required_work_tags, pawn.childhood->work_disables)) {
        continue;
      }
      float weight = backstory_selection_weight(*backstory);
      if (weight < 0.0f) weight = 0.0f;
      if (total == 0.0f) {
        result = backstory;
        total = weight;
        continue;
      }
      if (rand.range(0.0f, total + weight) >= total) result = backstory;
      total += weight;
    }
  }
  if (total == 0.0f) {
    // The game logs an error and takes any backstory of the slot.
    std::vector<const BackstoryDef*> any;
    for (const BackstoryDef& backstory : pack.defs<BackstoryDef>()) {
      if (backstory.slot == slot) any.push_back(&backstory);
    }
    result = any.empty() ? nullptr : any[static_cast<std::size_t>(rand.range(0, static_cast<int>(any.size())))];
  }
  return result;
}

const BackstoryDef* random_backstory(Rand& rand, const std::vector<const BackstoryDef*>& list) {
  return list[static_cast<std::size_t>(rand.range(0, static_cast<int>(list.size())))];
}

}  // namespace

bool overlaps_with_on_any_work_type(const DataPack& pack, WorkTags a, WorkTags b) {
  for (const WorkTypeDef& work_type : pack.defs<WorkTypeDef>()) {
    if ((work_type.work_tags & a) != WorkTags::None && (work_type.work_tags & b) != WorkTags::None) return true;
  }
  return false;
}

bool filter_matches(const BackstoryCategoryFilter& filter, const BackstoryDef& backstory) {
  const std::vector<std::string>& spawn = backstory.spawn_categories;
  const bool childhood = backstory.slot == BackstorySlot::Childhood;
  const bool adulthood = backstory.slot == BackstorySlot::Adulthood;
  if (any_shared(spawn, filter.exclude)) return false;
  if (childhood && any_shared(spawn, filter.exclude_childhood)) return false;
  if (adulthood && any_shared(spawn, filter.exclude_adulthood)) return false;
  if (!filter.categories_childhood.empty() && childhood && !any_shared(spawn, filter.categories_childhood)) {
    return false;
  }
  if (!filter.categories_adulthood.empty() && adulthood && !any_shared(spawn, filter.categories_adulthood)) {
    return false;
  }
  if (backstory.requires_spawn_category && filter.categories.empty()) {
    if (childhood && filter.categories_childhood.empty()) return false;
    if (adulthood && filter.categories_adulthood.empty()) return false;
  }
  if (!filter.categories.empty()) return any_shared(spawn, filter.categories);
  return true;
}

const FactionDef* bio_faction_def(Rand& rand, const World& world, const PawnGenerationRequest& request) {
  if (request.faction != nullptr) return request.faction->def;
  // The one-pass reservoir over a Where with weight 1 each
  // (tryMedievalOrBetter false). Faction.Hidden falls back to the def's flag
  // when the faction sets none; the sim's flag is only ever set to true.
  const Faction* pick = nullptr;
  float total = 0.0f;
  for (const Faction& faction : world.factions()) {
    if (is_player(faction) || faction.hidden || faction.def->hidden || !faction.def->humanlike_faction ||
        faction.temporary) {
      continue;
    }
    if (total == 0.0f) {
      pick = &faction;
      total = 1.0f;
      continue;
    }
    if (rand.range(0.0f, total + 1.0f) >= total) pick = &faction;
    total += 1.0f;
  }
  if (pick != nullptr) return pick->def;
  return &world.pack().get<FactionDef>("Ancients");
}

void give_appropriate_bio(Rand& rand, const World& world, Pawn& pawn, const FactionDef* faction_type,
                          const PawnGenerationRequest& request) {
  const DataPack& pack = world.pack();
  const std::vector<const BackstoryCategoryFilter*> filters = backstory_filters_for(world, pawn, faction_type);
  const bool baby = (developmental_stage(pawn) & DevelopmentalStage::Baby) != DevelopmentalStage::None;
  if (!request.force_no_backstory && !request.only_use_forced_backstories && !baby) {
    static_cast<void>(rand.value());
  }
  // PawnBioAndNameGenerator.GiveShuffledBioTo.
  const PawnKindDef& kind = *pawn.kind_def;
  const bool adult = age_biological_years_float(pawn) >= 20.0f;
  if (request.force_no_backstory) return;
  if (!kind.fixed_child_backstories.empty()) {
    pawn.childhood = random_backstory(rand, kind.fixed_child_backstories);
  } else if (!request.only_use_forced_backstories) {
    pawn.childhood = fill_backstory_slot_shuffled(
        rand, pack, pawn, BackstorySlot::Childhood, filters,
        adult ? std::optional<BackstorySlot>(BackstorySlot::Adulthood) : std::nullopt);
  }
  if (adult && !kind.fixed_adult_backstories.empty()) {
    pawn.adulthood = random_backstory(rand, kind.fixed_adult_backstories);
  } else if (adult && !request.only_use_forced_backstories) {
    pawn.adulthood = fill_backstory_slot_shuffled(rand, pack, pawn, BackstorySlot::Adulthood, filters, std::nullopt);
  }
}

}  // namespace rwsim::scenario
