#pragma once

// Needs and thoughts: RimWorld.NeedDef, ExpectationDef, ThoughtDef and
// ThoughtStage. The sim models the mood need (Need_Mood) and the thoughts a
// fight reaches; the ai area owns the rules (ai/needs.hpp). The other needs
// (food, rest, recreation, ...) lie outside a fight; their defs bind so the
// tracker's rules see the game's whole list.

#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/simple_curve.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/comp_properties.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"

namespace rwsim {

// RimWorld.NeedDef.
struct NeedDef : Def {
  static constexpr std::string_view kTypeName = "NeedDef";

  std::string need_class;
  Intelligence min_intelligence = Intelligence::Animal;
  bool colonist_and_prisoners_only = false;
  bool player_mechs_only = false;
  bool colonists_only = false;
  bool slaves_only = false;
  bool only_if_caused_by_hediff = false;
  bool only_if_caused_by_gene = false;
  bool only_if_caused_by_trait = false;
  bool only_if_caused_by_ideo = false;
  bool never_on_prisoner = false;
  bool never_on_slave = false;
  std::vector<const RoyalTitleDef*> title_required_any;
  std::vector<const HediffDef*> hediff_required_any;
  // PreceptDef names; ideoligions are not in the pack.
  std::vector<std::string> nullifying_precepts;
  std::vector<Poly<CompProperties>> required_comps;
  DevelopmentalStage developmental_stage_filter = DevelopmentalStage::Child | DevelopmentalStage::Adult;
  bool show_on_need_list = true;
  float base_level = 0.5f;
  bool major = false;
  int list_priority = 0;
  bool show_for_caravan_members = false;
  bool scale_bar = false;
  bool show_unit_ticks = false;
  float fall_per_day = 0.5f;
  float seeker_rise_per_hour = 0.0f;
  float seeker_fall_per_hour = 0.0f;
  bool freeze_while_sleeping = false;
  bool freeze_in_mental_state = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("needClass", need_class);
    b.field("minIntelligence", min_intelligence);
    b.field("colonistAndPrisonersOnly", colonist_and_prisoners_only);
    b.field("playerMechsOnly", player_mechs_only);
    b.field("colonistsOnly", colonists_only);
    b.field("slavesOnly", slaves_only);
    b.field("onlyIfCausedByHediff", only_if_caused_by_hediff);
    b.field("onlyIfCausedByGene", only_if_caused_by_gene);
    b.field("onlyIfCausedByTrait", only_if_caused_by_trait);
    b.field("onlyIfCausedByIdeo", only_if_caused_by_ideo);
    b.field("neverOnPrisoner", never_on_prisoner);
    b.field("neverOnSlave", never_on_slave);
    b.field("titleRequiredAny", title_required_any);
    b.field("hediffRequiredAny", hediff_required_any);
    b.field("nullifyingPrecepts", nullifying_precepts);
    b.field("requiredComps", required_comps);
    b.field("developmentalStageFilter", developmental_stage_filter);
    b.field("showOnNeedList", show_on_need_list);
    b.field("baseLevel", base_level);
    b.field("major", major);
    b.field("listPriority", list_priority);
    b.field("showForCaravanMembers", show_for_caravan_members);
    b.field("scaleBar", scale_bar);
    b.field("showUnitTicks", show_unit_ticks);
    b.field("fallPerDay", fall_per_day);
    b.field("seekerRisePerHour", seeker_rise_per_hour);
    b.field("seekerFallPerHour", seeker_fall_per_hour);
    b.field("freezeWhileSleeping", freeze_while_sleeping);
    b.field("freezeInMentalState", freeze_in_mental_state);
    b.ignore({"tutorHighlightTag"});
  }
};

// RimWorld.ExpectationDef: the expectation level a pawn's colony wealth (or
// its faction, for a pawn not of the player's) gives, and the stage of the
// Expectations thought it sets.
struct ExpectationDef : Def {
  static constexpr std::string_view kTypeName = "ExpectationDef";

  int order = -1;
  int thought_stage = -1;
  float max_map_wealth = -1.0f;
  float joy_tolerance_drop_per_day = 0.0f;
  float ritual_quality_offset = 0.0f;
  int joy_kinds_needed = 0;
  bool for_roles = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("order", order);
    b.field("thoughtStage", thought_stage);
    b.field("maxMapWealth", max_map_wealth);
    b.field("joyToleranceDropPerDay", joy_tolerance_drop_per_day);
    b.field("ritualQualityOffset", ritual_quality_offset);
    b.field("joyKindsNeeded", joy_kinds_needed);
    b.field("forRoles", for_roles);
  }
};

// RimWorld.ThoughtStage. The label is read only where Thought_Memory.GroupsWith
// compares two memories' labels (whether the label names the other pawn).
struct ThoughtStage {
  std::string label;
  float base_mood_effect = 0.0f;
  float base_opinion_offset = 0.0f;
  bool visible = true;

  template <class B>
  void bind(B& b) {
    b.field("label", label);
    b.field("baseMoodEffect", base_mood_effect);
    b.field("baseOpinionOffset", base_opinion_offset);
    b.field("visible", visible);
    b.ignore({"labelSocial", "labelAbstract", "description", "untranslatedLabel", "untranslatedLabelSocial"});
  }
};

// RimWorld.ThoughtDef. A stage the XML leaves null (IsNull) is an empty
// optional, as ThoughtState.ActiveFor and the workers that index stages read it.
struct ThoughtDef : Def {
  static constexpr std::string_view kTypeName = "ThoughtDef";

