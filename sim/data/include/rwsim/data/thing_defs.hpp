#pragma once

// Verse.ThingDef and the nested property classes the simulator reads:
// RaceProperties, ApparelProperties, ProjectileProperties, BuildingProperties,
// StuffProperties, GasProperties, the CompProperties family (its base is in
// data/comp_properties.hpp, Combat Extended's members in
// data/ce_comp_properties.hpp) and DeathActionProperties.
// RimWorld.FleshTypeDef lives here too because RaceProperties::is_flesh() reads
// its is_organic flag.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/color.hpp"
#include "rwsim/core/ranges.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_def_fwd.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/comp_properties.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/ingestion_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_filter.hpp"
#include "rwsim/data/verb_properties.hpp"

namespace rwsim {

struct ChemicalDef;

// RimWorld.FleshTypeDef. The wound graphics and thoughts are not modelled.
struct FleshTypeDef : Def {
  static constexpr std::string_view kTypeName = "FleshTypeDef";

  bool is_organic = true;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("isOrganic", is_organic);
    b.ignore({"ateDirect", "ateAsIngredient", "corpseCategory", "damageEffecter", "genericWounds", "bandagedWounds",
              "hediffWounds"});
  }
};

// RimWorld.CompProperties_CanBeDormant. The simulator reads these fields for
// automatic targetability; waking signals and delayed wake effects are deferred.
struct CompProperties_CanBeDormant final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_CanBeDormant";

  bool starts_dormant = false;
  bool job_dormancy = false;

  CompProperties_CanBeDormant() { comp_class = "CompCanBeDormant"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("startsDormant", starts_dormant);
    b.field("jobDormancy", job_dormancy);
    b.ignore({"wakeUpSignalTag", "maxDistAwakenByOther", "canWakeUpFogged", "wakeUpDelayRange", "awakeStateLabelKey",
              "dormantStateLabelKey", "wakeUpDelayStateLabelKey", "wakeUpEffect", "wakeUpRepeatSignalDelayRange",
              "showSleepingZs", "delayedWakeUpDoesZs", "dontShowDevGizmos", "freezeNeeds"});
  }
};

// RimWorld.CompProperties_Initiatable.
struct CompProperties_Initiatable final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Initiatable";

  int initiation_delay_ticks = 0;

  CompProperties_Initiatable() { comp_class = "CompInitiatable"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("initiationDelayTicks", initiation_delay_ticks);
  }
};

// RimWorld.CompProperties_Shield. The energy maximum and recharge rate are
// stats (EnergyShieldEnergyMax, EnergyShieldRechargeRate) in the def's statBases.
struct CompProperties_Shield final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Shield";

  int starting_ticks_to_reset = 3200;
  float min_draw_size = 1.2f;
  float max_draw_size = 1.55f;
  float energy_loss_per_damage = 0.033f;
  float energy_on_reset = 0.2f;
  bool blocks_ranged_weapons = true;

  CompProperties_Shield() { comp_class = "CompShield"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("startingTicksToReset", starting_ticks_to_reset);
    b.field("minDrawSize", min_draw_size);
    b.field("maxDrawSize", max_draw_size);
    b.field("energyLossPerDamage", energy_loss_per_damage);
    b.field("energyOnReset", energy_on_reset);
    b.field("blocksRangedWeapons", blocks_ranged_weapons);
  }
};

// RimWorld.CompProperties_Explosive.
struct CompProperties_Explosive final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Explosive";

  float explosive_radius = 1.9f;
  const DamageDef* explosive_damage_type = nullptr;
  int damage_amount_base = -1;
  float armor_penetration_base = -1.0f;
  const ThingDef* post_explosion_spawn_thing_def = nullptr;
  float post_explosion_spawn_chance = 0.0f;
  int post_explosion_spawn_thing_count = 1;
  bool apply_damage_to_explosion_cells_neighbors = false;
  const ThingDef* pre_explosion_spawn_thing_def = nullptr;
  float pre_explosion_spawn_chance = 0.0f;
  int pre_explosion_spawn_thing_count = 1;
  float chance_to_start_fire = 0.0f;
  bool damage_falloff = false;
  bool explode_on_killed = false;
  bool explode_on_destroyed = false;
  std::optional<GasType> post_explosion_gas_type;
  std::optional<float> post_explosion_gas_radius_override;
  int post_explosion_gas_amount = 255;
  bool do_visual_effects = true;
  bool do_sound_effects = true;
  float propagation_speed = 1.0f;
  const ThingDef* post_explosion_spawn_single_thing_def = nullptr;
  const ThingDef* pre_explosion_spawn_single_thing_def = nullptr;
  float explosive_expand_per_stackcount = 0.0f;
  float explosive_expand_per_fuel = 0.0f;
  std::vector<const DamageDef*> start_wick_on_damage_taken;
  float start_wick_hit_points_percent = 0.2f;
  IntRange wick_ticks{140, 150};
  float wick_scale = 1.0f;
  std::vector<const DamageDef*> start_wick_on_internal_damage_taken;
  bool draw_wick = true;
  float chance_never_explode_from_damage = 0.0f;
  float destroy_thing_on_explosion_size = 0.0f;
  const DamageDef* required_damage_type_to_explode = nullptr;
  std::optional<IntRange> countdown_ticks;

  CompProperties_Explosive() { comp_class = "CompExplosive"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("explosiveRadius", explosive_radius);
    b.field("explosiveDamageType", explosive_damage_type);
    b.field("damageAmountBase", damage_amount_base);
    b.field("armorPenetrationBase", armor_penetration_base);
    b.field("postExplosionSpawnThingDef", post_explosion_spawn_thing_def);
    b.field("postExplosionSpawnChance", post_explosion_spawn_chance);
    b.field("postExplosionSpawnThingCount", post_explosion_spawn_thing_count);
    b.field("applyDamageToExplosionCellsNeighbors", apply_damage_to_explosion_cells_neighbors);
    b.field("preExplosionSpawnThingDef", pre_explosion_spawn_thing_def);
    b.field("preExplosionSpawnChance", pre_explosion_spawn_chance);
    b.field("preExplosionSpawnThingCount", pre_explosion_spawn_thing_count);
    b.field("chanceToStartFire", chance_to_start_fire);
    b.field("damageFalloff", damage_falloff);
    b.field("explodeOnKilled", explode_on_killed);
    b.field("explodeOnDestroyed", explode_on_destroyed);
    b.field("postExplosionGasType", post_explosion_gas_type);
    b.field("postExplosionGasRadiusOverride", post_explosion_gas_radius_override);
    b.field("postExplosionGasAmount", post_explosion_gas_amount);
    b.field("doVisualEffects", do_visual_effects);
    b.field("doSoundEffects", do_sound_effects);
    b.field("propagationSpeed", propagation_speed);
    b.field("postExplosionSpawnSingleThingDef", post_explosion_spawn_single_thing_def);
    b.field("preExplosionSpawnSingleThingDef", pre_explosion_spawn_single_thing_def);
    b.field("explosiveExpandPerStackcount", explosive_expand_per_stackcount);
    b.field("explosiveExpandPerFuel", explosive_expand_per_fuel);
    b.field("startWickOnDamageTaken", start_wick_on_damage_taken);
    b.field("startWickHitPointsPercent", start_wick_hit_points_percent);
    b.field("wickTicks", wick_ticks);
    b.field("wickScale", wick_scale);
    b.field("startWickOnInternalDamageTaken", start_wick_on_internal_damage_taken);
    b.field("drawWick", draw_wick);
    b.field("chanceNeverExplodeFromDamage", chance_never_explode_from_damage);
    b.field("destroyThingOnExplosionSize", destroy_thing_on_explosion_size);
    b.field("requiredDamageTypeToExplode", required_damage_type_to_explode);
    b.field("countdownTicks", countdown_ticks);
    b.ignore({"explosionEffect", "explosionSound", "extraInspectStringKey", "wickMessages"});
  }
};

// RimWorld.CompProperties_Art: CompArt.CanShowArt reads the quality it needs
// (a weapon's is Excellent), and a thing whose art is set up stacks with
// nothing (CompArt.AllowStackWith). The name and description makers are text.
struct CompProperties_Art final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Art";

  QualityCategory min_quality_for_artistic = QualityCategory::Awful;
  bool must_be_full_grave = false;
  bool can_be_enjoyed_as_art = false;

  CompProperties_Art() { comp_class = "CompArt"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("minQualityForArtistic", min_quality_for_artistic);
    b.field("mustBeFullGrave", must_be_full_grave);
    b.field("canBeEnjoyedAsArt", can_be_enjoyed_as_art);
    b.ignore({"nameMaker", "descriptionMaker"});
  }
};

// RimWorld.CompOxygenPusher reduces room vacuum on its rare tick.
struct CompProperties_OxygenPusher final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_OxygenPusher";

  bool requires_power = true;
  float air_per_second_per_hundred_cells = 0.1f;

  CompProperties_OxygenPusher() { comp_class = "CompOxygenPusher"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("requiresPower", requires_power);
    b.field("airPerSecondPerHundredCells", air_per_second_per_hundred_cells);
  }
};

// RimWorld.CompProperties_Glower: light sources matter for the darkness rules.
struct CompProperties_Glower final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Glower";

  float overlight_radius = 0.0f;
  float glow_radius = 14.0f;
  ColorInt glow_color = ColorInt(255, 255, 255, 0) * 1.45f;
  bool color_picker_enabled = false;
  bool darklight_toggle = false;
  bool override_is_cave_plant = false;

  CompProperties_Glower() { comp_class = "CompGlower"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("overlightRadius", overlight_radius);
    b.field("glowRadius", glow_radius);
    b.field("glowColor", glow_color);
    b.field("colorPickerEnabled", color_picker_enabled);
    b.field("darklightToggle", darklight_toggle);
    b.field("overrideIsCavePlant", override_is_cave_plant);
  }
};

// Verse.CompProperties_Lifespan (world/lifespan.hpp holds the rule): the
// thing is killed once its age reaches lifespanTicks, as Wallraise's rocks
// are. The expire effecter is drawing.
struct CompProperties_Lifespan final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Lifespan";

  int lifespan_ticks = 100;
  const ThingDef* plant_def_to_spawn = nullptr;

  CompProperties_Lifespan() { comp_class = "CompLifespan"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("lifespanTicks", lifespan_ticks);
    b.field("plantDefToSpawn", plant_def_to_spawn);
    b.ignore({"expireEffect"});
  }
};

// RimWorld.CompProperties_Power. The runtime comp class and consumption
// describe the power role. A plant or battery can also transmit power.
struct CompProperties_Power : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Power";

  bool transmits_power = false;
  float base_power_consumption = 0.0f;
  float idle_power_draw = -1.0f;
  bool short_circuit_in_rain = false;

  static bool is_plant_class(std::string_view comp_class) {
    // CompPowerPlant and its subclasses in RimWorld 1.7.
    return comp_class == "CompPowerPlant" || comp_class == "CompPowerPlantAncientReactor" ||
           comp_class == "CompPowerPlantElectroharvester" || comp_class == "CompPowerPlantGravcore" ||
           comp_class == "CompPowerPlantSolar" || comp_class == "CompPowerPlantSteam" ||
           comp_class == "CompPowerPlantWater" || comp_class == "CompPowerPlantWind";
  }
  bool is_producer() const { return role() == Role::Producer; }
  bool is_consumer() const { return role() == Role::Consumer; }
  bool is_transmitter() const { return role() == Role::Transmitter; }
  virtual bool is_battery() const { return comp_class == "CompPowerBattery"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("transmitsPower", transmits_power);
    b.field("basePowerConsumption", base_power_consumption);
    b.field("idlePowerDraw", idle_power_draw);
    b.field("shortCircuitInRain", short_circuit_in_rain);
    b.ignore({"showPowerNeededIfOff", "soundPowerOn", "soundPowerOff", "soundAmbientPowered",
              "soundAmbientProducingPower", "powerUpgrades", "alwaysDisplayAsUsingPower"});
  }

 private:
  enum class Role { None, Producer, Consumer, Transmitter };

  Role role() const {
    if (is_battery() || comp_class == "ThingComp") return Role::None;
    if (comp_class == "CompPowerTransmitter") return Role::Transmitter;
    if (is_plant_class(comp_class) || base_power_consumption < 0.0f) return Role::Producer;
    if (base_power_consumption > 0.0f) return Role::Consumer;
    // A custom comp with no draw can transmit without being a connection wire
    // in Verse; ThingDef.EverTransmitsPower and isPowerConduit govern placement.
    if (comp_class != "CompPowerTrader" && transmits_power) return Role::Transmitter;
    return Role::None;
  }
};

