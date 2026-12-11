#pragma once

// The field tend: the drafted tend order a player gives
// (RimWorld.FloatMenuOptionProvider_DraftedTend, its first option, with the
// medicine HealthAIUtility.FindBestMedicine picks from the doctor's
// inventory), carried out by JobDriver_TendPatient (job_drivers.hpp), and,
// under the Combat Extended ruleset, CE's Stabilize order
// (CombatExtended.FloatMenuOptionProvider_Stabilize with
// Stabilization_Utility.Stabilize) carried out by JobDriver_Stabilize. It has
// the shape of the ability runtime's cast_refusal and queue_casting_job and
// of the drugs' drug_use_refusal and use_drug: field_tend_refusal is exactly
// the sequence of checks the float menu makes before it offers the order, and
// order_field_tend gives the job the option's action gives, so a mask built
// from the query never disagrees with the execution. The query changes
// nothing in the world.
//
// The order is the player's. A pawn the policy or a bot controls is a
// player's pawn: the float menu's player-control rules (a drafted colonist
// the player controls: CanTakeOrder's colonist rule, the providers' Drafted
// and IsValidTendTarget's draft check) are the human player's UI, which a
// controller of either side bypasses as the training command's Attack does,
// and the rules that read Faction.OfPlayer read the doctor's faction as the
// player's (the order's player side): its colonists, prisoners and slaves are
// the colony's, its pawns have player settings (Pawn_PlayerSettings: the
// medical care ResetMedicalCare gives, and AiState::self_tend, which the env
// turns on for a controller's pawns). JobDriver_TendPatient reads the same
// side for a pawn of the player's faction or a player-forced job; Combat
// Extended's CompTend self tend, the game's AI, reads the game's own rules.
//
// Which order a field tend gives (FieldTendOrder): under Combat Extended a
// drafted player offered both picks CE's Stabilize for a patient other than
// the doctor that has a bleeding wound to stabilize, when
// Stabilization_Utility finds medicine for it (else the option does nothing
// but a message); otherwise the vanilla tend, which is also the only option
// for oneself (CE's provider cannot target the doctor). The vanilla tend's
// second option, without medicine when the doctor has some, is not the
// field tend's.

#include <cstdint>
#include <optional>
#include <string_view>

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct Thing;
struct ThingDef;

// RimWorld.MedicalCareCategory.
enum class MedicalCareCategory : std::uint8_t { NoCare, NoMeds, HerbalOrWorse, NormalOrWorse, Best };

// Why a field tend is refused, in the order the float menu checks.
enum class TendRefusal : std::uint8_t {
  None,
  // FloatMenuMakerMap.ShouldGenerateFloatMenuForPawn: the doctor is dead,
  // downed (IsIncapped), unspawned or deathresting.
  DoctorUnable,
  // Pawn.CanTakeOrder: a pawn in a mental state is not player controlled.
  MentalState,
  // FloatMenuOptionProvider.RequiresManipulation: CapableOf(Manipulation).
  NoManipulation,
  // TargetThingValid (an unspawned patient) or IsValidTendTarget: a patient
  // that is neither downed nor of the doctor's colony (a colonist, a
  // prisoner or a slave of the order's player side), or hostile to it.
  InvalidPatient,
  // Pawn_HealthTracker.HasHediffsNeedingTend: nothing is tendable now
  // (CannotTend: TendingNotRequired, or no option for oneself).
  NothingToTend,
  // Pawn.WorkTypeIsDisabled(Doctor): the doctor's backstories, traits,
  // hediffs, genes, slavery or age disable the Doctor work type (its tags
  // Caring, Commoner and AllWork).
  DoctorDisabled,
  // ReachabilityUtility.CanReach(patient, ClosestTouch, Deadly).
  NoPath,
  // Pawn_PlayerSettings.selfTend is off for a doctor tending itself.
  SelfTendDisabled,
  // The patient is in an aggro mental state without Scaria.
  PatientAggro,
};
std::string_view tend_refusal_name(TendRefusal refusal);

// The order a field tend gives.
enum class FieldTendOrder : std::uint8_t {
  // RimWorld.JobDriver_TendPatient (TendPatient): repeated treatments until
  // nothing is tendable.
  Tend,
  // CombatExtended.JobDriver_Stabilize (Stabilize): one bleeding wound
  // stabilized per wait until none can be, one medicine used at the end.
  Stabilize,
};

// What an accepted field tend will do.
struct FieldTendPlan {
  FieldTendOrder order = FieldTendOrder::Tend;
  // The job's target B: the medicine the order uses (in the doctor's
  // inventory or hands, the patient's inventory under Stabilize, or on the
  // ground), null for a tend without medicine.
  Thing* medicine = nullptr;
  // The wait of one treatment: (int)(600 / MedicalTendSpeed) for a tend,
  // (int)(60 / MedicalTendSpeed) for a stabilize.
  int treatment_ticks = 0;
};

// The legality query: what the float menu checks, in its order, for the
// doctor ordered to tend the patient now (the doctor itself or another
// pawn, standing or downed). None means the order is accepted. Changes
// nothing.
TendRefusal field_tend_refusal(World& world, const Pawn& doctor, const Pawn& patient);
// The checks of field_tend_refusal that read only the doctor: the selected
// pawn's (DoctorUnable, MentalState, NoManipulation) and the Doctor work type
// (DoctorDisabled), whatever the patient. Changes nothing.
TendRefusal field_tend_doctor_refusal(World& world, const Pawn& doctor);
// The wait of one treatment of the order by the doctor:
// (int)(600 / MedicalTendSpeed) for a tend (JobDriver_TendPatient's
// BaseTendDuration; a self tend has no factor of its own), (int)(60 /
// MedicalTendSpeed) for a stabilize (JobDriver_Stabilize's).
int field_tend_treatment_ticks(World& world, const Pawn& doctor, FieldTendOrder order);
// Pawn_PlayerSettings.selfTend, the health tab's toggle: whether the player
// lets the pawn tend itself. The env turns it on for the pawns a policy or a
// bot controls, the player's pawns of the order's player side.
void set_self_tend(Pawn& pawn, bool on);
// The plan of an accepted field tend, empty when it is refused. Changes
// nothing.
std::optional<FieldTendPlan> field_tend_plan(World& world, const Pawn& doctor, const Pawn& patient);
// The controller's order: field_tend_refusal, and when it is None the
// option's job taken as an order (TryTakeOrderedJob, JobTag.Misc): TendPatient
// with target A the patient, B the medicine, count 1 and draftedTend; under
// Combat Extended, when the plan stabilizes, Stabilize with A the patient, B
// the medicine and count 1. Returns the refusal.
TendRefusal order_field_tend(World& world, AiContext& ctx, Pawn& doctor, Pawn& patient);

// HealthAIUtility.FindBestMedicine(healer, patient, onlyUseInventory) with the
// healer's faction as the player's: nothing for a patient whose medical care
// allows no medicine or who needs none; the healer's inventory medicine the
// patient's medical care allows (any medicine for a patient without player
// settings when only the inventory is searched), the highest MedicalPotency
// first (OrderByDescending keeps the inventory order of equals); then, unless
// only the inventory is searched, the closest reachable spawned medicine of
// the map's Medicine group by priority (GenClosest.ClosestThing_Global_Reachable
// from the patient), which wins only when its potency is higher. The search
// of the colony animals' packs finds none: the sim makes no animals.
Thing* find_best_medicine(World& world, const Pawn& healer, const Pawn& patient, bool only_use_inventory);

}  // namespace rwsim
