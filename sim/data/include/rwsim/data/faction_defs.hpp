#pragma once

// Faction definitions: RimWorld.FactionDef and the pawn group makers that turn
// raid points into pawn kinds.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/royalty_defs.hpp"

namespace rwsim {

struct PawnGroupKindDef : Def {
  static constexpr std::string_view kTypeName = "PawnGroupKindDef";

  std::string worker_class = "PawnGroupKindWorker";

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("workerClass", worker_class);
  }
};

// RimWorld.BossDef (Biotech): the pawn kind a bossgroup brings, which
// GameComponent_Bossgroup.ReservedByBossgroup keeps out of pawn groups until
// appearAfterTicks has passed.
struct BossDef : Def {
  static constexpr std::string_view kTypeName = "BossDef";

  const PawnKindDef* kind_def = nullptr;
  int appear_after_ticks = 2147483647;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("kindDef", kind_def);
    b.field("appearAfterTicks", appear_after_ticks);
  }
};

// RimWorld.PawnGenOption, written <KindName>weight</KindName>.
struct PawnGenOption {
  static constexpr KeyedElement kKeyed{"kind", "selectionWeight", true};

  const PawnKindDef* kind = nullptr;
  float selection_weight = 0.0f;

  // PawnGenOption.Cost.
  float cost() const { return kind->combat_power; }

  template <class B>
  void bind(B& b) {
    b.field("kind", kind);
    b.field("selectionWeight", selection_weight);
  }
};

// RimWorld.PawnGroupMaker.
struct PawnGroupMaker {
  const PawnGroupKindDef* kind_def = nullptr;
  float commonality = 100.0f;
  // RaidStrategyDef names; strategies are not in the pack.
  std::vector<std::string> disallowed_strategies;
  float max_total_points = 9999999.0f;
  std::vector<PawnGenOption> options;
  std::vector<PawnGenOption> traders;
  std::vector<PawnGenOption> carriers;
  std::vector<PawnGenOption> guards;

  template <class B>
  void bind(B& b) {
    b.field("kindDef", kind_def);
    b.field("commonality", commonality);
    b.field("disallowedStrategies", disallowed_strategies);
    b.field("maxTotalPoints", max_total_points);
    b.field("options", options);
    b.field("traders", traders);
    b.field("carriers", carriers);
    b.field("guards", guards);
  }
};

struct FactionDef : Def {
  static constexpr std::string_view kTypeName = "FactionDef";

  bool is_player = false;
  bool humanlike_faction = true;
  bool hidden = false;
  std::vector<PawnGroupMaker> pawn_group_makers;
  SimpleCurve raid_commonality_from_points_curve;
  bool auto_flee = true;
  FloatRange attackers_down_percentage_range_for_auto_flee{0.4f, 0.7f};
  bool can_siege = false;
  bool can_stage_attacks = false;
  bool can_use_avoid_grid = true;
  bool can_psychic_ritual_siege = false;
  float earliest_raid_days = 0.0f;
  FloatRange allowed_arrival_temperature_range{-1000.0f, 1000.0f};
  const PawnKindDef* basic_member_kind = nullptr;
  std::vector<const PawnKindDef*> fixed_leader_kinds;
  SimpleCurve max_pawn_cost_per_total_points_curve;
  std::vector<std::string> royal_title_tags;
  bool hostile_to_factionless_humanlikes = false;
  bool raids_forbidden = false;
  bool animals_flee_danger = true;
  int required_count_at_game_start = 0;
  int max_configurable_at_world_creation = -1;
  int starting_count_at_world_creation = 1;
  TechLevel tech_level = TechLevel::Undefined;
  std::vector<BackstoryCategoryFilter> backstory_filters;
  // Folded into backstory_filters by the loader (FactionDef.PostLoad).
  std::vector<std::string> backstory_categories;
  std::optional<ThingFilter> apparel_stuff_filter;
  std::optional<XenotypeSet> xenotype_set;
  // RaidStrategyDef and RaidAgeRestrictionDef names; neither is in the pack.
  std::vector<std::string> disallowed_raid_strategies;
  std::vector<std::string> disallowed_raid_age_restrictions;
  bool must_start_one_enemy = false;
  bool natural_enemy = false;
  bool permanent_enemy = false;
  bool permanent_enemy_to_everyone_except_player = false;
  std::vector<const FactionDef*> permanent_enemy_to_everyone_except;
  int max_count_at_game_start = 0;
  bool can_make_randomly = false;
  // FactionDef.RoyalTitlesAwardableInSeniorityOrderForReading, which the
  // loader fills: the awardable RoyalTitleDefs (RoyalTitleDef.Awardable)
  // sharing a tag with royalTitleTags, in database order sorted by seniority.
  std::vector<const RoyalTitleDef*> royal_titles_awardable_in_seniority_order;

  // FactionDef.HasRoyalTitles.
  bool has_royal_titles() const { return !royal_titles_awardable_in_seniority_order.empty(); }

  // FactionDef.PermanentlyHostileTo. An empty exception list stands for the
  // game's null list, which grants no exceptions.
  bool permanently_hostile_to(const FactionDef& other) const {
    if (permanent_enemy) return true;
    if (!permanent_enemy_to_everyone_except.empty()) {
      bool excepted = false;
      for (const FactionDef* except : permanent_enemy_to_everyone_except) {
        if (except == &other) excepted = true;
      }
      if (!excepted) return true;
    }
    return permanent_enemy_to_everyone_except_player && !other.is_player;
  }