// RimWorld.CompProperties_Battery. The capacity is in watt-days, while
// CompPowerBattery.StoredEnergy is a runtime value.
struct CompProperties_Battery : CompProperties_Power {
  static constexpr std::string_view kClassName = "CompProperties_Battery";

  float stored_energy_max = 1000.0f;
  float efficiency = 0.5f;

  CompProperties_Battery() { comp_class = "CompPowerBattery"; }
  bool is_battery() const override { return true; }

  template <class B>
  void bind(B& b) {
    CompProperties_Power::bind(b);
    b.field("storedEnergyMax", stored_energy_max);
    b.field("efficiency", efficiency);
  }
};

// RimWorld.CompProperties_Mannable: the comp class makes the building need a
// pawn at it (CompMannable.MannedNow). manWorkType and planetLayerWhitelist
// feed only CompMannable.CompFloatMenuOptions and CompInspectStringExtra.
struct CompProperties_Mannable : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Mannable";

  WorkTags man_work_type = WorkTags::None;
  std::vector<std::string> planet_layer_whitelist;

  CompProperties_Mannable() { comp_class = "CompMannable"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("manWorkType", man_work_type);
    b.field("planetLayerWhitelist", planet_layer_whitelist);
  }
};

// RimWorld.CompProperties_Stunnable: the damage types that stun the thing
// through CompStunnable's StunHandler and the ones it adapts to. The EMP
// effecter fields are visual.
struct CompProperties_Stunnable final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Stunnable";

  std::vector<const DamageDef*> affected_damage_defs;
  std::vector<const DamageDef*> adaptable_damage_defs;

  CompProperties_Stunnable() { comp_class = "CompStunnable"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("affectedDamageDefs", affected_damage_defs);
    b.field("adaptableDamageDefs", adaptable_damage_defs);
    b.ignore({"useLargeEMPEffecter", "empEffecterDimensions", "empEffecterOffset", "empChancePerTick"});
  }
};

// RimWorld.CompProperties_Refuelable: CompRefuelable.Initialize fills the tank
// to fuelCapacity * initialFuelPercent, HasFuel needs at least
// minimumFueledThreshold, and ConsumeFuel reads destroyOnNoFuel and
// fuelIsMortarBarrel. CompTick uses the passive burn rate and its gates.
struct CompProperties_Refuelable final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Refuelable";

  float fuel_consumption_rate = 1.0f;
  float fuel_capacity = 2.0f;
  float initial_fuel_percent = 0.0f;
  std::optional<ThingFilter> fuel_filter;
  bool destroy_on_no_fuel = false;
  bool consume_fuel_only_when_used = false;
  bool consume_fuel_only_when_powered = false;
  bool fuel_is_mortar_barrel = false;
  float minimum_fueled_threshold = 0.0f;
  float fuel_multiplier = 1.0f;
  bool factor_by_difficulty = false;
  bool external_ticking = false;

  CompProperties_Refuelable() { comp_class = "CompRefuelable"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("fuelConsumptionRate", fuel_consumption_rate);
    b.field("fuelCapacity", fuel_capacity);
    b.field("initialFuelPercent", initial_fuel_percent);
    b.ignore({"autoRefuelPercent", "fuelConsumptionPerTickInRain"});
    b.field("fuelFilter", fuel_filter);
    b.field("destroyOnNoFuel", destroy_on_no_fuel);
    b.field("consumeFuelOnlyWhenUsed", consume_fuel_only_when_used);
    b.field("consumeFuelOnlyWhenPowered", consume_fuel_only_when_powered);
    b.ignore({"showFuelGizmo", "initialAllowAutoRefuel", "showAllowAutoRefuelToggle", "allowRefuelIfNotEmpty"});
    b.field("fuelIsMortarBarrel", fuel_is_mortar_barrel);
    b.ignore({"targetFuelLevelConfigurable", "initialConfigurableTargetFuelLevel", "drawOutOfFuelOverlay"});
    b.field("minimumFueledThreshold", minimum_fueled_threshold);
    b.ignore({"drawFuelGaugeInMap", "atomicFueling"});
    b.field("fuelMultiplier", fuel_multiplier);
    b.field("factorByDifficulty", factor_by_difficulty);
    b.ignore({"fuelLabel", "fuelGizmoLabel", "outOfFuelMessage", "fuelIconPath"});
    b.field("externalTicking", external_ticking);
    b.ignore({"hideGizmosIfNotPlayerFaction", "functionsInVacuum", "canEjectFuel"});
  }
};

// The comp classes below decide whether a glower is lit (FlickUtility.WantsToBeOn
// and the IThingGlower comps that CompGlower.ShouldBeLitNow asks). Each
// constructor names its comp class, which the world tests; their fields feed
// rituals, mech clusters and the disruptor flare, which the simulator does not
// model.
struct CompProperties_Lightball : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Lightball";

  CompProperties_Lightball() { comp_class = "CompLightball"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.ignore({"soundDefsPerSpeakerCount", "maxSpeakerDistance"});
  }
};

struct CompProperties_Loudspeaker : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Loudspeaker";

  CompProperties_Loudspeaker() { comp_class = "CompLoudspeaker"; }
};

struct CompProperties_RitualSignalSender : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_RitualSignalSender";

  CompProperties_RitualSignalSender() { comp_class = "CompRitualSignalSender"; }
};

struct CompProperties_MechGestatorTank : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_MechGestatorTank";

  CompProperties_MechGestatorTank() { comp_class = "CompMechGestatorTank"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.ignore({"triggeredMessage", "triggerRadiusRange", "dormantGraphic", "emptyGraphic", "triggerSound",
              "mechKindOptions"});
  }
};

struct CompProperties_SendSignalOnCountdown : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_SendSignalOnCountdown";

  CompProperties_SendSignalOnCountdown() { comp_class = "CompSendSignalOnCountdown"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.ignore({"countdownCurveTicks", "signalTag"});
  }
};

struct CompProperties_SendSignalOnMotion : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_SendSignalOnMotion";

  CompProperties_SendSignalOnMotion() { comp_class = "CompSendSignalOnMotion"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.ignore({"triggerOnPawnInRoom", "radius", "enableAfterTicks", "onlyHumanlike", "triggeredBySkipPsycasts",
              "signalTag"});
  }
};

struct CompProperties_DisruptorFlare : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_DisruptorFlare";

  float radius = 0.0f;

  CompProperties_DisruptorFlare() { comp_class = "CompDisruptorFlare"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("radius", radius);
    b.ignore({"destroyWarningEffecterDef", "effecterDef"});
  }
};

// RimWorld.CompProperties_UseEffectInstallImplant: the hediff an item installs
// when used, on a part of the given def. PawnTechHediffsGenerator.InstallPart
// installs it on a generated pawn when no recipe takes the item (Mechlink).
struct CompProperties_UseEffectInstallImplant final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_UseEffectInstallImplant";

  const HediffDef* hediff_def = nullptr;
  const BodyPartDef* body_part = nullptr;

  CompProperties_UseEffectInstallImplant() { comp_class = "CompUseEffect_InstallImplant"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("hediffDef", hediff_def);
    b.field("bodyPart", body_part);
    b.ignore({"canUpgrade", "allowNonColonists", "requiresExistingHediff", "maxSeverity", "minSeverity",
              "requiresPsychicallySensitive", "doCameraShake", "moteOnUsed", "moteOnUsedScale", "fleckOnUsed",
              "fleckOnUsedScale", "effecterOnUsed", "warmupEffecter"});
  }
};

// RimWorld.CompProperties_Drug. ChemicalDef is registered separately from
// ThingDef so the combat-health integration can resolve the native chemical.
struct CompProperties_Drug final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Drug";

  const ChemicalDef* chemical = nullptr;
  float addictiveness = 0.0f;
  float min_tolerance_to_addict = 0.0f;
  float existing_addiction_severity_offset = 0.1f;
  float need_level_offset = 1.0f;
  FloatRange overdose_severity_offset = FloatRange::zero();
  float large_overdose_chance = 0.0f;
  bool is_combat_enhancing_drug = false;
  bool teetotaler_can_consume = false;
  float list_order = 0.0f;

  CompProperties_Drug() { comp_class = "CompDrug"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("chemical", chemical);
    b.field("addictiveness", addictiveness);
    b.field("minToleranceToAddict", min_tolerance_to_addict);
    b.field("existingAddictionSeverityOffset", existing_addiction_severity_offset);
    b.field("needLevelOffset", need_level_offset);
    b.field("overdoseSeverityOffset", overdose_severity_offset);
    b.field("largeOverdoseChance", large_overdose_chance);
    b.field("isCombatEnhancingDrug", is_combat_enhancing_drug);
    b.field("teetotalerCanConsume", teetotaler_can_consume);
    b.field("listOrder", list_order);
  }
};

// CompProperties_Nociosphere.AttackDetails. A combat encounter starts in onslaught.
struct NociosphereAttack {
  const AbilityDef* ability = nullptr;
  bool requires_pawn = true;
  bool ai_prefer_artificial = false;
  float max_cooldown_ticks = 500.0f;

  template <class B>
  void bind(B& b) {
    b.field("ability", ability);
    b.field("requiresPawn", requires_pawn);
    b.field("aiPreferArtificial", ai_prefer_artificial);
    b.field("maxCooldownTicks", max_cooldown_ticks);
  }
};

struct CompProperties_Nociosphere final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Nociosphere";
  std::vector<NociosphereAttack> attacks;

  CompProperties_Nociosphere() { comp_class = "CompNociosphere"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("attacks", attacks);
    b.ignore({"activityOnRoofCollapsed", "minOnslaughtTicks", "cooldownTicks", "onCooldownString",
              "sentOnslaughtDurationSeconds", "onslaughtInspectText", "becomingUnstableInspectText",
              "unstableInspectText", "unstableWarning", "leftLetterLabel", "leftLetterText",
              "onslaughtEndedMessage", "departingMessage", "activeTicks", "ticksToActivate", "jobString",
              "activateLabelString", "activateDescString", "activateTexPath", "activatingString",
              "targetingParameters"});
  }
};

// RimWorld.CompProperties_Devourer. The def overrides the defaults for all three fields.
struct CompProperties_Devourer final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Devourer";

  int complete_digestion_damage = 125;
  SimpleCurve body_size_digest_time_curve{{{0.2f, 10.0f}, {1.0f, 60.0f}, {3.5f, 90.0f}}};
  SimpleCurve time_damage_curve{{{0.0f, 5.0f}, {60.0f, 35.0f}}};

  CompProperties_Devourer() { comp_class = "CompDevourer"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("completeDigestionDamage", complete_digestion_damage);
    b.field("bodySizeDigestTimeCurve", body_size_digest_time_curve);
    b.field("timeDamageCurve", time_damage_curve);
    b.ignore({"messageDigested", "messageEmerged", "messageEmergedCorpse", "messageDigestionCompleted",
              "digestingInspector"});
  }
};

