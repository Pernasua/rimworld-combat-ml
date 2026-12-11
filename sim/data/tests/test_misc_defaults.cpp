// The C# default values of the smaller def structs, as the game's field
// initializers leave them before XML is applied (tools/reference/cs_fields).

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("SkillDef and LifeStageDef defaults match the C# field initializers") {
  SkillDef skill;
  CHECK(skill.usually_defined_in_backstories);
  CHECK(!skill.pawn_creator_summary_visible);
  CHECK(skill.disabling_work_tags == WorkTags::None);
  CHECK_EQ(skill.list_order, 0.0f);
  CHECK(!skill.never_disabled_based_on_work_types);

  LifeStageDef stage;
  CHECK(stage.visible);
  CHECK(!stage.reproductive);
  CHECK(!stage.always_downed);
  CHECK(stage.developmental_stage == DevelopmentalStage::Adult);
  CHECK_EQ(stage.worker_class, "LifeStageWorker");
  CHECK(stage.involuntary_sleep_is_negative_event);
  CHECK(stage.think_tree_main_override == nullptr);
  CHECK(stage.can_do_random_mental_breaks);
  CHECK(!stage.can_sleep_while_held);
  CHECK(stage.can_voluntarily_sleep);
  CHECK(stage.can_sleep_when_starving);
  CHECK(stage.can_initiate_social_interaction);
  CHECK_EQ(stage.equipment_draw_distance_factor, 1.0f);
  CHECK(stage.stat_offsets.empty());
  CHECK(stage.stat_factors.empty());
  CHECK_EQ(stage.body_size_factor, 1.0f);
  CHECK_EQ(stage.health_scale_factor, 1.0f);
  CHECK_EQ(stage.hunger_rate_factor, 1.0f);
  CHECK_EQ(stage.market_value_factor, 1.0f);
  CHECK_EQ(stage.food_max_factor, 1.0f);
  CHECK_EQ(stage.attach_point_scale_factor, 1.0f);
  CHECK_EQ(stage.melee_damage_factor, 1.0f);
  CHECK(stage.involuntary_sleep_mtb_days_from_rest.empty());
  CHECK(!stage.fall_asleep_max_threshold_override.has_value());
  CHECK(!stage.natural_wake_threshold_override.has_value());
}

TEST_CASE("TraitDef and TraitDegreeData defaults match the C# field initializers") {
  TraitDef def;
  CHECK(def.degree_datas.empty());
  CHECK(def.conflicting_traits.empty());
  CHECK(def.exclusion_tags.empty());
  CHECK(def.required_work_tags == WorkTags::None);
  CHECK(def.disabled_work_tags == WorkTags::None);
  CHECK(def.disable_hostility_from_faction == nullptr);
  CHECK(def.can_be_suppressed);
  CHECK_EQ(def.commonality, 1.0f);
  CHECK_EQ(def.commonality_female, -1.0f);
  CHECK(def.allow_on_hostile_spawn);
  CHECK(def.data_at_degree(0) == nullptr);

  TraitDegreeData data;
  CHECK_EQ(data.label, "");
  CHECK_EQ(data.degree, 0);
  CHECK_EQ(data.commonality, 1.0f);
  CHECK(data.think_tree == nullptr);
  CHECK(data.random_mental_state == nullptr);
  CHECK(data.random_mental_state_mtb_days_mood_curve.empty());
  CHECK(data.forced_mental_state == nullptr);
  CHECK_EQ(data.forced_mental_state_mtb_days, -1.0f);
  CHECK(data.skill_gains.empty());
  CHECK_EQ(data.social_fight_chance_factor, 1.0f);
  CHECK_EQ(data.market_value_factor_offset, 0.0f);
  CHECK_EQ(data.random_disease_mtb_days, 0.0f);
  CHECK_EQ(data.hunger_rate_factor, 1.0f);
  CHECK_EQ(data.pain_offset, 0.0f);
  CHECK_EQ(data.pain_factor, 1.0f);
  CHECK_EQ(data.mental_state_giver_class, "TraitMentalStateGiver");

  // DataAtDegree finds the matching degree and falls back to the first entry.
  def.degree_datas.push_back(TraitDegreeData{});
  def.degree_datas.back().degree = 2;
  def.degree_datas.push_back(TraitDegreeData{});
  def.degree_datas.back().degree = -1;
  REQUIRE(def.data_at_degree(-1) != nullptr);
  CHECK_EQ(def.data_at_degree(-1)->degree, -1);
  CHECK_EQ(def.data_at_degree(5)->degree, 2);
}

