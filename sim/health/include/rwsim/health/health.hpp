#pragma once

// The health rules over the plain state in health_state.hpp: Verse.Pawn_HealthTracker,
// HediffSet, Hediff with the modelled subclasses and comps, HediffMaker,
// HealthUtility, PawnCapacitiesHandler with the PawnCapacityWorker classes,
// PawnCapacityUtility, SummaryHealthHandler and the race HediffGiver sets.
//
// Hediffs are values in pawn.health.hediffs. A pointer or reference into that
// vector stays valid only until the next call that can add or remove a hediff
// (anything taking World&), so callers hold load ids across such calls.
// Making a hediff whose class or comp is outside the model throws
// std::invalid_argument naming it. Every call that can draw opens its own
// stream {world.tick(), pawn.id, purpose, n} with one of the purposes in
// health::rng, n counting the pawn's health streams opened on this tick.

#include <cstdint>
#include <limits>
#include <string_view>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health_state.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
struct StartingHediff;
}

namespace rwsim::health {

// Sub purposes of rng_purpose::kHealth, one per family of entry points.
namespace rng {
// add_hediff, adjust_severity, try_anesthetize, cure, try_apply_giver and
// everything they cause: missing parts, giver hediffs, the death-on-downed
// roll and a kill.
inline constexpr std::uint16_t kAddHediff = rng_purpose::kHealth + 0;
// health_tick.
inline constexpr std::uint16_t kTick = rng_purpose::kHealth + 1;
// health_tick_interval.
inline constexpr std::uint16_t kTickInterval = rng_purpose::kHealth + 2;
// get_random_not_missing_part.
inline constexpr std::uint16_t kRandomPart = rng_purpose::kHealth + 3;
// post_apply_damage (pre_apply_damage draws nothing itself).
inline constexpr std::uint16_t kDamage = rng_purpose::kHealth + 4;
// kill.
inline constexpr std::uint16_t kKill = rng_purpose::kHealth + 5;
// add_starting_hediffs.
inline constexpr std::uint16_t kStartingHediffs = rng_purpose::kHealth + 6;
// check_for_state_change, remove_hediff, notify_hediff_changed,
// hediff_severity_set, heal and restore_part.
inline constexpr std::uint16_t kStateChange = rng_purpose::kHealth + 7;
// tended and do_tend.
inline constexpr std::uint16_t kTended = rng_purpose::kHealth + 8;
// make_hediff, pre_finalize_injury and set_is_permanent.
inline constexpr std::uint16_t kMakeHediff = rng_purpose::kHealth + 9;
// would_die_after_adding_hediff and would_be_downed_after_adding_hediff
// (HediffMaker draws for the missing parts they try).
inline constexpr std::uint16_t kPredicate = rng_purpose::kHealth + 10;
}  // namespace rng

// Verse.DamageWorker.DamageResult. Health fills it from add_hediff; combat
// owns the rest. hediffs holds load ids.
struct DamageResult {
  bool wounded = false;
  bool headshot = false;
  bool deflected = false;
  bool stunned = false;
  bool deflected_by_metal_armor = false;
  bool diminished = false;
  bool diminished_by_metal_armor = false;
  Thing* hit_thing = nullptr;
  std::vector<const BodyPartRecord*> parts;
  std::vector<int> hediffs;
  float total_damage_dealt = 0.0f;