// RimWorld.CompProperties_TurretGun, the autonomous gun mounted on a mechanoid.
struct CompProperties_TurretGun final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_TurretGun";

  const ThingDef* turret_def = nullptr;

  CompProperties_TurretGun() { comp_class = "CompTurretGun"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("turretDef", turret_def);
    b.ignore({"angleOffset", "autoAttack", "renderNodeProperties"});
  }
};

// RimWorld.CompProperties_ProjectileInterceptor (combat/projectile_interceptor.hpp
// holds the rules). The drawing, sound, effecter and gizmo fields are not bound.
struct CompProperties_ProjectileInterceptor final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_ProjectileInterceptor";

  float radius = 0.0f;
  int cooldown_ticks = 0;
  int disarmed_by_emp_for_ticks = 0;
  bool intercept_ground_projectiles = false;
  bool intercept_air_projectiles = false;
  bool intercept_non_hostile_projectiles = false;
  bool intercept_outgoing_projectiles = false;
  int charge_interval_ticks = 0;
  int charge_duration_ticks = 0;
  int hit_points = -1;
  int recharge_hit_points_interval_ticks = 240;
  bool hit_points_restore_instantly_after_charge = false;
  bool start_with_max_hit_points = true;
  bool activated = false;
  int active_duration = 0;

  CompProperties_ProjectileInterceptor() { comp_class = "CompProjectileInterceptor"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("radius", radius);
    b.field("cooldownTicks", cooldown_ticks);
    b.field("disarmedByEmpForTicks", disarmed_by_emp_for_ticks);
    b.field("interceptGroundProjectiles", intercept_ground_projectiles);
    b.field("interceptAirProjectiles", intercept_air_projectiles);
    b.field("interceptNonHostileProjectiles", intercept_non_hostile_projectiles);
    b.field("interceptOutgoingProjectiles", intercept_outgoing_projectiles);
    b.field("chargeIntervalTicks", charge_interval_ticks);
    b.field("chargeDurationTicks", charge_duration_ticks);
    b.field("hitPoints", hit_points);
    b.field("rechargeHitPointsIntervalTicks", recharge_hit_points_interval_ticks);
    b.field("hitPointsRestoreInstantlyAfterCharge", hit_points_restore_instantly_after_charge);
    b.field("startWithMaxHitPoints", start_with_max_hit_points);
    b.field("activated", activated);
    b.field("activeDuration", active_duration);
    b.ignore({"drawWithNoSelection", "minAlpha", "idlePulseSpeed", "minIdleAlpha", "gizmoTipKey",
              "alwaysShowHitpointsGizmo", "color", "reactivateEffect", "interceptEffect", "activeSound"});
  }
};

// RimWorld.CompProperties_DestroyAfterDelay (world/destroy_after_delay.hpp
// holds the rule). The countdown label fields are not bound.
struct CompProperties_DestroyAfterDelay final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_DestroyAfterDelay";

  int delay_ticks = 0;
  DestroyMode destroy_mode = DestroyMode::Vanish;

  CompProperties_DestroyAfterDelay() { comp_class = "CompDestroyAfterDelay"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("delayTicks", delay_ticks);
    b.field("destroyMode", destroy_mode);
    b.ignore({"displayCountdownOnLabel", "countdownLabel"});
  }
};

// RimWorld.CompProperties_ApparelVerbOwner (combat/apparel_verbs.hpp holds the
// rules): worn apparel whose def's verbs its wearer casts. The gizmo's hot key
// is UI.
struct CompProperties_ApparelVerbOwner : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_ApparelVerbOwner";

  bool display_gizmo_while_undrafted = true;
  bool display_gizmo_while_drafted = true;

  CompProperties_ApparelVerbOwner() { comp_class = "CompApparelVerbOwner"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("displayGizmoWhileUndrafted", display_gizmo_while_undrafted);
    b.field("displayGizmoWhileDrafted", display_gizmo_while_drafted);
    b.ignore({"hotKey"});
  }
};

// RimWorld.CompProperties_ApparelVerbOwnerCharged: the verbs spend charges;
// with destroyOnEmpty the apparel is destroyed by its last one. The charge noun
// is UI text.
struct CompProperties_ApparelVerbOwnerCharged : CompProperties_ApparelVerbOwner {
  static constexpr std::string_view kClassName = "CompProperties_ApparelVerbOwnerCharged";

  int max_charges = 0;
  bool destroy_on_empty = false;

  CompProperties_ApparelVerbOwnerCharged() { comp_class = "CompApparelVerbOwner_Charged"; }

  template <class B>
  void bind(B& b) {
    CompProperties_ApparelVerbOwner::bind(b);
    b.field("maxCharges", max_charges);
    b.field("destroyOnEmpty", destroy_on_empty);
    b.ignore({"chargeNoun"});
  }
};

// RimWorld.CompProperties_ApparelReloadable: charges a colonist reloads with
// ammo outside a fight, or that come back after baseReloadTicks with
// replenishAfterCooldown. The reload sound and cooldown text are UI.
struct CompProperties_ApparelReloadable final : CompProperties_ApparelVerbOwnerCharged {
  static constexpr std::string_view kClassName = "CompProperties_ApparelReloadable";

  const ThingDef* ammo_def = nullptr;
  int ammo_count_to_refill = 0;
  int ammo_count_per_charge = 0;
  int base_reload_ticks = 60;
  bool replenish_after_cooldown = false;

  CompProperties_ApparelReloadable() { comp_class = "CompApparelReloadable"; }

  template <class B>
  void bind(B& b) {
    CompProperties_ApparelVerbOwnerCharged::bind(b);
    b.field("ammoDef", ammo_def);
    b.field("ammoCountToRefill", ammo_count_to_refill);
    b.field("ammoCountPerCharge", ammo_count_per_charge);
    b.field("baseReloadTicks", base_reload_ticks);
    b.field("replenishAfterCooldown", replenish_after_cooldown);
    b.ignore({"soundReload", "cooldownGerund"});
  }
};

// Verse.CompProperties_AIUSablePack (the game's spelling): a pack a
// non-player wearer pops on its own (Verse.CompAIUsablePack; the XML's
// compClass names the subclass, CompFirefoamPack in vanilla).
struct CompProperties_AIUSablePack : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_AIUSablePack";

  int check_interval = 60;

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("checkInterval", check_interval);
  }
};

// RimWorld.CompProperties_DisruptorFlarePack: Anomaly's flare pack comp
// (CompDisruptorFlarePack, a CompAIUsablePack whose ChanceToUse returns 0).
struct CompProperties_DisruptorFlarePack final : CompProperties_AIUSablePack {
  static constexpr std::string_view kClassName = "CompProperties_DisruptorFlarePack";

  float field_radius = 8.9f;
  float duration_seconds = 30.0f;

  CompProperties_DisruptorFlarePack() { comp_class = "CompDisruptorFlarePack"; }

  template <class B>
  void bind(B& b) {
    CompProperties_AIUSablePack::bind(b);
    b.field("fieldRadius", field_radius);
    b.field("durationSeconds", duration_seconds);
  }
};

// RimWorld.CompProperties_HunterDrone: Odyssey's hunter drone detonation comp.
struct CompProperties_HunterDrone final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_HunterDrone";

  float explosion_radius = 2.9f;
  const DamageDef* explosion_damage_type = nullptr;
  int explosion_damage_amount = 40;

  CompProperties_HunterDrone() { comp_class = "CompHunterDrone"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("explosionRadius", explosion_radius);
    b.field("explosionDamageType", explosion_damage_type);
    b.field("explosionDamageAmount", explosion_damage_amount);
  }
};

// RimWorld.CompProperties_ReleaseGas: Biotech/Anomaly gas releasing comp
// (Apparel_PackTox and gas shells). The releasing effecter is presentation.
struct CompProperties_ReleaseGas final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_ReleaseGas";

  GasType gas_type = GasType::ToxGas;
  float cells_to_fill = 0.0f;
  float duration_seconds = 1.0f;

  CompProperties_ReleaseGas() { comp_class = "CompReleaseGas"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("gasType", gas_type);
    b.field("cellsToFill", cells_to_fill);
    b.field("durationSeconds", duration_seconds);
    b.ignore({"effecterReleasing"});
  }
};

// RimWorld.CompProperties_SpawnPawnOnDestroyed. An EggSac uses CompSpawnLarva.
struct CompProperties_SpawnPawnOnDestroyed final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_SpawnPawnOnDestroyed";
  const PawnKindDef* pawn_kind = nullptr;
  std::string lord_job;

  CompProperties_SpawnPawnOnDestroyed() { comp_class = "CompSpawnPawnOnDestroyed"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("pawnKind", pawn_kind);
    b.type_name("lordJob", lord_job);
  }
};

// RimWorld.CompProperties_MechCarrier. Only the fixed ingredient can be
// consumed in a battle. Player hauling and refills belong to colony work.
struct CompProperties_MechCarrier final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_MechCarrier";
  const ThingDef* fixed_ingredient = nullptr;
  int cost_per_pawn = 0;
  int max_ingredient_count = 0;
  int starting_ingredient_count = 0;
  const PawnKindDef* spawn_pawn_kind = nullptr;
  int cooldown_ticks = 900;
  int max_pawns_to_spawn = 3;

  CompProperties_MechCarrier() { comp_class = "CompMechCarrier"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("fixedIngredient", fixed_ingredient);
    b.field("costPerPawn", cost_per_pawn);
    b.field("maxIngredientCount", max_ingredient_count);
    b.field("startingIngredientCount", starting_ingredient_count);
    b.field("spawnPawnKind", spawn_pawn_kind);
    b.field("cooldownTicks", cooldown_ticks);
    b.field("maxPawnsToSpawn", max_pawns_to_spawn);
    b.ignore({"spawnEffecter", "spawnedMechEffecter", "attachSpawnedEffecter", "attachSpawnedMechEffecter"});
  }
};

// RimWorld.CompProperties_MechPowerCell (world/mech_power_cell.hpp holds the
// rules): a battery that runs down after totalPowerTicks. The gizmo label and
// tooltip are UI.
struct CompProperties_MechPowerCell final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_MechPowerCell";

  int total_power_ticks = 2500;
  bool kill_when_depleted = true;

  CompProperties_MechPowerCell() { comp_class = "CompMechPowerCell"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("totalPowerTicks", total_power_ticks);
    b.field("killWhenDepleted", kill_when_depleted);
    b.ignore({"showGizmoOnNonPlayerControlled", "labelOverride", "tooltipOverride"});
  }
};

// RimWorld.CompProperties_EquippableAbility: the weapon gives its holder an
// ability while it is the primary (CompEquippableAbility; combat/ability.hpp
// keeps the ability's state on the weapon).
struct CompProperties_EquippableAbility : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_EquippableAbility";

  const AbilityDef* ability_def = nullptr;

  CompProperties_EquippableAbility() { comp_class = "CompEquippableAbility"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("abilityDef", ability_def);
  }
};

// RimWorld.CompProperties_EquippableAbilityReloadable: the ability's charges
// (maxCharges, full when the weapon is made), reloaded with ammo outside a
// fight or replenished after baseReloadTicks with replenishAfterCooldown. The
// reload sound and the charge and cooldown words are UI.
struct CompProperties_EquippableAbilityReloadable final : CompProperties_EquippableAbility {
  static constexpr std::string_view kClassName = "CompProperties_EquippableAbilityReloadable";

  int max_charges = 0;
  const ThingDef* ammo_def = nullptr;
  int ammo_count_to_refill = 0;
  int ammo_count_per_charge = 0;
  int base_reload_ticks = 60;
  bool replenish_after_cooldown = false;

  CompProperties_EquippableAbilityReloadable() { comp_class = "CompEquippableAbilityReloadable"; }

  template <class B>
  void bind(B& b) {
    CompProperties_EquippableAbility::bind(b);
    b.field("maxCharges", max_charges);
    b.field("ammoDef", ammo_def);
    b.field("ammoCountToRefill", ammo_count_to_refill);
    b.field("ammoCountPerCharge", ammo_count_per_charge);
    b.field("baseReloadTicks", base_reload_ticks);
    b.field("replenishAfterCooldown", replenish_after_cooldown);
    b.ignore({"soundReload", "chargeNoun", "cooldownGerund"});
  }
};

