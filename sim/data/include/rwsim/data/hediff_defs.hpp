#pragma once

// Hediff definitions: Verse.HediffDef with its stages and comp properties, and
// Verse.PawnCapacityDef, which capacity modifiers and stats name.

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/verb_properties.hpp"

namespace rwsim {

struct PawnCapacityDef : Def {
  static constexpr std::string_view kTypeName = "PawnCapacityDef";

  int list_order = 0;
  std::string worker_class = "PawnCapacityWorker";
  bool lethal_flesh = false;
  bool lethal_mechanoids = false;
  float min_for_capable = 0.0f;
  float min_value = 0.0f;
  bool zero_if_cannot_be_awake = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("listOrder", list_order);
    b.type_name("workerClass", worker_class);
    b.field("lethalFlesh", lethal_flesh);
    b.field("lethalMechanoids", lethal_mechanoids);
    b.field("minForCapable", min_for_capable);
    b.field("minValue", min_value);
    b.field("zeroIfCannotBeAwake", zero_if_cannot_be_awake);
    b.ignore({"labelMechanoids", "labelAnimals", "labelAnomalyEntity", "labelDrones", "showOnHumanlikes",
              "showOnAnimals", "showOnMechanoids", "showOnAnomalyEntities", "showOnDrones", "showOnCaravanHealthTab"});
  }
};

// The HediffComp classes the health area names, the System.Type a
// HediffCompProperties.compClass resolves to when the pack loads; Other for
// every other class.
enum class HediffCompClass : std::uint8_t {
  Other,
  TendDuration,
  GetsPermanent,
  Disappears,
  DisappearsDisableable,
  DisappearsPausableLethalInjuries,
  DisappearsOnDeath,
  SeverityPerDay,
  SeverityPerSecond,
  ReactOnDamage,
  DissolveGearOnDeath,
  HealPermanentWounds,
  Immunizable,
  ImmunizableToxic,
  Infecter,
  GrowthMode,
  SkillDecay,
  VerbGiver,
  Discoverable,
  SurgeryInspectable,
  DrugEffectFactor,
  Effecter,
  FleshbeastEmerge,
  MessageAfterTicks,
  PsychicHarmonizer,
  ThoughtSetter,
  RecoveryThought,
  LetterOnDeath,
  MessageAboveSeverity,
  MessageOnRemoval,
  MessageStageIncreased,
  AttachPoints,
  SeverityFromEntropy,
  Invisibility,
  Disorientation,
  SeverityFromHemogen,
  VacuumExposure,
  SeverityFromGasDensityDirect,
  // Combat Extended's (CE 1.6.7.4.0, Source/CombatExtended/CombatExtended/Comps).
  Stabilize,
  InfecterCE,
  Beanbag,
  Venom,
  FleshOnly,
  Prometheum,
};

// Verse.HediffCompProperties. The XML picks the subclass with a Class attribute
// and each subclass constructor names its HediffComp in compClass.
struct HediffCompProperties : PolyBase {
  static constexpr std::string_view kClassName = "HediffCompProperties";
  using PolyRoot = HediffCompProperties;

  std::string comp_class;
  // comp_class_name() resolved once the properties are bound (post_load).
  HediffCompClass comp = HediffCompClass::Other;

  // The HediffComp class the properties make: compClass, else, for properties
  // of a class the sim binds as the base (whose constructor would have named
  // it), HediffComp_X for HediffCompProperties_X.
  std::string comp_class_name() const;
  // Resolves comp from comp_class_name(); the loader calls it after binding.
  void post_load();

  template <class B>
  void bind(B& b) {
    b.type_name("compClass", comp_class);
  }
};

struct HediffCompProperties_TendDuration final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_TendDuration";

  HediffCompProperties_TendDuration() { comp_class = "HediffComp_TendDuration"; }

  float base_tend_duration_hours = -1.0f;
  float tend_overlap_hours = 3.0f;
  bool tend_all_at_once = false;
  int disappears_at_total_tend_quality = -1;
  float severity_per_day_tended = 0.0f;
  bool show_tend_quality = true;

  // HediffCompProperties_TendDuration.TendIsPermanent and the tick getters.
  bool tend_is_permanent() const { return base_tend_duration_hours < 0.0f; }
  int tend_ticks_full() const { return mathf::round_to_int((base_tend_duration_hours + tend_overlap_hours) * 2500.0f); }
  int tend_ticks_base() const { return mathf::round_to_int(base_tend_duration_hours * 2500.0f); }
  int tend_ticks_overlap() const { return mathf::round_to_int(tend_overlap_hours * 2500.0f); }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("baseTendDurationHours", base_tend_duration_hours);
    b.field("tendOverlapHours", tend_overlap_hours);
    b.field("tendAllAtOnce", tend_all_at_once);
    b.field("disappearsAtTotalTendQuality", disappears_at_total_tend_quality);
    b.field("severityPerDayTended", severity_per_day_tended);
    b.field("showTendQuality", show_tend_quality);
    b.ignore({"labelTendedWell", "labelTreatedWell", "labelTendedWellInner", "labelTreatedWellInner",
              "labelSolidTendedWell", "labelSolidTreatedWell"});
  }
};

struct HediffCompProperties_GetsPermanent final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_GetsPermanent";

  HediffCompProperties_GetsPermanent() { comp_class = "HediffComp_GetsPermanent"; }

  float become_permanent_chance_factor = 1.0f;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("becomePermanentChanceFactor", become_permanent_chance_factor);
    b.ignore({"permanentLabel", "instantlyPermanentLabel"});
  }
};

