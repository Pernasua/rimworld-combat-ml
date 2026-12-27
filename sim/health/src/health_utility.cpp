// Verse.HealthUtility's combat helpers: the hediff a damage def leaves on a
// part, severity adjustment, curing, anesthesia, a pawn kind's starting
// hediffs and the time left before blood loss kills; RimWorld.TendUtility's
// tending with Medicine.GetMedicineCountToFullyHeal, and Combat Extended's
// stabilizing (HediffComp_Stabilize.Stabilize, CE_Utility.CanBeStabilized).

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "health_internal.hpp"
#include "rwsim/core/dotnet_sort.hpp"
#include "rwsim/core/ranges.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::health {

namespace detail {

// HealthUtility.AdjustSeverity: the first hediff of the def changes, or a
// positive offset makes one with that severity.
void adjust_severity(World& world, Pawn& pawn, Rand& rand, const HediffDef& def, float severity_offset) {
  if (severity_offset == 0.0f) return;
  if (HediffRecord* hediff = first_hediff_of_def(pawn, def)) {
    severity_set(world, pawn, rand, *hediff, hediff->severity + severity_offset);
  } else if (severity_offset > 0.0f) {
    HediffRecord made = make_hediff(pawn, rand, def, nullptr);
    severity_set(world, pawn, rand, made, severity_offset);
    add_hediff(world, pawn, rand, std::move(made), nullptr, nullptr, nullptr);
  }
}

// HealthUtility.Cure(Hediff) without its message. A def with
// cureAllAtOnceIfCuredByItem loses every hediff of the def, at most 10000
// more as in the game's loop guard.
void cure(World& world, Pawn& pawn, Rand& rand, int load_id) {
  const HediffRecord* hediff = find_hediff(pawn, load_id);
  if (hediff == nullptr) return;
  const HediffDef& def = *hediff->def;
  remove_hediff(world, pawn, rand, load_id);
  if (!def.cure_all_at_once_if_cured_by_item) return;
  for (int i = 0; i < 10000; ++i) {
    const HediffRecord* next = first_hediff_of_def(pawn, def);
    if (next == nullptr) break;
    remove_hediff(world, pawn, rand, next->load_id);
  }
}

}  // namespace detail

// The game reads part.def without a null check; a null part keeps the damage
// def's own hediff.
const HediffDef* hediff_def_from_damage(const Pawn& pawn, const DamageDef& damage, const BodyPartRecord* part) {
  const HediffDef* result = damage.hediff;
  if (part == nullptr) return result;
  if (is_skin_covered(pawn, *part) && damage.hediff_skin != nullptr) result = damage.hediff_skin;
  if (is_solid(pawn, *part) && damage.hediff_solid != nullptr) result = damage.hediff_solid;
  return result;
}

void adjust_severity(World& world, Pawn& pawn, const HediffDef& def, float severity_offset) {
  Rand rand = detail::open_rand(world, pawn, rng::kAddHediff);
  detail::adjust_severity(world, pawn, rand, def, severity_offset);
}

void cure(World& world, Pawn& pawn, int load_id) {
  detail::require_hediff(pawn, load_id);
  Rand rand = detail::open_rand(world, pawn, rng::kAddHediff);
  detail::cure(world, pawn, rand, load_id);
}

// HealthUtility.TryAnesthetize: force_downed spares the pawn the death on
// downed roll when the anesthetic downs it.
bool try_anesthetize(World& world, Pawn& pawn) {
  if (!detail::race(pawn).is_flesh()) return false;
  Rand rand = detail::open_rand(world, pawn, rng::kAddHediff);
  pawn.health.force_downed = true;
  detail::add_hediff(world, pawn, rand, detail::hediff_def(world, "Anesthetic"), nullptr, nullptr, nullptr);
  pawn.health.force_downed = false;
  return true;
}

