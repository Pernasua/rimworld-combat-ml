#pragma once

// The explicit combat drug use: a controller gives a pawn one of the combat
// drugs it carries, as the player does with the gear tab's consume button
// (ITab_Pawn_Gear, FoodUtility.WillIngestFromInventoryNow and
// IngestFromInventoryNow). It has the shape of the ability runtime's
// cast_refusal and queue_casting_job (ai/abilities.hpp) and of the packs'
// pack_use_refusal and use_pack (ai/packs.hpp): usable_drugs lists the drugs
// in a stable order, drug_info describes one, drug_use_refusal is exactly the
// sequence of checks the player's path runs before use_drug orders the
// ingestion, so a mask built from it never disagrees with the execution.
//
// The combat drugs are the ThingDefs whose CompProperties_Drug sets
// isCombatEnhancingDrug (go-juice and yayo in the game), the ones
// JobGiver_TakeCombatEnhancingDrug and PawnInventoryGenerator's combat drugs
// take. The vanilla AI's Lord duty drug step (JobGiver_TakeCombatEnhancingDrug)
// is unchanged; both give the pawn the same Ingest job.

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct Thing;
struct ThingDef;
struct HediffDef;

// The combat drug defs the pawn carries: each def once, in the inventory
// order of its first stack. The order changes only when a def's last dose is
// taken (it leaves the list) or a new def comes into the inventory.
std::vector<const ThingDef*> usable_drugs(const Pawn& pawn);

// One carried combat drug as a controller sees it.
struct DrugInfo {
  const ThingDef* def = nullptr;
  // The doses carried: the stack counts of the def's inventory things.
  int carried_count = 0;
  // Toils_Ingest.ChewIngestible's duration for one dose:
  // ingestible.baseIngestTicks times JobDriver_Ingest.ChewDurationMultiplier
  // (1 / EatingSpeed with useEatingSpeedStat, else 1), rounded. A drafted
  // pawn chews where it stands; an undrafted one first carries the dose to a
  // chew spot (Toils_Ingest.CarryIngestibleToChewSpot).
  int ingest_ticks = 0;
  // The hediff the first IngestionOutcomeDoer_GiveHediff gives (the drug's
  // high, which health's drug_buff_ticks_left counts down), or null.
  const HediffDef* high = nullptr;
};

// The description of a carried combat drug of the def; empty when the pawn
// carries none or the def is no combat drug.
std::optional<DrugInfo> drug_info(World& world, const Pawn& pawn, const ThingDef& drug);

// Why a drug use is refused, in the order the player's path checks. The
// game lets a pawn take a drug however high it already is (an overdose is
// CompDrug's risk), so no high refuses.
enum class DrugRefusal : std::uint8_t {
  None,
  // The pawn is dead, downed, not spawned or carried by another pawn
  // (ITab_Pawn_Gear.CanControl's downed and carried rules).
  CasterUnable,
  // ITab_Pawn_Gear.CanControl: a pawn in a mental state takes no order.
  MentalState,
  // The pawn carries no combat drug of the def.
  NoneCarried,
  // FoodUtility.WillIngestFromInventoryNow: PawnUtility.CanTakeDrug refuses a
  // teetotaler (a negative DrugDesire) unless the drug's teetotalerCanConsume
  // or an active Gene_ChemicalDependency of its chemical allows it.
  CannotTakeDrug,
  // Thing.IngestibleNow: the dose is burning.
  NotIngestibleNow,
};
std::string_view drug_refusal_name(DrugRefusal refusal);

// The legality query: what the player's path checks, in its order, for the
// pawn taking the drug of the def now. None means the order is accepted: the
// pawn takes the Ingest job at once, or after its busy stance or stun, as in
// the game. The gear tab's player-control rules (the faction, a colonist the
// player controls) are the human player's UI and do not bind a controller
// (the training command orders either side the same way).
DrugRefusal drug_use_refusal(World& world, const Pawn& pawn, const ThingDef& drug);

// The controller's use: drug_use_refusal, and when it is None,
// FoodUtility.IngestFromInventoryNow on the def's first inventory stack: an
// Ingest job of the stack with count min(stack, the def's
// defaultNumToIngestAtOnce) taken as an order (TryTakeOrderedJob, JobTag.Misc).
// Returns the refusal.
DrugRefusal use_drug(World& world, AiContext& ctx, Pawn& pawn, const ThingDef& drug);

}  // namespace rwsim