struct HediffCompProperties_Disappears : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_Disappears";

  HediffCompProperties_Disappears() { comp_class = "HediffComp_Disappears"; }

  IntRange disappears_after_ticks;
  bool show_remaining_time = false;
  bool can_use_decimals_short_form = false;
  const MentalStateDef* required_mental_state = nullptr;
  bool send_letter_on_disappear_if_dead = true;
  bool leave_fresh_wounds = true;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("disappearsAfterTicks", disappears_after_ticks);
    b.field("showRemainingTime", show_remaining_time);
    b.field("canUseDecimalsShortForm", can_use_decimals_short_form);
    b.field("requiredMentalState", required_mental_state);
    b.field("sendLetterOnDisappearIfDead", send_letter_on_disappear_if_dead);
    b.field("leaveFreshWounds", leave_fresh_wounds);
    b.ignore({"messageOnDisappear", "letterTextOnDisappear", "letterLabelOnDisappear"});
  }
};

struct HediffCompProperties_Infecter : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_Infecter";

  HediffCompProperties_Infecter() { comp_class = "HediffComp_Infecter"; }

  float infection_chance = 0.5f;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("infectionChance", infection_chance);
  }
};

// Verse.HediffDefFactor: another hediff scaling this one's severity gain.
struct HediffDefFactor {
  const HediffDef* hediff_def = nullptr;
  float factor = 1.0f;

  template <class B>
  void bind(B& b) {
    b.field("hediffDef", hediff_def);
    b.field("factor", factor);
  }
};

struct HediffCompProperties_Immunizable final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_Immunizable";

  HediffCompProperties_Immunizable() { comp_class = "HediffComp_Immunizable"; }

  float immunity_per_day_not_sick = 0.0f;
  float immunity_per_day_sick = 0.0f;
  float severity_per_day_not_immune = 0.0f;
  float severity_per_day_immune = 0.0f;
  FloatRange severity_per_day_not_immune_random_factor{1.0f, 1.0f};
  std::vector<HediffDefFactor> severity_factors_from_hediffs;
  bool hidden = false;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("immunityPerDayNotSick", immunity_per_day_not_sick);
    b.field("immunityPerDaySick", immunity_per_day_sick);
    b.field("severityPerDayNotImmune", severity_per_day_not_immune);
    b.field("severityPerDayImmune", severity_per_day_immune);
    b.field("severityPerDayNotImmuneRandomFactor", severity_per_day_not_immune_random_factor);
    b.field("severityFactorsFromHediffs", severity_factors_from_hediffs);
    b.field("hidden", hidden);
  }
};

// Verse.HediffCompProperties_Invisibility (PsychicInvisibility, and the
// Anomaly entities' hediffs): the pawn cannot be perceived while the comp is
// not visible (world/invisibility.hpp reads it, health ticks it).
struct HediffCompProperties_Invisibility final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_Invisibility";

  HediffCompProperties_Invisibility() { comp_class = "HediffComp_Invisibility"; }

  bool visible_to_player = false;
  int fade_duration_ticks = 0;
  int recover_from_disrupted_ticks = 0;
  bool affected_by_disruptor = true;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("visibleToPlayer", visible_to_player);
    b.field("fadeDurationTicks", fade_duration_ticks);
    b.field("recoverFromDisruptedTicks", recover_from_disrupted_ticks);
    b.field("affectedByDisruptor", affected_by_disruptor);
  }
};

// Verse.HediffCompProperties_Disorientation (PsychicVertigo): the pawn
// wanders off a short way now and then.
struct HediffCompProperties_Disorientation final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_Disorientation";

  HediffCompProperties_Disorientation() { comp_class = "HediffComp_Disorientation"; }

  float wander_mtb_hours = -1.0f;
  float wander_radius = 0.0f;
  int single_wander_duration_ticks = -1;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("wanderMtbHours", wander_mtb_hours);
    b.field("wanderRadius", wander_radius);
    b.field("singleWanderDurationTicks", single_wander_duration_ticks);
  }
};

// Verse.HediffCompProperties_SeverityFromEntropy (the PsychicEntropy
// hediff): the comp sets the severity to the neural heat's relative value.
struct HediffCompProperties_SeverityFromEntropy final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_SeverityFromEntropy";

  HediffCompProperties_SeverityFromEntropy() { comp_class = "HediffComp_SeverityFromEntropy"; }
};

// Verse.HediffCompProperties_SeverityFromGasDensityDirect (Biotech's
// ToxGasExposure): maps gas density percent to discrete severity stages.
struct HediffCompProperties_SeverityFromGasDensityDirect final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_SeverityFromGasDensityDirect";

  GasType gas_type = GasType::BlindSmoke;
  int interval_ticks = 60;
  std::vector<float> density_stages;

  HediffCompProperties_SeverityFromGasDensityDirect() { comp_class = "HediffComp_SeverityFromGasDensityDirect"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("gasType", gas_type);
    b.field("intervalTicks", interval_ticks);
    b.field("densityStages", density_stages);
  }
};

// Verse.HediffCompProperties_VacuumExposure.
struct HediffCompProperties_VacuumExposure final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_VacuumExposure";

  float severity_per_second_unexposed = 0.0f;

  HediffCompProperties_VacuumExposure() { comp_class = "HediffComp_VacuumExposure"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("severityPerSecondUnexposed", severity_per_second_unexposed);
  }
};

