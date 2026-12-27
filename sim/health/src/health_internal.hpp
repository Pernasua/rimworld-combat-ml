#pragma once

// Health internals shared by the sources in this directory. The public entry
// points in health.hpp open one stream each; everything here takes the Rand of
// the entry point that is running, so the draws a call causes follow the C#
// call order inside one stream.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/listener.hpp"

namespace rwsim::health::detail {

// ---- World access -------------------------------------------------------------

// The stream {world.tick(), pawn.id, purpose, n}, n counting the pawn's health
// streams opened on this tick.
Rand open_rand(World& world, Pawn& pawn, std::uint16_t purpose);
// world.listener, or a listener whose hooks do nothing.
WorldListener& listener(World& world);
const RaceProperties& race(const Pawn& pawn);
const HediffDef& hediff_def(const World& world, std::string_view name);
const PawnCapacityDef& capacity_def(const World& world, std::string_view name);
// The HediffDefOf and PawnCapacityDefOf handles that a pawn's tick reads,
// resolved once per pack (DataPack::derived) so a tick looks up no def by name.
struct HealthDefOf {
  explicit HealthDefOf(const DataPack& pack);
  static const HealthDefOf& of(const World& world);

  const std::vector<const BodyPartRecord*>& parts_with_tag(const BodyDef& body, const BodyPartTagDef* tag) const;

  const HediffDef& psychic_amplifier;
  const HediffDef& psychic_entropy;
  const HediffDef& deathrest;
  const PawnCapacityDef& consciousness;
  const PawnCapacityDef& manipulation;
  const PawnCapacityDef& blood_pumping;
  const PawnCapacityDef& breathing;
  const PawnCapacityDef& blood_filtration;
  const StatDef& medical_tend_quality;
  // The medicine stats TendUtility and CombatExtended.HediffComp_Stabilize read.
  const StatDef& medical_potency;
  const StatDef& medical_quality_max;
  // Standard body part tag handles used by PawnCapacityWorker subclasses.
  const BodyPartTagDef* tag_consciousness_source = nullptr;
  const BodyPartTagDef* tag_moving_limb_core = nullptr;
  const BodyPartTagDef* tag_moving_limb_segment = nullptr;
  const BodyPartTagDef* tag_moving_limb_digit = nullptr;
  const BodyPartTagDef* tag_pelvis = nullptr;
  const BodyPartTagDef* tag_spine = nullptr;
  const BodyPartTagDef* tag_manipulation_limb_core = nullptr;
  const BodyPartTagDef* tag_manipulation_limb_segment = nullptr;
  const BodyPartTagDef* tag_manipulation_limb_digit = nullptr;
  const BodyPartTagDef* tag_talking_source = nullptr;
  const BodyPartTagDef* tag_talking_pathway = nullptr;
  const BodyPartTagDef* tag_tongue = nullptr;
  const BodyPartTagDef* tag_eating_source = nullptr;
  const BodyPartTagDef* tag_eating_pathway = nullptr;
  const BodyPartTagDef* tag_sight_source = nullptr;
  const BodyPartTagDef* tag_hearing_source = nullptr;
  const BodyPartTagDef* tag_breathing_source = nullptr;
  const BodyPartTagDef* tag_breathing_pathway = nullptr;
  const BodyPartTagDef* tag_breathing_source_cage = nullptr;
  const BodyPartTagDef* tag_blood_filtration_kidney = nullptr;
  const BodyPartTagDef* tag_blood_filtration_liver = nullptr;
  const BodyPartTagDef* tag_blood_filtration_source = nullptr;
  const BodyPartTagDef* tag_blood_pumping_source = nullptr;
  const BodyPartTagDef* tag_metabolism_source = nullptr;

 private:
  std::size_t tag_count_ = 0;
  std::vector<std::vector<const BodyPartRecord*>> parts_by_body_tag_;
};
// Thing.GetStatValue through world.stats; throws std::logic_error when no stat
// source is installed.
float pawn_stat(const World& world, const Pawn& pawn, const StatDef& stat);
float pawn_stat(const World& world, const Pawn& pawn, std::string_view stat_name);
bool has_tag(const BodyPartRecord& part, std::string_view tag_name);
const BodyPartRecord& part_at(const Pawn& pawn, int index);
inline int part_index(const BodyPartRecord* part) { return part == nullptr ? -1 : part->index; }
std::optional<std::size_t> index_of(const Pawn& pawn, int load_id);
// Throws std::invalid_argument when the pawn has no hediff with the load id; the
// public entry points that take a load id check it first.
void require_hediff(const Pawn& pawn, int load_id);
// Load ids of the set in list order, for loops whose body can change the set
// (the game's copy of the list). A set of up to kInline hediffs is copied
// without an allocation.
class LoadIds {
 public:
  explicit LoadIds(const Pawn& pawn);
  const int* begin() const { return size_ <= kInline ? inline_.data() : heap_.data(); }
  const int* end() const { return begin() + size_; }
  std::size_t size() const { return size_; }
  int operator[](std::size_t i) const { return begin()[i]; }

