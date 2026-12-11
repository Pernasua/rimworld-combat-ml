#pragma once

// The pawn's available melee verbs, which StatWorker_MeleeDPS and
// StatWorker_MeleeArmorPenetration read through
// Pawn_MeleeVerbs.GetUpdatedAvailableVerbsList. Combat owns the verbs, so it
// implements this interface and game installs it with
// StatWorkerSource::set_melee_verb_source.

#include <optional>
#include <vector>

#include "rwsim/stats/verb_stats.hpp"

namespace rwsim::stats {

// RimWorld.VerbEntry as the melee verb list holds it.
struct MeleeVerbEntry {
  // Verb.verbProps, Verb.tool and Verb.EquipmentSource (null for a body part
  // or hediff verb).
  const VerbProperties* verb_props = nullptr;
  const Tool* tool = nullptr;
  const Thing* equipment = nullptr;
  // Verb.HediffCompSource, present for a verb a hediff gives.
  std::optional<HediffVerbSource> hediff_source;
  // VerbEntry.GetSelectionWeight(null): the cached
  // VerbUtility.FinalSelectionWeight, or 0 when the verb is unusable on a
  // null target.
  float selection_weight = 0.0f;
};

struct MeleeVerbSource {
  virtual ~MeleeVerbSource() = default;
  // Pawn_MeleeVerbs.GetUpdatedAvailableVerbsList(terrainTools: false), in list
  // order.
  virtual std::vector<MeleeVerbEntry> available_melee_verbs(const Pawn& pawn) const = 0;
};

}  // namespace rwsim::stats