// Verse.HediffCompProperties_SeverityFromHemogen (the HemogenCraving
// hediff): the severity moves each tick by the hourly rate for a pawn with
// hemogen left, or the one for an empty hemogen gene.
struct HediffCompProperties_SeverityFromHemogen final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_SeverityFromHemogen";

  float severity_per_hour_empty = 0.0f;
  float severity_per_hour_hemogen = 0.0f;

  HediffCompProperties_SeverityFromHemogen() { comp_class = "HediffComp_SeverityFromHemogen"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("severityPerHourEmpty", severity_per_hour_empty);
    b.field("severityPerHourHemogen", severity_per_hour_hemogen);
  }
};

struct HediffCompProperties_SeverityPerDay final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_SeverityPerDay";

  HediffCompProperties_SeverityPerDay() { comp_class = "HediffComp_SeverityPerDay"; }

  float severity_per_day = 0.0f;
  bool show_days_to_recover = false;
  bool show_hours_to_recover = false;
  float mechanitor_factor = 1.0f;
  float reverse_severity_change_chance = 0.0f;
  FloatRange severity_per_day_range = FloatRange::zero();
  float min_age = 0.0f;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("severityPerDay", severity_per_day);
    b.field("showDaysToRecover", show_days_to_recover);
    b.field("showHoursToRecover", show_hours_to_recover);
    b.field("mechanitorFactor", mechanitor_factor);
    b.field("reverseSeverityChangeChance", reverse_severity_change_chance);
    b.field("severityPerDayRange", severity_per_day_range);
    b.field("minAge", min_age);
  }
};

// Verse.HediffCompProperties_DrugEffectFactor.
struct HediffCompProperties_DrugEffectFactor : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_DrugEffectFactor";
  const ChemicalDef* chemical = nullptr;

  HediffCompProperties_DrugEffectFactor() { comp_class = "HediffComp_DrugEffectFactor"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("chemical", chemical);
  }
};

struct HediffCompProperties_VerbGiver final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_VerbGiver";

  HediffCompProperties_VerbGiver() { comp_class = "HediffComp_VerbGiver"; }

  std::vector<VerbProperties> verbs;
  std::vector<Tool> tools;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("verbs", verbs);
    b.field("tools", tools);
    b.ignore({"ownerTypeOverride"});
  }
};

struct HediffCompProperties_Discoverable : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_Discoverable";

  HediffCompProperties_Discoverable() { comp_class = "HediffComp_Discoverable"; }

  bool send_letter_when_discovered = false;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("sendLetterWhenDiscovered", send_letter_when_discovered);
    b.ignore({"discoverLetterLabel", "discoverLetterText", "messageType", "letterType"});
  }
};

struct HediffCompProperties_DisappearsOnDeath : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_DisappearsOnDeath";

  HediffCompProperties_DisappearsOnDeath() { comp_class = "HediffComp_DisappearsOnDeath"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
  }
};

struct HediffCompProperties_KillAfterDays : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_KillAfterDays";

  HediffCompProperties_KillAfterDays() { comp_class = "HediffComp_KillAfterDays"; }

  int days = 0;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("days", days);
  }
};

struct HediffCompProperties_ChanceToRemove : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_ChanceToRemove";

  HediffCompProperties_ChanceToRemove() { comp_class = "HediffComp_ChanceToRemove"; }

  int interval_ticks = 0;
  float chance = 0.0f;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("intervalTicks", interval_ticks);
    b.field("chance", chance);
  }
};

struct HediffCompProperties_DisappearsDisableable : HediffCompProperties_Disappears {
  static constexpr std::string_view kClassName = "HediffCompProperties_DisappearsDisableable";

  HediffCompProperties_DisappearsDisableable() { comp_class = "HediffComp_DisappearsDisableable"; }

  bool initially_disabled = false;

  template <class B>
  void bind(B& b) {
    HediffCompProperties_Disappears::bind(b);
    b.field("initiallyDisabled", initially_disabled);
  }
};

struct HediffCompProperties_DisappearsAndKills final : HediffCompProperties_DisappearsDisableable {
  static constexpr std::string_view kClassName = "HediffCompProperties_DisappearsAndKills";

  HediffCompProperties_DisappearsAndKills() { comp_class = "HediffComp_DisappearsAndKills"; }
};

struct HediffCompProperties_SeverityPerSecond final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_SeverityPerSecond";

  HediffCompProperties_SeverityPerSecond() { comp_class = "HediffComp_SeverityPerSecond"; }

  FloatRange severity_per_second_range = FloatRange::zero();

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("severityPerSecondRange", severity_per_second_range);
  }
};

struct HediffCompProperties_ReactOnDamage final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_ReactOnDamage";

  HediffCompProperties_ReactOnDamage() { comp_class = "HediffComp_ReactOnDamage"; }

  const DamageDef* damage_def_incoming = nullptr;
  const BodyPartDef* create_hediff_on = nullptr;
  const HediffDef* create_hediff = nullptr;
  bool vomit = false;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("damageDefIncoming", damage_def_incoming);
    b.field("createHediffOn", create_hediff_on);
    b.field("createHediff", create_hediff);
    b.field("vomit", vomit);
  }
};

