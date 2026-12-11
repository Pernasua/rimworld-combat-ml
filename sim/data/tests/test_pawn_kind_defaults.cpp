// The C# default values of bare pawn kind, backstory and faction structs, as
// the game's field initializers leave them before XML is applied
// (tools/reference/cs_fields).

#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("PawnKindDef defaults match the C# field initializers") {
  PawnKindDef def;
  CHECK_EQ(def.def_name, "UnnamedDef");
  CHECK(def.race == nullptr);
  CHECK(def.default_faction_def == nullptr);
  CHECK(def.backstory_filters.empty());
  CHECK(def.backstory_categories.empty());
  CHECK(def.forced_traits.empty());
  CHECK(def.disallowed_traits.empty());
  CHECK(!def.xenotype_set.has_value());
  CHECK(def.use_faction_xenotypes);
  CHECK(!def.is_boss);
  CHECK(def.move_speed_factor_by_terrain_tag.empty());
  CHECK_EQ(def.backstory_cryptosleep_commonality, 0.0f);
  CHECK(!def.chronological_age_range.has_value());
  CHECK_EQ(def.min_generation_age, 0);
  CHECK_EQ(def.max_generation_age, 999999);
  CHECK(!def.faction_leader);
  CHECK(!def.fixed_gender.has_value());
  CHECK(def.allow_old_age_injuries);
  CHECK(!def.pawn_group_development_stage.has_value());
  CHECK(!def.destroy_gear_on_drop);
  CHECK(def.can_strip);
  CHECK_EQ(def.defend_point_radius, -1.0f);
  CHECK(!def.faction_hostile_on_kill);
  CHECK(!def.faction_hostile_on_death);
  CHECK(!def.hostile_to_all);
  CHECK(!def.initial_resistance_range.has_value());
  CHECK(!def.initial_will_range.has_value());
  CHECK(!def.override_death_on_downed_chance.has_value());
  CHECK(!def.force_death_on_downed);
  CHECK(!def.immune_to_game_condition_effects);
  CHECK(!def.immune_to_traps);
  CHECK(def.collides_with_pawns);
  CHECK(!def.ignores_pain_shock);
  CHECK(def.can_melee_attack);
  CHECK(!def.use_fixed_rotation);
  CHECK(def.fixed_rotation == Rot4::north());
  CHECK(!def.can_open_any_door);
  CHECK(def.can_open_doors);
  CHECK(def.is_fighter);
  CHECK_EQ(def.combat_power, -1.0f);
  CHECK(def.can_arrive_manhunter);
  CHECK(!def.can_be_sapper);
  CHECK(!def.is_good_breacher);
  CHECK(def.allow_in_mech_clusters);
  CHECK_EQ(def.max_per_group, 2147483647);
  CHECK(def.can_be_scattered);
  CHECK(def.appears_randomly_in_combat_groups);
  CHECK(!def.ai_avoid_cover);
  CHECK_EQ(def.flee_health_threshold_range.min, -0.4f);
  CHECK_EQ(def.flee_health_threshold_range.max, 0.4f);
  CHECK_EQ(def.accept_arrest_chance_factor, 1.0f);
  CHECK(!def.can_use_avoid_grid);
  CHECK(def.item_quality == QualityCategory::Normal);
  CHECK(!def.force_weapon_quality.has_value());
  CHECK(!def.force_normal_gear_quality);
  CHECK_EQ(def.gear_health_range.min, 1.0f);
  CHECK_EQ(def.gear_health_range.max, 1.0f);
  CHECK_EQ(def.weapon_money.min, 0.0f);
  CHECK_EQ(def.weapon_money.max, 0.0f);
  CHECK(def.weapon_tags.empty());
  CHECK(def.weapon_stuff_override == nullptr);
  CHECK_EQ(def.apparel_money.max, 0.0f);
  CHECK(def.apparel_required.empty());
  CHECK(def.apparel_tags.empty());
  CHECK_EQ(def.apparel_allow_headgear_chance, 1.0f);
  CHECK(!def.ignore_apparel_allow_chance);
  CHECK(!def.apparel_ignore_seasons);
  CHECK(def.tech_hediffs_required.empty());
  CHECK_EQ(def.tech_hediffs_money.max, 0.0f);
  CHECK_EQ(def.tech_hediffs_chance, 0.0f);
  CHECK_EQ(def.tech_hediffs_max_amount, 1);
  CHECK_EQ(def.biocode_weapon_chance, 0.0f);
  CHECK(def.starting_hediffs.empty());
  CHECK_EQ(def.naked_chance, 0.0f);
  CHECK(def.existing_damage.empty());
  CHECK(def.min_apparel_quality == QualityCategory::Awful);
  CHECK(def.max_apparel_quality == QualityCategory::Excellent);
  CHECK(def.fixed_inventory.empty());
  CHECK(!def.inventory_options.has_value());
  CHECK_EQ(def.inv_nutrition, 0.0f);
  CHECK(def.inv_food_def == nullptr);
  CHECK_EQ(def.chemical_addiction_chance, 0.0f);
  CHECK_EQ(def.combat_enhancing_drugs_chance, 0.0f);
  CHECK_EQ(def.combat_enhancing_drugs_count.min, 0);
  CHECK_EQ(def.combat_enhancing_drugs_count.max, 0);
  CHECK(!def.trader);
  CHECK(def.skills.empty());
  CHECK(def.required_work_tags == WorkTags::None);
  CHECK(def.disabled_work_tags == WorkTags::None);
  CHECK_EQ(def.extra_skill_levels, 0);
  CHECK_EQ(def.min_total_skill_levels, 0);
  CHECK_EQ(def.min_best_skill_level, 0);
  CHECK_EQ(def.wild_group_size.min, 1);
  CHECK_EQ(def.wild_group_size.max, 1);
  CHECK_EQ(def.eco_system_weight, 1.0f);

  // RaceProps follows the race's RaceProperties once both resolve.
  CHECK(def.race_props() == nullptr);
  ThingDef race;
  def.race = &race;
  CHECK(def.race_props() == nullptr);
  race.race.emplace();
  race.race->base_health_scale = 1.75f;
  REQUIRE(def.race_props() != nullptr);
  CHECK_EQ(def.race_props()->base_health_scale, 1.75f);
}

