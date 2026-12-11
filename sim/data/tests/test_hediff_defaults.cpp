// The C# default values of bare hediff structs, as the game's constructors and
// field initializers leave them before XML is applied (tools/reference/cs_fields).

#include <limits>

#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("HediffDef defaults match the C# field initializers") {
  HediffDef def;
  CHECK_EQ(def.def_name, "UnnamedDef");
  CHECK_EQ(def.hediff_class, "Hediff");
  CHECK(def.comps.empty());
  CHECK_EQ(def.initial_severity, 0.5f);
  CHECK_EQ(def.lethal_severity, -1.0f);
  CHECK(def.stages.empty());
  CHECK(!def.tendable);
  CHECK(def.is_bad);
  CHECK(def.spawn_thing_on_removed == nullptr);
  CHECK_EQ(def.chance_to_cause_no_pain, 0.0f);
  CHECK(!def.makes_sick_thought);
  CHECK(def.makes_alert);
  CHECK(def.chemical_need == nullptr);
  CHECK_EQ(def.min_severity, 0.0f);
  CHECK_EQ(def.max_severity, std::numeric_limits<float>::max());
  CHECK(!def.scenario_can_add);
  CHECK(def.hediff_givers.empty());
  CHECK(!def.cure_all_at_once_if_cured_by_item);
  CHECK(def.ever_curable_by_item);
  CHECK(def.tags.empty());
  CHECK(!def.chronic);
  CHECK(!def.keep_on_body_part_restoration);
  CHECK(!def.counts_as_added_part_or_implant);
  CHECK(!def.blocks_social_interaction);
  CHECK(!def.blocks_sleeping);
  CHECK(!def.level_is_quantity);
  CHECK(!def.prevents_crawling);
  CHECK(!def.pregnant);
  CHECK(def.remove_with_tags.empty());
  CHECK(def.only_life_threatening_to.empty());
  CHECK(def.can_affect_bionic_or_implant);
  CHECK(def.default_install_part == nullptr);
  CHECK(def.duplication_allowed);
  CHECK(!def.prevents_death);
  CHECK(!def.is_infection);
  CHECK(!def.organic_added_bodypart);
  CHECK(!def.deprioritize_healing);
  CHECK(!def.display_wound);
  CHECK(!def.injury_props.has_value());
  CHECK(!def.added_part_props.has_value());
  CHECK(def.label_noun.empty());
}

TEST_CASE("HediffDef derived properties follow the C# getters") {
  HediffDef def;
  CHECK(!def.is_addiction());
  def.hediff_class = "Hediff_Addiction";
  CHECK(def.is_addiction());

  // A hediff with no comps, givers or lethal stages can be mothballed.
  CHECK(def.always_allow_mothball());
  def.stages.emplace_back();
  CHECK(def.always_allow_mothball());
  def.stages.back().death_mtb_days = 30.0f;
  CHECK(!def.always_allow_mothball());
  def.stages.clear();
  def.hediff_givers.push_back(std::make_shared<const HediffGiver>());
  CHECK(!def.always_allow_mothball());
  def.hediff_givers.clear();

  CHECK(!def.has_comp("HediffComp_TendDuration"));
  CHECK(def.comp_props<HediffCompProperties_TendDuration>() == nullptr);
  CHECK(!def.possible_to_develop_immunity_naturally());

  auto tend = std::make_shared<HediffCompProperties_TendDuration>();
  tend->base_tend_duration_hours = 8.0f;
  def.comps.push_back(tend);
  CHECK(!def.always_allow_mothball());
  CHECK(def.has_comp("HediffComp_TendDuration"));
  CHECK(!def.has_comp("HediffComp_Immunizable"));
  REQUIRE(def.comp_props<HediffCompProperties_TendDuration>() != nullptr);
  CHECK_EQ(def.comp_props<HediffCompProperties_TendDuration>()->base_tend_duration_hours, 8.0f);
  CHECK(def.comp_props<HediffCompProperties_Immunizable>() == nullptr);

  // Immunity develops only when some immunity rate is positive.
  auto immunizable = std::make_shared<HediffCompProperties_Immunizable>();
  def.comps.push_back(immunizable);
  CHECK(def.has_comp("HediffComp_Immunizable"));
  CHECK(!def.possible_to_develop_immunity_naturally());
  immunizable->immunity_per_day_sick = 0.1f;
  CHECK(def.possible_to_develop_immunity_naturally());
  immunizable->immunity_per_day_sick = 0.0f;
  immunizable->immunity_per_day_not_sick = 0.2f;
  CHECK(def.possible_to_develop_immunity_naturally());
}

