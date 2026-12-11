#include "rwsim/env/tier.hpp"

#include <stdexcept>
#include <string>

namespace rwsim::env {

TierSettings TierSettings::low() {
  // Reaction a second or more, attention two or three, no coordination, high
  // execution noise, switches quickly.
  TierSettings tier;
  tier.reaction_ticks = 60;
  tier.max_enemies = 3;
  tier.max_candidates = 3;
  tier.see_intents = false;
  tier.see_plans = false;
  tier.execution_noise = 0.25f;
  tier.min_switch_ticks = 6;
  return tier;
}

TierSettings TierSettings::medium() {
  TierSettings tier;
  tier.reaction_ticks = 24;
  tier.max_enemies = 6;
  tier.max_candidates = 12;
  tier.see_intents = true;
  tier.see_plans = false;
  tier.execution_noise = 0.1f;
  tier.min_switch_ticks = 12;
  return tier;
}

TierSettings TierSettings::high() { return TierSettings{}; }

TierSettings TierSettings::unshackled() {
  TierSettings tier;
  tier.reaction_ticks = 0;
  tier.max_enemies = kMaxEnemies;
  tier.max_candidates = kMaxCandidates;
  tier.see_intents = true;
  tier.see_plans = true;
  tier.execution_noise = 0.0f;
  tier.min_switch_ticks = 0;
  return tier;
}

TierSettings tier_preset(std::string_view name) {
  if (name == "low") return TierSettings::low();
  if (name == "medium") return TierSettings::medium();
  if (name == "high") return TierSettings::high();
  if (name == "unshackled") return TierSettings::unshackled();
  throw std::invalid_argument("unknown tier preset: " + std::string(name));
}

}  // namespace rwsim::env
