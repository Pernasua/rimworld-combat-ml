#include "rwsim/scenario/pawn_genes.hpp"

#include <utility>
#include <vector>

#include "rwsim/core/linq.hpp"
#include "rwsim/core/ranges.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/scenario/pawn_traits_and_genes.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {
namespace {

float chance_of(const XenotypeChance& entry) { return entry.chance; }

// XenotypesAvailableFor's local AddOrAdjust over the insertion-ordered
// dictionary tmpXenotypeChances.
void add_or_adjust(std::vector<XenotypeChance>& chances, const XenotypeChance& entry, const XenotypeDef& baseliner) {
  if (entry.xenotype == &baseliner) return;
  for (XenotypeChance& existing : chances) {
    if (existing.xenotype == entry.xenotype) {
      existing.chance += entry.chance;
      return;
    }
  }
  chances.push_back(entry);
}

}  // namespace

std::vector<XenotypeChance> xenotypes_available_for(const DataPack& pack, const PawnKindDef& kind,
                                                    const FactionDef* faction_def, const Faction* faction) {
  const XenotypeDef& baseliner = pack.get<XenotypeDef>("Baseliner");
  const FactionDef* def = faction != nullptr && faction->def != nullptr ? faction->def : faction_def;
  std::vector<XenotypeChance> chances;
  if (kind.use_faction_xenotypes && def != nullptr && def->xenotype_set.has_value()) {
    for (const XenotypeChance& entry : def->xenotype_set->xenotype_chances) add_or_adjust(chances, entry, baseliner);
  }
  if (kind.xenotype_set.has_value()) {
    for (const XenotypeChance& entry : kind.xenotype_set->xenotype_chances) add_or_adjust(chances, entry, baseliner);
  }
  const float rest = 1.0f - linq::sum(chances, chance_of);
  if (rest > 0.0f) chances.push_back(XenotypeChance{&baseliner, rest});
  return chances;
}

const XenotypeDef& get_xenotype_for_generated_pawn(Rand& rand, const DataPack& pack,
                                                   const PawnGenerationRequest& request) {
  const XenotypeDef& baseliner = pack.get<XenotypeDef>("Baseliner");
  if (request.forced_xenotype != nullptr) return *request.forced_xenotype;
  if (request.forced_custom_xenotype.has_value()) return baseliner;
  if (rand.chance(request.force_baseliner_chance)) return baseliner;
  if (!request.allowed_xenotypes.empty()) {
    return *request.allowed_xenotypes[static_cast<std::size_t>(
        rand.range(0, static_cast<int>(request.allowed_xenotypes.size())))];
  }
  std::vector<XenotypeChance> chances = xenotypes_available_for(pack, *request.kind, nullptr, request.faction);
  if (request.must_be_capable_of_violence) {
    std::erase_if(chances, [](const XenotypeChance& entry) { return !entry.xenotype->can_generate_as_combatant; });
  }
  // A Dictionary is not an IList, so TryRandomElementByWeight takes its
  // enumerable path.
  if (const XenotypeChance* pick = rand.try_random_element_by_weight_enumerable(chances, chance_of)) {
    return *pick->xenotype;
  }
  return baseliner;
}

const XenotypeDef& adjust_xenotype_for_factionless_pawn(Rand& rand, const DataPack& pack,
                                                        const XenotypeDef& xenotype) {
  const auto& xenotypes = pack.defs<XenotypeDef>();
  const auto weight = [](const XenotypeDef& def) { return def.factionless_generation_weight; };
  // Twice the custom xenotype count, which is 0: the draw decides nothing,
  // since TryRandomElement on the empty database fails either way.
  constexpr float kCustomWeight = 0.0f;
  static_cast<void>(rand.range(0.0f, linq::sum(xenotypes, weight) + kCustomWeight));
  if (const XenotypeDef* pick = rand.try_random_element_by_weight(xenotypes, weight)) return *pick;
  return xenotype;
}

void generate_genes(Rand& rand, World& world, TraitsAndGenes& story, const XenotypeDef& xenotype,
                    const PawnGenerationRequest& request) {
  if (!xenotype.double_xenotype_chances.empty() &&
      rand.value() < linq::sum(xenotype.double_xenotype_chances, chance_of)) {
    if (const XenotypeChance* second = rand.try_random_element_by_weight(xenotype.double_xenotype_chances, chance_of)) {
      story.set_xenotype(*second->xenotype);
    }
  }
  story.set_xenotype(xenotype);
  if (rand.value() < xenotype.generate_with_xenogerm_replicating_hediff_chance &&
      xenotype.xenogerm_replicating_duration_left_days_range != FloatRange::zero()) {
    Pawn& pawn = story.pawn();
    HediffRecord hediff = health::make_hediff(world, pawn, world.pack().get<HediffDef>("XenogermReplicating"));
    if (health::has_disappears_comp(hediff)) {
      hediff.ticks_to_disappear = mathf::floor_to_int(
          xenotype.xenogerm_replicating_duration_left_days_range.random_in_range(rand) * static_cast<float>(ticks::kPerDay));
    }
    health::add_hediff(world, pawn, std::move(hediff));
  }
  if (request.forced_custom_xenotype.has_value()) {
    for (const GeneDef* gene : request.forced_custom_xenotype->genes) {
      story.add_gene(*gene, !request.forced_custom_xenotype->inheritable);
    }
  }
  for (const GeneDef* gene : request.forced_xenogenes) story.add_gene(*gene, true);
  for (const GeneDef* gene : request.forced_endogenes) story.add_gene(*gene, false);
}

}  // namespace rwsim::scenario
