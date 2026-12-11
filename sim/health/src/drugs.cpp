#include "rwsim/health/drugs.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

#include "health_internal.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/ingestion_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::health {
namespace {

constexpr std::uint16_t kIngestDrug = rng_purpose::kHealth + 11;

float severity(const Pawn& pawn, const HediffDef* def) {
  if (def == nullptr) return 0.0f;
  const HediffRecord* hediff = first_hediff_of_def(pawn, *def);
  return hediff != nullptr ? hediff->severity : 0.0f;
}

// CompDrug.PrePostIngested; Need_Chemical is outside the combat model.
void addiction_before_outcomes(World& world, Pawn& pawn, Rand& rand, const CompProperties_Drug& props) {
  if (!(props.addictiveness > 0.0f) || !pawn.def->race->is_flesh()) return;
  const ChemicalDef& chemical = *props.chemical;
  if (HediffRecord* addiction = first_hediff_of_def(pawn, *chemical.addiction_hediff)) {
    detail::severity_set(world, pawn, rand, *addiction, addiction->severity + props.existing_addiction_severity_offset);
    return;
  }
  float tolerance = severity(pawn, chemical.tolerance_hediff);
  float chance = props.addictiveness;
  // DrugStatsUtility.ToleranceToAddictivenessFactorCurve.
  static const SimpleCurve factor({{0.0f, 1.0f}, {0.5f, 5.0f}, {0.8f, 15.0f}});
  if (chemical.tolerance_hediff != nullptr && tolerance > 0.0f) chance *= factor.evaluate(tolerance);
  for (const GeneRecord& gene : pawn.genes) {
    if (gene_active(pawn, gene) && gene.def->chemical == &chemical) chance *= gene.def->addiction_chance_factor;
  }
  // Native code reads Rand.Value even when chance is zero or tolerance is low.
  if (rand.value() < chance && tolerance >= props.min_tolerance_to_addict) {
    detail::add_hediff(world, pawn, rand, *chemical.addiction_hediff, nullptr, nullptr, nullptr);
  }
}

// CompDrug.PostIngested: overdose follows the ingestion outcomes.
void overdose_after_outcomes(World& world, Pawn& pawn, Rand& rand, const CompProperties_Drug& props) {
  if (!(props.addictiveness > 0.0f) || !pawn.def->race->is_flesh()) return;
  float chance = 1.0f;
  bool dependent = false;
  for (const GeneRecord& gene : pawn.genes) {
    if (gene.def->chemical != props.chemical) continue;
    if (gene_active(pawn, gene)) chance *= gene.def->overdose_chance_factor;
    // The native dependency exception checks the gene's class, even inactive.
    if (gene.def->gene_class == "Gene_ChemicalDependency") dependent = true;
  }
  if (!rand.chance(chance)) return;
  const HediffDef& overdose = world.pack().get<HediffDef>("DrugOverdose");
  const float current = severity(pawn, &overdose);
  if (current < 0.9f && !dependent && rand.value() < props.large_overdose_chance) {
    detail::adjust_severity(world, pawn, rand, overdose, rand.range(0.85f, 0.99f) - current);
  } else {
    const float offset = props.overdose_severity_offset.random_in_range(rand) / body_size(pawn);
    if (offset > 0.0f) detail::adjust_severity(world, pawn, rand, overdose, offset);
  }
}

}  // namespace

float chemical_effect(const Pawn& pawn, const ChemicalDef* chemical, float effect,
                      bool apply_gene_tolerance_factor, bool divide_by_body_size) {
  // HediffComp_DrugEffectFactor.EffectFactorSeverityCurve.
  static const SimpleCurve factor({{0.0f, 1.0f}, {1.0f, 0.25f}});
  if (chemical != nullptr) {
    for (const HediffRecord& hediff : pawn.health.hediffs) {
      if (!detail::has_comps(hediff)) continue;
      for (const Poly<HediffCompProperties>& comp : hediff.def->comps) {
        const auto* drug_factor = comp->as<HediffCompProperties_DrugEffectFactor>();
        if (drug_factor != nullptr && drug_factor->chemical == chemical) effect *= factor.evaluate(hediff.severity);
      }
    }
  }
  if (apply_gene_tolerance_factor) {
    for (const GeneRecord& gene : pawn.genes) {
      if (gene_active(pawn, gene) && gene.def->chemical == chemical) effect *= gene.def->tolerance_buildup_factor;
    }
  }
  if (divide_by_body_size) effect /= body_size(pawn);
  return effect;
}

