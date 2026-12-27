// The C# default values of bare def structs, as the game's constructors and
// field initializers leave them before XML is applied (tools/reference/cs_fields).

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("ThingDef defaults match the C# field initializers") {
  ThingDef def;
  CHECK_EQ(def.def_name, "UnnamedDef");
  CHECK_EQ(def.index, 0xFFFF);
  CHECK(def.passability == Traversability::Standable);
  CHECK_EQ(def.path_cost, 0);
  CHECK(def.path_cost_ignore_repeat);
  CHECK(def.default_placing_rot == Rot4::north());
  CHECK(def.blocks_altitudes.empty());
  CHECK(def.altitude_layer == AltitudeLayer::Item);
  CHECK(def.thing_class.empty());
  CHECK(def.category == ThingCategory::None);
  CHECK(def.ticker_type == TickerType::Never);
  CHECK_EQ(def.stack_limit, 1);
  CHECK(def.size == IntVec2(1, 1));
  CHECK(def.destroyable);
  CHECK(def.rotatable);
  CHECK(!def.randomize_rotation_on_spawn);
  CHECK(!def.small_volume);
  CHECK(def.use_hit_points);
  CHECK(def.comps.empty());
  CHECK(!def.has_interaction_cell);
  CHECK_EQ(def.interaction_cell_offset.x, 0);
  CHECK_EQ(def.interaction_cell_offset.z, 0);
  CHECK_EQ(def.generate_commonality, 1.0f);
  CHECK_EQ(def.generate_allow_chance, 1.0f);
  CHECK_EQ(def.starting_hp_range.min, 1.0f);
  CHECK_EQ(def.starting_hp_range.max, 1.0f);
  CHECK(!def.selectable);
  CHECK(!def.holds_roof);
  CHECK(def.surface_type == SurfaceType::None);
  CHECK(!def.wipes_plants);
  CHECK(!def.block_plants);
  CHECK_EQ(def.fill_percent, 0.0f);
  CHECK(def.tradeability == Tradeability::All);
  CHECK(def.verbs.empty());
  CHECK(def.tools.empty());
  CHECK(def.equipment_type == EquipmentType::None);
  CHECK(def.tech_level == TechLevel::Undefined);
  CHECK(!def.building.has_value());
  CHECK(!def.race.has_value());
  CHECK(!def.apparel.has_value());
  CHECK(!def.projectile.has_value());
  CHECK(!def.stuff_props.has_value());
}