// The fleck and mote are visual, but HediffComp_DissolveGearOnDeath.Notify_PawnKilled
// draws a position for each of moteCount motes when either is set, so their
// names and the count and offset range are bound. Filth and sound are not.
struct HediffCompProperties_DissolveGearOnDeath final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_DissolveGearOnDeath";

  HediffCompProperties_DissolveGearOnDeath() { comp_class = "HediffComp_DissolveGearOnDeath"; }

  // FleckDef and ThingDef names; only whether one is set matters.
  std::string fleck;
  std::string mote;
  int mote_count = 3;
  FloatRange mote_offset_range{0.2f, 0.4f};
  const HediffDef* injury_created_on_death = nullptr;
  IntRange injury_count;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("fleck", fleck);
    b.field("mote", mote);
    b.field("moteCount", mote_count);
    b.field("moteOffsetRange", mote_offset_range);
    b.field("injuryCreatedOnDeath", injury_created_on_death);
    b.field("injuryCount", injury_count);
    b.ignore({"filth", "filthCount", "sound"});
  }
};

struct HediffCompProperties_GiveHediff : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_GiveHediff";

  HediffCompProperties_GiveHediff() { comp_class = "HediffComp_GiveHediff"; }

  const HediffDef* hediff_def = nullptr;
  bool skip_if_already_exists = false;
  float at_severity = 1.0f;
  bool disappears_after_giving = false;

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("hediffDef", hediff_def);
    b.field("skipIfAlreadyExists", skip_if_already_exists);
    b.field("atSeverity", at_severity);
    b.field("disappearsAfterGiving", disappears_after_giving);
    b.ignore({"letterDef", "letterLabel", "letterText"});
  }
};

// Combat Extended's hediff comp properties, each with the C# fields in
// declaration order and their defaults.

// CombatExtended.HediffCompProperties_Stabilize: a wound a medic can stabilize,
// whose bleeding HediffComp_Stabilize.BleedModifier scales.
struct HediffCompProperties_Stabilize final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_Stabilize";

  HediffCompProperties_Stabilize() { comp_class = "HediffComp_Stabilize"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
  }
};

// CombatExtended.HediffCompProperties_InfecterCE: a wound that can get infected.
struct HediffCompProperties_InfecterCE final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_InfecterCE";

  float infection_chance_per_hour_untended = 0.01f;

  HediffCompProperties_InfecterCE() { comp_class = "HediffComp_InfecterCE"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("infectionChancePerHourUntended", infection_chance_per_hour_untended);
  }
};

// CombatExtended.HediffCompProperties_Beanbag: a less-lethal hit that cramps the
// muscles (MuscleSpasms).
struct HediffCompProperties_Beanbag final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_Beanbag";

  float base_severity_per_damage = 0.05f;

  HediffCompProperties_Beanbag() { comp_class = "HediffComp_Beanbag"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("BaseSeverityPerDamage", base_severity_per_damage);
  }
};

// CombatExtended.HediffCompProperties_Venom: a wound that builds up venom
// (VenomBuildup) for a while.
struct HediffCompProperties_Venom final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_Venom";

  float venom_per_severity = 0.0f;
  int min_ticks = 0;
  int max_ticks = 0;

  HediffCompProperties_Venom() { comp_class = "HediffComp_Venom"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
    b.field("VenomPerSeverity", venom_per_severity);
    b.field("MinTicks", min_ticks);
    b.field("MaxTicks", max_ticks);
  }
};

// CombatExtended.HediffCompProperties_FleshOnly: a hediff that only flesh gets.
struct HediffCompProperties_FleshOnly final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_FleshOnly";

  HediffCompProperties_FleshOnly() { comp_class = "HediffComp_FleshOnly"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
  }
};

// CombatExtended.HediffCompProperties_Prometheum: a pawn soaked in prometheum
// keeps burning (PrometheumSoaked).
struct HediffCompProperties_Prometheum final : HediffCompProperties {
  static constexpr std::string_view kClassName = "HediffCompProperties_Prometheum";

  HediffCompProperties_Prometheum() { comp_class = "HediffComp_Prometheum"; }

  template <class B>
  void bind(B& b) {
    HediffCompProperties::bind(b);
  }
};

template <>
struct PolyClasses<HediffCompProperties> {
  using type = TypeList<HediffCompProperties, HediffCompProperties_TendDuration, HediffCompProperties_GetsPermanent,
                        HediffCompProperties_Disappears, HediffCompProperties_Infecter,
                        HediffCompProperties_Immunizable, HediffCompProperties_SeverityPerDay,
                        HediffCompProperties_VerbGiver, HediffCompProperties_Discoverable,
                        HediffCompProperties_DisappearsOnDeath, HediffCompProperties_KillAfterDays,
                        HediffCompProperties_ChanceToRemove, HediffCompProperties_DisappearsDisableable,
                        HediffCompProperties_DisappearsAndKills, HediffCompProperties_SeverityPerSecond,
                        HediffCompProperties_ReactOnDamage, HediffCompProperties_DissolveGearOnDeath,
                        HediffCompProperties_GiveHediff, HediffCompProperties_DrugEffectFactor,
                        HediffCompProperties_SeverityFromEntropy, HediffCompProperties_Invisibility,
                        HediffCompProperties_Disorientation, HediffCompProperties_SeverityFromHemogen,
                        HediffCompProperties_VacuumExposure, HediffCompProperties_SeverityFromGasDensityDirect,
                        // Combat Extended's.
                        HediffCompProperties_Stabilize, HediffCompProperties_InfecterCE,
                        HediffCompProperties_Beanbag, HediffCompProperties_Venom, HediffCompProperties_FleshOnly,
                        HediffCompProperties_Prometheum>;
};

// Verse.HediffGiver, the base of the givers a def, a stage or a HediffGiverSetDef
// lists. The subclasses the health area does not model (HediffGiver_Random and
// the others) are bound as the base, keeping their class name, and counted in
// the load report.
struct HediffGiver : PolyBase {
  static constexpr std::string_view kClassName = "HediffGiver";
  using PolyRoot = HediffGiver;