  std::string thought_class;
  std::string worker_class;
  std::vector<std::optional<ThoughtStage>> stages;
  int stack_limit = 1;
  float stacked_effect_multiplier = 0.75f;
  bool stages_stack = false;
  float duration_days = 0.0f;
  bool invert = false;
  bool valid_while_despawned = false;
  const ThoughtDef* next_thought = nullptr;
  const ThoughtDef* produces_memory_thought = nullptr;
  std::vector<const TraitDef*> nullifying_traits;
  std::vector<const TraitDef*> never_nullify_if_any_trait;
  std::vector<TraitRequirement> nullifying_trait_degrees;
  // TaleDef and PreceptDef names: tales and ideoligions are not in the pack.
  std::vector<std::string> nullifying_own_tales;
  std::vector<std::string> nullifying_precepts;
  std::vector<const HediffDef*> nullifying_hediffs;
  std::vector<const GeneDef*> nullifying_genes;
  std::vector<const TraitDef*> required_traits;
  std::vector<const GeneDef*> required_genes;
  // int.MinValue: no degree required (ThoughtDef.RequiresSpecificTraitsDegree).
  int required_traits_degree = std::numeric_limits<int>::min();
  std::vector<const HediffDef*> required_hediffs;
  const StatDef* effect_multiplying_stat = nullptr;
  SimpleCurve effect_multiplying_stat_curve;
  const HediffDef* hediff = nullptr;
  const MentalStateDef* mental_state = nullptr;
  // GameConditionDef name; game conditions are not in the pack.
  std::string game_condition;
  bool nullified_if_not_colonist = false;
  const ThoughtDef* thought_to_make = nullptr;
  bool show_bubble = false;
  const ExpectationDef* min_expectation = nullptr;
  const ExpectationDef* min_expectation_for_negative_thought = nullptr;
  std::vector<const ThoughtDef*> replace_thoughts;
  DevelopmentalStage developmental_stage_filter = DevelopmentalStage::Child | DevelopmentalStage::Adult;
  const ChemicalDef* chemical_def = nullptr;
  bool lerp_mood_to_zero = false;
  int stack_limit_for_same_other_pawn = -1;
  float lerp_opinion_to_zero_after_duration_pct = 0.7f;
  DevelopmentalStage social_target_developmental_stage_filter = DevelopmentalStage::Child | DevelopmentalStage::Adult;
  bool ignore_subhumans = true;
  bool do_not_apply_to_quest_lodgers = false;
  float max_cumulated_opinion_offset = std::numeric_limits<float>::max();
  // TaleDef name.
  std::string tale_def;
  Gender gender = Gender::None;

  // ThoughtDef.DurationTicks: (int)(durationDays * 60000).
  int duration_ticks() const { return static_cast<int>(duration_days * 60000.0f); }
  // ThoughtDef.RequiresSpecificTraitsDegree.
  bool requires_specific_traits_degree() const { return required_traits_degree != std::numeric_limits<int>::min(); }

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("thoughtClass", thought_class);
    b.type_name("workerClass", worker_class);
    b.field("stages", stages);
    b.field("stackLimit", stack_limit);
    b.field("stackedEffectMultiplier", stacked_effect_multiplier);
    b.field("stagesStack", stages_stack);
    b.field("durationDays", duration_days);
    b.field("invert", invert);
    b.field("validWhileDespawned", valid_while_despawned);
    b.field("nextThought", next_thought);
    b.field("producesMemoryThought", produces_memory_thought);
    b.field("nullifyingTraits", nullifying_traits);
    b.field("neverNullifyIfAnyTrait", never_nullify_if_any_trait);
    b.field("nullifyingTraitDegrees", nullifying_trait_degrees);
    b.field("nullifyingOwnTales", nullifying_own_tales);
    b.field("nullifyingPrecepts", nullifying_precepts);
    b.field("nullifyingHediffs", nullifying_hediffs);
    b.field("nullifyingGenes", nullifying_genes);
    b.field("requiredTraits", required_traits);
    b.field("requiredGenes", required_genes);
    b.field("requiredTraitsDegree", required_traits_degree);
    b.field("requiredHediffs", required_hediffs);
    b.field("effectMultiplyingStat", effect_multiplying_stat);
    b.field("effectMultiplyingStatCurve", effect_multiplying_stat_curve);
    b.field("hediff", hediff);
    b.field("mentalState", mental_state);
    b.field("gameCondition", game_condition);
    b.field("nullifiedIfNotColonist", nullified_if_not_colonist);
    b.field("thoughtToMake", thought_to_make);
    b.field("showBubble", show_bubble);
    b.field("minExpectation", min_expectation);
    b.field("minExpectationForNegativeThought", min_expectation_for_negative_thought);
    b.field("replaceThoughts", replace_thoughts);
    b.field("developmentalStageFilter", developmental_stage_filter);
    b.field("chemicalDef", chemical_def);
    b.field("lerpMoodToZero", lerp_mood_to_zero);
    b.field("stackLimitForSameOtherPawn", stack_limit_for_same_other_pawn);
    b.field("lerpOpinionToZeroAfterDurationPct", lerp_opinion_to_zero_after_duration_pct);
    b.field("socialTargetDevelopmentalStageFilter", social_target_developmental_stage_filter);
    b.field("ignoreSubhumans", ignore_subhumans);
    b.field("doNotApplyToQuestLodgers", do_not_apply_to_quest_lodgers);
    b.field("maxCumulatedOpinionOffset", max_cumulated_opinion_offset);
    b.field("taleDef", tale_def);
    b.field("gender", gender);
    b.ignore({"icon", "labelInBracketsExtraForHediff"});
  }
};

}  // namespace rwsim