// HealthUtility.AddStartingHediffs, run while the pawn is being generated.
// The duration roll happens even when the hediff did not stay in the set; the
// game then writes it to the detached hediff, which the model drops.
void add_starting_hediffs(World& world, Pawn& pawn, const std::vector<StartingHediff>& entries) {
  Rand rand = detail::open_rand(world, pawn, rng::kStartingHediffs);
  HealthState& health = pawn.health;
  const bool was_generating = health.generating;
  health.generating = true;
  for (const StartingHediff& entry : entries) {
    if (has_hediff(pawn, *entry.def) || !rand.chance(entry.chance.value_or(1.0f))) continue;
    const HediffRecord* added = detail::add_hediff(world, pawn, rand, *entry.def, nullptr, nullptr, nullptr);
    const int load_id = added != nullptr ? added->load_id : -1;
    if (entry.severity) {
      if (HediffRecord* hediff = find_hediff(pawn, load_id)) detail::severity_set(world, pawn, rand, *hediff, *entry.severity);
    }
    if (entry.duration_ticks_range) {
      const int ticks = entry.duration_ticks_range->random_in_range(rand);
      HediffRecord* hediff = find_hediff(pawn, load_id);
      if (hediff == nullptr) continue;
      // TryGetComp<HediffComp_Disappears>() is null here and the game throws.
      if (!has_disappears_comp(*hediff)) {
        throw std::invalid_argument("starting hediff " + entry.def->def_name + " has a duration but no Disappears comp");
      }
      hediff->ticks_to_disappear = ticks;
    }
  }
  health.generating = was_generating;
}

namespace {

// TendUtility.NoMedicinePotency, NoMedicineQualityMax, NoDoctorTendQuality,
// SelfTendQualityFactor, and GetOptimalHediffsToTendWithSingleTreatment's
// severity limit for the injuries one treatment with medicine covers.
constexpr float kNoMedicinePotency = 0.3f;
constexpr float kNoMedicineQualityMax = 0.7f;
constexpr float kNoDoctorTendQuality = 0.75f;
constexpr float kSelfTendQualityFactor = 0.7f;
constexpr float kSingleTreatmentInjurySeverity = 20.0f;

struct Tendable {
  int load_id;
  const HediffDef* def;
  bool injury;
  float priority;
  float severity;
};

// The hediffs that are TendableNow in TendUtility.SortByTendPriority order:
// GenCollection.SortByDescending by tend priority, then severity (List.Sort,
// unstable).
std::vector<Tendable> tendable_in_tend_priority_order(const Pawn& patient) {
  std::vector<Tendable> tendable;
  for (const HediffRecord& hediff : patient.health.hediffs) {
    if (tendable_now(patient, hediff)) {
      tendable.push_back(
          {hediff.load_id, hediff.def, is_injury(hediff), tend_priority(patient, hediff), hediff.severity});
    }
  }
  // List.Sort leaves a list of one alone; SortByTendPriority does too.
  if (tendable.size() > 1) {
    dotnet::sort(tendable, [](const Tendable& a, const Tendable& b) {
      return a.priority != b.priority ? dotnet::compare_to(b.priority, a.priority)
                                      : dotnet::compare_to(b.severity, a.severity);
    });
  }
  return tendable;
}

// TendUtility.GetOptimalHediffsToTendWithSingleTreatment over a list already in
// tend priority order (Medicine.GetMedicineCountToFullyHeal passes its own).
std::vector<std::size_t> optimal_treatment(const std::vector<Tendable>& tendable, bool using_medicine) {
  std::vector<std::size_t> picked;
  if (tendable.empty()) return picked;
  picked.push_back(0);
  const Tendable& first = tendable.front();
  // HediffDef.CompProps reads the def's list whatever the hediff class.
  const HediffCompProperties_TendDuration* tend_props = nullptr;
  for (const Poly<HediffCompProperties>& props : first.def->comps) {
    tend_props = props->as<HediffCompProperties_TendDuration>();
    if (tend_props != nullptr) break;
  }
  if (tend_props != nullptr && tend_props->tend_all_at_once) {
    for (std::size_t i = 1; i < tendable.size(); ++i) {
      if (tendable[i].def == first.def) picked.push_back(i);
    }
  } else if (first.injury && using_medicine) {
    float severity = first.severity;
    for (std::size_t i = 1; i < tendable.size(); ++i) {
      if (tendable[i].injury && severity + tendable[i].severity <= kSingleTreatmentInjurySeverity) {
        severity += tendable[i].severity;
        picked.push_back(i);
      }
    }
  }
  return picked;
}

const StatSource& stat_source(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("tending reads stats without world.stats");
  return *world.stats;
}

}  // namespace

float calculate_base_tend_quality(const World& world, const Pawn* doctor, const Pawn* patient,
                                  const ThingDef* medicine) {
  const detail::HealthDefOf& defs = detail::HealthDefOf::of(world);
  const float potency = medicine != nullptr
                            ? stat_source(world).stat_value_abstract(*medicine, defs.medical_potency, nullptr)
                            : kNoMedicinePotency;
  const float quality_max = medicine != nullptr
                                ? stat_source(world).stat_value_abstract(*medicine, defs.medical_quality_max, nullptr)
                                : kNoMedicineQualityMax;
  float quality =
      doctor != nullptr ? detail::pawn_stat(world, *doctor, defs.medical_tend_quality) : kNoDoctorTendQuality;
  quality *= potency;
  // Building_Bed's MedicalTendQualityOffset: no pawn of a fight lies in a bed.
  if (doctor == patient && doctor != nullptr) quality *= kSelfTendQualityFactor;
  return mathf::clamp(quality, 0.0f, quality_max);
}

