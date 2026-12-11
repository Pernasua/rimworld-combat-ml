#pragma once

#include <cstdint>
#include <span>

#include "ce_env_fixture.hpp"
#include "rwsim/env/mask.hpp"

namespace rwsim::env_test {

inline constexpr int kCeReloadExceptionSeed = 4;
inline constexpr int kCeReloadExceptionTick = 232;
inline constexpr int kCeReloadExceptionPawn = 102;

inline scenario::ScenarioSpec ce_reload_exception_spec() {
  return scenario::load_scenario_file(test::source_path("sim/env/tests/data/ce_reload_exception.json"), *ce_pack());
}

// The drafted rifleman waits and auto-melees the charging slasher. Its
// reload interrupts melee cooldown and CE's riposte kills it inside StartJob.
inline env::Action ce_reload_exception_action(int team, int tick, std::span<const std::uint8_t> mask,
                                              const env::ObservationSchema& schema) {
  if (team == 0 && tick == kCeReloadExceptionTick) {
    constexpr int reload_row = 2;
    REQUIRE(mask[static_cast<std::size_t>(schema.ability_mask_offset + reload_row)] != 0);
    return {env::ActionKind::UseAbility, reload_row, env::kAbilityTargetSelf};
  }
  const int melee = env::attack_option(0, env::kCeVerbSlotMelee, schema.verb_slots);
  if (team == 1 && mask[static_cast<std::size_t>(schema.attack_mask_offset + melee)] != 0) {
    return {env::ActionKind::Attack, melee};
  }
  return {env::ActionKind::Continue, -1};
}

}  // namespace rwsim::env_test