  // DamageResult.LastHitPart.
  const BodyPartRecord* last_hit_part() const { return parts.empty() ? nullptr : parts.back(); }
  // DamageResult.AddPart and AddHediff.
  void add_part(Thing* thing, const BodyPartRecord* part) {
    hit_thing = thing;
    parts.push_back(part);
  }
  void add_hediff(int load_id) { hediffs.push_back(load_id); }
};

// ---- Hediff classes -------------------------------------------------------

// The modelled class of HediffDef.hediffClass; throws std::invalid_argument
// for a class outside the model.
HediffClass hediff_class(const HediffDef& def);
// Whether make_hediff can make a hediff of the def: its class and, for a
// class with comps, each comp are inside the model.
bool hediff_def_modelled(const HediffDef& def);
inline bool is_injury(const HediffRecord& hediff) { return hediff.hediff_class == HediffClass::Injury; }
inline bool is_missing_part(const HediffRecord& hediff) { return hediff.hediff_class == HediffClass::MissingPart; }
// Hediff_AddedPart, and Hediff_Implant with it (Hediff_AddedPart derives from it).
inline bool is_added_part(const HediffRecord& hediff) { return hediff.hediff_class == HediffClass::AddedPart; }
inline bool is_implant(const HediffRecord& hediff) {
  return hediff.hediff_class == HediffClass::Implant || hediff.hediff_class == HediffClass::AddedPart;
}

// ---- Body parts: HediffSet, BodyPartDef and BodyPartRecord queries ---------

const BodyDef& body(const Pawn& pawn);
// Hediff.Part: null for a whole-body hediff.
const BodyPartRecord* part_of(const Pawn& pawn, const HediffRecord& hediff);
// BodyPartDef.GetMaxHealth: CeilToInt(hitPoints * HealthScale).
float part_max_health(const Pawn& pawn, const BodyPartRecord& part);
// HediffSet.GetPartHealth; 0 for a null part.
float get_part_health(const Pawn& pawn, const BodyPartRecord* part);
bool part_is_missing(const Pawn& pawn, const BodyPartRecord& part);
// BodyPartDef.IsSolid and IsSkinCovered over the pawn's added parts.
bool is_solid(const Pawn& pawn, const BodyPartRecord& part);
bool is_skin_covered(const Pawn& pawn, const BodyPartRecord& part);
// BodyPartDef.GetHitChanceFactorFor.
float hit_chance_factor_for(const BodyPartDef& part, const DamageDef* damage);
// DamageWorker_AddInjury.ShouldReduceDamageToPreservePart: an Outside part that
// is not the core part. PawnCapacityUtility.CalculatePartEfficiency reads it
// too, so it lives here below combat.
bool should_reduce_damage_to_preserve_part(const BodyPartRecord& part);
inline bool is_inside(const BodyPartRecord& part) { return part.depth == BodyPartDepth::Inside; }
inline bool is_outside(const BodyPartRecord& part) { return part.depth == BodyPartDepth::Outside; }
// BodyPartRecord.groups contains the group named group_name (FullHead for
// BodyPartGroupDefOf.FullHead).
bool part_in_group(const BodyPartRecord& part, std::string_view group_name);
// HediffSet.GetBrain: the first not-missing part tagged ConsciousnessSource.
const BodyPartRecord* brain(const Pawn& pawn);
// HediffSet.HasHead, cached until the set changes.
bool has_head(const Pawn& pawn);
// HediffSet.GetNotMissingParts in BodyDef.AllParts order.
std::vector<const BodyPartRecord*> not_missing_parts(const Pawn& pawn,
                                                     BodyPartHeight height = BodyPartHeight::Undefined,
                                                     BodyPartDepth depth = BodyPartDepth::Undefined,
                                                     const BodyPartTagDef* tag = nullptr,
                                                     const BodyPartRecord* part_parent = nullptr);
// HediffSet.GetRandomNotMissingPart: weighted by coverage and the part's hit
// chance factor for the damage, null when nothing has coverage.
const BodyPartRecord* get_random_not_missing_part(World& world, Pawn& pawn, const DamageDef* damage,
                                                  BodyPartHeight height = BodyPartHeight::Undefined,
                                                  BodyPartDepth depth = BodyPartDepth::Undefined,
                                                  const BodyPartRecord* part_parent = nullptr);
// HediffSet.GetCoverageOfNotMissingNaturalParts.
float coverage_of_not_missing_natural_parts(const Pawn& pawn, const BodyPartRecord& part);
// HediffSet.GetMissingPartsCommonAncestors: the topmost missing parts, in
// breadth-first order from the core part.
std::vector<const HediffRecord*> missing_parts_common_ancestors(const Pawn& pawn);
// HediffSet.HasDirectlyAddedPartFor, PartOrAnyAncestorHasDirectlyAddedParts
// and AncestorHasDirectlyAddedParts.
bool has_directly_added_part_for(const Pawn& pawn, const BodyPartRecord& part);
bool part_or_any_ancestor_has_directly_added_parts(const Pawn& pawn, const BodyPartRecord& part);
bool ancestor_has_directly_added_parts(const Pawn& pawn, const BodyPartRecord& part);

// ---- Hediff queries ---------------------------------------------------------

HediffRecord* find_hediff(Pawn& pawn, int load_id);
const HediffRecord* find_hediff(const Pawn& pawn, int load_id);
// HediffSet.HasHediff, without and with a part.
bool has_hediff(const Pawn& pawn, const HediffDef& def, bool must_be_visible = false);
bool has_hediff(const Pawn& pawn, const HediffDef& def, const BodyPartRecord* part, bool must_be_visible = false);
// HediffSet.GetFirstHediffOfDef.
const HediffRecord* first_hediff_of_def(const Pawn& pawn, const HediffDef& def, bool must_be_visible = false);
HediffRecord* first_hediff_of_def(Pawn& pawn, const HediffDef& def, bool must_be_visible = false);
// Hediff.CurStageIndex and CurStage (null for a def without stages).
int hediff_stage_index(const HediffRecord& hediff);
const HediffStage* hediff_stage(const HediffRecord& hediff);
// Hediff.Visible with the Hediff_Hangover override.
bool visible(const Pawn& pawn, const HediffRecord& hediff);
// HediffComp_TendDuration.IsTended and HediffComp_GetsPermanent.IsPermanent
// through Hediff.IsTended and IsPermanent.
bool is_tended(const HediffRecord& hediff);
bool is_permanent(const HediffRecord& hediff);
// Hediff.TendableNow with the Hediff_MissingPart override.
bool tendable_now(const Pawn& pawn, const HediffRecord& hediff, bool ignore_timer = false);
// Hediff.TendPriority.
float tend_priority(const Pawn& pawn, const HediffRecord& hediff);
// Pawn_HealthTracker.HasHediffsNeedingTend.
bool has_hediffs_needing_tend(const Pawn& pawn);
// Hediff.PainOffset, PainFactor, BleedRate, Bleeding and
// SummaryHealthPercentImpact with their subclass overrides.
float pain_offset(const Pawn& pawn, const HediffRecord& hediff);
float pain_factor(const HediffRecord& hediff);
float bleed_rate(const Pawn& pawn, const HediffRecord& hediff);
bool bleeding(const Pawn& pawn, const HediffRecord& hediff);
float summary_health_percent_impact(const Pawn& pawn, const HediffRecord& hediff);
// Hediff.IsLethal and CauseDeathNow.
bool is_lethal(const HediffRecord& hediff);
bool cause_death_now(const HediffRecord& hediff);
// HediffSet.FactorForDamage: the product of the current stages' damage factors.
float factor_for_damage(const Pawn& pawn, const DamageDef* damage);
// HealthUtility.GetHediffDefFromDamage.
const HediffDef* hediff_def_from_damage(const Pawn& pawn, const DamageDef& damage, const BodyPartRecord* part);

// ---- Hediff lifecycle -------------------------------------------------------

// HediffMaker.MakeHediff: a detached hediff with its load id and Hediff.PostMake
// applied (including the comps' CompPostMake).
HediffRecord make_hediff(World& world, Pawn& pawn, const HediffDef& def, const BodyPartRecord* part = nullptr);
// HediffWithComps.TryGetComp<HediffComp_Disappears>() is not null: the hediff
// has a Disappears comp or one of its subclasses, whose ticks_to_disappear a
// caller may set on a detached hediff before adding it (PawnGenerator.GenerateGenes).
bool has_disappears_comp(const HediffRecord& hediff);
// HediffComp_GetsPermanent.PreFinalizeInjury on a detached injury; nothing for
// an injury without the comp, as the C# callers check for it. The injury must
// be on a part.
void pre_finalize_injury(World& world, Pawn& pawn, HediffRecord& injury);
// HediffComp_GetsPermanent.IsPermanent setter; nothing for a hediff without the
// comp, as the C# callers check for it.
void set_is_permanent(World& world, Pawn& pawn, HediffRecord& hediff, bool value);
// HediffComp_GetsPermanent.SetPainCategory: the category, then the tracker's
// Notify_HediffChanged, as for a detached hediff too; nothing for a hediff
// without the comp, as the C# callers check for it.
void set_pain_category(World& world, Pawn& pawn, HediffRecord& hediff, PainCategory category);
// Hediff.Severity setter: clamps and, for a hediff in the set, notifies the
// tracker when the stage changes or an injury's rounded severity rises.
void hediff_severity_set(World& world, Pawn& pawn, HediffRecord& hediff, float value);
// Pawn_HealthTracker.AddHediff. Returns the hediff with the added one's load
// id when it is in the set afterwards, else null: it merged into another, the
// def was null, its part was already missing, or something it caused removed
// it (a destroyed part, a kill). C# AddHediff returns nothing and its callers
// keep reading the object they passed (DamageWorker_AddInjury.FinalizeAndAddInjury
// reads injury.Severity and Part), so a caller that needs those values after a
// null keeps its own copy.
HediffRecord* add_hediff(World& world, Pawn& pawn, HediffRecord hediff, const BodyPartRecord* part = nullptr,
                         const DamageInfo* dinfo = nullptr, DamageResult* result = nullptr);
HediffRecord* add_hediff(World& world, Pawn& pawn, const HediffDef& def, const BodyPartRecord* part = nullptr,
                         const DamageInfo* dinfo = nullptr, DamageResult* result = nullptr);
// Pawn_HealthTracker.RemoveHediff; nothing happens when the hediff is gone.
void remove_hediff(World& world, Pawn& pawn, int load_id);
// Hediff.Heal with the Hediff_Injury override.
void heal(World& world, Pawn& pawn, int load_id, float amount);
// Hediff.Tended: HediffComp_TendDuration.CompTended and the Hediff_MissingPart
// override.
void tended(World& world, Pawn& pawn, int load_id, float quality, float max_quality);

// ---- Tending (RimWorld.TendUtility, RimWorld.Medicine) ----------------------

// TendUtility.CalculateBaseTendQuality(doctor, patient, medicine def): the
// doctor's MedicalTendQuality (0.75 without a doctor) times the medicine's
// MedicalPotency (0.3 without medicine), times 0.7 when the doctor tends
// itself (SelfTendQualityFactor), clamped to [0, the medicine's
// MedicalQualityMax] (0.7 without medicine). The patient's bed offset is not
// added: no pawn of a fight lies in a bed.
float calculate_base_tend_quality(const World& world, const Pawn* doctor, const Pawn* patient,
                                  const ThingDef* medicine);
// TendUtility.GetOptimalHediffsToTendWithSingleTreatment: the load ids of what
// one treatment tends. The tendable hediffs (TendableNow) in SortByTendPriority
// order (an unstable List.Sort by tend priority, then severity, both
// descending); the first, then every other of its def when the def tends all
// at once, else with medicine for an injury first every other injury in that
// order while the severities sum to at most 20.
std::vector<int> optimal_hediffs_to_tend(const Pawn& patient, bool using_medicine);
// Medicine.GetMedicineCountToFullyHeal: how many treatments with medicine
// tend every hediff that is tendable now.
int medicine_count_to_fully_heal(const Pawn& patient);
// TendUtility.DoTend(doctor, patient, medicine): nothing unless the patient
// has a hediff needing tending; a destroyed medicine counts as none (the game
// warns). Each hediff of optimal_hediffs_to_tend is Tended at
// calculate_base_tend_quality with the medicine's MedicalQualityMax as the
// cap (0.7 without medicine), in order on one kTended stream, then the
// medicine loses one of its stack (destroyed at the last). The records, the
// guest count, the animal bond, the ideoligion roles and quest signals are
// outside a fight; Pawn_MindState.Notify_SelfTended stamps a tick only the
// self-tend givers read, which are out of scope.
void do_tend(World& world, Pawn* doctor, Pawn& patient, Thing* medicine = nullptr);
// TendUtility.DoTend(null, patient, null): the pawn generator's tend, quality
// 0.225 with cap 0.7.
void do_tend(World& world, Pawn& patient);

// ---- Combat Extended's stabilizing (CombatExtended.HediffComp_Stabilize) ----

// CE_Utility.CanBeStabilized: a HediffWithComps that bleeds (its BleedRate
// is not 0), is neither tended nor permanent, and has HediffComp_Stabilize
// not yet stabilized.
bool can_be_stabilized(const Pawn& pawn, const HediffRecord& hediff);
// HediffComp_Stabilize.Stabilize(medic, medicine): bleedModifier becomes 1
// less 2 times the medic's MedicalTendQuality times the medicine's
// MedicalPotency, and the wound is stabilized; nothing dirties the cached
// bleed total, as in the game. A wound already stabilized or without the comp
// throws std::logic_error (the game logs an error).
void stabilize(World& world, const Pawn& medic, Pawn& patient, int load_id, const Thing& medicine);
// Pawn_HealthTracker.Notify_HediffChanged.
void notify_hediff_changed(World& world, Pawn& pawn, int load_id);
// Pawn_HealthTracker.RestorePart.
void restore_part(World& world, Pawn& pawn, const BodyPartRecord& part, int exception_load_id = -1,
                  bool check_state_change = true);
// HealthUtility.AdjustSeverity.
void adjust_severity(World& world, Pawn& pawn, const HediffDef& def, float severity_offset);
// HealthUtility.Cure.
void cure(World& world, Pawn& pawn, int load_id);
// HealthUtility.TryAnesthetize.
bool try_anesthetize(World& world, Pawn& pawn);
// PawnGenerator's HealthUtility.AddStartingHediffs over kind_def.startingHediffs.
void add_starting_hediffs(World& world, Pawn& pawn, const std::vector<StartingHediff>& entries);
// HediffGiver.TryApply for a caller outside health (the pawn generator's
// birthday givers). Appends to added_load_ids the hediffs it added that are
// still in the set.
bool try_apply_giver(World& world, Pawn& pawn, const HediffGiver& giver, std::vector<int>* added_load_ids = nullptr);

// ---- Totals and capacities --------------------------------------------------

// HediffSet.PainTotal and BleedRateTotal, cached until the set changes.
float pain_total(const Pawn& pawn);
float bleed_rate_total(const Pawn& pawn);
// SummaryHealthHandler.SummaryHealthPercent.
float summary_health_percent(const Pawn& pawn);
// HealthUtility.TicksUntilDeathDueToBloodLoss.
int ticks_until_death_due_to_blood_loss(const Pawn& pawn);
// PawnCapacitiesHandler.GetLevel and CapableOf; the World supplies the stats
// that PawnCapacityModifier and HediffStage.capacityFactorEffectMultiplier read.
float capacity_level(const World& world, const Pawn& pawn, const PawnCapacityDef& capacity);
bool capable_of(const World& world, const Pawn& pawn, const PawnCapacityDef& capacity);
// PawnCapacitiesHandler.CanBeAwake.
bool can_be_awake(const World& world, const Pawn& pawn);
// PawnCapacityUtility.CalculatePartEfficiency.
float part_efficiency(const Pawn& pawn, const BodyPartRecord& part, bool ignore_added_parts = false);
// PawnCapacityUtility.CalculateTagEfficiency without impactors: 1 with no part
// of the tag. A null lerp stands for the default FloatRange, which skips the
// lerp; a negative best_part_weight averages all parts.
float tag_efficiency(const Pawn& pawn, std::string_view tag, float maximum = std::numeric_limits<float>::max(),
                     const FloatRange* lerp = nullptr, float best_part_weight = -1.0f);
// PawnCapacityUtility.CalculateNaturalPartsAverageEfficiency.
float natural_parts_average_efficiency(const Pawn& pawn, const BodyPartGroupDef& group);

// ---- Health state -----------------------------------------------------------

// RaceProperties.IsFlesh and Pawn_HealthTracker.CanBleed.
bool is_flesh(const Pawn& pawn);
bool can_bleed(const Pawn& pawn);
// Pawn_HealthTracker.InPainShock, CanCrawl and Crawling.
bool in_pain_shock(const World& world, const Pawn& pawn);
bool can_crawl(const World& world, const Pawn& pawn);
bool crawling(const World& world, const Pawn& pawn);
// PawnUtility.GetPosture (no charging mechs or pawn-holding buildings).
// PawnPosture is ai state that world/pawn.hpp composes; health only reads it.
PawnPosture posture(const Pawn& pawn);
// Pawn_HealthTracker.LethalDamageThreshold.
float lethal_damage_threshold(const Pawn& pawn);
// DamageDef.ExternalViolenceFor.
bool external_violence_for(const DamageDef& damage, const Thing& thing);
// Pawn_HealthTracker.ShouldBeDead and ShouldBeDowned.
bool should_be_dead(const World& world, const Pawn& pawn);
bool should_be_downed(const World& world, const Pawn& pawn);
// Pawn_HealthTracker.WouldDieAfterAddingHediff and WouldBeDownedAfterAddingHediff
// for a detached hediff on its own part.
bool would_die_after_adding_hediff(World& world, Pawn& pawn, const HediffRecord& hediff);
bool would_be_downed_after_adding_hediff(World& world, Pawn& pawn, const HediffRecord& hediff);

// ---- Entry points -----------------------------------------------------------

// Pawn_HealthTracker.PreApplyDamage; true when apparel absorbed the damage.
bool pre_apply_damage(World& world, Pawn& pawn, DamageInfo& dinfo);
// Pawn_HealthTracker.PostApplyDamage.
void post_apply_damage(World& world, Pawn& pawn, const DamageInfo& dinfo, float total_damage_dealt);
// Pawn_HealthTracker.CheckForStateChange with no hediff.
void check_for_state_change(World& world, Pawn& pawn, const DamageInfo* dinfo);
// Pawn.Kill: health's steps and the listener's in the game's order.
void kill(World& world, Pawn& pawn, const DamageInfo* dinfo);
// Pawn_HealthTracker.Reset: Mobile with no hediffs (the pawn generator's
// retry when a pawn came out downed).
void reset(Pawn& pawn);
// Pawn_HealthTracker.Notify_Resurrected. A mech repairs part of its damage.
// Death refusal heals a humanlike but can leave scars.
void resurrect(World& world, Pawn& pawn);
// Pawn_HealthTracker.HealthTick and HealthTickInterval; the game calls them
// from Pawn.Tick and Pawn.TickInterval.
void health_tick(World& world, Pawn& pawn);
void health_tick_interval(World& world, Pawn& pawn, int delta);

// GasUtility.PawnGasEffectsTickInterval, which Pawn.TickInterval runs after
// the draft controller: every 50 hash ticks (with the delta) a spawned pawn
// meets the gas of its cell. The effects that harm a pawn are deferred
// (docs/ARCHITECTURE.md, Deferred (health)), so instead of skipping them
// this throws std::logic_error where the game would act: rot stink on an
// animal or humanlike (LungRotExposure), and tox gas on a pawn that would
// gain ToxGasExposure (GasUtility.IsAffectedByExposure) or toxic buildup
// (ToxicUtility.DoPawnToxicDamage with ToxicResistance and
// ToxicEnvironmentResistance below 1). Deadlife dust acts only on shamblers,
// which the sim does not make.
void pawn_gas_effects_tick_interval(World& world, Pawn& pawn, int delta);

// VacuumUtility.PawnVacuumTickInterval and HediffGiver_VacuumBurn. The
// returned injury goes through Thing.TakeDamage in the simulation.
std::optional<DamageInfo> pawn_vacuum_effects_tick_interval(World& world, Pawn& pawn, int delta);
// GasUtility.IsAffectedByExposure: a humanlike wearing no apparel and
// carrying no active gene that is immune to tox gas exposure.
bool is_affected_by_gas_exposure(const Pawn& pawn);

}  // namespace rwsim::health