std::vector<int> optimal_hediffs_to_tend(const Pawn& patient, bool using_medicine) {
  const std::vector<Tendable> tendable = tendable_in_tend_priority_order(patient);
  std::vector<int> load_ids;
  for (const std::size_t i : optimal_treatment(tendable, using_medicine)) load_ids.push_back(tendable[i].load_id);
  return load_ids;
}

int medicine_count_to_fully_heal(const Pawn& patient) {
  std::vector<Tendable> tendable = tendable_in_tend_priority_order(patient);
  // The game stops (with an error) after one pass more than the set has
  // hediffs; each pass takes at least one hediff, so it never gets there.
  int count = 0;
  while (true) {
    const std::vector<std::size_t> picked = optimal_treatment(tendable, true);
    if (picked.empty()) break;
    ++count;
    // List.Remove of each picked hediff: the indices come in ascending order.
    for (auto it = picked.rbegin(); it != picked.rend(); ++it) {
      tendable.erase(tendable.begin() + static_cast<std::ptrdiff_t>(*it));
    }
  }
  return count;
}

void do_tend(World& world, Pawn* doctor, Pawn& patient, Thing* medicine) {
  if (!has_hediffs_needing_tend(patient)) return;
  // The game warns about destroyed medicine and tends without it.
  if (medicine != nullptr && medicine->destroyed) medicine = nullptr;
  const ThingDef* medicine_def = medicine != nullptr ? medicine->def : nullptr;
  const float quality = calculate_base_tend_quality(world, doctor, &patient, medicine_def);
  const std::vector<int> to_tend = optimal_hediffs_to_tend(patient, medicine != nullptr);
  const float max_quality =
      medicine_def != nullptr
          ? stat_source(world).stat_value_abstract(*medicine_def, detail::HealthDefOf::of(world).medical_quality_max,
                                                   nullptr)
          : kNoMedicineQualityMax;
  Rand rand = detail::open_rand(world, patient, rng::kTended);
  for (const int load_id : to_tend) detail::tended(world, patient, rand, load_id, quality, max_quality);
  if (medicine != nullptr) {
    // The TechMedicineUsed sound is sound; the stack loses one dose.
    if (medicine->stack_count > 1) {
      --medicine->stack_count;
    } else if (!medicine->destroyed) {
      destroy(world, *medicine);
    }
  }
}

void do_tend(World& world, Pawn& patient) { do_tend(world, nullptr, patient, nullptr); }

bool can_be_stabilized(const Pawn& pawn, const HediffRecord& hediff) {
  if (!detail::has_comps(hediff)) return false;
  if (bleed_rate(pawn, hediff) == 0.0f || is_tended(hediff) || is_permanent(hediff)) return false;
  return hediff.has_stabilize_comp && !hediff.stabilized;
}

void stabilize(World& world, const Pawn& medic, Pawn& patient, int load_id, const Thing& medicine) {
  detail::require_hediff(patient, load_id);
  HediffRecord& hediff = *find_hediff(patient, load_id);
  if (!hediff.has_stabilize_comp) {
    throw std::logic_error(hediff.def->def_name + " has no HediffComp_Stabilize to stabilize");
  }
  if (hediff.stabilized) throw std::logic_error("CE tried to stabilize an injury that is already stabilized");
  const detail::HealthDefOf& defs = detail::HealthDefOf::of(world);
  const float bleed_reduction = 2.0f * detail::pawn_stat(world, medic, defs.medical_tend_quality) *
                                stat_source(world).stat_value(medicine, defs.medical_potency, true);
  hediff.bleed_modifier = 1.0f - bleed_reduction;
  hediff.stabilized = true;
}

int ticks_until_death_due_to_blood_loss(const Pawn& pawn) {
  const float bleed_rate = bleed_rate_total(pawn);
  if (bleed_rate < 0.0001f) return std::numeric_limits<int>::max();
  float blood_loss = 0.0f;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (detail::is_def(hediff, "BloodLoss")) {
      blood_loss = hediff.severity;
      break;
    }
  }
  return static_cast<int>((1.0f - blood_loss) / bleed_rate * 60000.0f);
}

}  // namespace rwsim::health
