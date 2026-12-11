#pragma once

// The ruleset a fight plays under: the game's own rules, or Combat Extended's
// where CE replaces them. It is a property of the loaded pack set
// (DataPack::ruleset, read in a fight as World::ruleset): combat_extended
// exactly when one of its overlay packs declares it (docs/data-pack.md,
// "Overlay packs"). A rule that differs under a ruleset dispatches on it once,
// at the top of the rule.

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace rwsim {

enum class Ruleset : std::uint8_t {
  Vanilla,
  CombatExtended,
};

// The names the formats use (rwsim-mod-pack-1, rwsim-env-config-1,
// rwsim-scenario-1), in enum order.
inline constexpr std::array<std::string_view, 2> kRulesetNames = {"vanilla", "combat_extended"};

constexpr std::string_view ruleset_name(Ruleset ruleset) { return kRulesetNames[static_cast<std::size_t>(ruleset)]; }

// The ruleset of a name; nullopt for a name kRulesetNames lacks.
constexpr std::optional<Ruleset> ruleset_from_name(std::string_view name) {
  for (std::size_t i = 0; i < kRulesetNames.size(); ++i) {
    if (kRulesetNames[i] == name) return static_cast<Ruleset>(i);
  }
  return std::nullopt;
}

}  // namespace rwsim
