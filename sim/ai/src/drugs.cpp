// The explicit combat drug use: the gear tab's consume button
// (ITab_Pawn_Gear, FoodUtility.WillIngestFromInventoryNow and
// IngestFromInventoryNow, PawnUtility.CanTakeDrug) for a controller.

#include "rwsim/ai/drugs.hpp"

#include <algorithm>
#include <utility>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/ingestion_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
namespace {

// ThingDef.IsCombatEnhancingDrug: a CompDrug with isCombatEnhancingDrug.
bool is_combat_drug(const ThingDef& def) {
  const auto* drug = def.comp_properties<CompProperties_Drug>();
  return drug != nullptr && drug->is_combat_enhancing_drug && def.ingestible.has_value();
}

// The pawn's first inventory stack of the def, or null.
Thing* first_stack(const Pawn& pawn, const ThingDef& def) {
  for (Thing* thing : pawn.inventory) {
    if (thing->def == &def && !thing->destroyed && thing->stack_count > 0) return thing;
  }
  return nullptr;
}

// PawnUtility.CanTakeDrugForDependency: an active Gene_ChemicalDependency of
// the drug's chemical.
bool can_take_drug_for_dependency(const Pawn& pawn, const CompProperties_Drug& drug) {
  return std::ranges::any_of(pawn.genes, [&](const GeneRecord& gene) {
    return gene.def->gene_class == "Gene_ChemicalDependency" && gene_active(pawn, gene) &&
           gene.def->chemical == drug.chemical;
  });
}

// PawnUtility.CanTakeDrug; the ideoligion's drug precepts are out of scope
// (HistoryEvent.DoerWillingToDo holds).
bool can_take_drug(const Pawn& pawn, const ThingDef& def) {
  const auto* drug = def.comp_properties<CompProperties_Drug>();
  if (drug == nullptr) return false;
  if (can_take_drug_for_dependency(pawn, *drug)) return true;
  return drug->teetotaler_can_consume || !is_teetotaler(pawn);
}

}  // namespace

std::vector<const ThingDef*> usable_drugs(const Pawn& pawn) {
  std::vector<const ThingDef*> drugs;
  for (const Thing* thing : pawn.inventory) {
    if (thing->destroyed || thing->stack_count <= 0 || !is_combat_drug(*thing->def)) continue;
    if (std::ranges::find(drugs, thing->def) == drugs.end()) drugs.push_back(thing->def);
  }
  return drugs;
}

std::optional<DrugInfo> drug_info(World& world, const Pawn& pawn, const ThingDef& drug) {
  if (!is_combat_drug(drug) || first_stack(pawn, drug) == nullptr) return std::nullopt;
  DrugInfo info;
  info.def = &drug;
  for (const Thing* thing : pawn.inventory) {
    if (thing->def == &drug && !thing->destroyed) info.carried_count += thing->stack_count;
  }
  const IngestibleProperties& ingestible = *drug.ingestible;
  // JobDriver_Ingest.ChewDurationMultiplier and Toils_Ingest.ChewIngestible.
  float multiplier = 1.0f;
  if (ingestible.use_eating_speed_stat) {
    multiplier = 1.0f / world.stats->stat_value(pawn, world.pack().get<StatDef>("EatingSpeed"), true);
  }
  info.ingest_ticks = mathf::round_to_int(static_cast<float>(ingestible.base_ingest_ticks) * multiplier);
  for (const Poly<IngestionOutcomeDoer>& outcome : ingestible.outcome_doers) {
    if (const auto* give = outcome->as<IngestionOutcomeDoer_GiveHediff>()) {
      info.high = give->hediff_def;
      break;
    }
  }
  return info;
}

std::string_view drug_refusal_name(DrugRefusal refusal) {
  switch (refusal) {
    case DrugRefusal::None: return "none";
    case DrugRefusal::CasterUnable: return "caster_unable";
    case DrugRefusal::MentalState: return "mental_state";
    case DrugRefusal::NoneCarried: return "none_carried";
    case DrugRefusal::CannotTakeDrug: return "cannot_take_drug";
    case DrugRefusal::NotIngestibleNow: return "not_ingestible_now";
  }
  return "unknown";
}

DrugRefusal drug_use_refusal(World& world, const Pawn& pawn, const ThingDef& drug) {
  static_cast<void>(world);
  // ITab_Pawn_Gear.CanControl: not downed, not in a mental state, not
  // carried (a carried pawn is not spawned).
  if (pawn.dead() || pawn.downed() || !pawn.spawned) return DrugRefusal::CasterUnable;
  if (pawn.in_mental_state()) return DrugRefusal::MentalState;
  // The consume button belongs to a carried stack of the drug.
  const Thing* stack = is_combat_drug(drug) ? first_stack(pawn, drug) : nullptr;
  if (stack == nullptr) return DrugRefusal::NoneCarried;
  // FoodUtility.WillIngestFromInventoryNow: a drug gives no nutrition, so
  // PawnUtility.CanTakeDrug, then Thing.IngestibleNow.
  if (!can_take_drug(pawn, drug)) return DrugRefusal::CannotTakeDrug;
  if (combat::is_burning(*stack)) return DrugRefusal::NotIngestibleNow;
  return DrugRefusal::None;
}

DrugRefusal use_drug(World& world, AiContext& ctx, Pawn& pawn, const ThingDef& drug) {
  const DrugRefusal refusal = drug_use_refusal(world, pawn, drug);
  if (refusal != DrugRefusal::None) return refusal;
  Thing* stack = first_stack(pawn, drug);
  // FoodUtility.IngestFromInventoryNow: count min(stackCount,
  // WillIngestStackCountOf), which is defaultNumToIngestAtOnce for a drug.
  Job job = make_job(ctx, job_def(world, "Ingest"), LocalTarget(stack));
  job.count = std::min(stack->stack_count, drug.ingestible->default_num_to_ingest_at_once);
  try_take_ordered_job(world, ctx, pawn, std::move(job), JobTag::Misc);
  return DrugRefusal::None;
}

}  // namespace rwsim