TEST_CASE("PolyBase::as casts to a final class and to a class with subclasses alike") {
  // HediffCompProperties_DisappearsDisableable is final and derives from
  // HediffCompProperties_Disappears, which is not: as<T>() answers what
  // dynamic_cast answers, for objects the loader did not make.
  const auto disableable = std::make_shared<HediffCompProperties_DisappearsDisableable>();
  const auto disappears = std::make_shared<HediffCompProperties_Disappears>();
  const auto base = std::make_shared<HediffCompProperties>();
  const HediffCompProperties& as_disableable = *disableable;
  const HediffCompProperties& as_disappears = *disappears;
  CHECK(as_disableable.as<HediffCompProperties_DisappearsDisableable>() == disableable.get());
  CHECK(as_disableable.as<HediffCompProperties_Disappears>() == disableable.get());
  CHECK(as_disableable.as<HediffCompProperties_TendDuration>() == nullptr);
  CHECK(as_disappears.as<HediffCompProperties_DisappearsDisableable>() == nullptr);
  CHECK(as_disappears.as<HediffCompProperties_Disappears>() == disappears.get());
  CHECK(base->as<HediffCompProperties_DisappearsDisableable>() == nullptr);
  CHECK(base->as<HediffCompProperties_TendDuration>() == nullptr);
  CHECK(base->as<HediffCompProperties>() == base.get());
}

TEST_CASE("HediffStage defaults match the C# field initializers") {
  HediffStage stage;
  CHECK_EQ(stage.min_severity, 0.0f);
  CHECK(stage.label.empty());
  CHECK(stage.become_visible);
  CHECK(!stage.life_threatening);
  CHECK_EQ(stage.vomit_mtb_days, -1.0f);
  CHECK_EQ(stage.death_mtb_days, -1.0f);
  CHECK(!stage.mtb_death_destroys_brain);
  CHECK_EQ(stage.pain_factor, 1.0f);
  CHECK_EQ(stage.pain_offset, 0.0f);
  CHECK_EQ(stage.total_bleed_factor, 1.0f);
  CHECK_EQ(stage.natural_healing_factor, -1.0f);
  CHECK_EQ(stage.regeneration, -1.0f);
  CHECK_EQ(stage.forget_memory_thought_mtb_days, -1.0f);
  CHECK_EQ(stage.pct_conditional_thoughts_nullified, 0.0f);
  CHECK_EQ(stage.pct_all_thought_nullification, 0.0f);
  CHECK_EQ(stage.opinion_of_others_factor, 1.0f);
  CHECK_EQ(stage.fertility_factor, 1.0f);
  CHECK_EQ(stage.hunger_rate_factor, 1.0f);
  CHECK_EQ(stage.hunger_rate_factor_offset, 0.0f);
  CHECK_EQ(stage.rest_fall_factor, 1.0f);
  CHECK_EQ(stage.rest_fall_factor_offset, 0.0f);
  CHECK_EQ(stage.social_fight_chance_factor, 1.0f);
  CHECK_EQ(stage.food_poisoning_chance_factor, 1.0f);
  CHECK_EQ(stage.mental_break_mtb_days, -1.0f);
  CHECK(!stage.blocks_mental_breaks);
  CHECK(!stage.blocks_inspirations);
  CHECK_EQ(stage.override_mood_base, -1.0f);
  CHECK_EQ(stage.severity_gain_factor, 1.0f);
  CHECK(!stage.remove_roam_mtb);
  CHECK(!stage.prevent_vacuum_burns);
  CHECK(stage.allowed_mental_break_intensities.empty());
  CHECK(stage.make_immune_to.empty());
  CHECK(stage.cap_mods.empty());
  CHECK(stage.hediff_givers.empty());
  CHECK(stage.mental_state_givers.empty());
  CHECK(stage.stat_offsets.empty());
  CHECK(stage.stat_factors.empty());
  CHECK(stage.stat_offsets_by_severity.empty());
  CHECK(stage.stat_factors_by_severity.empty());
  CHECK(stage.damage_factors.empty());
  CHECK(stage.enables_needs.empty());
  CHECK(stage.disables_needs.empty());
  CHECK(!stage.multiply_stat_changes_by_severity);
  CHECK(stage.stat_offset_effect_multiplier == nullptr);
  CHECK(stage.stat_factor_effect_multiplier == nullptr);
  CHECK(stage.capacity_factor_effect_multiplier == nullptr);
  CHECK(stage.disabled_work_tags == WorkTags::None);
  CHECK(!stage.blocks_sleeping);
  CHECK_EQ(stage.part_efficiency_offset, 0.0f);
  CHECK(!stage.part_ignore_missing_hp);
  CHECK(!stage.destroy_part);

  CHECK(!stage.affects_social_interactions());
  stage.opinion_of_others_factor = 0.5f;
  CHECK(stage.affects_social_interactions());
  CHECK(!stage.affects_memory());
  stage.forget_memory_thought_mtb_days = 2.0f;
  CHECK(stage.affects_memory());
  stage.forget_memory_thought_mtb_days = -1.0f;
  stage.pct_conditional_thoughts_nullified = 0.3f;
  CHECK(stage.affects_memory());
}