TEST_CASE("ThingDef derived properties follow the C# getters") {
  ThingDef def;
  // Fillage: below 0.01 none, above 0.99 full, else partial.
  CHECK(def.fillage() == FillCategory::None);
  def.fill_percent = 0.01f;
  CHECK(def.fillage() == FillCategory::Partial);
  def.fill_percent = 0.99f;
  CHECK(def.fillage() == FillCategory::Partial);
  def.fill_percent = 0.995f;
  CHECK(def.fillage() == FillCategory::Full);
  CHECK(def.make_fog());

  // A bare def is not a weapon; an Item with a tool is a melee weapon.
  CHECK(!def.is_weapon());
  def.category = ThingCategory::Item;
  def.tools.emplace_back();
  CHECK(def.is_weapon());
  CHECK(def.is_melee_weapon());
  CHECK(!def.is_ranged_weapon());
  CHECK(!def.is_weapon_using_projectiles());
  // A shooting verb makes it ranged.
  VerbProperties shoot;
  shoot.verb_class = "Verb_Shoot";
  def.verbs.push_back(shoot);
  CHECK(def.is_ranged_weapon());
  CHECK(!def.is_melee_weapon());
  CHECK(def.is_weapon_using_projectiles());
  // Apparel with verbs is not a weapon.
  def.apparel.emplace();
  CHECK(def.is_apparel());
  CHECK(!def.is_weapon());

  // VolumePerUnit is 0.1 for small-volume items and 1 otherwise.
  CHECK_EQ(def.volume_per_unit(), 1.0f);
  def.small_volume = true;
  CHECK_EQ(def.volume_per_unit(), 0.1f);

  // Doors are the Building_Door class family; a signal action is not one.
  CHECK(!def.is_door());
  def.thing_class = "Building_Door";
  CHECK(def.is_door());
  def.thing_class = "Building_MultiTileDoor";
  CHECK(def.is_door());
  def.thing_class = "SignalAction_OpenDoor";
  CHECK(!def.is_door());

  // Edifice needs a Building with building.isEdifice.
  def.category = ThingCategory::Building;
  CHECK(!def.is_edifice());
  def.building.emplace();
  CHECK(def.is_edifice());
  def.building->is_edifice = false;
  CHECK(!def.is_edifice());

  // Stat bases: the first entry for the stat, else the default.
  StatDef mass;
  mass.def_name = "Mass";
  CHECK_EQ(def.stat_base("Mass", 1.0f), 1.0f);
  def.stat_bases.push_back(StatModifier{&mass, 3.5f});
  def.stat_bases.push_back(StatModifier{&mass, 9.0f});
  CHECK_EQ(def.stat_base("Mass", 1.0f), 3.5f);
  CHECK_EQ(def.stat_base("MarketValue", 42.0f), 42.0f);
  CHECK_EQ(def.stat_base(mass), 3.5f);

  // The first comp of a class, and the shield test on blocksRangedWeapons.
  CHECK(def.comp_properties<CompProperties_Shield>() == nullptr);
  CHECK(!def.is_shield_that_blocks_ranged());
  auto shield = std::make_shared<CompProperties_Shield>();
  def.comps.push_back(std::make_shared<CompProperties>());
  def.comps.push_back(shield);
  CHECK(def.comp_properties<CompProperties_Shield>() == shield.get());
  CHECK(def.is_shield_that_blocks_ranged());
  CHECK_EQ(def.comps[0]->comp_class, "ThingComp");
  CHECK_EQ(shield->comp_class, "CompShield");
}

TEST_CASE("ThingDef MadeFromStuff and BlocksPlanting follow the C# getters") {
  ThingDef def;
  // MadeFromStuff: any stuffCategories entry.
  CHECK(!def.made_from_stuff());
  def.stuff_categories.push_back(nullptr);
  CHECK(def.made_from_stuff());

  // BlocksPlanting(canWipePlants: false): blockPlants, a plant, any fillage or
  // an edifice block; a building that supports plants (sowTag) or is an
  // attachment never does.
  ThingDef item;
  item.category = ThingCategory::Item;
  CHECK(!item.blocks_planting());
  item.block_plants = true;
  CHECK(item.blocks_planting());
  ThingDef plant;
  plant.category = ThingCategory::Plant;
  CHECK(plant.blocks_planting());
  ThingDef sandbag;
  sandbag.category = ThingCategory::Building;
  sandbag.fill_percent = 0.5f;
  sandbag.building.emplace();
  sandbag.building->is_edifice = false;
  CHECK(sandbag.blocks_planting());
  sandbag.fill_percent = 0.0f;
  CHECK(!sandbag.blocks_planting());
  sandbag.building->is_edifice = true;
  CHECK(sandbag.blocks_planting());
  CHECK(!sandbag.building->supports_plants());
  sandbag.building->sow_tag = "Hydroponic";
  CHECK(sandbag.building->supports_plants());
  CHECK(!sandbag.blocks_planting());
  sandbag.building->sow_tag.reset();
  sandbag.building->is_attachment = true;
  CHECK(!sandbag.blocks_planting());
}

