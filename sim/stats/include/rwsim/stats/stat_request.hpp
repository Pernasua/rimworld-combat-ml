#pragma once

// RimWorld.StatRequest for things and thing defs. An AbilityDef's request is
// StatWorkerSource::stat_value_ability; royal title and terrain requests are
// out of scope: the sim evaluates no stat of a TerrainDef.
//
// StatRequest.For(thing, pawn) differs from For(thing) only in req.Pawn, which
// StatWorker reads in the ability branch alone; so the sim's callers of
// GetStatValueForPawn (VerbProperties.GetForceMissFactorFor) use for_thing.

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim::stats {

struct StatRequest {
  const Thing* thing = nullptr;
  const ThingDef* def = nullptr;
  const ThingDef* stuff = nullptr;
  // StatRequest.QualityCategory: the thing's CompQuality level, else Normal.
  QualityCategory quality = QualityCategory::Normal;

  // StatRequest.For(Thing): the thing, its def and stuff, and the quality
  // that TryGetQuality reports.
  static StatRequest for_thing(const Thing& thing) {
    return StatRequest{&thing, thing.def, thing.stuff, thing.quality.value_or(QualityCategory::Normal)};
  }
  // StatRequest.For(BuildableDef, ThingDef stuffDef, QualityCategory).
  static StatRequest for_def(const ThingDef& def, const ThingDef* stuff = nullptr,
                             QualityCategory quality = QualityCategory::Normal) {
    return StatRequest{nullptr, &def, stuff, quality};
  }

  // StatRequest.HasThing.
  bool has_thing() const { return thing != nullptr; }
};

}  // namespace rwsim::stats