TEST_CASE("PawnCapacityModifier, InjuryProps and AddedBodyPartProps defaults") {
  PawnCapacityModifier mod;
  CHECK(mod.capacity == nullptr);
  CHECK_EQ(mod.offset, 0.0f);
  CHECK_EQ(mod.set_max, 999.0f);
  CHECK_EQ(mod.post_factor, 1.0f);
  CHECK(mod.stat_factor_mod == nullptr);
  CHECK(mod.set_max_curve_override.empty());
  CHECK(mod.set_max_curve_evaluate_stat == nullptr);
  // The sentinel 999 means no setMax unless a curve and its stat are given.
  CHECK(!mod.set_max_defined());
  mod.set_max = 0.5f;
  CHECK(mod.set_max_defined());
  mod.set_max = 999.0f;
  mod.set_max_curve_override = SimpleCurve({CurvePoint{0.0f, 1.0f}, CurvePoint{1.0f, 0.2f}});
  CHECK(!mod.set_max_defined());
  StatDef stat;
  mod.set_max_curve_evaluate_stat = &stat;
  CHECK(mod.set_max_defined());

  InjuryProps injury;
  CHECK_EQ(injury.pain_per_severity, 1.0f);
  CHECK_EQ(injury.average_pain_per_severity_permanent, 0.5f);
  CHECK_EQ(injury.bleed_rate, 0.0f);
  CHECK(!injury.can_merge);

  AddedBodyPartProps added;
  CHECK_EQ(added.part_efficiency, 1.0f);
  CHECK(added.solid);
  CHECK(!added.is_good_weapon);
  CHECK(!added.better_than_natural);

  HediffGiver giver;
  CHECK(giver.hediff == nullptr);
  CHECK(giver.parts_to_affect.empty());
  CHECK(!giver.can_affect_any_live_part);
  CHECK(giver.allow_on_lodgers);
  CHECK(giver.allow_on_quest_reward_pawns);
  CHECK(giver.allow_on_quest_reserved_pawns);
  CHECK(giver.allow_on_beggars);
  CHECK_EQ(giver.count_to_affect, 1);
}