template <>
struct PolyClasses<CompProperties> {
  using type = TypeList<CompProperties, CompProperties_CanBeDormant, CompProperties_Initiatable, CompProperties_Shield,
                        CompProperties_Explosive, CompProperties_Art, CompProperties_Glower, CompProperties_OxygenPusher,
                        CompProperties_Lifespan,
                        CompProperties_Power, CompProperties_Battery, CompProperties_Mannable,
                        CompProperties_Stunnable, CompProperties_Refuelable, CompProperties_Lightball,
                        CompProperties_Loudspeaker,
                        CompProperties_RitualSignalSender, CompProperties_MechGestatorTank,
                        CompProperties_SendSignalOnCountdown, CompProperties_SendSignalOnMotion,
                        CompProperties_DisruptorFlare, CompProperties_UseEffectInstallImplant,
                        CompProperties_Drug, CompProperties_ProjectileInterceptor, CompProperties_TurretGun,
                        CompProperties_Devourer, CompProperties_Nociosphere,
                        CompProperties_DestroyAfterDelay, CompProperties_ApparelVerbOwner,
                        CompProperties_ApparelVerbOwnerCharged, CompProperties_ApparelReloadable,
                        CompProperties_AIUSablePack, CompProperties_DisruptorFlarePack,
                        CompProperties_HunterDrone, CompProperties_ReleaseGas, CompProperties_MechCarrier,
                        CompProperties_MechPowerCell, CompProperties_SpawnPawnOnDestroyed,
                        CompProperties_EquippableAbility, CompProperties_EquippableAbilityReloadable,
                        // Combat Extended's (data/ce_comp_properties.hpp).
                        CompProperties_AmmoUser, CompProperties_FireModes, CompProperties_Fragments,
                        CompProperties_ArmorDurability, CompProperties_ExplosiveCE, CompProperties_Charges,
                        CompProperties_Suppressable, CompProperties_Inventory, CompProperties_TacticalManager,
                        CompProperties_BipodComp>;
};

// Verse.DeathActionProperties. The Anomaly subclasses (DeathActionProperties_
// Divide, _Vanish) bind as the base and keep their class name.
struct DeathActionProperties : PolyBase {
  static constexpr std::string_view kClassName = "DeathActionProperties";
  using PolyRoot = DeathActionProperties;

  std::string worker_class = "DeathActionWorker_Simple";

  template <class B>
  void bind(B& b) {
    b.type_name("workerClass", worker_class);
  }
};

template <>
struct PolyClasses<DeathActionProperties> {
  using type = TypeList<DeathActionProperties>;
};

// RaceProperties.deathAction starts as a new DeathActionProperties, not null.
inline Poly<DeathActionProperties> default_death_action() {
  auto props = std::make_shared<DeathActionProperties>();
  props->class_name = std::string(DeathActionProperties::kClassName);
  mark_poly_class<DeathActionProperties>(*props);
  return props;
}

// Verse.LifeStageAge.
struct LifeStageAge {
  const LifeStageDef* def = nullptr;
  float min_age = 0.0f;

  template <class B>
  void bind(B& b) {
    b.field("def", def);
    b.field("minAge", min_age);
    b.ignore({"soundCall", "soundAngry", "soundWounded", "soundDeath", "soundAmbience", "soundAttack"});
  }
};

// Verse.LifeStageWorkSettings: a work type the race cannot do below an age,
// written as <WorkTypeDefName>minAge</WorkTypeDefName>.
struct LifeStageWorkSettings {
  static constexpr KeyedElement kKeyed{"workType", "minAge"};

  const WorkTypeDef* work_type = nullptr;
  int min_age = 0;

  template <class B>
  void bind(B& b) {
    b.field("workType", work_type);
    b.field("minAge", min_age);
  }
};

// Verse.RaceProperties.
struct RaceProperties {
  Intelligence intelligence = Intelligence::Animal;
  bool can_fly_in_vacuum = false;
  float flight_start_chance_on_job_start = 0.0f;
  float flight_speed_factor = 2.8f;
  // RaceProperties.fleshType; null means FleshTypeDefOf.Normal (RaceProperties.FleshType).
  const FleshTypeDef* flesh_type = nullptr;
  const ThingDef* blood_def = nullptr;
  bool has_genders = true;
  Gender force_gender = Gender::None;
  bool needs_rest = true;
  const ThinkTreeDef* think_tree_main = nullptr;
  const ThinkTreeDef* think_tree_constant = nullptr;
  const DutyDef* duty_boss = nullptr;
  FoodTypeFlags food_type = FoodTypeFlags::None;
  const BodyDef* body = nullptr;
  Poly<DeathActionProperties> death_action = default_death_action();
  SimpleCurve age_generation_curve;
  float life_expectancy = 10.0f;
  std::vector<const HediffGiverSetDef*> hediff_giver_sets;
  // RaceProperties.roamMtbDays, read through Pawn.RoamMtbDays and Pawn.Roamer.
  std::optional<float> roam_mtb_days;
  bool doesnt_move = false;
  bool can_open_factionless_doors = true;
  bool always_awake = false;
  bool always_violent = false;
  bool is_immune_to_infections = false;
  float bleed_rate_factor = 1.0f;
  bool herd_animal = false;
  bool predator = false;
  float max_prey_body_size = 99999.0f;
  float petness = 0.0f;
  float manhunter_on_damage_chance = 0.0f;
  float manhunter_on_tame_fail_chance = 0.0f;
  bool can_be_predator_prey = true;
  bool give_non_tool_user_beat_fire_verb = false;
  bool disable_ignite_verb = false;
  std::vector<const ThingDef*> cross_aggro_with;
  int max_mech_energy = 100;
  int mech_fixed_skill_level = 10;
  std::optional<int> bullet_stagger_delay_ticks;
  std::optional<float> bullet_stagger_speed_factor;
  bool bullet_stagger_ignore_body_size = false;
  // MechWeightClassDef is not registered.
  std::string mech_weight_class;
  float base_body_size = 1.0f;
  float base_health_scale = 1.0f;
  float base_hunger_rate = 1.0f;
  std::vector<LifeStageAge> life_stage_ages;
  std::vector<LifeStageWorkSettings> life_stage_work_settings;
  bool has_meat = true;
  bool has_corpse = true;
  // The race's leather (ThoughtWorker_HumanLeatherApparel reads the human's).
  const ThingDef* leather_def = nullptr;

  // RaceProperties.Humanlike and RaceProperties.ToolUser compare the enum value.
  bool humanlike() const { return intelligence >= Intelligence::Humanlike; }
  bool tool_user() const { return intelligence >= Intelligence::ToolUser; }
  // RaceProperties.IsFlesh: FleshType.isOrganic, where the Normal flesh type is organic.
  bool is_flesh() const { return flesh_type == nullptr || flesh_type->is_organic; }
  bool can_be_vacuum_burnt = true;

  // RaceProperties.IsMechanoid: FleshType == FleshTypeDefOf.Mechanoid.
  bool is_mechanoid() const { return flesh_type != nullptr && flesh_type->def_name == "Mechanoid"; }
  // RaceProperties.Insect: FleshType == FleshTypeDefOf.Insectoid.
  bool insect() const { return flesh_type != nullptr && flesh_type->def_name == "Insectoid"; }
  // RaceProperties.IsAnomalyEntity with Anomaly active.
  bool is_anomaly_entity() const {
    return flesh_type != nullptr && (flesh_type->def_name == "EntityMechanical" ||
                                     flesh_type->def_name == "EntityFlesh" || flesh_type->def_name == "Fleshbeast");
  }
  // RaceProperties.Animal.
  bool animal() const { return !tool_user() && is_flesh() && !is_anomaly_entity(); }

  template <class B>
  void bind(B& b) {
    b.field("intelligence", intelligence);
    b.field("canFlyInVacuum", can_fly_in_vacuum);
    b.field("flightStartChanceOnJobStart", flight_start_chance_on_job_start);
    b.field("flightSpeedFactor", flight_speed_factor);
    b.field("fleshType", flesh_type);
    b.field("bloodDef", blood_def);
    b.field("hasGenders", has_genders);
    b.field("forceGender", force_gender);
    b.field("needsRest", needs_rest);
    b.field("thinkTreeMain", think_tree_main);
    b.field("thinkTreeConstant", think_tree_constant);
    b.field("dutyBoss", duty_boss);
    b.field("foodType", food_type);
    b.field("body", body);
    b.field("deathAction", death_action);
    b.field("ageGenerationCurve", age_generation_curve);
    b.field("lifeExpectancy", life_expectancy);
    b.field("hediffGiverSets", hediff_giver_sets);
    b.field("roamMtbDays", roam_mtb_days);
    b.field("doesntMove", doesnt_move);
    b.field("canOpenFactionlessDoors", can_open_factionless_doors);
    b.field("alwaysAwake", always_awake);
    b.field("alwaysViolent", always_violent);
    b.field("isImmuneToInfections", is_immune_to_infections);
    b.field("bleedRateFactor", bleed_rate_factor);
    b.field("herdAnimal", herd_animal);
    b.field("predator", predator);
    b.field("maxPreyBodySize", max_prey_body_size);
    b.field("petness", petness);
    b.field("manhunterOnDamageChance", manhunter_on_damage_chance);
    b.field("manhunterOnTameFailChance", manhunter_on_tame_fail_chance);
    b.field("canBePredatorPrey", can_be_predator_prey);
    b.field("giveNonToolUserBeatFireVerb", give_non_tool_user_beat_fire_verb);
    b.field("disableIgniteVerb", disable_ignite_verb);
    b.field("crossAggroWith", cross_aggro_with);
    b.field("maxMechEnergy", max_mech_energy);
    b.field("mechFixedSkillLevel", mech_fixed_skill_level);
    b.field("bulletStaggerDelayTicks", bullet_stagger_delay_ticks);
    b.field("bulletStaggerSpeedFactor", bullet_stagger_speed_factor);
    b.field("bulletStaggerIgnoreBodySize", bullet_stagger_ignore_body_size);
    b.field("mechWeightClass", mech_weight_class);
    b.field("baseBodySize", base_body_size);
    b.field("baseHealthScale", base_health_scale);
    b.field("baseHungerRate", base_hunger_rate);
    b.field("lifeStageAges", life_stage_ages);
    b.field("lifeStageWorkSettings", life_stage_work_settings);
    b.field("hasMeat", has_meat);
    b.field("hasCorpse", has_corpse);
    b.field("leatherDef", leather_def);
    b.field("canBeVacuumBurnt", can_be_vacuum_burnt);
    b.ignore({"bloodSmearDef", "nameCategory", "wildBiomes", "makesFootprints", "executionRange",
              "allowedOnCaravan", "canReleaseToWild", "playerCanChangeMaster", "showTrainables", "hideTrainingTab",
              "renderTree", "startingAnimation", "linkedCorpseKind", "canBecomeShambler", "neverIncludeInQuests",
              "packAnimal", "nuzzleMtbHours", "herdMigrationAllowed", "animalType",
              "willNeverEat", "disableAreaControl", "waterSeeker", "waterCellCost", "disableMating",
              "canCrossBreedWith", "canFishForFood", "manhunterPackUseLabelFrom",
              "canFlyIntoMap", "canLeaveMapFlying",
              "leaveMapOnFleeChance", "mechEnabledWorkTypes", "mechWorkTypePriorities", "bulletStaggerEffecterDef",
              "detritusLeavings", "gestationPeriodDays", "litterSizeCurve", "mateMtbHours", "untrainableTags",
              "trainableTags", "trainability", "specialTrainables", "nameGenerator", "nameGeneratorFemale",
              "nameOnTameChance", "meatLabel", "meatColor", "meatMarketValue",
              "specificMeatDef", "useMeatFrom", "useLeatherFrom", "hasUnnaturalCorpse",
              "corpseHiddenWhileUndiscovered", "specialShadowData", "headPosPerRotation",
              "soundCallIntervalRange", "soundCallIntervalFriendlyFactor", "soundCallIntervalAggressiveFactor",
              "soundMeleeHitPawn", "soundMeleeHitBuilding", "soundMeleeMiss", "soundMeleeDodge", "soundAmbience",
              "soundMoving", "soundEating", "knowledgeCategory", "anomalyKnowledge"});
  }
};