TEST_CASE("PawnKindDef nested helper defaults") {
  TraitRequirement trait;
  CHECK(trait.def == nullptr);
  CHECK(!trait.degree.has_value());

  SkillRange skill;
  CHECK(skill.skill == nullptr);
  CHECK_EQ(skill.range.min, 1);
  CHECK_EQ(skill.range.max, 1);

  StartingHediff hediff;
  CHECK(hediff.def == nullptr);
  CHECK(!hediff.severity.has_value());
  CHECK(!hediff.chance.has_value());
  CHECK(!hediff.duration_ticks_range.has_value());

  MiscDamage damage;
  CHECK(damage.damage == nullptr);
  CHECK(damage.groups.empty());
  CHECK(!damage.chance.has_value());

  ThingDefCountClass count;
  CHECK(count.thing_def == nullptr);
  CHECK_EQ(count.count, 1);
  CHECK(!count.chance.has_value());
  CHECK(count.stuff == nullptr);
  CHECK(count.quality == QualityCategory::Normal);

  PawnInventoryOption option;
  CHECK(option.thing_def == nullptr);
  CHECK_EQ(option.count_range.min, 1);
  CHECK_EQ(option.count_range.max, 1);
  CHECK_EQ(option.choice_chance, 1.0f);
  CHECK_EQ(option.skip_chance, 0.0f);
  CHECK(option.sub_options_take_all.empty());
  CHECK(option.sub_options_choose_one.empty());

  BackstoryCategoryFilter filter;
  CHECK(filter.categories.empty());
  CHECK(filter.exclude.empty());
  CHECK_EQ(filter.commonality, 1.0f);

  // The baseliner share is what the listed xenotypes leave over.
  XenotypeSet set;
  CHECK_EQ(set.baseliner_chance(), 1.0f);
  XenotypeDef hussar;
  hussar.def_name = "Hussar";
  XenotypeDef baseliner;
  baseliner.def_name = "Baseliner";
  set.xenotype_chances.push_back(XenotypeChance{.xenotype = &hussar, .chance = 0.25f});
  set.xenotype_chances.push_back(XenotypeChance{.xenotype = &baseliner, .chance = 0.5f});
  CHECK_NEAR(set.baseliner_chance(), 0.75f, 1e-6f);
}

TEST_CASE("XenotypeDef defaults match the C# field initializers") {
  XenotypeDef def;
  CHECK(def.genes.empty());
  CHECK(!def.inheritable);
  CHECK_EQ(def.combat_power_factor, 1.0f);
  CHECK(def.can_generate_as_combatant);
  CHECK_EQ(def.factionless_generation_weight, 1.0f);
  CHECK_EQ(def.chance_to_use_name_maker, 0.0f);
  CHECK(def.forbidden_weapon_classes.empty());
  CHECK_EQ(def.generate_with_xenogerm_replicating_hediff_chance, 0.0f);
  CHECK_EQ(def.xenogerm_replicating_duration_left_days_range.min, 0.0f);
  CHECK_EQ(def.xenogerm_replicating_duration_left_days_range.max, 0.0f);
  CHECK(def.double_xenotype_chances.empty());
  CHECK_EQ(def.display_priority, 0.0f);
}

TEST_CASE("BackstoryDef defaults match the C# field initializers") {
  BackstoryDef def;
  CHECK(def.slot == BackstorySlot::Childhood);
  CHECK(def.skill_gains.empty());
  CHECK(def.work_disables == WorkTags::None);
  CHECK(def.required_work_tags == WorkTags::None);
  CHECK(def.spawn_categories.empty());
  CHECK(def.forced_traits.empty());
  CHECK(def.disallowed_traits.empty());
  CHECK(def.shuffleable);
  CHECK(!def.requires_spawn_category);

  SkillGain gain;
  CHECK(gain.skill == nullptr);
  CHECK_EQ(gain.amount, 0);
  BackstoryTrait trait;
  CHECK(trait.def == nullptr);
  CHECK_EQ(trait.degree, 0);
}