TEST_CASE("VerbProperties defaults match the C# field initializers") {
  VerbProperties verb;
  CHECK(verb.category == VerbCategory::Misc);
  CHECK_EQ(verb.verb_class, "Verb");
  CHECK(verb.is_primary);
  CHECK(verb.violent);
  CHECK_EQ(verb.min_range, 0.0f);
  CHECK_EQ(verb.range, 1.42f);
  CHECK_EQ(verb.burst_shot_count, 1);
  CHECK_EQ(verb.ticks_between_burst_shots, 15);
  CHECK_EQ(verb.noise_radius, 3.0f);
  CHECK(!verb.has_standard_command);
  CHECK(verb.targetable);
  CHECK(verb.require_line_of_sight);
  CHECK(verb.force_normal_time_speed);
  CHECK(verb.stop_burst_without_los);
  CHECK(!verb.surprise_attack.has_value());
  CHECK_EQ(verb.commonality, 1.0f);
  CHECK(verb.min_intelligence == Intelligence::Animal);
  CHECK_EQ(verb.warmup_time, 0.0f);
  CHECK_EQ(verb.default_cooldown_time, 0.0f);
  CHECK(verb.draw_aim_pie);
  CHECK(verb.melee_damage_def == nullptr);
  CHECK_EQ(verb.melee_damage_base_amount, 1);
  CHECK_EQ(verb.melee_armor_penetration_base, -1.0f);
  CHECK(verb.ai_is_weapon);
  CHECK(!verb.ai_is_building_destroyer);
  CHECK_EQ(verb.ai_avoid_friendly_fire_radius, 0.0f);
  CHECK(verb.default_projectile == nullptr);
  CHECK_EQ(verb.forced_miss_radius, 0.0f);
  CHECK_EQ(verb.forced_miss_radius_classic_mortars, -1.0f);
  CHECK(!verb.is_mortar);
  CHECK_EQ(verb.accuracy_touch, 1.0f);
  CHECK_EQ(verb.accuracy_short, 1.0f);
  CHECK_EQ(verb.accuracy_medium, 1.0f);
  CHECK_EQ(verb.accuracy_long, 1.0f);
  CHECK(verb.can_go_wild);
  CHECK_EQ(verb.beam_width, 1.0f);
  CHECK_EQ(verb.beam_fire_size_range.min, 0.0f);
  CHECK_EQ(verb.beam_fire_size_range.max, 1.0f);
  CHECK_EQ(verb.spray_thickness_cells, 1);
  CHECK(verb.fly_with_carried_thing);

  // TargetingParameters: pawns, buildings, animals, humans, mechs, subhumans,
  // entities and bloodfeeders are targetable by default; locations are not.
  CHECK(!verb.target_params.can_target_locations);
  CHECK(verb.target_params.can_target_pawns);
  CHECK(verb.target_params.can_target_buildings);
  CHECK(!verb.target_params.can_target_items);
  CHECK(verb.target_params.can_target_animals);
  CHECK(verb.target_params.can_target_humans);
  CHECK(verb.target_params.can_target_mechs);
  CHECK(verb.target_params.can_target_subhumans);
  CHECK(verb.target_params.can_target_entities);
  CHECK(verb.target_params.map_object_targets_must_be_auto_attackable);
  CHECK(verb.target_params.can_target_bloodfeeders);
  CHECK(verb.target_params.thing_category == ThingCategory::None);
  CHECK_EQ(verb.target_params.map_bounds_contracted_by, 0);

  // The class family tests behind IsMeleeAttack and LaunchesProjectile.
  CHECK(!verb.is_melee_attack());
  CHECK(!verb.launches_projectile());
  verb.verb_class = "Verb_MeleeAttackDamage";
  CHECK(verb.is_melee_attack());
  verb.verb_class = "Verb_MeleeApplyHediff";
  CHECK(verb.is_melee_attack());
  verb.verb_class = "Verb_Shoot";
  CHECK(!verb.is_melee_attack());
  CHECK(verb.launches_projectile());
  verb.verb_class = "Verb_LaunchProjectileStaticOneUse";
  CHECK(verb.launches_projectile());
  CHECK(verb.ranged());
  for (const auto* name : {"Verb_ShootBeam", "Verb_SpewFire", "Verb_ArcSprayIncinerator", "Verb_ArcSprayProjectile"}) {
    verb.verb_class = name;
    CHECK(!verb.launches_projectile());
    CHECK(verb.ranged());
  }
  verb.verb_class = "Verb_CastAbility";
  CHECK(!verb.ranged());
}