// RimWorld.ApparelProperties.
struct ApparelProperties {
  std::vector<const BodyPartGroupDef*> body_part_groups;
  std::vector<const ApparelLayerDef*> layers;
  std::vector<std::string> tags;
  std::vector<const AbilityDef*> abilities;
  bool can_be_generated_to_satisfy_warmth = true;
  bool can_be_generated_to_satisfy_vacuum_resistance = true;
  bool can_be_generated_to_satisfy_toxic_environment_resistance = true;
  // ThoughtWorker_ApparelDamaged counts only apparel the wearer cares about.
  bool care_if_damaged = true;
  bool ignored_by_non_violent = false;
  bool ai_pick_up_opportunistically = false;
  bool blocks_vision = false;
  bool immune_to_tox_gas_exposure = false;
  bool counts_as_clothing_for_nudity = true;
  Gender gender = Gender::None;
  bool legs_naked_unless_covered_by_something_else = false;
  float score_offset = 0.0f;
  DevelopmentalStage developmental_stage_filter = DevelopmentalStage::Adult;

  template <class B>
  void bind(B& b) {
    b.field("bodyPartGroups", body_part_groups);
    b.field("layers", layers);
    b.field("tags", tags);
    b.field("abilities", abilities);
    b.field("canBeGeneratedToSatisfyWarmth", can_be_generated_to_satisfy_warmth);
    b.field("canBeGeneratedToSatisfyVacuumResistance", can_be_generated_to_satisfy_vacuum_resistance);
    b.field("canBeGeneratedToSatisfyToxicEnvironmentResistance",
            can_be_generated_to_satisfy_toxic_environment_resistance);
    b.field("careIfDamaged", care_if_damaged);
    b.field("ignoredByNonViolent", ignored_by_non_violent);
    b.field("ai_pickUpOpportunistically", ai_pick_up_opportunistically);
    b.field("blocksVision", blocks_vision);
    b.field("immuneToToxGasExposure", immune_to_tox_gas_exposure);
    b.field("countsAsClothingForNudity", counts_as_clothing_for_nudity);
    b.field("gender", gender);
    b.field("legsNakedUnlessCoveredBySomethingElse", legs_naked_unless_covered_by_something_else);
    b.field("scoreOffset", score_offset);
    b.field("developmentalStageFilter", developmental_stage_filter);
    b.ignore({"wornGraphicPath", "wornGraphicPaths", "wornGraphicData", "useWornGraphicMask", "renderNodeProperties",
              "renderSkipFlags", "drawData", "parentTagDef", "forceEyesVisibleForRotations",
              "shellRenderedBehindHead", "defaultOutfitTags", "canBeDesiredForIdeo",
              "ideoDesireAllowedFactionCategoryTags", "ideoDesireDisallowedFactionCategoryTags", "wearPerDay",
              "careIfWornByCorpse", "blocksAddedPartWoundGraphics", "slaveApparel",
              "mechanitorApparel", "useDeflectMetalEffect",
              "anyTechLevelCanUseForWarmth", "soundWear", "soundRemove"});
  }
};

// RimWorld.PlantProperties. Plant growth, sowing and harvest act outside a
// fight; the glow grid reads cavePlant (GlowLight's isCavePlant).
struct PlantProperties {
  bool cave_plant = false;
  std::string tree_category;
  float fertility_min = 0.9f;
  bool completely_ignore_fertility = false;
  std::vector<std::string> wild_terrain_tags;
  // The drawn size from seedling to grown (Combat Extended's plant height).
  FloatRange visual_size_range{0.9f, 1.1f};

  template <class B>
  void bind(B& b) {
    b.field("cavePlant", cave_plant);
    b.field("treeCategory", tree_category);
    b.field("fertilityMin", fertility_min);
    b.field("completelyIgnoreFertility", completely_ignore_fertility);
    b.field("wildTerrainTags", wild_terrain_tags);
    b.field("visualSizeRange", visual_size_range);
    b.ignore({"allowAutoCut", "autoHarvestable", "blockAdjacentSow", "burnedThingDef", "canDeteriorate",
              "cavePlantWeight", "choppedThingDef", "destroyedByFlooding",
              "dieFromToxicFallout", "dieIfLeafless", "dieIfNoSunlight", "diesToLight", "drugForHarvestPurposes",
              "fertilitySensitivity", "forceIsTree", "growDays", "growMinGlow", "growOptimalGlow",
              "harvestAfterGrowth", "harvestFailable", "harvestMinGrowth", "harvestTag", "harvestWork",
              "harvestYield", "harvestYieldAffectedByDifficulty", "harvestedThingDef", "humanFoodPlant",
              "immatureGraphicPath", "immatureSnowOverlayGraphicPath", "interferesWithRoof", "isStump",
              "leaflessGraphicPath", "leaflessImmatureGraphicPath", "leaflessSnowOverlayGraphicPath",
              "lifespanDaysPerGrowDays", "maxGrowthTemperature", "maxMeshCount", "maxOptimalGrowthTemperature",
              "minSpacingBetweenSamePlant", "mustBePermanentDarknessToSow", "mustBeWildToSow", "neverBlightable",
              "plantRespawningCommonalityFactor", "pollutedGraphicPath", "pollution", "purpose",
              "showGrowthInInspectPane", "showInFrozenWater", "skipDeteriorationMessage", "smashedThingDef",
              "snowOverlayGraphicPath", "soundHarvestFinish", "soundHarvesting", "sowMinSkill",
              "sowResearchPrerequisites", "sowTags", "sowWork", "terraformable", "terrainBlacklist",
              "topWindExposure", "treeLoversCareIfChopped", "vacuumResistant", "warnIfMarkedForCut",
              "wildClusterRadius", "wildClusterWeight", "wildEqualLocalDistribution", "wildOrder",
              "wildPlantUseDistanceToShore"});
  }
};

// Verse.ProjectileProperties.
struct ProjectileProperties {
  float speed = 5.0f;
  bool fly_overhead = false;
  bool always_free_intercept = false;
  const DamageDef* damage_def = nullptr;
  // -1 means the damage def's defaultDamage (ProjectileProperties.GetDamageAmount).
  int damage_amount_base = -1;
  // Below zero means the damage def's defaultArmorPenetration
  // (ProjectileProperties.GetArmorPenetration).
  float armor_penetration_base = -1.0f;
  float stopping_power = 0.5f;
  std::vector<ExtraDamage> extra_damages;
  float arc_height_factor = 0.0f;
  float explosion_radius = 0.0f;
  int explosion_delay = 0;
  const ThingDef* pre_explosion_spawn_thing_def = nullptr;
  float pre_explosion_spawn_chance = 1.0f;
  int pre_explosion_spawn_thing_count = 1;
  const ThingDef* post_explosion_spawn_thing_def = nullptr;
  const ThingDef* post_explosion_spawn_thing_def_water = nullptr;
  float post_explosion_spawn_chance = 1.0f;
  int post_explosion_spawn_thing_count = 1;
  std::optional<GasType> post_explosion_gas_type;
  bool apply_damage_to_explosion_cells_neighbors = false;
  float explosion_chance_to_start_fire = 0.0f;
  bool explosion_damage_falloff = false;
  const ThingDef* pre_explosion_spawn_single_thing_def = nullptr;
  const ThingDef* post_explosion_spawn_single_thing_def = nullptr;
  const ThingDef* filth = nullptr;
  float filth_chance = 1.0f;
  IntRange filth_count{0, 0};
  int num_extra_hit_cells = 0;
  bool explosion_spawns_single_filth = false;
  // Terrain a Projectile_Liquid lays on impact, such as Odyssey's insect sludge.
  const TerrainDef* spawn_terrain = nullptr;
  float terrain_chance = 1.0f;
  bool terrain_replaces_floors = false;
  const ThingDef* spawns_thing_def = nullptr;
  bool try_adjacent_free_spaces = false;
  const PawnKindDef* spawns_pawn_kind = nullptr;
  bool ai_is_incendiary = false;
  // Combat Extended's ProjectilePropertiesCE fields when the Class names it
  // (data/ce_defs.hpp); null otherwise.
  Poly<ProjectilePropertiesCE> ce;

  template <class B>
  void bind(B& b) {
    b.field("speed", speed);
    b.field("flyOverhead", fly_overhead);
    b.field("alwaysFreeIntercept", always_free_intercept);
    b.field("damageDef", damage_def);
    b.field("damageAmountBase", damage_amount_base);
    b.field("armorPenetrationBase", armor_penetration_base);
    b.field("stoppingPower", stopping_power);
    b.field("extraDamages", extra_damages);
    b.field("arcHeightFactor", arc_height_factor);
    b.field("explosionRadius", explosion_radius);
    b.field("explosionDelay", explosion_delay);
    b.field("preExplosionSpawnThingDef", pre_explosion_spawn_thing_def);
    b.field("preExplosionSpawnChance", pre_explosion_spawn_chance);
    b.field("preExplosionSpawnThingCount", pre_explosion_spawn_thing_count);
    b.field("postExplosionSpawnThingDef", post_explosion_spawn_thing_def);
    b.field("postExplosionSpawnThingDefWater", post_explosion_spawn_thing_def_water);
    b.field("postExplosionSpawnChance", post_explosion_spawn_chance);
    b.field("postExplosionSpawnThingCount", post_explosion_spawn_thing_count);
    b.field("postExplosionGasType", post_explosion_gas_type);
    b.field("applyDamageToExplosionCellsNeighbors", apply_damage_to_explosion_cells_neighbors);
    b.field("explosionChanceToStartFire", explosion_chance_to_start_fire);
    b.field("explosionDamageFalloff", explosion_damage_falloff);
    b.field("preExplosionSpawnSingleThingDef", pre_explosion_spawn_single_thing_def);
    b.field("postExplosionSpawnSingleThingDef", post_explosion_spawn_single_thing_def);
    b.field("filth", filth);
    b.field("filthChance", filth_chance);
    b.field("filthCount", filth_count);
    b.field("numExtraHitCells", num_extra_hit_cells);
    b.field("explosionSpawnsSingleFilth", explosion_spawns_single_filth);
    b.field("spawnTerrain", spawn_terrain);
    b.field("terrainChance", terrain_chance);
    b.field("terrainReplacesFloors", terrain_replaces_floors);
    b.field("spawnsThingDef", spawns_thing_def);
    b.field("tryAdjacentFreeSpaces", try_adjacent_free_spaces);
    b.field("spawnsPawnKind", spawns_pawn_kind);
    b.field("ai_IsIncendiary", ai_is_incendiary);
    b.ignore({"shadowSize", "landedEffecter", "spinRate", "useGraphicClass", "soundHitThickRoof", "soundExplode",
              "soundImpactAnticipate", "soundAmbient", "soundImpact", "explosionRadiusDisplayPadding",
              "doExplosionVFX", "screenShakeFactor",
              "explosionEffect", "explosionEffectLifetimeTicks", "beamMoteDef", "beamStartOffset"});
    b.subclass("ProjectileProperties", ce);
  }
};