TEST_CASE("GeneDef defaults match the C# field initializers") {
  GeneDef def;
  CHECK_EQ(def.gene_class, "Gene");
  CHECK(def.display_category == nullptr);
  CHECK_EQ(def.display_order_in_category, 0.0f);
  CHECK(def.render_node_properties.empty());
  CHECK(def.endogene_category == EndogeneCategory::None);
  CHECK(!def.passion_mod.has_value());
  CHECK(!def.hair_color_override.has_value());
  CHECK(!def.body_type.has_value());
  CHECK(def.forced_head_types.empty());
  // GeneDef.RandomChosen: the default complexity of 1 is a biostat; without
  // biostats only a look member or a render node makes a gene random.
  CHECK(!def.is_random_chosen());
  def.biostat_cpx = 0;
  CHECK(!def.is_random_chosen());
  def.render_node_properties.emplace_back();
  CHECK(def.is_random_chosen());
  def.render_node_properties.clear();
  def.forced_head_types.push_back("Narrow");
  CHECK(def.is_random_chosen());
  def.biostat_arc = 1;
  CHECK(!def.is_random_chosen());
  def = GeneDef{};
  CHECK_EQ(GeneCategoryDef{}.display_priority_in_xenotype, 0.0f);
  CHECK(def.forced_traits.empty());
  CHECK(def.disabled_work_tags == WorkTags::None);
  CHECK_EQ(def.min_age_active, 0.0f);
  CHECK_EQ(def.lovin_mtb_factor, 1.0f);
  CHECK(!def.immune_to_tox_gas_exposure);
  CHECK(!def.water_cell_cost.has_value());
  CHECK(def.stat_offsets.empty());
  CHECK(def.conditional_stat_affecters.empty());
  CHECK_EQ(def.pain_offset, 0.0f);
  CHECK_EQ(def.pain_factor, 1.0f);
  CHECK_EQ(def.food_poisoning_chance_factor, 1.0f);
  CHECK(def.damage_factors.empty());
  CHECK(def.make_immune_to.empty());
  CHECK_EQ(def.addiction_chance_factor, 1.0f);
  CHECK_EQ(def.overdose_chance_factor, 1.0f);
  CHECK_EQ(def.tolerance_buildup_factor, 1.0f);
  CHECK(!def.sterilize);
  CHECK(def.cap_mods.empty());
  CHECK(!def.prevent_permanent_wounds);
  CHECK_EQ(def.social_fight_chance_factor, 1.0f);
  CHECK_EQ(def.aggro_mental_break_selection_chance_factor, 1.0f);
  CHECK_EQ(def.mental_break_mtb_days, 0.0f);
  CHECK_EQ(def.missing_gene_romance_chance_factor, 1.0f);
  CHECK_EQ(def.prison_break_mtb_factor, 1.0f);
  CHECK_EQ(def.biostat_cpx, 1);
  CHECK_EQ(def.biostat_met, 0);
  CHECK_EQ(def.biostat_arc, 0);
  CHECK(def.prerequisite == nullptr);
  CHECK_EQ(def.selection_weight, 1.0f);
  CHECK(def.can_generate_in_gene_set);
  CHECK_EQ(def.market_value_factor, 1.0f);
  CHECK(!def.remove_on_redress);
  CHECK(def.pass_on_directly);
  CHECK_EQ(def.selection_weight_factor_dark_skin, 1.0f);
  CHECK_EQ(def.selection_weight_cultist, 1.0f);

  GeneticTraitData trait;
  CHECK(trait.def == nullptr);
  CHECK_EQ(trait.degree, 0);
  ConditionalStatAffecter affecter;
  CHECK_EQ(affecter.class_name, "");
  CHECK(affecter.stat_factors.empty());
}