TEST_CASE("Tool defaults match the C# field initializers") {
  Tool tool;
  CHECK(tool.id.empty());
  CHECK(tool.label.empty());
  CHECK(tool.label_used_in_logging);
  CHECK(tool.capacities.empty());
  CHECK_EQ(tool.power, 0.0f);
  CHECK_EQ(tool.armor_penetration, -1.0f);
  CHECK_EQ(tool.cooldown_time, 0.0f);
  CHECK(!tool.surprise_attack.has_value());
  CHECK(tool.hediff == nullptr);
  CHECK_EQ(tool.chance_factor, 1.0f);
  CHECK(!tool.always_treat_as_weapon);
  CHECK(tool.extra_melee_damages.empty());
  CHECK(tool.linked_body_parts_group == nullptr);
  CHECK(!tool.ensure_linked_body_parts_group_always_usable);
}

TEST_CASE("ProjectileProperties defaults match the C# field initializers") {
  ProjectileProperties projectile;
  CHECK_EQ(projectile.speed, 5.0f);
  CHECK(!projectile.fly_overhead);
  CHECK(!projectile.always_free_intercept);
  CHECK(projectile.damage_def == nullptr);
  CHECK_EQ(projectile.damage_amount_base, -1);
  CHECK_EQ(projectile.armor_penetration_base, -1.0f);
  CHECK_EQ(projectile.stopping_power, 0.5f);
  CHECK(projectile.extra_damages.empty());
  CHECK_EQ(projectile.arc_height_factor, 0.0f);
  CHECK_EQ(projectile.explosion_radius, 0.0f);
  CHECK_EQ(projectile.explosion_delay, 0);
  CHECK_EQ(projectile.pre_explosion_spawn_chance, 1.0f);
  CHECK_EQ(projectile.pre_explosion_spawn_thing_count, 1);
  CHECK_EQ(projectile.post_explosion_spawn_chance, 1.0f);
  CHECK_EQ(projectile.post_explosion_spawn_thing_count, 1);
  CHECK(!projectile.post_explosion_gas_type.has_value());
  CHECK(!projectile.apply_damage_to_explosion_cells_neighbors);
  CHECK_EQ(projectile.explosion_chance_to_start_fire, 0.0f);
  CHECK(!projectile.explosion_damage_falloff);
  CHECK_EQ(projectile.filth_chance, 1.0f);
  CHECK_EQ(projectile.num_extra_hit_cells, 0);
  CHECK(!projectile.ai_is_incendiary);
}