// RimWorld.FilthProperties: how a filth thing lies, thickens and lets fire
// in (FilthMaker, FireUtility.ChanceToStartFireIn). The sim spawns only
// Combat Extended's IncendiaryFuel; other filth is deferred.
struct FilthProperties {
  float cleaning_work_to_reduce_thickness = 35.0f;
  bool can_filth_attach = false;
  bool rain_washes = false;
  bool allows_fire = true;
  bool ignore_filth_multiplier_stat = false;
  int max_thickness = 100;
  FloatRange disappears_in_days{0.0f, 0.0f};
  FilthSourceFlags placement_mask = FilthSourceFlags::Unnatural;

  template <class B>
  void bind(B& b) {
    b.field("cleaningWorkToReduceThickness", cleaning_work_to_reduce_thickness);
    b.field("canFilthAttach", can_filth_attach);
    b.field("rainWashes", rain_washes);
    b.field("allowsFire", allows_fire);
    b.field("ignoreFilthMultiplierStat", ignore_filth_multiplier_stat);
    b.field("maxThickness", max_thickness);
    b.field("disappearsInDays", disappears_in_days);
    b.field("placementMask", placement_mask);
    b.ignore({"cleaningSound"});
  }
};

// RimWorld.GasProperties: a gas thing's lifetime (the Gas thing class; the
// vanilla 1.6 gases are the gas grid's, data/common_enums.hpp's GasType).
struct GasProperties {
  FloatRange expire_seconds{30.0f, 30.0f};
  float rotation_speed = 0.0f;
  // Combat Extended's GasPropertiesCE fields when the Class names it
  // (data/ce_defs.hpp); null otherwise.
  Poly<GasPropertiesCE> ce;

  template <class B>
  void bind(B& b) {
    b.field("expireSeconds", expire_seconds);
    b.field("rotationSpeed", rotation_speed);
    b.subclass("GasProperties", ce);
  }
};

// Verse.PawnFlyerProperties: how a PawnFlyer (combat/pawn_flyer.hpp) moves its
// pawn. The shadow texture is drawing. An empty progressCurve is the C# null
// curve (PawnFlyerWorker.AdjustedProgress returns the time fraction).
struct PawnFlyerProperties {
  std::string worker_class = "PawnFlyerWorker";
  SimpleCurve progress_curve;
  float flight_duration_min = 0.5f;
  float flight_speed = 12.0f;
  float height_factor = 2.0f;
  IntRange stun_duration_ticks_range{0, 0};

  template <class B>
  void bind(B& b) {
    b.type_name("workerClass", worker_class);
    b.field("progressCurve", progress_curve);
    b.field("flightDurationMin", flight_duration_min);
    b.field("flightSpeed", flight_speed);
    b.field("heightFactor", height_factor);
    b.field("stunDurationTicksRange", stun_duration_ticks_range);
    b.ignore({"shadowTexPath"});
  }
};

// RimWorld.BuildingProperties.
struct BuildingProperties {
  bool is_edifice = true;
  bool always_exchange_vacuum = false;
  bool can_exchange_vacuum = false;
  bool is_airtight = false;
  bool is_stuffable_airtight = false;
  std::vector<std::string> building_tags;
  bool is_inert = false;
  bool is_targetable = true;
  bool deconstructible = true;
  bool claimable = true;
  bool is_sittable = false;
  bool is_wall = false;
  bool allow_wire_connection = true;
  bool ship_part = false;
  bool is_natural_rock = false;
  bool is_resource_rock = false;
  bool repairable = true;
  float roof_collapse_damage_multiplier = 1.0f;
  const ThingDef* smoothed_thing = nullptr;
  // BuildingProperties.unsmoothedThing: not in the XML; the def whose
  // smoothedThing this is (BuildingProperties.FinalizeInit, the data pack's
  // load).
  const ThingDef* unsmoothed_thing = nullptr;
  float combat_power = 0.0f;
  bool is_fence = false;
  int max_items_in_cell = 1;
  bool can_be_damaged_by_attacks = true;
  bool is_power_conduit = false;
  bool can_construct_in_corner = false;
  bool is_attachment = false;
  bool is_player_ejectable = false;
  const ThingDef* turret_gun_def = nullptr;
  FloatRange turret_burst_warmup_time{0.25f, 0.75f};
  float turret_burst_cooldown_time = -1.0f;
  float turret_initial_cooldown_time = 0.0f;
  bool ai_combat_dangerous = false;
  bool ai_chill_destination = true;
  bool ai_never_trash_this = false;
  bool roamer_can_open = false;
  float powered_door_open_speed_factor = 1.0f;
  float powered_door_close_speed_factor = 1.0f;
  float unpowered_door_open_speed_factor = 1.0f;
  float unpowered_door_close_speed_factor = 1.0f;
  // BuildingProperties.sowTag.
  std::optional<std::string> sow_tag;
  bool is_trap = false;
  bool trap_destroy_on_spring = false;
  float trap_peaceful_wild_animals_spring_chance_factor = 1.0f;
  const DamageArmorCategoryDef* trap_damage_category = nullptr;
  bool is_support_door = false;
  // A storage building's settings: fixedStorageSettings, the parent of its
  // own (StorageSettings.AllowedToAccept asks both), and
  // defaultStorageSettings, which its own copy at spawn (Building_Storage).
  std::optional<StorageSettingsProperties> fixed_storage_settings;
  std::optional<StorageSettingsProperties> default_storage_settings;

  // BuildingProperties.SupportsPlants.
  bool supports_plants() const { return sow_tag.has_value(); }
  // BuildingProperties.IsTurret.
  bool is_turret() const { return turret_gun_def != nullptr; }

  template <class B>
  void bind(B& b) {
    b.field("isEdifice", is_edifice);
    b.field("alwaysExchangeVacuum", always_exchange_vacuum);
    b.field("canExchangeVacuum", can_exchange_vacuum);
    b.field("isAirtight", is_airtight);
    b.field("isStuffableAirtight", is_stuffable_airtight);
    b.field("buildingTags", building_tags);
    b.field("isInert", is_inert);
    b.field("isTargetable", is_targetable);
    b.field("deconstructible", deconstructible);
    b.field("claimable", claimable);
    b.field("isSittable", is_sittable);
    b.field("isWall", is_wall);
    b.field("allowWireConnection", allow_wire_connection);
    b.field("shipPart", ship_part);
    b.field("isNaturalRock", is_natural_rock);
    b.field("isResourceRock", is_resource_rock);
    b.field("repairable", repairable);
    b.field("roofCollapseDamageMultiplier", roof_collapse_damage_multiplier);
    b.field("smoothedThing", smoothed_thing);
    b.field("combatPower", combat_power);
    b.field("isFence", is_fence);
    b.field("maxItemsInCell", max_items_in_cell);
    b.field("canBeDamagedByAttacks", can_be_damaged_by_attacks);
    b.field("isPowerConduit", is_power_conduit);
    b.field("canConstructInCorner", can_construct_in_corner);
    b.field("isAttachment", is_attachment);
    b.field("isPlayerEjectable", is_player_ejectable);
    b.field("turretGunDef", turret_gun_def);
    b.field("turretBurstWarmupTime", turret_burst_warmup_time);
    b.field("turretBurstCooldownTime", turret_burst_cooldown_time);
    b.field("turretInitialCooldownTime", turret_initial_cooldown_time);
    b.field("ai_combatDangerous", ai_combat_dangerous);
    b.field("ai_chillDestination", ai_chill_destination);
    b.field("ai_neverTrashThis", ai_never_trash_this);
    b.field("roamerCanOpen", roamer_can_open);
    b.field("fixedStorageSettings", fixed_storage_settings);
    b.field("defaultStorageSettings", default_storage_settings);
    b.field("poweredDoorOpenSpeedFactor", powered_door_open_speed_factor);
    b.field("poweredDoorCloseSpeedFactor", powered_door_close_speed_factor);
    b.field("unpoweredDoorOpenSpeedFactor", unpowered_door_open_speed_factor);
    b.field("unpoweredDoorCloseSpeedFactor", unpowered_door_close_speed_factor);
    b.field("sowTag", sow_tag);
    b.field("isTrap", is_trap);
    b.field("trapDestroyOnSpring", trap_destroy_on_spring);
    b.field("trapPeacefulWildAnimalsSpringChanceFactor", trap_peaceful_wild_animals_spring_chance_factor);
    b.field("trapDamageCategory", trap_damage_category);
    b.field("isSupportDoor", is_support_door);
    b.ignore({"alwaysDeconstructible", "alwaysUninstallable", "leavingsBlacklist", "forcedCostLeavings",
              "multiSittable", "sitIgnoreOrientation", "spawnedConceptLearnOpportunity",
              "boughtConceptLearnOpportunity", "expandHomeArea", "blueprintClass", "blueprintGraphicData",
              "uninstallWork", "forceShowRoomStats", "neverBuildable",
              "draftAttackNonDeconstructable", "wantsHopperAdjacent",
              "canPlaceOverImpassablePlant", "heatPerTickWhileWorking", "canBuildNonEdificesUnder",
              "canPlaceOverWall", "isPlaceOverableWall", "allowAutoroof", "preventDeteriorationOnTop",
              "preventDeteriorationInside", "isMealSource", "hasFuelingPort", "naturalTerrain",
              "leaveTerrain", "minMechClusterPoints", "destroyShakeAmount", "destroySound", "soundMeleeHitOverride",
              "destroyEffecter", "buildingSizeCategory", "relatedBuildCommands", "relatedTerrain",
              "alwaysShowRelatedBuildCommands", "useIdeoColor", "wakeDormantPawnsOnConstruction",
              "paintable", "isHopper", "quickTargetable", "displayAttackToDestroyOnInspectPane",
              "isEscapableContainer", "biomeSpecific", "crater", "canLandGravshipOn", "supportsWallAttachments", "openingStartedSound",
              "fullGraveGraphicData", "bed_healPerDay", "bed_defaultMedical", "bed_showSleeperBody", "bed_humanlike",
              "bed_maxBodySize", "bed_caravansCanUse", "bed_slabBed", "bed_crib", "bed_pawnDrawOffset",
              "bed_canBeMedical", "bed_DisplayOwnerType", "bed_DisplayOwnersInInspectString",
              "bed_countsForBedroomOrBarracks", "bed_emptyCountsForBarracks", "bed_UseSheetColor",
              "nutritionCostPerDispense", "soundDispense", "turretTopDrawSize", "turretTopOffset",
              "playTargetAcquiredSound", "turretTopLoadedGraphic", "requiredMechWeightClasses",
              "preferConnectingToFences", "soundDoorOpenPowered", "soundDoorClosePowered", "soundDoorOpenManual",
              "soundDoorCloseManual", "soundDoorCloseEnd", "doorTempEqualizeIntervalClosed",
              "doorTempEqualizeIntervalOpen", "doorTempEqualizeRate", "defaultPlantToGrow",
              "mineableThing", "mineableYield", "veinMineable", "mineableNonMinedEfficiency", "mineableDropChance",
              "mineableYieldWasteable", "mineableScatterCommonality", "mineableScatterLumpSizeRange",
              "mineablePreventMeteorite", "mineablePreventNaturalRockOnSurface", "ignoreStoredThingsBeauty",
              "storageGroupTag", "groupingLabel",
              "groupingOrder", "trapUnarmedGraphicData", "workTableRoomRole", "workTableNotInRoomRoleFactor",
              "unpoweredWorkTableWorkSpeedFactor", "workTableCompleteSoundDef", "watchBuildingStandDistanceRange",
              "watchBuildingStandRectWidth", "watchBuildingInSameRoom", "joyKind", "haulToContainerDuration",
              "instrumentRange", "minDistanceToSameTypeOfBuilding", "artificialForMeditationPurposes",
              "effectWatching", "gibbetCageTopGraphicData", "gibbetCorposeDrawOffset",
              "gibbetCagePlaceCorpseEffecter", "openingEffect", "barDrawData", "gestatorFormingMote",
              "gestatorCycleCompleteMote", "gestatorFormedMote", "mechGestatorCylinderGraphic",
              "mechGestatorTopGraphic", "formingGraphicData", "formingMechBobSpeed", "formingMechYBobDistance",
              "formingMechPerRotationOffset", "maxFormedMechDrawSize", "subcoreScannerFixedIngredients",
              "subcoreScannerTicks", "subcoreScannerHediff", "destroyBrain", "subcoreScannerOutputDef",
              "subcoreScannerStartEffect", "subcoreScannerWorking", "subcoreScannerComplete", "isInsectCocoon",
              "wastepackAtomizerBottomGraphic", "wastepackAtomizerWindowGraphic",
              "wastepackAtomizerOperationEffecter", "bookendGraphicEast", "bookendGraphicNorth", "doorTopGraphic",
              "doorSupportGraphic", "upperMoverGraphic", "doorTopGraphicOffset", "doorSupportGraphicOffset",
              "doorTopHorizontalOffset", "doorTopVerticalOffset", "groundSpawnerThingToSpawn",
              "groundSpawnerSpawnDelay", "groundSpawnerDestroyAdjacent", "groundSpawnerSustainerSound",
              "groundSpawnerSustainedEffecter", "groundSpawnerCompleteEffecter", "groundSpawnerLetterLabel",
              "groundSpawnerLetterText"});
  }
};

