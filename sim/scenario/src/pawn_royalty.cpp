#include "rwsim/scenario/pawn_royalty.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/royalty_defs.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {
namespace {

// TraitSet.HasTrait: an unsuppressed trait of the def.
bool has_trait(const Pawn& pawn, std::string_view def_name) {
  return std::ranges::any_of(pawn.traits, [&](const TraitRecord& trait) {
    return !trait.suppressed && trait.def->def_name == def_name;
  });
}

// RoyalTitleUtility.ShouldBecomeConceitedOnNewTitle: never for an ascetic;
// for a pawn of the player's faction (the sim has no quest lodgers) only with
// one of RoyalTitleUtility.ConceitedTraits (TraitDefOf.Abrasive, Greedy and
// Jealous); always for anyone else.
bool should_become_conceited(const World& world, const Pawn& pawn) {
  if (has_trait(pawn, "Ascetic")) return false;
  const Faction* faction = world.find_faction(pawn.faction);
  if (faction != nullptr && is_player(*faction)) {
    return has_trait(pawn, "Abrasive") || has_trait(pawn, "Greedy") || has_trait(pawn, "Jealous");
  }
  return true;
}

// FactionManager.RandomRoyalFaction: TryRandomElement over GetFactions (not
// the player's, hidden, temporary or defeated) that have royal titles. A
// scenario's factions never set their own hidden flag, so Faction.Hidden is
// the def's.
const Faction& random_royal_faction(Rand& rand, const World& world, const PawnKindDef& kind) {
  std::vector<const Faction*> royal;
  for (const Faction& faction : world.factions()) {
    if (is_player(faction) || faction.def->hidden || faction.temporary || faction.defeated) continue;
    if (faction.def->has_royal_titles()) royal.push_back(&faction);
  }
  if (royal.empty()) {
    throw std::logic_error("PawnGenerator: " + kind.def_name +
                           " is given a royal title and no faction of the World has royal titles");
  }
  return *royal[static_cast<std::size_t>(rand.range(0, static_cast<int>(royal.size())))];
}

std::string title_abilities_deferred(const PawnKindDef& kind, const RoyalTitleDef& title) {
  return kind.def_name + " is given the royal title " + title.def_name + ", which grants " +
         title.granted_abilities.front()->def_name +
         ", and the abilities of royal titles (Pawn_RoyaltyTracker.UpdateAvailableAbilities) are deferred";
}

// PawnKindDef.minTitleRequired raises a title of lower seniority, or none.
const RoyalTitleDef* raised_to_minimum(const PawnKindDef& kind, const RoyalTitleDef* title) {
  const RoyalTitleDef* minimum = kind.min_title_required;
  if (minimum != nullptr && (title == nullptr || title->seniority < minimum->seniority)) return minimum;
  return title;
}

}  // namespace

void generate_royal_title(Rand& rand, World& world, Pawn& pawn, const PawnGenerationRequest& request) {
  if (request.forbid_any_title || pawn.faction == kNoFaction ||
      (request.allowed_developmental_stages & DevelopmentalStage::Newborn) != DevelopmentalStage::None) {
    return;
  }
  const PawnKindDef& kind = *request.kind;
  const RoyalTitleDef* title = request.fixed_title;
  if (title == nullptr) {
    if (kind.title_required != nullptr) {
      title = kind.title_required;
    } else if (!kind.title_select_one.empty() && rand.chance(kind.royal_title_chance)) {
      const RoyalTitleDef* const* picked =
          rand.random_element_by_weight(kind.title_select_one, [](const RoyalTitleDef* t) { return t->commonality; });
      title = picked != nullptr ? *picked : nullptr;
    }
  }
  title = raised_to_minimum(kind, title);
  if (title == nullptr) return;
  const Faction& holder = request.faction != nullptr && request.faction->def->has_royal_titles()
                              ? *request.faction
                              : random_royal_faction(rand, world, kind);
  // Pawn_RoyaltyTracker.SetTitle (grantRewards false): a new title in the
  // faction, conceited as the pawn is when it first holds one there.
  const auto held = std::ranges::find_if(pawn.royal_titles, [&](const RoyalTitleRecord& r) {
    return r.faction == holder.id;
  });
  if (held != pawn.royal_titles.end()) {
    held->def = title;
  } else {
    pawn.royal_titles.push_back({holder.id, title, should_become_conceited(world, pawn)});
  }
  // OnPostTitleChanged's UpdateAvailableAbilities.
  if (!title->granted_abilities.empty()) {
    throw std::logic_error("PawnGenerator: " + title_abilities_deferred(kind, *title));
  }
  // HediffMaker.MakeHediff(PsychicAmplifier) on the brain, AddHediff, then
  // Hediff_Level.SetLevelTo(maxPsylinkLevel). The pawn has no psylink yet
  // (no hediff comes before the initial hediffs), so ChangePsylinkLevel adds
  // that amplifier.
  if (title->max_psylink_level > 0) {
    health::change_psylink_level(world, pawn, 1);
    health::set_psylink_level(world, pawn, title->max_psylink_level);
  }
}

const RoyalTitleDef* current_title(const Pawn& pawn, FactionId faction) {
  for (const RoyalTitleRecord& title : pawn.royal_titles) {
    if (title.faction == faction) return title.def;
  }
  return nullptr;
}

QualityCategory title_gear_quality(const Pawn& pawn, QualityCategory quality) {
  if (pawn.faction == kNoFaction) return quality;
  const RoyalTitleDef* title = current_title(pawn, pawn.faction);
  if (title == nullptr) return quality;
  return static_cast<QualityCategory>(mathf::clamp(static_cast<int>(quality),
                                                   static_cast<int>(title->required_minimum_apparel_quality),
                                                   static_cast<int>(QualityCategory::Legendary)));
}

std::vector<const RoyalTitleDef*> titles_kind_can_hold(const PawnKindDef& kind) {
  std::vector<const RoyalTitleDef*> titles;
  const auto add = [&](const RoyalTitleDef* title) {
    title = raised_to_minimum(kind, title);
    if (title != nullptr && std::ranges::find(titles, title) == titles.end()) titles.push_back(title);
  };
  if (kind.title_required != nullptr) {
    add(kind.title_required);
    return titles;
  }
  bool can_fail = true;
  if (!kind.title_select_one.empty() && kind.royal_title_chance > 0.0f) {
    for (const RoyalTitleDef* title : kind.title_select_one) {
      if (title->commonality <= 0.0f) continue;
      add(title);
      // Rand.Chance of 1 or more always passes, and a pick by positive
      // weight always finds a title.
      if (kind.royal_title_chance >= 1.0f) can_fail = false;
    }
  }
  if (can_fail) add(nullptr);
  return titles;
}

std::string deferred_title_abilities(const PawnKindDef& kind) {
  for (const RoyalTitleDef* title : titles_kind_can_hold(kind)) {
    if (!title->granted_abilities.empty()) return title_abilities_deferred(kind, *title);
  }
  return {};
}

}  // namespace rwsim::scenario