TEST_CASE("RaceProperties defaults match the C# field initializers") {
  RaceProperties race;
  CHECK(race.intelligence == Intelligence::Animal);
  CHECK(race.flesh_type == nullptr);
  CHECK(race.has_genders);
  CHECK(race.force_gender == Gender::None);
  CHECK(race.needs_rest);
  CHECK(race.think_tree_main == nullptr);
  CHECK(race.food_type == FoodTypeFlags::None);
  CHECK(race.body == nullptr);
  REQUIRE(race.death_action != nullptr);
  CHECK_EQ(race.death_action->worker_class, "DeathActionWorker_Simple");
  CHECK_EQ(race.death_action->class_name, "DeathActionProperties");
  CHECK_EQ(race.life_expectancy, 10.0f);
  CHECK(!race.roam_mtb_days.has_value());
  CHECK(race.can_open_factionless_doors);
  CHECK(!race.always_violent);
  CHECK_EQ(race.bleed_rate_factor, 1.0f);
  CHECK(!race.predator);
  CHECK_EQ(race.max_prey_body_size, 99999.0f);
  CHECK_EQ(race.petness, 0.0f);
  CHECK_EQ(race.manhunter_on_damage_chance, 0.0f);
  CHECK(race.can_be_predator_prey);
  CHECK(!race.disable_ignite_verb);
  CHECK_EQ(race.max_mech_energy, 100);
  CHECK_EQ(race.mech_fixed_skill_level, 10);
  CHECK(!race.bullet_stagger_delay_ticks.has_value());
  CHECK_EQ(race.base_body_size, 1.0f);
  CHECK_EQ(race.base_health_scale, 1.0f);
  CHECK_EQ(race.base_hunger_rate, 1.0f);
  CHECK(race.life_stage_ages.empty());
  CHECK(race.has_corpse);

  // Derived: an unset flesh type is Normal (organic), so a bare race is an animal.
  CHECK(!race.humanlike());
  CHECK(!race.tool_user());
  CHECK(race.is_flesh());
  CHECK(!race.is_mechanoid());
  CHECK(race.animal());
  race.intelligence = Intelligence::ToolUser;
  CHECK(race.tool_user());
  CHECK(!race.humanlike());
  CHECK(!race.animal());
  race.intelligence = Intelligence::Humanlike;
  CHECK(race.humanlike());
  FleshTypeDef mechanoid;
  mechanoid.def_name = "Mechanoid";
  mechanoid.is_organic = false;
  race.flesh_type = &mechanoid;
  CHECK(race.is_mechanoid());
  CHECK(!race.is_flesh());
  FleshTypeDef fleshbeast;
  fleshbeast.def_name = "Fleshbeast";
  race.intelligence = Intelligence::Animal;
  race.flesh_type = &fleshbeast;
  CHECK(race.is_flesh());
  CHECK(race.is_anomaly_entity());
  CHECK(!race.animal());
}

TEST_CASE("BuildingProperties defaults match the C# field initializers") {
  BuildingProperties building;
  CHECK(building.is_edifice);
  CHECK(building.building_tags.empty());
  CHECK(!building.is_inert);
  CHECK(building.is_targetable);
  CHECK(building.deconstructible);
  CHECK(building.claimable);
  CHECK(!building.is_wall);
  CHECK(!building.ship_part);
  CHECK(!building.is_natural_rock);
  CHECK(building.repairable);
  CHECK_EQ(building.roof_collapse_damage_multiplier, 1.0f);
  CHECK_EQ(building.combat_power, 0.0f);
  CHECK(!building.is_fence);
  CHECK_EQ(building.max_items_in_cell, 1);
  CHECK(building.can_be_damaged_by_attacks);
  CHECK(building.turret_gun_def == nullptr);
  CHECK_EQ(building.turret_burst_warmup_time.min, 0.25f);
  CHECK_EQ(building.turret_burst_warmup_time.max, 0.75f);
  CHECK_EQ(building.turret_burst_cooldown_time, -1.0f);
  CHECK_EQ(building.turret_initial_cooldown_time, 0.0f);
  CHECK(!building.ai_combat_dangerous);
  CHECK(building.ai_chill_destination);
  CHECK(!building.ai_never_trash_this);
  CHECK_EQ(building.powered_door_open_speed_factor, 1.0f);
  CHECK_EQ(building.unpowered_door_close_speed_factor, 1.0f);
  CHECK(!building.is_trap);
  CHECK_EQ(building.trap_peaceful_wild_animals_spring_chance_factor, 1.0f);
  CHECK(!building.is_support_door);
  CHECK(!building.sow_tag.has_value());
}

