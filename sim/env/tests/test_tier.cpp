#include <stdexcept>

#include "rwsim/env/tier.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;

TEST_CASE("tier presets: unshackled lifts every limit") {
  const TierSettings tier = TierSettings::unshackled();
  CHECK_EQ(tier.reaction_ticks, 0);
  CHECK_EQ(tier.max_enemies, kMaxEnemies);
  CHECK_EQ(tier.max_candidates, kMaxCandidates);
  CHECK(tier.see_intents);
  CHECK(tier.see_plans);
  CHECK_EQ(tier.execution_noise, 0.0f);
  CHECK_EQ(tier.min_switch_ticks, 0);
}

TEST_CASE("tier presets: the readable ladder loosens from low to high") {
  const TierSettings low = TierSettings::low();
  const TierSettings medium = TierSettings::medium();
  const TierSettings high = TierSettings::high();
  CHECK(high == TierSettings{});
  // Reaction a second or more at the bottom, near zero at the top.
  CHECK(low.reaction_ticks >= 60);
  CHECK(low.reaction_ticks > medium.reaction_ticks);
  CHECK(medium.reaction_ticks > high.reaction_ticks);
  // Attention two or three at the bottom, all of them at the top.
  CHECK(low.max_enemies <= 3);
  CHECK(low.max_candidates <= 3);
  CHECK(low.max_enemies < medium.max_enemies);
  CHECK_EQ(high.max_enemies, kMaxEnemies);
  CHECK_EQ(high.max_candidates, kMaxCandidates);
  // Coordination none at the bottom, every intent and plan at the top.
  CHECK(!low.see_intents);
  CHECK(!low.see_plans);
  CHECK(high.see_intents);
  CHECK(high.see_plans);
  // Execution noise high at the bottom, almost none at the top.
  CHECK(low.execution_noise > medium.execution_noise);
  CHECK(medium.execution_noise > high.execution_noise);
  CHECK(high.execution_noise > 0.0f);
  // Discipline: switches quickly at the bottom, holds at the top.
  CHECK(low.min_switch_ticks < medium.min_switch_ticks);
  CHECK(medium.min_switch_ticks < high.min_switch_ticks);
}

TEST_CASE("tier presets: by name") {
  CHECK(tier_preset("low") == TierSettings::low());
  CHECK(tier_preset("medium") == TierSettings::medium());
  CHECK(tier_preset("high") == TierSettings::high());
  CHECK(tier_preset("unshackled") == TierSettings::unshackled());
  CHECK_THROWS_AS(tier_preset("nightmare"), std::invalid_argument);
}