// Verse.StuffProperties.
struct StuffProperties {
  float commonality = 1.0f;
  bool is_airtight = false;
  std::vector<const StuffCategoryDef*> categories;
  bool allowed_in_stuff_generation = true;
  std::vector<StatModifier> stat_offsets;
  std::vector<StatModifier> stat_factors;
  std::vector<StatModifierQuality> stat_offsets_quality;
  std::vector<StatModifierQuality> stat_factors_quality;

  // StuffProperties.CanMake: t is made from stuff and shares a stuff category
  // with this one.
  bool can_make(const ThingDef& t) const;

  template <class B>
  void bind(B& b) {
    b.field("commonality", commonality);
    b.field("categories", categories);
    b.field("allowedInStuffGeneration", allowed_in_stuff_generation);
    b.field("isAirtight", is_airtight);
    b.field("statOffsets", stat_offsets);
    b.field("statFactors", stat_factors);
    b.field("statOffsetsQuality", stat_offsets_quality);
    b.field("statFactorsQuality", stat_factors_quality);
    b.ignore({"stuffAdjective", "color", "constructEffect", "appearance", "allowColorGenerators",
              "canSuggestUseDefaultStuff", "soundImpactBullet", "soundImpactMelee",
              "soundMeleeHitSharp", "soundMeleeHitBlunt"});
  }
};

// Verse.DamageMultiplier.
struct DamageMultiplier {
  const DamageDef* damage_def = nullptr;
  float multiplier = 1.0f;

  template <class B>
  void bind(B& b) {
    b.field("damageDef", damage_def);
    b.field("multiplier", multiplier);
  }
};

// Verse.CostListForDifficulty: the cost that replaces a def's own when the
// difficulty's named flag is set (or clear, with invert).
struct CostListForDifficulty {
  std::string difficulty_var;
  std::vector<ThingDefCountClass> cost_list;
  int cost_stuff_count = 0;
  bool invert = false;

  template <class B>
  void bind(B& b) {
    b.field("difficultyVar", difficulty_var);
    b.field("costList", cost_list);
    b.field("costStuffCount", cost_stuff_count);
    b.field("invert", invert);
  }
};

// Verse.ThingDef, with the Verse.BuildableDef fields first as the game declares
// them. Members whose C# type is a def the pack does not register
// (WeaponClassDef, TerrainAffordanceDef) keep the def names, and so does
// thingCategories, which the world matches by name; the categories' own
// childThingDefs carry the resolved links (ThingCategoryDef).
struct ThingDef : Def {
  static constexpr std::string_view kTypeName = "ThingDef";

  // BuildableDef
  std::vector<StatModifier> stat_bases;
  Traversability passability = Traversability::Standable;
  bool force_passable_by_flying_pawns = false;
  int path_cost = 0;
  bool path_cost_ignore_repeat = true;
  std::vector<ThingDefCountClass> cost_list;
  int cost_stuff_count = 0;
  std::vector<const StuffCategoryDef*> stuff_categories;
  std::optional<CostListForDifficulty> cost_list_for_difficulty;
  // Read by DoorUtility.WallRequirementCells for a multi-cell door.
  Rot4 default_placing_rot = Rot4::north();
  std::vector<AltitudeLayer> blocks_altitudes;
  std::string terrain_affordance_needed;
  AltitudeLayer altitude_layer = AltitudeLayer::Item;

  // ThingDef
  std::string thing_class;
  ThingCategory category = ThingCategory::None;
  TickerType ticker_type = TickerType::Never;
  int stack_limit = 1;
  IntVec2 size{1, 1};
  bool destroyable = true;
  bool rotatable = true;
  bool small_volume = false;
  bool use_hit_points = true;
  bool receives_signals = false;
  std::vector<Poly<CompProperties>> comps;
  std::vector<const ThingDef*> virtual_defs;
  const ThingDef* virtual_def_parent = nullptr;
  bool randomize_rotation_on_spawn = false;
  std::vector<DamageMultiplier> damage_multipliers;
  bool is_tech_hediff = false;
  bool is_frame_int = false;
  std::vector<Cell> multiple_interaction_cell_offsets;
  Cell interaction_cell_offset{0, 0};
  bool has_interaction_cell = false;
  float generate_commonality = 1.0f;
  float generate_allow_chance = 1.0f;
  FloatRange starting_hp_range = FloatRange::one();
  bool always_flee = false;
  std::vector<const RecipeDef*> recipes;
  bool is_mech_cluster_threat = false;
  // GenPlace.PlaceSpotQualityAt: nothing is dropped onto a thing of the def.
  bool prevent_dropping_things_on = false;
  bool pathfinder_dangerous = false;
  bool can_interact_through_corners = false;
  const ThingDef* default_stuff = nullptr;
  bool selectable = false;
  bool is_auto_attackable_map_object = false;
  bool always_haulable = false;
  bool designate_haulable = false;
  std::vector<std::string> thing_categories;
  // ThingDef.minifiedDef: the minified thing a building packs into (Minifiable).
  const ThingDef* minified_def = nullptr;
  bool mineable = false;
  // GenPlace.PlaceSpotQualityAt: two save-compressible things never share a cell.
  bool save_compressible = false;
  bool holds_roof = false;
  float fill_percent = 0.0f;
  bool covers_floor = false;
  SurfaceType surface_type = SurfaceType::None;
  bool wipes_plants = false;
  bool block_plants = false;
  bool block_light = false;
  bool block_wind = false;
  Tradeability tradeability = Tradeability::All;
  std::vector<std::string> trade_tags;
  // ThingDef.healthAffectsPrice, which StatPart_Health reads.
  bool health_affects_price = true;
  std::vector<VerbProperties> verbs;
  std::vector<Tool> tools;
  EquipmentType equipment_type = EquipmentType::None;
  TechLevel tech_level = TechLevel::Undefined;
  std::vector<std::string> weapon_classes;
  std::vector<std::string> weapon_tags;
  std::vector<std::string> tech_hediffs_tags;
  bool violent_tech_hediff = false;
  bool destroy_on_drop = false;
  std::vector<StatModifier> equipped_stat_offsets;
  const ThingDef* projectile_when_loaded = nullptr;
  std::optional<FilthProperties> filth;
  std::optional<GasProperties> gas;
  std::optional<BuildingProperties> building;
  std::optional<RaceProperties> race;
  std::optional<ApparelProperties> apparel;
  std::optional<PlantProperties> plant;
  std::optional<ProjectileProperties> projectile;
  std::optional<StuffProperties> stuff_props;
  std::optional<IngestibleProperties> ingestible;
  std::optional<PawnFlyerProperties> pawn_flyer;

  // ThingDef.AllRecipes: recipes, then every RecipeDef whose recipeUsers holds
  // this def, in database order (duplicates kept); filled by the loader.
  std::vector<const RecipeDef*> all_recipes;
  // Combat Extended's AmmoDef fields (and its subclasses') when the def's Class
  // names one, the C# `def as AmmoDef` (data/ce_defs.hpp); null otherwise.
  Poly<AmmoDef> ammo;