  const HediffDef* hediff = nullptr;
  std::vector<const BodyPartDef*> parts_to_affect;
  bool can_affect_any_live_part = false;
  bool allow_on_lodgers = true;
  bool allow_on_quest_reward_pawns = true;
  bool allow_on_quest_reserved_pawns = true;
  bool allow_on_beggars = true;
  int count_to_affect = 1;

  template <class B>
  void bind(B& b) {
    b.field("hediff", hediff);
    b.field("partsToAffect", parts_to_affect);
    b.field("canAffectAnyLivePart", can_affect_any_live_part);
    b.field("allowOnLodgers", allow_on_lodgers);
    b.field("allowOnQuestRewardPawns", allow_on_quest_reward_pawns);
    b.field("allowOnQuestReservedPawns", allow_on_quest_reserved_pawns);
    b.field("allowOnBeggars", allow_on_beggars);
    b.field("countToAffect", count_to_affect);
  }
};

// Verse.HediffGiver_Bleeding: blood loss from the bleed rate total.
struct HediffGiver_Bleeding final : HediffGiver {
  static constexpr std::string_view kClassName = "HediffGiver_Bleeding";
};

// Verse.HediffGiver_BrainInjury; the letter members are not bound.
struct HediffGiver_BrainInjury final : HediffGiver {
  static constexpr std::string_view kClassName = "HediffGiver_BrainInjury";

  float chance_per_damage_pct = 0.0f;

  template <class B>
  void bind(B& b) {
    HediffGiver::bind(b);
    b.field("chancePerDamagePct", chance_per_damage_pct);
    b.ignore({"letterLabel", "letter"});
  }
};

// Verse.HediffGiver_Birthday: the chance by age fraction of gaining the hediff
// on a birthday, and the severity a pawn generated with it has accumulated.
struct HediffGiver_Birthday final : HediffGiver {
  static constexpr std::string_view kClassName = "HediffGiver_Birthday";

  SimpleCurve age_fraction_chance_curve;
  float average_severity_per_day_before_generation = 0.0f;

  template <class B>
  void bind(B& b) {
    HediffGiver::bind(b);
    b.field("ageFractionChanceCurve", age_fraction_chance_curve);
    b.field("averageSeverityPerDayBeforeGeneration", average_severity_per_day_before_generation);
  }
};

// Verse.HediffGiver_Heat: heatstroke from the ambient temperature.
struct HediffGiver_Heat : HediffGiver {
  static constexpr std::string_view kClassName = "HediffGiver_Heat";
};

// Verse.HediffGiver_Hypothermia, with the insectoid variant of the hediff.
struct HediffGiver_Hypothermia : HediffGiver {
  static constexpr std::string_view kClassName = "HediffGiver_Hypothermia";

  const HediffDef* hediff_insectoid = nullptr;

  template <class B>
  void bind(B& b) {
    HediffGiver::bind(b);
    b.field("hediffInsectoid", hediff_insectoid);
  }
};

// Verse.HediffGiver_RandomAgeCurved: a mean time between events by age
// fraction.
struct HediffGiver_RandomAgeCurved : HediffGiver {
  static constexpr std::string_view kClassName = "HediffGiver_RandomAgeCurved";

  SimpleCurve age_fraction_mtb_days_curve;
  int min_player_population = 0;

  template <class B>
  void bind(B& b) {
    HediffGiver::bind(b);
    b.field("ageFractionMtbDaysCurve", age_fraction_mtb_days_curve);
    b.field("minPlayerPopulation", min_player_population);
  }
};

// Verse.HediffGiver_Terrain: the terrain's hediff while standing on it.
struct HediffGiver_Terrain : HediffGiver {
  static constexpr std::string_view kClassName = "HediffGiver_Terrain";
};

// Verse.HediffGiver_VacuumBurn: vacuum exposure (Odyssey).
struct HediffGiver_VacuumBurn : HediffGiver {
  static constexpr std::string_view kClassName = "HediffGiver_VacuumBurn";
};

// Verse.HediffGiver_AddSeverity (the PsychicEntropy stages): on an MTB,
// gives the hediff and adds severity to it. NaN and -1 are the C# defaults
// its ConfigErrors reject.
struct HediffGiver_AddSeverity final : HediffGiver {
  static constexpr std::string_view kClassName = "HediffGiver_AddSeverity";

  float severity_amount = std::numeric_limits<float>::quiet_NaN();
  float mtb_hours = -1.0f;

  template <class B>
  void bind(B& b) {
    HediffGiver::bind(b);
    b.field("severityAmount", severity_amount);
    b.field("mtbHours", mtb_hours);
  }
};

// Verse.HediffGiver_Refresh (the PsychicEntropy overwhelming stage): resets
// the hediff's age, or gives it.
struct HediffGiver_Refresh final : HediffGiver {
  static constexpr std::string_view kClassName = "HediffGiver_Refresh";
};

template <>
struct PolyClasses<HediffGiver> {
  using type = TypeList<HediffGiver, HediffGiver_Bleeding, HediffGiver_BrainInjury, HediffGiver_Birthday,
                        HediffGiver_Heat, HediffGiver_Hypothermia, HediffGiver_RandomAgeCurved, HediffGiver_Terrain,
                        HediffGiver_VacuumBurn, HediffGiver_AddSeverity, HediffGiver_Refresh>;
};

// Verse.MentalStateGiver.
struct MentalStateGiver {
  const MentalStateDef* mental_state = nullptr;
  float mtb_days = 0.0f;

