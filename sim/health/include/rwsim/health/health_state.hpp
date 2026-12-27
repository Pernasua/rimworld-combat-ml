#pragma once

// Pawn health state: Verse.Pawn_HealthTracker, HediffSet, Hediff with the
// subclasses and comps that carry state of their own, PawnCapacitiesHandler,
// SummaryHealthHandler and RimWorld.Pawn_PsychicEntropyTracker. Plain data composed into Pawn by world/pawn.hpp;
// the health area (rwsim/health/health.hpp) owns every rule that changes it.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/data/ruleset.hpp"

namespace rwsim {

struct HediffStage;

// Verse.PainCategory; the value is the factor HediffComp_GetsPermanent.PainFactor
// returns.
enum class PainCategory : int { Painless = 0, LowPain = 1, MediumPain = 3, HighPain = 6 };

// The Hediff subclasses the simulator models, from HediffDef.hediffClass.
// health::hediff_class maps the class name: Hediff_High and
// Hediff_CoveredInFirefoam behave as HediffWithComps and Hediff_Inhumanized as
// Hediff, since their own members are labels and rendering; Psylink is
// Verse.Hediff_Psylink with its base Hediff_Level; any other class throws when
// a hediff of it is made.
enum class HediffClass : std::uint8_t {
  Hediff,
  HediffWithComps,
  Injury,
  MissingPart,
  Implant,
  AddedPart,
  Alcohol,
  Hangover,
  Addiction,
  Psylink,
  // Verse.Hediff_DisruptorFlash: a HediffWithComps whose stage PostAdd builds.
  DisruptorFlash,
};

// One Verse.Hediff. The subclass and comp fields hold their C# defaults when
// the hediff's class or comps do not have them.
struct HediffRecord {
  // Hediff.loadID, assigned per pawn from HealthState::next_hediff_load_id.
  int load_id = -1;
  const HediffDef* def = nullptr;
  HediffClass hediff_class = HediffClass::Hediff;
  // Hediff.part as an index into the pawn's BodyDef::all_parts; -1 is the whole body.
  int part_index = -1;
  // Hediff.severityInt, ageTicks, tickAdded, causesNoPain, visible,
  // canBeThreateningToPart.
  float severity = 0.0f;
  int age_ticks = 0;
  int tick_added = -1;
  int death_refusal_uses = 0;
  bool causes_no_pain = false;
  bool visible = false;
  bool can_be_threatening_to_part = true;
  // Hediff.sourceDef, sourceLabel, sourceBodyPartGroup, sourceHediffDef,
  // sourceToolLabel.
  const ThingDef* source_def = nullptr;
  std::string source_label;
  const BodyPartGroupDef* source_body_part_group = nullptr;
  const HediffDef* source_hediff_def = nullptr;
  std::string source_tool_label;

  // The stage a class builds for itself (Hediff_DisruptorFlash.stage, from
  // PostAdd), which CurStage gives instead of the def's; null otherwise.
  std::shared_ptr<const HediffStage> computed_stage;

  // Hediff_Injury.destroysBodyParts.
  bool destroys_body_parts = true;
  // Hediff_MissingPart.lastInjury and isFreshInt.
  const HediffDef* last_injury = nullptr;
  bool is_fresh = false;

  // HediffComp_TendDuration.tendTicksLeft, tendQuality, totalTendQuality.
  int tend_ticks_left = -1;
  float tend_quality = 0.0f;
  float total_tend_quality = 0.0f;
  // HediffComp_GetsPermanent.permanentDamageThreshold, isPermanentInt, painCategory.
  float permanent_damage_threshold = 9999.0f;
  bool is_permanent = false;
  PainCategory pain_category = PainCategory::Painless;
  // HediffComp_Disappears.ticksToDisappear, disappearsAfterTicks, seed, and
  // HediffComp_DisappearsDisableable.disabled.
  int ticks_to_disappear = 0;
  int disappears_after_ticks = 0;
  int disappears_seed = 0;
  bool disappears_disabled = false;
  // HediffComp_SeverityPerDay.severityPerDay.
  float severity_per_day = 0.0f;
  float severity_per_second = 0.0f;
  // Only Hediff_RapidRegeneration consumes this pool.
  float regeneration_hp = 100.0f;
  // HediffComp_HealPermanentWounds.ticksToHeal.
  int ticks_to_heal = 0;
  // Hediff_Level.level (Hediff_Psylink).
  int level = 1;
  // HediffComp_Invisibility.lastDisrupted and wasForcedVisibleLastTick
  // (everVisible only feeds the codex and the hidden items list).
  int invisibility_last_disrupted = -99999;
  bool invisibility_was_forced_visible_last_tick = false;