  // ThingDef.Fillage.
  FillCategory fillage() const {
    if (fill_percent < 0.01f) return FillCategory::None;
    if (fill_percent > 0.99f) return FillCategory::Full;
    return FillCategory::Partial;
  }
  // ThingDef.MakeFog and Thing.FireBulwark both test for a full fillage.
  bool make_fog() const { return fillage() == FillCategory::Full; }
  // BuildableDef.Altitude: AltitudeLayer.AltitudeFor, the layer's index times
  // Altitudes' 10 * AltInc step (Verse.Altitudes.Alts).
  float altitude() const { return static_cast<float>(static_cast<int>(altitude_layer)) * 0.36585367f; }
  // ThingDef.CanBenefitFromCover: pawns and turrets.
  bool can_benefit_from_cover() const {
    return category == ThingCategory::Pawn || (building.has_value() && building->is_turret());
  }
  bool is_apparel() const { return apparel.has_value(); }
  bool is_stuff() const { return stuff_props.has_value(); }
  // BuildableDef.MadeFromStuff.
  bool made_from_stuff() const { return !stuff_categories.empty(); }
  bool is_frame() const { return is_frame_int; }
  // ThingDef.CanHaveFaction: frames, pawns and buildings. Blueprints (IsBlueprint)
  // are generated at load (ThingDefGenerator_Buildings), so no def of the pack is one.
  bool can_have_faction() const {
    return is_frame() || category == ThingCategory::Pawn || category == ThingCategory::Building;
  }
  // ThingDef.EverHaulable.
  bool ever_haulable() const { return always_haulable || designate_haulable; }
  // ThingDef.IsWeapon.
  bool is_weapon() const {
    return category == ThingCategory::Item && (!verbs.empty() || !tools.empty()) && !is_apparel();
  }
  // ThingDef.IsRangedWeapon: a weapon with a verb that is not a melee attack.
  bool is_ranged_weapon() const {
    if (!is_weapon()) return false;
    for (const VerbProperties& verb : verbs) {
      if (!verb.is_melee_attack()) return true;
    }
    return false;
  }
  bool is_melee_weapon() const { return is_weapon() && !is_ranged_weapon(); }
  // ThingDef.IsWeaponUsingProjectiles.
  bool is_weapon_using_projectiles() const {
    if (!is_weapon()) return false;
    for (const VerbProperties& verb : verbs) {
      if (verb.launches_projectile()) return true;
    }
    return false;
  }
  // ThingDef.IsDoor: thingClass derives from Building_Door.
  bool is_door() const {
    return thing_class == "Building_Door" || thing_class == "Building_SupportedDoor" ||
           thing_class == "Building_MultiTileDoor" || thing_class == "Building_HackableDoor" ||
           thing_class == "Building_JammedDoor" || thing_class == "Building_VacBarrier";
  }
  // ThingDef.IsSmoothed: a smoothed building (one some def smooths into).
  bool is_smoothed() const { return building && building->unsmoothed_thing != nullptr; }
  // ThingDef.CanInteractThroughCorners: the canInteractThroughCorners field,
  // or a building that holds the roof and is not unsmoothed natural rock.
  bool interacts_through_corners() const {
    if (can_interact_through_corners) return true;
    if (category != ThingCategory::Building || !holds_roof) return false;
    return !(building && building->is_natural_rock && !is_smoothed());
  }
  // ThingDef.IsFence.
  bool is_fence() const { return building && building->is_fence; }
  // ThingDef.AffectsRegions: impassable, a door or a fence.
  bool affects_regions() const { return passability == Traversability::Impassable || is_door() || is_fence(); }
  // ThingDef.AffectsReachability: AffectsRegions, or a def whose occupied
  // cells are reachable diagonally (TouchPathEndModeUtility.
  // MakesOccupiedCellsAlwaysReachableDiagonally: CanInteractThroughCorners;
  // the sim makes no frames, whose built def would decide).
  bool affects_reachability() const { return affects_regions() || interacts_through_corners(); }
  // ThingDef.IsCorpse: thingClass derives from Corpse.
  bool is_corpse() const { return thing_class == "Corpse" || thing_class == "UnnaturalCorpse"; }
  // EdificeUtility.IsEdifice: a Building with building.isEdifice. ThingDef.PostLoad
  // gives every Building def a BuildingProperties (the loader does the same).
  bool is_edifice() const { return category == ThingCategory::Building && building && building->is_edifice; }
  // ThingDef.BlocksPlanting with canWipePlants false, the form GenSpawn.SpawningWipes uses.
  bool blocks_planting() const {
    if (building && (building->supports_plants() || building->is_attachment)) return false;
    return block_plants || category == ThingCategory::Plant || fillage() != FillCategory::None || is_edifice();
  }
  // ThingDef.GetCompProperties<T>: the first comp of that class.
  template <class T>
  const T* comp_properties() const {
    for (const Poly<CompProperties>& comp : comps) {
      if (comp == nullptr) continue;
      if (const T* typed = comp->as<T>()) return typed;
    }
    return nullptr;
  }
  // ThingDef.EverTransmitsPower includes batteries and other power comps.
  bool ever_transmits_power() const {
    for (const Poly<CompProperties>& comp : comps) {
      if (comp == nullptr) continue;
      const auto* power = comp->as<CompProperties_Power>();
      if (power != nullptr && power->transmits_power) return true;
    }
    return false;
  }
  // ThingDef.IsShieldThatBlocksRanged.
  bool is_shield_that_blocks_ranged() const {
    const CompProperties_Shield* shield = comp_properties<CompProperties_Shield>();
    return shield != nullptr && shield->blocks_ranged_weapons;
  }
  // StatWorker.GetBaseValueFor: the first statBases entry for the stat, else the
  // caller's default (the StatDef's defaultBaseValue in the game).
  float stat_base(std::string_view stat_def_name, float default_value) const {
    for (const StatModifier& modifier : stat_bases) {
      if (modifier.stat != nullptr && modifier.stat->def_name == stat_def_name) return modifier.value;
    }
    return default_value;
  }
  float stat_base(const StatDef& stat) const { return stat_base(stat.def_name, stat.default_base_value); }
  // ThingDef.IsMedicine: statBases lists StatDefOf.MedicalPotency.
  bool is_medicine() const {
    for (const StatModifier& modifier : stat_bases) {
      if (modifier.stat != nullptr && modifier.stat->def_name == "MedicalPotency") return true;
    }
    return false;
  }
  // ThingDef.VolumePerUnit.
  float volume_per_unit() const { return small_volume ? 0.1f : 1.0f; }

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("statBases", stat_bases);
    b.field("passability", passability);
    b.field("forcePassableByFlyingPawns", force_passable_by_flying_pawns);
    b.field("pathCost", path_cost);
    b.field("pathCostIgnoreRepeat", path_cost_ignore_repeat);
    b.field("costList", cost_list);
    b.field("costStuffCount", cost_stuff_count);
    b.field("stuffCategories", stuff_categories);
    b.field("costListForDifficulty", cost_list_for_difficulty);
    b.field("defaultPlacingRot", default_placing_rot);
    b.field("blocksAltitudes", blocks_altitudes);
    b.field("terrainAffordanceNeeded", terrain_affordance_needed);
    b.field("altitudeLayer", altitude_layer);
    b.type_name("thingClass", thing_class);
    b.field("category", category);
    b.field("tickerType", ticker_type);
    b.field("stackLimit", stack_limit);
    b.field("size", size);
    b.field("destroyable", destroyable);
    b.field("rotatable", rotatable);
    b.field("smallVolume", small_volume);
    b.field("useHitPoints", use_hit_points);
    b.field("receivesSignals", receives_signals);
    b.field("comps", comps);
    b.field("virtualDefs", virtual_defs);
    b.field("virtualDefParent", virtual_def_parent);
    b.field("randomizeRotationOnSpawn", randomize_rotation_on_spawn);
    b.field("damageMultipliers", damage_multipliers);
    b.field("isTechHediff", is_tech_hediff);
    b.field("isFrameInt", is_frame_int);
    b.field("multipleInteractionCellOffsets", multiple_interaction_cell_offsets);
    b.field("interactionCellOffset", interaction_cell_offset);
    b.field("hasInteractionCell", has_interaction_cell);
    b.field("generateCommonality", generate_commonality);
    b.field("generateAllowChance", generate_allow_chance);
    b.field("startingHpRange", starting_hp_range);
    b.field("alwaysFlee", always_flee);
    b.field("recipes", recipes);
    b.field("isMechClusterThreat", is_mech_cluster_threat);
    b.field("preventDroppingThingsOn", prevent_dropping_things_on);
    b.field("pathfinderDangerous", pathfinder_dangerous);
    b.field("canInteractThroughCorners", can_interact_through_corners);
    b.field("defaultStuff", default_stuff);
    b.field("selectable", selectable);
    b.field("isAutoAttackableMapObject", is_auto_attackable_map_object);
    b.field("alwaysHaulable", always_haulable);
    b.field("designateHaulable", designate_haulable);
    b.field("thingCategories", thing_categories);
    b.field("minifiedDef", minified_def);
    b.field("mineable", mineable);
    b.field("saveCompressible", save_compressible);
    b.field("holdsRoof", holds_roof);
    b.field("fillPercent", fill_percent);
    b.field("coversFloor", covers_floor);
    b.field("surfaceType", surface_type);
    b.field("wipesPlants", wipes_plants);
    b.field("blockPlants", block_plants);
    b.field("blockLight", block_light);
    b.field("blockWind", block_wind);
    b.field("tradeability", tradeability);
    b.field("tradeTags", trade_tags);
    b.field("healthAffectsPrice", health_affects_price);
    b.field("verbs", verbs);
    b.field("tools", tools);
    b.field("equipmentType", equipment_type);
    b.field("techLevel", tech_level);
    b.field("weaponClasses", weapon_classes);
    b.field("weaponTags", weapon_tags);
    b.field("techHediffsTags", tech_hediffs_tags);
    b.field("violentTechHediff", violent_tech_hediff);
    b.field("destroyOnDrop", destroy_on_drop);
    b.field("equippedStatOffsets", equipped_stat_offsets);
    b.field("projectileWhenLoaded", projectile_when_loaded);
    b.field("filth", filth);
    b.field("gas", gas);
    b.field("building", building);
    b.field("race", race);
    b.field("apparel", apparel);
    b.field("plant", plant);
    b.field("projectile", projectile);
    b.field("stuffProps", stuff_props);
    b.field("ingestible", ingestible);
    b.field("pawnFlyer", pawn_flyer);
    b.ignore({// BuildableDef
              "fertility", "stuffCategorySummary", "drawStyleCategory", "clearBuildingArea",
              "resourcesFractionWhenDeconstructed",
              "dominantStyleCategory",
              "forceMoveItemsBeforeConstruction", "isAltar", "useStuffTerrainAffordance", "buildingPrerequisites",
              "discoveryPrerequisites", "researchPrerequisites", "minMonolithLevel", "constructionSkillPrerequisite",
              "artisticSkillPrerequisite", "minTechLevelToBuild", "maxTechLevelToBuild",
              "requireInspectedGravEngine", "repairEffect", "constructEffect", "colorPerStuff",
              "canGenerateDefaultDesignator", "ideoBuilding", "specialDisplayRadius", "placeWorkers",
              "designationCategory", "designatorDropdown", "designationHotKey", "uiOrder", "uiIconPath",
              "uiIconPathsStuff", "uiIconOffset", "uiIconColor", "uiIconColorTwo", "uiIconForStackCount",
              // ThingDef: production, trade, UI, graphics and sound
              "devNote", "killedLeavingsRanges", "killedLeavings", "killedLeavingsPlayerHostile",
              "killedLeavingsChance", "forceLeavingsAllowed", "butcherProducts", "smeltProducts", "smeltable",
              "burnableByRecipe", "recipeMaker", "isUnfinishedThing",
              "leaveResourcesWhenKilled", "slagDef", "interactionCellIcon", "interactionCellIconReverse",
              "filthLeaving", "forceDebugSpawnable", "intricate", "scatterableOnMapGen", "deepCommonality",
              "deepCountPerCell", "deepCountPerPortion", "deepLumpSizeRange", "canOverlapZones",
              "thingSetMakerTags", "messageOnDeteriorateInStorage",
              "deteriorateFromEnvironmentalEffects", "canDeteriorateUnspawned", "canLoadIntoCaravan",
              "displayNumbersBetweenSameDefDistRange", "minRewardCount", "preventSkyfallersLandingOn",
              "requiresFactionToAcquire", "relicChance", "orderedTakeGroup", "allowedArchonexusCount",
              "possessionCount", "notifyMapRemoved", "canScatterOver", "genericMarketSellable", "drawHighlight",
              "highlightColor", "drawHighlightOnlyForHostile", "autoTargetNearbyIdenticalThings",
              "hiddenWhileUndiscovered", "disableImpassableShotOverConfigError",
              "showInSearch", "bringAlongOnGravship", "dropPodFaller", "dropPodActive",
              "preventSpawningInResourcePod", "noRightClickDraftAttack", "gravshipSpawnPriority", "replaceTags",
              "preventGravshipLandingOn", "graphicData", "drawerType", "drawOffscreen", "colorGenerator",
              "hideAtSnowOrSandDepth", "drawDamagedOverlay", "castEdgeShadows", "staticSunShadowHeight",
              "useSameGraphicForGhost", "useBlueprintGraphicAsGhost", "randomStyle", "randomStyleChance",
              "canEditAnyStyle", "dontPrint", "killedLeavingsExpandRect", "minifiedManualDraw",
              "minifiedDrawScale", "overrideMinifiedRot", "minifiedDrawOffset", "deselectedSelectionBracketFactor",
              "containedPawnsSelectable", "containedItemsSelectable", "neverMultiSelect", "hasTooltip",
              "inspectorTabs", "seeThroughFog", "drawGUIOverlay", "drawGUIOverlayQuality",
              "resourceReadoutPriority", "resourceReadoutAlwaysShow", "drawPlaceWorkersWhileSelected",
              "drawPlaceWorkersWhileInstallBlueprintSelected", "storedConceptLearnOpportunity", "uiIconScale",
              "hasCustomRectForSelector", "hideStats", "hideInspect", "onlyShowInspectString", "hideMainDesc",
              "socialPropernessMatters", "stealable", "soundSpawned",
              "soundDrop", "soundPickup", "soundInteract", "soundImpactDefault", "soundPlayInstrument", "soundOpen",
              "isSaveable", "neverOverlapFloors",
              "blockWeather", "tradeNeverStack", "tradeNeverGenerateStacked",
              "colorGeneratorInTraderStock", "equippedAngleOffset", "equippedDistanceOffset", "meleeHitSound",
              "recoilPower", "recoilRelaxation", "rotateInShelves",
              "mergeVerbGizmos", "entityDefToBuild", "ideoBuildingNamerBase", "entityCodexEntry",
              "mote", "skyfaller", "ritualFocus", "ingredient", "portal", "canBeUsedUnderRoof"});
    b.subclass("ThingDef", ammo);
  }
};

inline bool StuffProperties::can_make(const ThingDef& t) const {
  if (!t.made_from_stuff()) return false;
  for (const StuffCategoryDef* wanted : t.stuff_categories) {
    for (const StuffCategoryDef* own : categories) {
      if (wanted == own) return true;
    }
  }
  return false;
}

}  // namespace rwsim