  template <class B>
  void bind(B& b) {
    b.field("mentalState", mental_state);
    b.field("mtbDays", mtb_days);
  }
};

// Verse.PawnCapacityModifier.
struct PawnCapacityModifier {
  const PawnCapacityDef* capacity = nullptr;
  float offset = 0.0f;
  float set_max = 999.0f;
  float post_factor = 1.0f;
  const StatDef* stat_factor_mod = nullptr;
  SimpleCurve set_max_curve_override;
  const StatDef* set_max_curve_evaluate_stat = nullptr;

  // PawnCapacityModifier.SetMaxDefined: an explicit setMax, or a curve with the
  // stat it is evaluated on.
  bool set_max_defined() const {
    if (mathf::approximately(set_max, 999.0f)) {
      return !set_max_curve_override.empty() && set_max_curve_evaluate_stat != nullptr;
    }
    return true;
  }

  template <class B>
  void bind(B& b) {
    b.field("capacity", capacity);
    b.field("offset", offset);
    b.field("setMax", set_max);
    b.field("postFactor", post_factor);
    b.field("statFactorMod", stat_factor_mod);
    b.field("setMaxCurveOverride", set_max_curve_override);
    b.field("setMaxCurveEvaluateStat", set_max_curve_evaluate_stat);
  }
};

// Verse.InjuryProps.
struct InjuryProps {
  float pain_per_severity = 1.0f;
  float average_pain_per_severity_permanent = 0.5f;
  float bleed_rate = 0.0f;
  bool can_merge = false;

  template <class B>
  void bind(B& b) {
    b.field("painPerSeverity", pain_per_severity);
    b.field("averagePainPerSeverityPermanent", average_pain_per_severity_permanent);
    b.field("bleedRate", bleed_rate);
    b.field("canMerge", can_merge);
    b.ignore({"destroyedLabel", "destroyedOutLabel", "useRemovedLabel", "alwaysUseDestroyedLabel"});
  }
};

// Verse.AddedBodyPartProps.
struct AddedBodyPartProps {
  float part_efficiency = 1.0f;
  bool solid = true;
  bool is_good_weapon = false;
  bool better_than_natural = false;

  template <class B>
  void bind(B& b) {
    b.field("partEfficiency", part_efficiency);
    b.field("solid", solid);
    b.field("isGoodWeapon", is_good_weapon);
    b.field("betterThanNatural", better_than_natural);
  }
};

// Verse.HediffStage.
struct HediffStage {
  float min_severity = 0.0f;
  std::string label;
  bool become_visible = true;
  bool life_threatening = false;
  float vomit_mtb_days = -1.0f;
  float death_mtb_days = -1.0f;
  bool mtb_death_destroys_brain = false;
  float pain_factor = 1.0f;
  float pain_offset = 0.0f;
  float total_bleed_factor = 1.0f;
  float natural_healing_factor = -1.0f;
  float regeneration = -1.0f;
  float forget_memory_thought_mtb_days = -1.0f;
  float pct_conditional_thoughts_nullified = 0.0f;
  float pct_all_thought_nullification = 0.0f;
  float opinion_of_others_factor = 1.0f;
  float fertility_factor = 1.0f;
  float hunger_rate_factor = 1.0f;
  float hunger_rate_factor_offset = 0.0f;
  float rest_fall_factor = 1.0f;
  float rest_fall_factor_offset = 0.0f;
  float social_fight_chance_factor = 1.0f;
  float food_poisoning_chance_factor = 1.0f;
  float mental_break_mtb_days = -1.0f;
  bool blocks_mental_breaks = false;
  bool blocks_inspirations = false;
  float override_mood_base = -1.0f;
  float severity_gain_factor = 1.0f;
  bool remove_roam_mtb = false;
  bool prevent_vacuum_burns = false;
  std::vector<MentalBreakIntensity> allowed_mental_break_intensities;
  std::vector<const HediffDef*> make_immune_to;
  std::vector<PawnCapacityModifier> cap_mods;
  std::vector<Poly<HediffGiver>> hediff_givers;
  std::vector<MentalStateGiver> mental_state_givers;
  std::vector<StatModifier> stat_offsets;
  std::vector<StatModifier> stat_factors;
  std::vector<StatModifierBySeverity> stat_offsets_by_severity;
  std::vector<StatModifierBySeverity> stat_factors_by_severity;
  std::vector<DamageFactor> damage_factors;
  std::vector<const NeedDef*> enables_needs;
  std::vector<const NeedDef*> disables_needs;
  bool multiply_stat_changes_by_severity = false;
  const StatDef* stat_offset_effect_multiplier = nullptr;
  const StatDef* stat_factor_effect_multiplier = nullptr;
  const StatDef* capacity_factor_effect_multiplier = nullptr;
  WorkTags disabled_work_tags = WorkTags::None;
  bool blocks_sleeping = false;
  float part_efficiency_offset = 0.0f;
  bool part_ignore_missing_hp = false;
  bool destroy_part = false;

  // HediffStage.AffectsSocialInteractions and AffectsMemory.
  bool affects_social_interactions() const { return opinion_of_others_factor != 1.0f; }
  bool affects_memory() const { return forget_memory_thought_mtb_days > 0.0f || pct_conditional_thoughts_nullified > 0.0f; }

