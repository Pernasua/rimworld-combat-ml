#pragma once

// Royalty's titles: RimWorld.RoyalTitleDef, the ranks a faction with royal
// titles awards (the Empire's, from freeholder to emperor), which pawn
// generation gives the kinds that ask for one (PawnKindDef.titleRequired,
// titleSelectOne, minTitleRequired).

#include <string>
#include <string_view>
#include <vector>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def.hpp"

namespace rwsim {

struct RoyalTitleDef : Def {
  static constexpr std::string_view kTypeName = "RoyalTitleDef";

  int seniority = 0;
  int favor_cost = 0;
  float commonality = 1.0f;
  // Pawn.CombinedDisabledWorkTags adds them for a conceited holder.
  WorkTags disabled_work_tags = WorkTags::None;
  // PawnGenerator.PostProcessGeneratedGear raises the quality of a holder's
  // generated gear to it.
  QualityCategory required_minimum_apparel_quality = QualityCategory::Awful;
  // FactionDef.royalTitleTags picks a faction's titles by these.
  std::vector<std::string> tags;
  // Pawn_RoyaltyTracker.UpdateAvailableAbilities gives them to a holder.
  std::vector<const AbilityDef*> granted_abilities;
  // PawnGenerator gives a generated holder a psylink of this level.
  int max_psylink_level = 0;

  // RoyalTitleDef.Awardable.
  bool awardable() const { return favor_cost > 0; }

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("seniority", seniority);
    b.field("favorCost", favor_cost);
    b.field("commonality", commonality);
    b.field("disabledWorkTags", disabled_work_tags);
    b.field("requiredMinimumApparelQuality", required_minimum_apparel_quality);
    b.field("tags", tags);
    b.field("grantedAbilities", granted_abilities);
    b.field("maxPsylinkLevel", max_psylink_level);
    // A title's ceremony, inheritance, room, food, apparel and decree
    // expectations, its thoughts and rewards, and the permits it buys belong
    // to a colony's life and a player's requests (docs/ARCHITECTURE.md,
    // Scenario, "Out of scope").
    b.ignore({"labelFemale", "changeHeirQuestPoints", "inheritanceWorkerOverrideClass", "requiredApparel", "permits",
              "minExpectation", "disabledJoyKinds", "rewards", "suppressIdleAlert", "canBeInherited",
              "allowDignifiedMeditationFocus", "permitPointsAwarded", "awardWorkerClass", "awardThought",
              "lostThought", "throneRoomRequirements", "bedroomRequirements", "recruitmentResistanceOffset",
              "foodRequirement", "replaceOnRecruited", "decreeMtbDays", "decreeMinIntervalDays",
              "decreeMentalBreakCommonality", "decreeTags", "speechCooldown"});
  }
};

}  // namespace rwsim