TEST_CASE("CompProperties subclasses set compClass in their constructors") {
  CompProperties base;
  CHECK_EQ(base.comp_class, "ThingComp");
  CompProperties_Explosive explosive;
  CHECK_EQ(explosive.comp_class, "CompExplosive");
  CHECK_EQ(explosive.explosive_radius, 1.9f);
  CHECK_EQ(explosive.damage_amount_base, -1);
  CHECK_EQ(explosive.armor_penetration_base, -1.0f);
  CHECK_EQ(explosive.post_explosion_spawn_chance, 0.0f);
  CHECK_EQ(explosive.post_explosion_gas_amount, 255);
  CHECK_EQ(explosive.wick_ticks.min, 140);
  CHECK_EQ(explosive.wick_ticks.max, 150);
  CHECK_EQ(explosive.start_wick_hit_points_percent, 0.2f);
  CHECK(!explosive.countdown_ticks.has_value());
  CompProperties_Glower glower;
  CHECK_EQ(glower.comp_class, "CompGlower");
  CHECK_EQ(glower.glow_radius, 14.0f);
  // new ColorInt(255, 255, 255, 0) * 1.45f truncates 369.75 to 369 per channel.
  CHECK(glower.glow_color == ColorInt(369, 369, 369, 0));
  // CompProperties_Power has no constructor; its subclass CompProperties_Battery names CompPowerBattery.
  CompProperties_Power power;
  CHECK_EQ(power.comp_class, "ThingComp");
  CHECK_EQ(power.base_power_consumption, 0.0f);
  CHECK(!power.transmits_power);
  CHECK_EQ(power.idle_power_draw, -1.0f);
  CHECK(!power.short_circuit_in_rain);
  power.transmits_power = true;
  CHECK(!power.is_transmitter());
  power.comp_class = "CompPowerTrader";
  CHECK(!power.is_transmitter());
  power.comp_class = "CompPowerPlantSolar";
  CHECK(power.is_producer() && !power.is_transmitter());
  CompProperties_Battery battery;
  CHECK_EQ(battery.comp_class, "CompPowerBattery");
  CHECK_EQ(battery.stored_energy_max, 1000.0f);
  CHECK_EQ(battery.efficiency, 0.5f);
  CHECK(BuildingProperties().allow_wire_connection);
  CompProperties_Mannable mannable;
  CHECK_EQ(mannable.comp_class, "CompMannable");
  CompProperties_Stunnable stunnable;
  CHECK_EQ(stunnable.comp_class, "CompStunnable");
  CHECK(stunnable.affected_damage_defs.empty());
  CHECK(stunnable.adaptable_damage_defs.empty());
  CompProperties_Refuelable refuelable;
  CHECK_EQ(refuelable.comp_class, "CompRefuelable");
  CHECK_EQ(refuelable.fuel_consumption_rate, 1.0f);
  CHECK_EQ(refuelable.fuel_capacity, 2.0f);
  CHECK_EQ(refuelable.initial_fuel_percent, 0.0f);
  CHECK(!refuelable.destroy_on_no_fuel);
  CHECK(!refuelable.consume_fuel_only_when_used);
  CHECK(!refuelable.consume_fuel_only_when_powered);
  CHECK(!refuelable.fuel_is_mortar_barrel);
  CHECK_EQ(refuelable.minimum_fueled_threshold, 0.0f);
  CHECK(!refuelable.external_ticking);
  CHECK_EQ(CompProperties_Lightball().comp_class, "CompLightball");
  CHECK_EQ(CompProperties_Loudspeaker().comp_class, "CompLoudspeaker");
  CHECK_EQ(CompProperties_RitualSignalSender().comp_class, "CompRitualSignalSender");
  CHECK_EQ(CompProperties_MechGestatorTank().comp_class, "CompMechGestatorTank");
  CHECK_EQ(CompProperties_SendSignalOnCountdown().comp_class, "CompSendSignalOnCountdown");
  CHECK_EQ(CompProperties_SendSignalOnMotion().comp_class, "CompSendSignalOnMotion");
  CHECK_EQ(CompProperties_DisruptorFlare().comp_class, "CompDisruptorFlare");
  CompProperties_Shield shield;
  CHECK_EQ(shield.starting_ticks_to_reset, 3200);
  CHECK_EQ(shield.energy_loss_per_damage, 0.033f);
  CHECK_EQ(shield.energy_on_reset, 0.2f);
  CHECK(shield.blocks_ranged_weapons);
  // CompProperties_ProjectileInterceptor: hitPoints -1, rechargeHitPointsIntervalTicks 240 and
  // startWithMaxHitPoints true; every other bound field is 0 or false.
  CompProperties_ProjectileInterceptor interceptor;
  CHECK_EQ(interceptor.comp_class, "CompProjectileInterceptor");
  CHECK_EQ(interceptor.radius, 0.0f);
  CHECK_EQ(interceptor.cooldown_ticks, 0);
  CHECK_EQ(interceptor.disarmed_by_emp_for_ticks, 0);
  CHECK(!interceptor.intercept_ground_projectiles);
  CHECK(!interceptor.intercept_air_projectiles);
  CHECK(!interceptor.intercept_non_hostile_projectiles);
  CHECK(!interceptor.intercept_outgoing_projectiles);
  CHECK_EQ(interceptor.charge_interval_ticks, 0);
  CHECK_EQ(interceptor.charge_duration_ticks, 0);
  CHECK_EQ(interceptor.hit_points, -1);
  CHECK_EQ(interceptor.recharge_hit_points_interval_ticks, 240);
  CHECK(!interceptor.hit_points_restore_instantly_after_charge);
  CHECK(interceptor.start_with_max_hit_points);
  CHECK(!interceptor.activated);
  CHECK_EQ(interceptor.active_duration, 0);
  CompProperties_DestroyAfterDelay delay;
  CHECK_EQ(delay.comp_class, "CompDestroyAfterDelay");
  CHECK_EQ(delay.delay_ticks, 0);
  CHECK(delay.destroy_mode == DestroyMode::Vanish);
}