  template <class B>
  void bind(B& b) {
    b.field("minSeverity", min_severity);
    b.field("label", label);
    b.field("becomeVisible", become_visible);
    b.field("lifeThreatening", life_threatening);
    b.field("vomitMtbDays", vomit_mtb_days);
    b.field("deathMtbDays", death_mtb_days);
    b.field("mtbDeathDestroysBrain", mtb_death_destroys_brain);
    b.field("painFactor", pain_factor);
    b.field("painOffset", pain_offset);
    b.field("totalBleedFactor", total_bleed_factor);
    b.field("naturalHealingFactor", natural_healing_factor);
    b.field("regeneration", regeneration);
    b.field("forgetMemoryThoughtMtbDays", forget_memory_thought_mtb_days);
    b.field("pctConditionalThoughtsNullified", pct_conditional_thoughts_nullified);
    b.field("pctAllThoughtNullification", pct_all_thought_nullification);
    b.field("opinionOfOthersFactor", opinion_of_others_factor);
    b.field("fertilityFactor", fertility_factor);
    b.field("hungerRateFactor", hunger_rate_factor);
    b.field("hungerRateFactorOffset", hunger_rate_factor_offset);
    b.field("restFallFactor", rest_fall_factor);
    b.field("restFallFactorOffset", rest_fall_factor_offset);
    b.field("socialFightChanceFactor", social_fight_chance_factor);
    b.field("foodPoisoningChanceFactor", food_poisoning_chance_factor);
    b.field("mentalBreakMtbDays", mental_break_mtb_days);
    b.field("blocksMentalBreaks", blocks_mental_breaks);
    b.field("blocksInspirations", blocks_inspirations);
    b.field("overrideMoodBase", override_mood_base);
    b.field("severityGainFactor", severity_gain_factor);
    b.field("removeRoamMtb", remove_roam_mtb);
    b.field("preventVacuumBurns", prevent_vacuum_burns);
    b.field("allowedMentalBreakIntensities", allowed_mental_break_intensities);
    b.field("makeImmuneTo", make_immune_to);
    b.field("capMods", cap_mods);
    b.field("hediffGivers", hediff_givers);
    b.field("mentalStateGivers", mental_state_givers);
    b.field("statOffsets", stat_offsets);
    b.field("statFactors", stat_factors);
    b.field("statOffsetsBySeverity", stat_offsets_by_severity);
    b.field("statFactorsBySeverity", stat_factors_by_severity);
    b.field("damageFactors", damage_factors);
    b.field("enablesNeeds", enables_needs);
    b.field("disablesNeeds", disables_needs);
    b.field("multiplyStatChangesBySeverity", multiply_stat_changes_by_severity);
    b.field("statOffsetEffectMultiplier", stat_offset_effect_multiplier);
    b.field("statFactorEffectMultiplier", stat_factor_effect_multiplier);
    b.field("capacityFactorEffectMultiplier", capacity_factor_effect_multiplier);
    b.field("disabledWorkTags", disabled_work_tags);
    b.field("blocksSleeping", blocks_sleeping);
    b.field("partEfficiencyOffset", part_efficiency_offset);
    b.field("partIgnoreMissingHP", part_ignore_missing_hp);
    b.field("destroyPart", destroy_part);
    b.ignore({"overrideLabel", "tale", "showRegenerationStat", "mentalBreakExplanation", "overrideTooltip",
              "extraTooltip"});
  }
};

struct HediffDef : Def {
  static constexpr std::string_view kTypeName = "HediffDef";

  std::string hediff_class = "Hediff";
  std::vector<Poly<HediffCompProperties>> comps;
  float initial_severity = 0.5f;
  float lethal_severity = -1.0f;
  std::vector<HediffStage> stages;
  // HediffDef.StageAtSeverity: the last stage whose minSeverity the severity
  // reaches, else the first; Hediff.CurStageIndex.
  int stage_at_severity(float severity) const {
    for (int i = static_cast<int>(stages.size()) - 1; i >= 0; --i) {
      if (severity >= stages[static_cast<std::size_t>(i)].min_severity) return i;
    }
    return 0;
  }
  bool tendable = false;
  bool is_bad = true;
  bool price_impact = false;
  float price_offset = 0.0f;
  const ThingDef* spawn_thing_on_removed = nullptr;
  float chance_to_cause_no_pain = 0.0f;
  bool can_apply_dod_chance_for_capacity_changes = false;
  bool makes_sick_thought = false;
  bool makes_alert = true;
  const NeedDef* chemical_need = nullptr;
  float min_severity = 0.0f;
  float max_severity = std::numeric_limits<float>::max();
  bool scenario_can_add = false;
  std::vector<Poly<HediffGiver>> hediff_givers;
  bool cure_all_at_once_if_cured_by_item = false;
  bool ever_curable_by_item = true;
  std::vector<std::string> tags;
  bool chronic = false;
  bool keep_on_body_part_restoration = false;
  bool counts_as_added_part_or_implant = false;
  bool blocks_social_interaction = false;
  bool blocks_sleeping = false;
  bool level_is_quantity = false;
  bool remove_on_deathrest_start = false;
  bool prevents_crawling = false;
  bool prevents_pregnancy = false;
  bool prevents_lung_rot = false;
  bool pregnant = false;
  std::vector<std::string> remove_with_tags;
  std::vector<const BodyPartDef*> only_life_threatening_to;
  bool can_affect_bionic_or_implant = true;
  const BodyPartDef* default_install_part = nullptr;
  bool duplication_allowed = true;
  bool prevents_death = false;
  // Hediff.AllAbilitiesForReading makes one ability of each.
  std::vector<const AbilityDef*> abilities;
  bool is_infection = false;
  bool force_remove_on_resurrection = false;
  bool organic_added_bodypart = false;
  bool deprioritize_healing = false;
  bool clears_ego = false;
  std::vector<Aptitude> aptitudes;
  bool display_wound = false;
  std::optional<InjuryProps> injury_props;
  std::optional<AddedBodyPartProps> added_part_props;
  std::string label_noun;