TEST_CASE("FactionDef defaults match the C# field initializers") {
  FactionDef def;
  CHECK_EQ(def.def_name, "UnnamedDef");
  CHECK(!def.is_player);
  CHECK(def.humanlike_faction);
  CHECK(!def.hidden);
  CHECK(def.pawn_group_makers.empty());
  CHECK(def.raid_commonality_from_points_curve.empty());
  CHECK(def.auto_flee);
  CHECK_EQ(def.attackers_down_percentage_range_for_auto_flee.min, 0.4f);
  CHECK_EQ(def.attackers_down_percentage_range_for_auto_flee.max, 0.7f);
  CHECK(!def.can_siege);
  CHECK(!def.can_stage_attacks);
  CHECK(def.can_use_avoid_grid);
  CHECK(!def.can_psychic_ritual_siege);
  CHECK_EQ(def.earliest_raid_days, 0.0f);
  CHECK_EQ(def.allowed_arrival_temperature_range.min, -1000.0f);
  CHECK_EQ(def.allowed_arrival_temperature_range.max, 1000.0f);
  CHECK(def.basic_member_kind == nullptr);
  CHECK(def.fixed_leader_kinds.empty());
  CHECK(def.max_pawn_cost_per_total_points_curve.empty());
  CHECK(!def.hostile_to_factionless_humanlikes);
  CHECK(!def.raids_forbidden);
  CHECK(def.animals_flee_danger);
  CHECK_EQ(def.required_count_at_game_start, 0);
  CHECK_EQ(def.max_configurable_at_world_creation, -1);
  CHECK_EQ(def.starting_count_at_world_creation, 1);
  CHECK(def.tech_level == TechLevel::Undefined);
  CHECK(def.backstory_filters.empty());
  CHECK(def.backstory_categories.empty());
  CHECK(!def.xenotype_set.has_value());
  CHECK(def.disallowed_raid_strategies.empty());
  CHECK(!def.must_start_one_enemy);
  CHECK(!def.natural_enemy);
  CHECK(!def.permanent_enemy);
  CHECK(!def.permanent_enemy_to_everyone_except_player);
  CHECK(def.permanent_enemy_to_everyone_except.empty());
  CHECK_EQ(def.max_count_at_game_start, 0);
  CHECK(!def.can_make_randomly);
}

TEST_CASE("FactionDef derived properties follow the C# getters") {
  FactionDef pirate;
  FactionDef player;
  player.is_player = true;
  FactionDef outlander;
  CHECK(!pirate.permanently_hostile_to(player));
  CHECK(!pirate.permanently_hostile_to(outlander));
  pirate.permanent_enemy = true;
  CHECK(pirate.permanently_hostile_to(player));
  pirate.permanent_enemy = false;
  pirate.permanent_enemy_to_everyone_except_player = true;
  CHECK(!pirate.permanently_hostile_to(player));
  CHECK(pirate.permanently_hostile_to(outlander));
  pirate.permanent_enemy_to_everyone_except_player = false;
  pirate.permanent_enemy_to_everyone_except.push_back(&outlander);
  CHECK(!pirate.permanently_hostile_to(outlander));
  CHECK(pirate.permanently_hostile_to(player));

  // Without a curve, or below zero points, raids are as common as ever.
  CHECK_EQ(pirate.raid_commonality_from_points(500.0f), 1.0f);
  pirate.raid_commonality_from_points_curve = SimpleCurve({{0.0f, 0.0f}, {1000.0f, 1.0f}});
  CHECK_EQ(pirate.raid_commonality_from_points(-1.0f), 1.0f);
  CHECK_NEAR(pirate.raid_commonality_from_points(500.0f), 0.5f, 1e-6f);
}

TEST_CASE("PawnGroupMaker, PawnGenOption and PawnGroupKindDef defaults") {
  PawnGroupKindDef kind;
  CHECK_EQ(kind.worker_class, "PawnGroupKindWorker");

  PawnGroupMaker maker;
  CHECK(maker.kind_def == nullptr);
  CHECK_EQ(maker.commonality, 100.0f);
  CHECK(maker.disallowed_strategies.empty());
  CHECK_EQ(maker.max_total_points, 9999999.0f);
  CHECK(maker.options.empty());
  CHECK(maker.traders.empty());
  CHECK(maker.carriers.empty());
  CHECK(maker.guards.empty());

  PawnGenOption option;
  CHECK(option.kind == nullptr);
  CHECK_EQ(option.selection_weight, 0.0f);
  PawnKindDef gunner;
  gunner.combat_power = 85.0f;
  option.kind = &gunner;
  CHECK_EQ(option.cost(), 85.0f);

  BossDef boss;
  CHECK(boss.kind_def == nullptr);
  CHECK_EQ(boss.appear_after_ticks, 2147483647);
}