  // FactionDef.RaidCommonalityFromPoints.
  float raid_commonality_from_points(float points) const {
    if (points < 0.0f || raid_commonality_from_points_curve.empty()) return 1.0f;
    return raid_commonality_from_points_curve.evaluate(points);
  }

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("isPlayer", is_player);
    b.field("humanlikeFaction", humanlike_faction);
    b.field("hidden", hidden);
    b.field("pawnGroupMakers", pawn_group_makers);
    b.field("raidCommonalityFromPointsCurve", raid_commonality_from_points_curve);
    b.field("autoFlee", auto_flee);
    b.field("attackersDownPercentageRangeForAutoFlee", attackers_down_percentage_range_for_auto_flee);
    b.field("canSiege", can_siege);
    b.field("canStageAttacks", can_stage_attacks);
    b.field("canUseAvoidGrid", can_use_avoid_grid);
    b.field("canPsychicRitualSiege", can_psychic_ritual_siege);
    b.field("earliestRaidDays", earliest_raid_days);
    b.field("allowedArrivalTemperatureRange", allowed_arrival_temperature_range);
    b.field("basicMemberKind", basic_member_kind);
    b.field("fixedLeaderKinds", fixed_leader_kinds);
    b.field("maxPawnCostPerTotalPointsCurve", max_pawn_cost_per_total_points_curve);
    b.field("royalTitleTags", royal_title_tags);
    b.field("hostileToFactionlessHumanlikes", hostile_to_factionless_humanlikes);
    b.field("raidsForbidden", raids_forbidden);
    b.field("animalsFleeDanger", animals_flee_danger);
    b.field("requiredCountAtGameStart", required_count_at_game_start);
    b.field("maxConfigurableAtWorldCreation", max_configurable_at_world_creation);
    b.field("startingCountAtWorldCreation", starting_count_at_world_creation);
    b.field("techLevel", tech_level);
    b.field("backstoryFilters", backstory_filters);
    b.field("backstoryCategories", backstory_categories);
    b.field("apparelStuffFilter", apparel_stuff_filter);
    b.field("xenotypeSet", xenotype_set);
    b.field("disallowedRaidStrategies", disallowed_raid_strategies);
    b.field("disallowedRaidAgeRestrictions", disallowed_raid_age_restrictions);
    b.field("mustStartOneEnemy", must_start_one_enemy);
    b.field("naturalEnemy", natural_enemy);
    b.field("permanentEnemy", permanent_enemy);
    b.field("permanentEnemyToEveryoneExceptPlayer", permanent_enemy_to_everyone_except_player);
    b.field("permanentEnemyToEveryoneExcept", permanent_enemy_to_everyone_except);
    b.field("maxCountAtGameStart", max_count_at_game_start);
    b.field("canMakeRandomly", can_make_randomly);
    b.ignore({"factionNameMaker", "settlementNameMaker", "playerInitialSettlementNameMaker", "fixedName",
              "listOrderPriority", "minSettlementTemperatureChanceCurve", "startingResearchTags",
              "startingTechprintsResearchTags", "recipePrerequisiteTags", "rescueesCanJoin", "pawnSingular",
              "pawnsPlural", "leaderTitle", "leaderTitleFemale", "royalFavorLabel", "royalFavorIconPath",
              "leaderForceGenerateNewPawn", "forageabilityFactor", "categoryTag",
              "dropPodActive", "dropPodIncoming", "defaultSettlementGroupKindDef", "canRequestTraders",
              "canRequestMilitaryAid", "canRequestOrbitalTrader", "canGenerateQuestSites",
              "hideGiftingInHostilityText", "arrivalModeWhitelist", "arrivalModeBlacklist", "layerWhitelist",
              "layerBlacklist", "arrivalLayerWhitelist", "arrivalLayerBlacklist", "neutralArrivalLayerWhitelist",
              "neutralArrivalLayerBlacklist", "raidArrivalLayerWhitelist", "raidArrivalLayerBlacklist",
              "settlementGenerationWeight", "generateNewLeaderFromMapMembersOnly",
              "configurationListOrderPriority", "replacesFaction", "displayInFactionSelection",
              "settlementLootMaker", "raidLootMaker", "raidLootValueFromPointsCurve",
              "caravanTraderKinds", "orbitalTraderKinds", "visitorTraderKinds", "baseTraderKinds", "melaninRange",
              "settlementTexturePath", "factionIconPath", "colorSpectrum", "royalTitleInheritanceRelations",
              "royalTitleInheritanceWorkerClass", "royalImplantRules", "renounceTitleMessage", "allowedCultures",
              "requiredMemes", "allowedMemes", "disallowedMemes", "disallowedPrecepts", "structureMemeWeights",
              "classicIdeo", "fixedIdeo", "ideoName", "hiddenIdeo", "ideoDescription", "styles", "deityPresets",
              "forcedMemes", "requiredPreceptsOnly", "dialogFactionGreetingHostile",
              "dialogFactionGreetingHostileAppreciative", "dialogFactionGreetingWary", "dialogFactionGreetingWarm",
              "dialogMilitaryAidSent", "messageDefendersAttacking"});
  }
};

}  // namespace rwsim