  // HediffDef.IsAddiction. The pack names the class without its hierarchy;
  // vanilla has no subclass of Hediff_Addiction.
  bool is_addiction() const { return hediff_class == "Hediff_Addiction"; }

  // HediffDef.CompProps<T>: the first comp of that properties class.
  template <class T>
  const T* comp_props() const {
    for (const auto& comp : comps) {
      if (const T* props = comp->template as<T>()) return props;
    }
    return nullptr;
  }

  // HediffDef.HasComp, by the HediffComp class the properties name.
  bool has_comp(std::string_view comp_class) const {
    for (const auto& comp : comps) {
      if (comp->comp_class == comp_class) return true;
    }
    return false;
  }

  // HediffDef.PossibleToDevelopImmunityNaturally.
  bool possible_to_develop_immunity_naturally() const {
    const auto* immunizable = comp_props<HediffCompProperties_Immunizable>();
    return immunizable != nullptr &&
           (immunizable->immunity_per_day_not_sick > 0.0f || immunizable->immunity_per_day_sick > 0.0f);
  }

  // HediffDef.AlwaysAllowMothball: nothing about the hediff changes over time.
  bool always_allow_mothball() const {
    if (!comps.empty()) return false;
    for (const HediffStage& stage : stages) {
      if (stage.death_mtb_days > 0.0f) return false;
    }
    return hediff_givers.empty();
  }

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("hediffClass", hediff_class);
    b.field("comps", comps);
    b.field("initialSeverity", initial_severity);
    b.field("lethalSeverity", lethal_severity);
    b.field("stages", stages);
    b.field("tendable", tendable);
    b.field("isBad", is_bad);
    b.field("priceImpact", price_impact);
    b.field("priceOffset", price_offset);
    b.field("spawnThingOnRemoved", spawn_thing_on_removed);
    b.field("chanceToCauseNoPain", chance_to_cause_no_pain);
    b.field("canApplyDodChanceForCapacityChanges", can_apply_dod_chance_for_capacity_changes);
    b.field("makesSickThought", makes_sick_thought);
    b.field("makesAlert", makes_alert);
    b.field("chemicalNeed", chemical_need);
    b.field("minSeverity", min_severity);
    b.field("maxSeverity", max_severity);
    b.field("scenarioCanAdd", scenario_can_add);
    b.field("hediffGivers", hediff_givers);
    b.field("cureAllAtOnceIfCuredByItem", cure_all_at_once_if_cured_by_item);
    b.field("everCurableByItem", ever_curable_by_item);
    b.field("tags", tags);
    b.field("chronic", chronic);
    b.field("keepOnBodyPartRestoration", keep_on_body_part_restoration);
    b.field("countsAsAddedPartOrImplant", counts_as_added_part_or_implant);
    b.field("blocksSocialInteraction", blocks_social_interaction);
    b.field("blocksSleeping", blocks_sleeping);
    b.field("levelIsQuantity", level_is_quantity);
    b.field("removeOnDeathrestStart", remove_on_deathrest_start);
    b.field("preventsCrawling", prevents_crawling);
    b.field("preventsPregnancy", prevents_pregnancy);
    b.field("preventsLungRot", prevents_lung_rot);
    b.field("pregnant", pregnant);
    b.field("removeWithTags", remove_with_tags);
    b.field("onlyLifeThreateningTo", only_life_threatening_to);
    b.field("canAffectBionicOrImplant", can_affect_bionic_or_implant);
    b.field("defaultInstallPart", default_install_part);
    b.field("duplicationAllowed", duplication_allowed);
    b.field("preventsDeath", prevents_death);
    b.field("abilities", abilities);
    b.field("isInfection", is_infection);
    b.field("forceRemoveOnResurrection", force_remove_on_resurrection);
    b.field("organicAddedBodypart", organic_added_bodypart);
    b.field("deprioritizeHealing", deprioritize_healing);
    b.field("clearsEgo", clears_ego);
    b.field("aptitudes", aptitudes);
    b.field("displayWound", display_wound);
    b.field("injuryProps", injury_props);
    b.field("addedPartProps", added_part_props);
    b.field("labelNoun", label_noun);
    b.ignore({"descriptionShort", "debugLabelExtra", "taleOnVisible", "recordDownedTale",
              "overrideTooltip", "extraTooltip", "inspectString",
              "allowMothballIfLowPriorityWorldPawn", "alwaysShowSeverity", "showGizmosOnCorpse",
              "hairColorOverride", "possiblePathways", "givesInfectionPathways", "allowedMeditationFocusTypes",
              "removeOnRedressChanceByDaysCurve", "removeOnQuestLodgers",
              "removeOnRedressIfNotOfKind", "woundAnchorRange", "defaultLabelColor", "renderNodeProperties",
              "skinColorOverride", "skinColorTint", "skinColorTintStrength", "skinShader",
              "forceRenderTreeRecache", "reportStringOverrides", "battleStateLabel", "labelNounPretty",
              "targetPrefix"});
  }
};

// Verse.HediffGiverSetDef: the givers RaceProperties.hediffGiverSets names.
struct HediffGiverSetDef : Def {
  static constexpr std::string_view kTypeName = "HediffGiverSetDef";

  std::vector<Poly<HediffGiver>> hediff_givers;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("hediffGivers", hediff_givers);
  }
};

}  // namespace rwsim