void ingest_combat_drug(World& world, Pawn& pawn, Thing& drug) {
  const auto* props = drug.def != nullptr ? drug.def->comp_properties<CompProperties_Drug>() : nullptr;
  if (drug.destroyed || drug.stack_count < 1 || pawn.dead() || props == nullptr || !props->is_combat_enhancing_drug ||
      !drug.def->ingestible.has_value()) {
    throw std::invalid_argument("cannot ingest the requested combat drug");
  }
  if (props->addictiveness > 0.0f && (props->chemical == nullptr || props->chemical->addiction_hediff == nullptr)) {
    throw std::invalid_argument("addictive combat drug has no chemical addiction definition");
  }
  const IngestibleProperties& ingestible = *drug.def->ingestible;
  // Validate supported effects before consuming anything. Need outcomes
  // retain their chance draws but have no tracker (needs are out of scope).
  for (const Poly<IngestionOutcomeDoer>& outcome : ingestible.outcome_doers) {
    if (const auto* give = outcome->as<IngestionOutcomeDoer_GiveHediff>()) {
      if (give->hediff_def == nullptr) throw std::invalid_argument("drug outcome has no hediff definition");
      (void)hediff_class(*give->hediff_def);
    } else if (outcome->as<IngestionOutcomeDoer_OffsetNeed>() == nullptr &&
               outcome->as<IngestionOutcomeDoer_OffsetPsyfocus>() == nullptr) {
      throw std::invalid_argument("unsupported combat drug outcome: " + outcome->class_name);
    }
  }
  Rand rand = detail::open_rand(world, pawn, kIngestDrug);
  const bool whole_stack = drug.stack_count == 1;
  if (!whole_stack) {
    // Thing.SplitOff allocates the consumed fragment before PrePostIngested.
    // Retain its ID allocation; the unheld fragment has no simulation work.
    Thing& fragment = make_thing(world, drug.def, drug.stuff);
    fragment.stack_count = 1;
    fragment.hit_points = drug.hit_points;
    --drug.stack_count;
  }
  addiction_before_outcomes(world, pawn, rand, *props);
  for (const Poly<IngestionOutcomeDoer>& outcome : ingestible.outcome_doers) {
    if (!(rand.value() < outcome->chance)) continue;
    if (const auto* give = outcome->as<IngestionOutcomeDoer_GiveHediff>()) {
      HediffRecord hediff = detail::make_hediff(pawn, rand, *give->hediff_def, nullptr);
      const float initial = give->severity > 0.0f ? give->severity : give->hediff_def->initial_severity;
      const float effect = chemical_effect(pawn, give->tolerance_chemical, initial,
                                          give->multiply_by_gene_tolerance_factors, give->divide_by_body_size);
      detail::severity_set(world, pawn, rand, hediff, effect);
      detail::add_hediff(world, pawn, rand, std::move(hediff), nullptr, nullptr, nullptr);
    } else if (const auto* psyfocus = outcome->as<IngestionOutcomeDoer_OffsetPsyfocus>()) {
      // IngestionOutcomeDoer_OffsetPsyfocus.DoIngestionOutcomeSpecial for one dose.
      if (has_psychic_entropy_tracker(pawn)) offset_psyfocus_directly(pawn, psyfocus->offset * 1.0f);
    }
  }
  if (whole_stack && !drug.destroyed) destroy(world, drug);
  overdose_after_outcomes(world, pawn, rand, *props);
}

int drug_buff_ticks_left(const World& world, const Pawn& pawn) {
  // HediffComp_SeverityModifierBase.SeverityUpdateInterval and the per-day
  // factor of one update.
  constexpr int kSeverityUpdateInterval = 200;
  int most = 0;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def->hediff_class != "Hediff_High") continue;
    const auto* per_day = detail::comp_props<HediffCompProperties_SeverityPerDay>(hediff);
    if (per_day == nullptr) continue;
    // The updates the severity takes to reach 0, each through the Severity
    // setter's clamp, with the stage's severity gain factor as it goes.
    HediffRecord high = hediff;
    int updates = 0;
    while (high.severity > 0.0f) {
      const float change = detail::severity_change_per_day(world, pawn, high, *per_day) * 0.0033333334f;
      if (!(change < 0.0f)) {
        throw std::logic_error("the drug high " + high.def->def_name + " does not wear off");
      }
      high.severity = mathf::clamp(high.severity + change, high.def->min_severity, high.def->max_severity);
      ++updates;
    }
    if (updates == 0) continue;
    int first = 1;
    while (!gen::is_hash_interval_tick(world.tick() + first, pawn.id, kSeverityUpdateInterval)) ++first;
    most = std::max(most, first + (updates - 1) * kSeverityUpdateInterval);
  }
  return most;
}

}  // namespace rwsim::health
