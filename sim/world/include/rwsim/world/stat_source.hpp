#pragma once

// The stat query every area makes: RimWorld.StatExtension.GetStatValue and
// GetStatValueAbstract. The stats area implements it, game installs it on the
// World, and an area's tests install a fake that answers the stats they need.

#include <stdexcept>

#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

struct Thing;
struct Pawn;

struct StatSource {
  virtual ~StatSource() = default;

  // StatExtension.GetStatValue(thing, stat, applyPostProcess).
  virtual float stat_value(const Thing& thing, const StatDef& stat, bool apply_post_process) const = 0;
  // StatExtension.GetStatValueAbstract(def, stat, stuff).
  virtual float stat_value_abstract(const ThingDef& def, const StatDef& stat, const ThingDef* stuff) const = 0;
  // StatExtension.GetStatValueAbstract(abilityDef, stat, forPawn): the
  // request StatRequest.For(AbilityDef, Pawn). A source that answers no
  // ability stats (an area's fake) throws.
  virtual float stat_value_ability(const AbilityDef& def, const StatDef& stat, const Pawn* for_pawn) const {
    throw std::logic_error("this stat source evaluates no ability stats");
  }
  // stat.Worker.IsDisabledFor(thing). A source that answers no such query (an
  // area's fake) throws.
  virtual bool is_disabled_for(const Thing* thing, const StatDef& stat) const {
    throw std::logic_error("this stat source answers no IsDisabledFor");
  }
};

}  // namespace rwsim