 private:
  static constexpr std::size_t kInline = 32;
  std::size_t size_;
  std::array<int, kInline> inline_;
  std::vector<int> heap_;
};
inline LoadIds load_ids(const Pawn& pawn) { return LoadIds(pawn); }
// The record with the load id, looked for at index first (where the caller last
// saw it) and then through the set; index follows the record. Null once the set
// no longer holds it.
HediffRecord* find_hediff_through_set(Pawn& pawn, int load_id, std::size_t& index);
inline HediffRecord* find_hediff_at(Pawn& pawn, int load_id, std::size_t& index) {
  std::vector<HediffRecord>& hediffs = pawn.health.hediffs;
  if (index < hediffs.size() && hediffs[index].load_id == load_id) return &hediffs[index];
  return find_hediff_through_set(pawn, load_id, index);
}
bool is_def(const HediffRecord& hediff, std::string_view def_name);
// The pawn's hediffs of the given class on the given part.
const HediffRecord* first_on_part(const Pawn& pawn, const BodyPartRecord& part, HediffClass hediff_class);

// ---- Comps --------------------------------------------------------------------

// The HediffComp classes the model runs. Inert covers comps whose members only
// label, render, give verbs combat owns, or belong to systems outside the
// model, and draw nothing.
enum class CompKind : std::uint8_t {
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
  SeverityFromEntropy,
  Invisibility,
  Disorientation,
  SeverityFromHemogen,
  VacuumExposure,
  SeverityFromGasDensityDirect,
  // Combat Extended's.
  Stabilize,
  Beanbag,
  Venom,
  FleshOnly,
  Prometheum,
  Inert,
};

// The comp's kind, or nullopt for a comp outside the model (comp_kind
// throws for it). Inline: every pass over a hediff's comps asks it.
inline std::optional<CompKind> modelled_comp_kind(const HediffCompProperties& props) {
  switch (props.comp) {
    case HediffCompClass::TendDuration: return CompKind::TendDuration;
    case HediffCompClass::GetsPermanent: return CompKind::GetsPermanent;
    case HediffCompClass::Disappears: return CompKind::Disappears;
    case HediffCompClass::DisappearsDisableable: return CompKind::DisappearsDisableable;
    case HediffCompClass::DisappearsPausableLethalInjuries: return CompKind::DisappearsPausableLethalInjuries;
    case HediffCompClass::DisappearsOnDeath: return CompKind::DisappearsOnDeath;
    case HediffCompClass::SeverityPerDay: return CompKind::SeverityPerDay;
    case HediffCompClass::SeverityPerSecond: return CompKind::SeverityPerSecond;
    case HediffCompClass::ReactOnDamage: return CompKind::ReactOnDamage;
    case HediffCompClass::DissolveGearOnDeath: return CompKind::DissolveGearOnDeath;
    case HediffCompClass::HealPermanentWounds: return CompKind::HealPermanentWounds;
    case HediffCompClass::SeverityFromEntropy: return CompKind::SeverityFromEntropy;
    case HediffCompClass::Invisibility: return CompKind::Invisibility;
    case HediffCompClass::Disorientation: return CompKind::Disorientation;
    case HediffCompClass::SeverityFromHemogen: return CompKind::SeverityFromHemogen;
    case HediffCompClass::VacuumExposure: return CompKind::VacuumExposure;
    case HediffCompClass::SeverityFromGasDensityDirect: return CompKind::SeverityFromGasDensityDirect;
    case HediffCompClass::Stabilize: return CompKind::Stabilize;
    case HediffCompClass::Beanbag: return CompKind::Beanbag;
    case HediffCompClass::Venom: return CompKind::Venom;
    case HediffCompClass::FleshOnly: return CompKind::FleshOnly;
    case HediffCompClass::Prometheum: return CompKind::Prometheum;
    // Immunity and infection are outside the simulator (combat only), with
    // their draws (Combat Extended's HediffComp_InfecterCE as well).
    case HediffCompClass::Immunizable:
    case HediffCompClass::ImmunizableToxic:
    case HediffCompClass::Infecter:
    case HediffCompClass::InfecterCE:
    // Disease progression over days is outside the simulator with its
    // draws: Carcinoma's growth mode and Dementia's skill decay, which the
    // pawn generator's birthday hediffs add.
    case HediffCompClass::GrowthMode:
    case HediffCompClass::SkillDecay:
    // Hediff verbs belong to combat; the rest label, render, write thoughts,
    // send letters or messages, or react to surgery, and none of them draws
    // in the calls health makes.
    case HediffCompClass::VerbGiver:
    case HediffCompClass::Discoverable:
    case HediffCompClass::SurgeryInspectable:
    case HediffCompClass::DrugEffectFactor:
    case HediffCompClass::Effecter:
    case HediffCompClass::FleshbeastEmerge:
    case HediffCompClass::MessageAfterTicks:
    case HediffCompClass::PsychicHarmonizer:
    case HediffCompClass::ThoughtSetter:
    case HediffCompClass::RecoveryThought:
    case HediffCompClass::LetterOnDeath:
    case HediffCompClass::MessageAboveSeverity:
    case HediffCompClass::MessageOnRemoval:
    case HediffCompClass::MessageStageIncreased:
    case HediffCompClass::AttachPoints:
      return CompKind::Inert;
    case HediffCompClass::Other:
      break;
  }
  return std::nullopt;
}

[[noreturn]] void throw_comp_outside_model(const HediffCompProperties& props);
// What the model runs for the comp class HediffCompProperties.compClass
// resolved to when the pack loaded (HediffCompProperties::comp); throws
// std::invalid_argument for a comp outside the model.
inline CompKind comp_kind(const HediffCompProperties& props) {
  if (const std::optional<CompKind> kind = modelled_comp_kind(props)) return *kind;
  throw_comp_outside_model(props);
}
// HediffWithComps and its subclasses have comps; a plain Hediff ignores the
// comps its def lists.
inline bool has_comps(const HediffRecord& hediff) { return hediff.hediff_class != HediffClass::Hediff; }
bool has_comp(const HediffRecord& hediff, CompKind kind);
inline bool is_disappears_kind(CompKind kind) {
  return kind == CompKind::Disappears || kind == CompKind::DisappearsDisableable ||
         kind == CompKind::DisappearsPausableLethalInjuries;
}
// The first comp properties of the given type, or null.
template <class Props>
const Props* comp_props(const HediffRecord& hediff) {
  if (!has_comps(hediff)) return nullptr;
  for (const Poly<HediffCompProperties>& props : hediff.def->comps) {
    if (const Props* typed = props->template as<Props>()) return typed;
  }
  return nullptr;
}

// HediffComp_SeverityPerDay.SeverityChangePerDay.
float severity_change_per_day(const World& world, const Pawn& pawn, const HediffRecord& hediff,
                              const HediffCompProperties_SeverityPerDay& props);

// ---- Caches -------------------------------------------------------------------

// HediffSet.DirtyCache with the capacity and summary health caches it dirties.
void dirty_cache(const Pawn& pawn);

// ---- Lifecycle ----------------------------------------------------------------

HediffRecord make_hediff(Pawn& pawn, Rand& rand, const HediffDef& def, const BodyPartRecord* part);
HediffRecord* add_hediff(World& world, Pawn& pawn, Rand& rand, HediffRecord hediff, const BodyPartRecord* part,
                         const DamageInfo* dinfo, DamageResult* result);
HediffRecord* add_hediff(World& world, Pawn& pawn, Rand& rand, const HediffDef& def, const BodyPartRecord* part,
                         const DamageInfo* dinfo, DamageResult* result);
// HediffSet.AddDirect.
void add_direct(World& world, Pawn& pawn, Rand& rand, HediffRecord hediff, const DamageInfo* dinfo,
                DamageResult* result);
void remove_hediff(World& world, Pawn& pawn, Rand& rand, int load_id);
// The Severity setter for a hediff in the set or a detached one.
void severity_set(World& world, Pawn& pawn, Rand& rand, HediffRecord& hediff, float value);
// Pawn_HealthTracker.Notify_HediffChanged; the hediff may be detached or null.
void notify_hediff_changed(World& world, Pawn& pawn, Rand& rand, const HediffDef* changed_def);
// Pawn_HealthTracker.CheckForStateChange; hediff_def is the def of the hediff
// passed in C#, or null.
void check_for_state_change(World& world, Pawn& pawn, Rand& rand, const DamageInfo* dinfo,
                            const HediffDef* changed_def);
void kill(World& world, Pawn& pawn, Rand& rand, const DamageInfo* dinfo);
void heal(World& world, Pawn& pawn, Rand& rand, int load_id, float amount);
void restore_part(World& world, Pawn& pawn, Rand& rand, const BodyPartRecord& part, int exception_load_id,
                  bool check_state_change);
// HediffComp_GetsPermanent.IsPermanent's setter; nothing for a hediff without
// the comp.
void set_is_permanent(World& world, Pawn& pawn, Rand& rand, HediffRecord& hediff, bool value);
void adjust_severity(World& world, Pawn& pawn, Rand& rand, const HediffDef& def, float severity_offset);
void cure(World& world, Pawn& pawn, Rand& rand, int load_id);
void tended(World& world, Pawn& pawn, Rand& rand, int load_id, float quality, float max_quality);

// ---- Hediff virtuals ----------------------------------------------------------

// Hediff.PostAdd with the subclass and comp overrides.
void post_add(World& world, Pawn& pawn, Rand& rand, int load_id, const DamageInfo* dinfo);
// Hediff_Psylink.TryGiveAbilityOfLevel: a random psycast of the level when the
// pawn's own abilities hold none (the listener's gain_ability).
void try_give_ability_of_level(World& world, Pawn& pawn, Rand& rand, int level);
// Hediff.PostRemoved for a hediff already out of the set.
void post_removed(World& world, Pawn& pawn, const HediffRecord& removed);
// Hediff.Tick (empty) and HediffWithComps.PostTick, which draw nothing. index
// is where the set holds the hediff.
void post_tick(World& world, Pawn& pawn, Rand& rand, int load_id, std::size_t index);
// Hediff.TickInterval with the subclass overrides, then HediffWithComps.PostTickInterval.
void tick_interval(World& world, Pawn& pawn, Rand& rand, int load_id, std::size_t index, int delta);
// Hediff.ShouldRemove with the subclass and comp overrides.
bool should_remove(const World& world, const Pawn& pawn, const HediffRecord& hediff);
// HediffComp_SeverityFromEntropy.EntropyAmount.
float severity_from_entropy(const World& world, const Pawn& pawn);
// Hediff.TryMergeWith: merges other into the hediff in the set at load_id.
bool try_merge_with(World& world, Pawn& pawn, Rand& rand, int load_id, const HediffRecord& other);
void notify_pawn_killed(World& world, Pawn& pawn, Rand& rand, int load_id);
void notify_pawn_died(World& world, Pawn& pawn, Rand& rand, int load_id);
void notify_pawn_post_apply_damage(World& world, Pawn& pawn, Rand& rand, int load_id, const DamageInfo& dinfo);

// ---- Givers -------------------------------------------------------------------

// HediffGiver.OnHediffAdded for every giver of the race's giver sets.
// Pawn_HealthTracker.AddHediff passes on the object it added, so the record is
// the set's copy as it stands after AddDirect and CheckForStateChange, or, when
// the hediff merged into another or has left the set, the copy AddHediff took
// once it had set the part.
void givers_on_hediff_added(World& world, Pawn& pawn, Rand& rand, HediffRecord added);
// HediffGiver.OnIntervalPassed for the givers listed on a hediff's def or stage
// or on the race's giver sets. The C# cause argument is dropped: only the
// letter of HediffGiver_Random and the severity gate of
// HediffGiver_RandomDrugEffect read it, and both are out of scope.
void givers_on_interval_passed(World& world, Pawn& pawn, Rand& rand, const std::vector<Poly<HediffGiver>>& givers);
void race_givers_on_interval_passed(World& world, Pawn& pawn, Rand& rand);

// ---- Predicates ---------------------------------------------------------------

bool is_mechanitor(const World& world, const Pawn& pawn);
bool deathless_active(const Pawn& pawn);
bool has_prevents_death(const Pawn& pawn);
bool any_hediff_prevents_crawling(const Pawn& pawn);
bool has_regeneration(const Pawn& pawn);
bool in_bed(const Pawn& pawn);
bool spawned_or_any_parent_spawned(const Thing& thing);
bool is_turret(const Thing& thing);
// Hediff_MissingPart.IsFresh, ParentIsMissing and IsFreshNonSolidExtremity.
bool missing_part_is_fresh(const HediffRecord& hediff);
bool parent_is_missing(const Pawn& pawn, const HediffRecord& hediff);
bool is_fresh_non_solid_extremity(const Pawn& pawn, const HediffRecord& hediff);
// Hediff_Injury.BleedingStoppedDueToAge.
bool bleeding_stopped_due_to_age(const HediffRecord& hediff);
// SanguophageUtility.ShouldBeDeathrestingOrInComaInsteadOfDead.
bool should_be_deathresting_or_in_coma(const World& world, const Pawn& pawn);

// ---- Randomness ---------------------------------------------------------------

// Rand.InsideUnitCircle and Rand.Sign, for draws whose results the model drops.
void inside_unit_circle(Rand& rand);
int sign(Rand& rand);

}  // namespace rwsim::health::detail