TEST_CASE("Cost lists, quality stat modifiers and stat parts default as the C# fields") {
  ThingDef def;
  CHECK(def.cost_list.empty());
  CHECK_EQ(def.cost_stuff_count, 0);
  CHECK(!def.cost_list_for_difficulty.has_value());
  CostListForDifficulty classic;
  CHECK(classic.difficulty_var.empty());
  CHECK(classic.cost_list.empty());
  CHECK_EQ(classic.cost_stuff_count, 0);
  CHECK(!classic.invert);
  ThingDefCountClass count;
  CHECK_EQ(count.count, 1);

  ApparelProperties apparel;
  CHECK(apparel.counts_as_clothing_for_nudity);
  StuffProperties stuff;
  CHECK(stuff.stat_offsets_quality.empty());
  CHECK(stuff.stat_factors_quality.empty());
  StatModifierQuality by_quality;
  by_quality.poor = 2.0f;
  CHECK_EQ(by_quality.value(QualityCategory::Poor), 2.0f);
  CHECK_EQ(by_quality.value(QualityCategory::Legendary), 0.0f);

  StatPart_Quality quality;
  CHECK(!quality.apply_to_negative_values);
  CHECK_EQ(quality.factor(QualityCategory::Awful), 1.0f);
  CHECK_EQ(quality.max_gain(QualityCategory::Masterwork), 9999999.0f);
  StatPart_SightPsychicSensitivityOffset sight;
  CHECK_EQ(sight.starts_at, 0.5f);
  CHECK_EQ(sight.min_bonus, 0.0f);
  CHECK_EQ(sight.max_bonus, 0.5f);
  CHECK_EQ(sight.ends_at, 0.0f);
  StatPart_Stuff stuff_part;
  CHECK_EQ(stuff_part.priority, 0.0f);
  CHECK(stuff_part.stuff_power_stat == nullptr);
  StatPart_Glow glow;
  CHECK(!glow.pawn_only);
  CHECK(!glow.ignore_if_incapable_of_sight);
  CHECK_EQ(StatPart_ShamblerCrawling{}.factor, 0.0f);
  CHECK_EQ(StatPart_Deathresting{}.factor, 0.0f);
}