  // Combat Extended's hediff comps.
  // Whether the def has CombatExtended.HediffComp_Stabilize (make_hediff sets
  // it), and the comp's stabilized and bleedModifier, which a medic's
  // JobDriver_Stabilize sets (health::stabilize).
  bool has_stabilize_comp = false;
  bool stabilized = false;
  float bleed_modifier = 1.0f;
  // CombatExtended.HediffComp_Venom._venomPerTick, _lifetime and
  // _isPermanent (unset until the comp's first tick reads IsPermanent).
  float venom_per_tick = 0.0f;
  int venom_lifetime = 0;
  std::optional<bool> venom_is_permanent;
};

// Pawn_MindState.lastBecameVisibleTick, lastBecameInvisibleTick and
// lastForcedVisibleTick. The game keeps them on the mind state; here they sit
// with the hediff comp that writes them (HediffComp_Invisibility, health's),
// since the other writers are Anomaly's revenant and sightstealer comps,
// which the sim does not make. world/invisibility.hpp reads them.
struct InvisibilityTicks {
  int last_became_visible_tick = -99999;
  int last_became_invisible_tick = -99999;
  int last_forced_visible_tick = -99999;
};

// PawnCapacitiesHandler.CacheStatus.
enum class CapacityCacheStatus : std::uint8_t { Uncached, Caching, Cached };

// PawnCapacitiesHandler.CacheElement.
struct CapacityCacheEntry {
  float value = 0.0f;
  CapacityCacheStatus status = CapacityCacheStatus::Uncached;
};

// RimWorld.PsychicEntropySeverity: the neural heat's band by its relative
// value (Pawn_PsychicEntropyTracker.EntropyThresholds).
enum class PsychicEntropySeverity : std::uint8_t { Safe, Overloaded, VeryOverloaded, Extreme, Overwhelming };

// RimWorld.Pawn_PsychicEntropyTracker's fields (health/psychic_entropy.hpp
// owns its rules). The game makes the tracker for flesh pawns only; the sim
// keeps the state on every pawn and runs it for flesh pawns. The caches the
// game fills from read-only properties are mutable.
struct PsychicEntropyState {
  // ticksSinceLastMote only times the heat pulse motes (drawing).
  float current_entropy = 0.0f;
  bool limit_entropy_amount = true;
  float current_psyfocus = -1.0f;
  float target_psyfocus = 0.5f;
  int last_meditation_tick = -1;
  // Psylink and psylinkCachedForTick: whether the cached
  // PawnUtility.GetMainPsylinkSource was a hediff, and its tick.
  mutable bool psylink_cached = false;
  mutable int psylink_cached_for_tick = -1;
  // psychicSensitivityCached and psychicSensitivityCachedTick.
  mutable float psychic_sensitivity_cached = 0.0f;
  mutable int psychic_sensitivity_cached_tick = -1;
};

struct HealthState {
  int last_vacuum_burn_tick = 0;
  // The World::ruleset() of the pawn's world, which make_thing copies here:
  // the health queries that take no World (bleed rate, pain, part
  // efficiency) dispatch on it where Combat Extended's patches change them.
  Ruleset ruleset = Ruleset::Vanilla;

  // Pawn_HealthTracker.healthState, forceDowned, overrideDeathOnDownedChance,
  // isBeingKilled, couldCrawl.
  PawnHealthState state = PawnHealthState::Mobile;
  bool force_downed = false;
  float override_death_on_downed_chance = -1.0f;
  bool is_being_killed = false;
  bool could_crawl = false;
  // PawnGenerator.IsBeingGenerated: the scenario sets it while it builds the
  // pawn, so Hediff_MissingPart.PostAdd starts missing parts healed.
  bool generating = false;

  // HediffSet.hediffs in list order.
  std::vector<HediffRecord> hediffs;
  int next_hediff_load_id = 0;
  // Sub-stream counter for the health RNG purposes (docs/ARCHITECTURE.md,
  // "Health"), restarted on each tick, so repeated health events in one tick
  // draw independently and a call added on one tick moves no other tick's
  // numbers.
  std::uint16_t rng_sequence = 0;
  int rng_tick = -1;

  // The caches below are mutable because the game fills them lazily from
  // read-only queries (HediffSet.PainTotal, PawnCapacitiesHandler.GetLevel,
  // SummaryHealthHandler.SummaryHealthPercent); only health writes them.
  //
  // HediffSet.cachedPain and cachedBleedRate (-1 when dirty); cachedHasHead,
  // cachedAnyHediffPreventsCrawling and cachedHasRegeneration (empty when
  // dirty); cachedDamageFactors in insertion order.
  mutable float cached_pain = -1.0f;
  mutable float cached_bleed_rate = -1.0f;
  mutable std::optional<bool> cached_has_head;
  mutable std::optional<bool> cached_any_hediff_prevents_crawling;
  mutable std::optional<bool> cached_has_regeneration;
  mutable std::vector<std::pair<const DamageDef*, float>> cached_damage_factors;
  // PawnCapacitiesHandler.cachedCapacityLevels, indexed by PawnCapacityDef::index.
  mutable std::vector<CapacityCacheEntry> capacity_cache;
  // SummaryHealthHandler.cachedSummaryHealthPercent and dirty.
  mutable float cached_summary_health_percent = 1.0f;
  mutable bool summary_health_dirty = true;

  // Pawn.psychicEntropy.
  PsychicEntropyState psychic_entropy;

  // The mind state's visibility ticks (InvisibilityTicks).
  InvisibilityTicks invisibility;
};

}  // namespace rwsim