TEST_CASE("HediffCompProperties subclasses set compClass and their defaults") {
  HediffCompProperties base;
  CHECK(base.comp_class.empty());

  HediffCompProperties_TendDuration tend;
  CHECK_EQ(tend.comp_class, "HediffComp_TendDuration");
  CHECK_EQ(tend.base_tend_duration_hours, -1.0f);
  CHECK_EQ(tend.tend_overlap_hours, 3.0f);
  CHECK(!tend.tend_all_at_once);
  CHECK_EQ(tend.disappears_at_total_tend_quality, -1);
  CHECK_EQ(tend.severity_per_day_tended, 0.0f);
  CHECK(tend.show_tend_quality);
  CHECK(tend.tend_is_permanent());
  CHECK_EQ(tend.tend_ticks_overlap(), 7500);
  tend.base_tend_duration_hours = 8.0f;
  CHECK(!tend.tend_is_permanent());
  CHECK_EQ(tend.tend_ticks_base(), 20000);
  CHECK_EQ(tend.tend_ticks_full(), 27500);

  HediffCompProperties_GetsPermanent permanent;
  CHECK_EQ(permanent.comp_class, "HediffComp_GetsPermanent");
  CHECK_EQ(permanent.become_permanent_chance_factor, 1.0f);

  HediffCompProperties_Disappears disappears;
  CHECK_EQ(disappears.comp_class, "HediffComp_Disappears");
  CHECK_EQ(disappears.disappears_after_ticks.min, 0);
  CHECK_EQ(disappears.disappears_after_ticks.max, 0);
  CHECK(!disappears.show_remaining_time);
  CHECK(disappears.required_mental_state == nullptr);
  CHECK(disappears.send_letter_on_disappear_if_dead);
  CHECK(disappears.leave_fresh_wounds);

  HediffCompProperties_Infecter infecter;
  CHECK_EQ(infecter.comp_class, "HediffComp_Infecter");
  CHECK_EQ(infecter.infection_chance, 0.5f);

  HediffCompProperties_Immunizable immunizable;
  CHECK_EQ(immunizable.comp_class, "HediffComp_Immunizable");
  CHECK_EQ(immunizable.immunity_per_day_not_sick, 0.0f);
  CHECK_EQ(immunizable.immunity_per_day_sick, 0.0f);
  CHECK_EQ(immunizable.severity_per_day_not_immune, 0.0f);
  CHECK_EQ(immunizable.severity_per_day_immune, 0.0f);
  CHECK_EQ(immunizable.severity_per_day_not_immune_random_factor.min, 1.0f);
  CHECK_EQ(immunizable.severity_per_day_not_immune_random_factor.max, 1.0f);
  CHECK(immunizable.severity_factors_from_hediffs.empty());
  CHECK(!immunizable.hidden);

  HediffDefFactor factor;
  CHECK(factor.hediff_def == nullptr);
  CHECK_EQ(factor.factor, 1.0f);

  HediffCompProperties_SeverityPerDay per_day;
  CHECK_EQ(per_day.comp_class, "HediffComp_SeverityPerDay");
  CHECK_EQ(per_day.severity_per_day, 0.0f);
  CHECK_EQ(per_day.mechanitor_factor, 1.0f);
  CHECK_EQ(per_day.reverse_severity_change_chance, 0.0f);
  CHECK_EQ(per_day.severity_per_day_range.min, 0.0f);
  CHECK_EQ(per_day.severity_per_day_range.max, 0.0f);
  CHECK_EQ(per_day.min_age, 0.0f);

  HediffCompProperties_VerbGiver verb_giver;
  CHECK_EQ(verb_giver.comp_class, "HediffComp_VerbGiver");
  CHECK(verb_giver.verbs.empty());
  CHECK(verb_giver.tools.empty());

  HediffCompProperties_Discoverable discoverable;
  CHECK_EQ(discoverable.comp_class, "HediffComp_Discoverable");
  CHECK(!discoverable.send_letter_when_discovered);

  HediffCompProperties_DisappearsOnDeath on_death;
  CHECK_EQ(on_death.comp_class, "HediffComp_DisappearsOnDeath");

  HediffCompProperties_KillAfterDays kill;
  CHECK_EQ(kill.comp_class, "HediffComp_KillAfterDays");
  CHECK_EQ(kill.days, 0);

  HediffCompProperties_ChanceToRemove chance;
  CHECK_EQ(chance.comp_class, "HediffComp_ChanceToRemove");
  CHECK_EQ(chance.interval_ticks, 0);
  CHECK_EQ(chance.chance, 0.0f);

  // as<T>() walks the hierarchy, so a subclass is also its base.
  Poly<HediffCompProperties> poly = std::make_shared<const HediffCompProperties_Infecter>();
  CHECK(poly->as<HediffCompProperties_Infecter>() != nullptr);
  CHECK(poly->as<HediffCompProperties_TendDuration>() == nullptr);
}

TEST_CASE("PawnCapacityDef defaults match the C# field initializers") {
  PawnCapacityDef def;
  CHECK_EQ(def.list_order, 0);
  CHECK_EQ(def.worker_class, "PawnCapacityWorker");
  CHECK(!def.lethal_flesh);
  CHECK(!def.lethal_mechanoids);
  CHECK_EQ(def.min_for_capable, 0.0f);
  CHECK_EQ(def.min_value, 0.0f);
  CHECK(!def.zero_if_cannot_be_awake);
}