TEST_CASE("TerrainDef defaults match the C# field initializers") {
  TerrainDef def;
  CHECK(def.stat_bases.empty());
  CHECK(def.passability == Traversability::Standable);
  CHECK_EQ(def.path_cost, 0);
  CHECK(def.path_cost_ignore_repeat);
  CHECK_EQ(def.fertility, -1.0f);
  CHECK(def.cost_list.empty());
  CHECK(!def.force_passable_by_flying_pawns);
  CHECK_EQ(def.terrain_affordance_needed, "");
  CHECK(def.edge_type == TerrainEdgeType::Hard);
  CHECK_EQ(def.render_precedence, 0);
  CHECK(def.affordances.empty());
  CHECK(!def.layerable);
  CHECK(!def.take_footprints);
  CHECK(!def.natural);
  CHECK(!def.avoid_wander);
  CHECK(def.changeable);
  CHECK(def.hold_snow_or_sand);
  CHECK(!def.extinguishes_fire);
  CHECK(def.tags.empty());
  CHECK(def.tools.empty());
  CHECK_EQ(def.extra_deterioration_factor, 0.0f);
  CHECK_EQ(def.destroy_on_bomb_damage_threshold, -1.0f);
  CHECK_EQ(def.extra_drafted_perceived_path_cost, 0);
  CHECK(def.category_type == TerrainCategoryType::Misc);
  CHECK_EQ(def.burn_damage, 0);
  CHECK(def.supports_rock);
  CHECK_EQ(def.toxic_buildup_factor, 0.0f);
  CHECK(!def.exposes_to_vacuum);
  CHECK(!def.dangerous);
  CHECK(def.can_ever_terraform);
  CHECK(def.water_body_type == WaterBodyType::None);
  CHECK_EQ(def.glow_radius, 0.0f);
  CHECK(def.glow_color == ColorInt(0, 0, 0, 0));
  CHECK(!def.bridge);
  CHECK(def.can_be_polluted);
  CHECK(def.generated_filth == nullptr);

  // The tag getters read the tags list.
  CHECK(!def.is_water());
  CHECK(!def.removable());
  def.tags = {"Water", "River"};
  CHECK(def.is_water());
  CHECK(def.is_river());
  CHECK(!def.is_soil());
  def.layerable = true;
  CHECK(def.removable());
}

TEST_CASE("RoofDef, WeatherDef, ApparelLayerDef and DifficultyDef defaults") {
  RoofDef roof;
  CHECK(!roof.is_natural);
  CHECK(!roof.is_thick_roof);
  CHECK(roof.collapse_leaving_thing_def == nullptr);
  CHECK(roof.can_collapse);

  WeatherDef weather;
  CHECK_EQ(weather.duration_range.min, 16000);
  CHECK_EQ(weather.duration_range.max, 160000);
  CHECK(!weather.repeatable);
  CHECK(!weather.is_bad);
  CHECK(weather.can_occur_as_random_forced_event);
  CHECK(weather.favorability == Favorability::Neutral);
  CHECK_EQ(weather.temperature_range.min, -999.0f);
  CHECK_EQ(weather.temperature_range.max, 999.0f);
  CHECK(weather.commonality_rainfall_factor.empty());
  CHECK_EQ(weather.transition_ticks_override, 2147483647);
  CHECK_EQ(weather.rain_rate, 0.0f);
  CHECK_EQ(weather.wind_speed_factor, 1.0f);
  CHECK_EQ(weather.move_speed_multiplier, 1.0f);
  CHECK_EQ(weather.accuracy_multiplier, 1.0f);
  CHECK_EQ(weather.max_range_cap, -1.0f);
  CHECK_EQ(weather.max_glow, 1.0f);
  CHECK_EQ(weather.worker_class, "WeatherWorker");

  ApparelLayerDef layer;
  CHECK_EQ(layer.draw_order, 0);

  StuffCategoryDef stuff;
  CHECK_EQ(stuff.def_name, "UnnamedDef");
  ToolCapacityDef capacity;
  CHECK_EQ(capacity.def_name, "UnnamedDef");

  DifficultyDef difficulty;
  CHECK(!difficulty.is_extreme);
  CHECK(!difficulty.is_custom);
  CHECK_EQ(difficulty.difficulty, -1);
  CHECK_EQ(difficulty.threat_scale, 1.0f);
  CHECK(difficulty.allow_big_threats);
  CHECK(difficulty.predators_hunt_humanlikes);
  CHECK_EQ(difficulty.scaria_rot_chance, 0.0f);
  CHECK_EQ(difficulty.manhunter_chance_on_damage_factor, 1.0f);
  CHECK_EQ(difficulty.enemy_death_on_downed_chance_factor, 1.0f);
  CHECK_EQ(difficulty.adaptation_effect_factor, 1.0f);
  CHECK(difficulty.allow_traps);
  CHECK(difficulty.allow_turrets);
  CHECK(difficulty.allow_mortars);
  CHECK(!difficulty.classic_mortars);
  CHECK_EQ(difficulty.low_pop_conversion_boost, 3.0f);
  CHECK_EQ(difficulty.min_threat_points_range_ceiling, 70.0f);
  CHECK_EQ(difficulty.child_aging_rate, 4.0f);
  CHECK_EQ(difficulty.adult_aging_rate, 1.0f);
  CHECK(difficulty.unwavering_prisoners);
  CHECK_EQ(difficulty.anomaly_threats_inactive_fraction, 0.08f);
  CHECK_EQ(difficulty.anomaly_threats_active_fraction, 0.3f);
  CHECK_EQ(difficulty.study_efficiency_factor, 1.0f);
}

TEST_CASE("PathGridDef defaults") {
  PathGridDef def;
  CHECK_EQ(def.worker_type, "PathGrid");
  CHECK(!def.fence_passable);
  CHECK(!def.flying);
}
