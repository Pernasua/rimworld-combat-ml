// The field tend (ai/tend.hpp): RimWorld.FloatMenuOptionProvider_DraftedTend
// with FloatMenuMakerMap's selected-pawn checks, HealthAIUtility.FindBestMedicine,
// MedicalCareUtility.AllowsMedicine, Pawn_PlayerSettings' medical care,
// JobDriver_TendPatient with Toils_Tend, PawnUtility.ForceWait and the
// Toils_Haul steps of its medicine collection; and Combat Extended's
// FloatMenuOptionProvider_Stabilize, Stabilization_Utility and
// JobDriver_Stabilize (CE 1.6.7.4.0).

#include "rwsim/ai/tend.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "think_internal.hpp"
#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_drivers.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// The defs the tend rules compare against (JobDefOf, WorkTypeDefOf,
// PawnCapacityDefOf, HediffDefOf, StatDefOf, ThingDefOf, and Combat
// Extended's CE_JobDefOf.Stabilize, which only the CE pack has), resolved
// once per pack.
struct TendDefs {
  explicit TendDefs(const DataPack& pack)
      : tend_patient(pack.get<JobDef>("TendPatient")),
        stabilize(pack.find<JobDef>("Stabilize")),
        wait(pack.get<JobDef>("Wait")),
        wait_maintain_posture(pack.get<JobDef>("Wait_MaintainPosture")),
        wait_downed(pack.get<JobDef>("Wait_Downed")),
        doctor(pack.get<WorkTypeDef>("Doctor")),
        manipulation(pack.get<PawnCapacityDef>("Manipulation")),
        scaria(pack.get<HediffDef>("Scaria")),
        deathrest(pack.get<HediffDef>("Deathrest")),
        medical_tend_speed(pack.get<StatDef>("MedicalTendSpeed")),
        medical_potency(pack.get<StatDef>("MedicalPotency")),
        medicine_herbal(pack.get<ThingDef>("MedicineHerbal")),
        medicine_industrial(pack.get<ThingDef>("MedicineIndustrial")) {}
  static const TendDefs& of(const DataPack& pack) { return pack.derived<TendDefs>(); }

  const JobDef& tend_patient;
  const JobDef* stabilize;
  const JobDef& wait;
  const JobDef& wait_maintain_posture;
  const JobDef& wait_downed;
  const WorkTypeDef& doctor;
  const PawnCapacityDef& manipulation;
  const HediffDef& scaria;
  const HediffDef& deathrest;
  const StatDef& medical_tend_speed;
  const StatDef& medical_potency;
  const ThingDef& medicine_herbal;
  const ThingDef& medicine_industrial;
};

// JobDriver_TendPatient.BaseTendDuration and CombatExtended.JobDriver_Stabilize's.
constexpr float kBaseTendDuration = 600.0f;
constexpr float kBaseStabilizeDuration = 60.0f;
// The wait at another pawn before taking its medicine (CollectMedicineToils).
constexpr int kTakeFromOtherInventoryTicks = 25;
// Toils_Haul.CheckForGetOpportunityDuplicate's search radius.
constexpr float kOpportunityDuplicateRadius = 8.0f;
// CombatExtended.Settings.medicineSearchRadius, the setting's default
// (Stabilization_Utility.TryFindNearbyMedicine reads its square).
constexpr float kMedicineSearchRadius = 5.0f;
// GenClosest.ClosestThing_Global_Reachable's maxDistance in FindBestMedicine.
constexpr float kMedicineGlobalSearchDistance = 9999.0f;

LocalTarget target_of(const Thing& thing) { return LocalTarget(const_cast<Thing*>(&thing)); }

std::unique_ptr<Toil> make_toil(std::string name) { return std::make_unique<Toil>(std::move(name)); }

// ---- The order's player side (ai/tend.hpp) -------------------------------------

// Pawn.IsColonist, IsQuestLodger, IsPrisonerOfColony, IsSlaveOfColony and the
// player's animals with the side's faction as Faction.OfPlayer: the patients
// IsValidTendTarget takes standing. Quest lodgers and the colony's subhumans
// (mutants) are not modelled.
bool of_colony(const Pawn& pawn, FactionId side) {
  if (side == kNoFaction) return false;
  if (pawn.faction == side && humanlike(pawn) && (!pawn.is_slave() || slave_is_secure(pawn))) return true;
  if (pawn.is_prisoner() && pawn.host_faction == side) return true;
  if (pawn.is_slave() && pawn.faction == side) return true;
  return pawn.faction == side && race_props(pawn).animal();
}

// Whether the pawn has Pawn_PlayerSettings (PawnComponentsUtility.
// AddAndRemoveDynamicComponents: of the player's faction or hosted by it).
bool has_player_settings(const Pawn& pawn, FactionId side) {
  return side != kNoFaction && (pawn.faction == side || pawn.host_faction == side);
}

// Pawn_PlayerSettings.medCare as Pawn_PlayerSettings.ResetMedicalCare sets it
// from PlaySettings' defaults (the player's medical care menus are not in the
// sim): Best for the side's own humanlikes, HerbalOrWorse for its slaves and
// animals and for the prisoners and guests it hosts (ghouls and entities are
// not modelled).
MedicalCareCategory medical_care(const Pawn& pawn, FactionId side) {
  if (pawn.faction == side && !race_props(pawn).animal() && !pawn.is_slave()) return MedicalCareCategory::Best;
  return MedicalCareCategory::HerbalOrWorse;
}

float potency_of(const World& world, const ThingDef& def) {
  return world.stats->stat_value_abstract(def, TendDefs::of(world.pack()).medical_potency, nullptr);
}

// MedicalCareUtility.AllowsMedicine.
bool allows_medicine(const World& world, MedicalCareCategory care, const ThingDef& medicine) {
  const TendDefs& defs = TendDefs::of(world.pack());
  switch (care) {
    case MedicalCareCategory::NoCare:
    case MedicalCareCategory::NoMeds:
      return false;
    case MedicalCareCategory::HerbalOrWorse:
      return potency_of(world, medicine) <= potency_of(world, defs.medicine_herbal);
    case MedicalCareCategory::NormalOrWorse:
      return potency_of(world, medicine) <= potency_of(world, defs.medicine_industrial);
    case MedicalCareCategory::Best:
      return true;
  }
  throw std::logic_error("unknown medical care category");
}

// The order's player side of a tend job: the doctor's faction for a pawn of
// the player's faction or a player-forced job, none for the game's AI
// (Combat Extended's CompTend).
FactionId player_side(const World& world, const Pawn& doctor, const Job& job) {
  return of_player(world, doctor) || job.player_forced ? doctor.faction : kNoFaction;
}

// HealthAIUtility.ShouldBeTendedNowByPlayer with the side as the player's:
// a pawn with player settings whose medical care is not NoCare (the
// execution interaction and slaughtering are outside a fight), with
// Pawn_HealthTracker.HasHediffsNeedingTendByPlayer: a hediff needs tending,
// and the pawn is a free member of the side or hosted by it (a nonhumanlike:
// of the side; beds and holding platforms are outside a fight; wild men are
// not modelled).
bool should_be_tended_now_by_player(const Pawn& pawn, FactionId side) {
  if (!has_player_settings(pawn, side)) return false;
  if (!health::has_hediffs_needing_tend(pawn)) return false;
  if (!humanlike(pawn)) return pawn.faction == side;
  return (pawn.faction == side && pawn.host_faction == kNoFaction) || pawn.host_faction == side;
}

// FloatMenuOptionProvider_DraftedTend.IsValidTendTarget, which CE's provider
// copies; its check that the doctor is drafted is the player's UI.
bool is_valid_tend_target(const World& world, const Pawn& doctor, const Pawn& patient) {
  if (patient.downed()) return true;
  if (hostile_to(world, patient, world.find_faction(doctor.faction))) return false;
  return of_colony(patient, doctor.faction);
}

bool aggro_without_scaria(const World& world, const Pawn& pawn) {
  return in_aggro_mental_state(pawn) && !health::has_hediff(pawn, TendDefs::of(world.pack()).scaria);
}

// ToilFailConditions.FailOnAggroMentalState.
std::function<JobCondition()> fail_on_aggro_mental_state(const JobDriver& driver, TargetIndex index) {
  return [&driver, index] {
    const Thing* thing = job_target(driver.job(), index).thing;
    const Pawn* pawn = thing != nullptr ? as_pawn(*thing) : nullptr;
    return pawn != nullptr && aggro_without_scaria(driver.world(), *pawn) ? JobCondition::Incompletable
                                                                         : JobCondition::Ongoing;
  };
}

// ---- The float menu's checks ----------------------------------------------------

// What both providers check of the selected pawn: Pawn.CanTakeOrder
// (spawned, no mental state; the colonist rule is the player's UI),
// FloatMenuMakerMap.ShouldGenerateFloatMenuForPawn (downed, deathresting;
// Lord.AllowsFloatMenu refuses only for lord jobs outside a fight) and
// FloatMenuOptionProvider.RequiresManipulation.
TendRefusal doctor_refusal(World& world, const Pawn& doctor) {
  const TendDefs& defs = TendDefs::of(world.pack());
  if (doctor.dead() || !doctor.spawned) return TendRefusal::DoctorUnable;
  if (doctor.in_mental_state()) return TendRefusal::MentalState;
  if (doctor.downed() || health::has_hediff(doctor, defs.deathrest)) return TendRefusal::DoctorUnable;
  if (!health::capable_of(world, doctor, defs.manipulation)) return TendRefusal::NoManipulation;
  return TendRefusal::None;
}

// FloatMenuOptionProvider_DraftedTend's option for a doctor past
// doctor_refusal.
TendRefusal tend_refusal(World& world, const Pawn& doctor, const Pawn& patient) {
  const TendDefs& defs = TendDefs::of(world.pack());
  // TargetThingValid: CanTargetDespawned is false; CanSelfTarget is true.
  if (!patient.spawned) return TendRefusal::InvalidPatient;
  if (!is_valid_tend_target(world, doctor, patient)) return TendRefusal::InvalidPatient;
  if (!health::has_hediffs_needing_tend(patient)) return TendRefusal::NothingToTend;
  if (stats::work_type_disabled(doctor, defs.doctor)) return TendRefusal::DoctorDisabled;
  if (!pawn_can_reach(doctor, target_of(patient), PathEndMode::ClosestTouch, Danger::Deadly)) {
    return TendRefusal::NoPath;
  }
  if (&patient == &doctor && has_player_settings(doctor, doctor.faction) && !doctor.ai.self_tend) {
    return TendRefusal::SelfTendDisabled;
  }
  if (aggro_without_scaria(world, patient)) return TendRefusal::PatientAggro;
  return TendRefusal::None;
}

// ---- Combat Extended's Stabilize (Stabilization_Utility) -----------------------

// Stabilization_Utility.TryFindNearbyMedicine: the closest spawned thing of
// the map's Medicine group within Settings.MedicineSearchRadiusSquared of the
// cell that is not forbidden to the doctor and that it can reach
// (CanReserveAndReach; the reservations are not modelled), the first of
// equals in the group's order.
Thing* nearby_medicine(World& world, const Pawn& doctor, Cell position) {
  const std::vector<Thing*> all = world.map().lister_things().things_in_group(ThingRequestGroup::Medicine);
  const float max_squared = kMedicineSearchRadius * kMedicineSearchRadius;
  float closest_squared = std::numeric_limits<float>::max();
  Thing* closest = nullptr;
  for (Thing* medicine : all) {
    if (!medicine->spawned || thing_is_forbidden(world, *medicine, doctor)) continue;
    if (!pawn_can_reach(doctor, LocalTarget(medicine), PathEndMode::ClosestTouch, Danger::Deadly)) continue;
    const float distance = static_cast<float>(medicine->position.distance_to_squared(position));
    if (distance <= max_squared && distance < closest_squared) {
      closest_squared = distance;
      closest = medicine;
    }
  }
  return closest;
}

// Stabilization_Utility.Stabilize's medicine: with none carried by either
// pawn, the nearest stack near the patient, else near the doctor (else the
// option gives only a message); otherwise Stabilization_Utility.FindBestMedicine:
// over the patient's inventory, the doctor's carried thing, then its
// inventory, the first thing of class Medicine with the highest MedicalPotency.
Thing* stabilize_medicine(World& world, const Pawn& doctor, const Pawn& patient) {
  const auto is_medicine = [](const Thing* thing) { return thing->def->is_medicine(); };
  const bool doctor_has = std::ranges::any_of(doctor.inventory, is_medicine);
  const bool patient_has = std::ranges::any_of(patient.inventory, is_medicine);
  const bool doctor_carrying = doctor.carried != nullptr && doctor.carried->def->is_medicine();
  if (!doctor_has && !doctor_carrying && !patient_has) {
    if (Thing* near_patient = nearby_medicine(world, doctor, patient.position)) return near_patient;
    return nearby_medicine(world, doctor, doctor.position);
  }
  const StatDef& potency_stat = TendDefs::of(world.pack()).medical_potency;
  Thing* best = nullptr;
  float best_potency = -1.0f;
  const auto consider = [&](Thing* source) {
    if (source == nullptr || !is_a(*source, "Medicine")) return;
    const float potency = world.stats->stat_value(*source, potency_stat, true);
    if (potency > best_potency) {
      best_potency = potency;
      best = source;
    }
  };
  if (patient_has) {
    for (Thing* thing : patient.inventory) consider(thing);
  }
  if (doctor_carrying) consider(doctor.carried);
  if (doctor_has) {
    for (Thing* thing : doctor.inventory) consider(thing);
  }
  return best;
}

// CombatExtended.FloatMenuOptionProvider_Stabilize's option for a doctor past
// doctor_refusal, with its action's medicine: null when there is no option,
// it is disabled, or its action finds no medicine.
Thing* stabilize_offer(World& world, const Pawn& doctor, const Pawn& patient) {
  const TendDefs& defs = TendDefs::of(world.pack());
  // MechanoidCanDo and CanSelfTarget are false; TargetThingValid.
  if (race_props(doctor).is_mechanoid() || &patient == &doctor || !patient.spawned) return nullptr;
  if (!is_valid_tend_target(world, doctor, patient)) return nullptr;
  // HediffSet.GetHediffsTendable().Any(CanBeStabilized).
  const bool any = std::ranges::any_of(patient.health.hediffs, [&](const HediffRecord& hediff) {
    return health::tendable_now(patient, hediff) && health::can_be_stabilized(patient, hediff);
  });
  if (!any) return nullptr;
  if (stats::work_type_disabled(doctor, defs.doctor)) return nullptr;
  if (!pawn_can_reach(doctor, target_of(patient), PathEndMode::ClosestTouch, Danger::Deadly)) return nullptr;
  return stabilize_medicine(world, doctor, patient);
}

std::optional<FieldTendPlan> make_plan(World& world, const Pawn& doctor, const Pawn& patient, TendRefusal& refusal) {
  refusal = doctor_refusal(world, doctor);
  if (refusal != TendRefusal::None) return std::nullopt;
  if (world.ruleset() == Ruleset::CombatExtended) {
    if (Thing* medicine = stabilize_offer(world, doctor, patient)) {
      return FieldTendPlan{FieldTendOrder::Stabilize, medicine,
                           field_tend_treatment_ticks(world, doctor, FieldTendOrder::Stabilize)};
    }
  }
  refusal = tend_refusal(world, doctor, patient);
  if (refusal != TendRefusal::None) return std::nullopt;
  Thing* medicine = find_best_medicine(world, doctor, patient, true);
  return FieldTendPlan{FieldTendOrder::Tend, medicine, field_tend_treatment_ticks(world, doctor, FieldTendOrder::Tend)};
}

// ---- Toils -----------------------------------------------------------------------

// The pawn whose inventory holds the thing ((ParentHolder as
// Pawn_InventoryTracker)?.pawn), or null.
Pawn* inventory_holder(const Thing& thing) {
  Pawn* holder = thing.holder != nullptr ? as_pawn(*thing.holder) : nullptr;
  if (holder == nullptr) return nullptr;
  return std::ranges::find(holder->inventory, &thing) != holder->inventory.end() ? holder : nullptr;
}

bool in_inventory(const Pawn& pawn, const Thing* thing) {
  return thing != nullptr && std::ranges::find(pawn.inventory, thing) != pawn.inventory.end();
}

// ReservationManager.CanReserveStack without other claims (the physical
// reservations are left out): the stack of a live thing for a spawned
// claimant, else 0. The sim has one map.
int can_reserve_stack(const Pawn& claimant, const Thing* thing) {
  if (!claimant.spawned || thing == nullptr || thing->destroyed) return 0;
  return thing->stack_count;
}

// PawnUtility.ForceWait(pawn, ticks, null, maintainPosture, maintainSleep:
// false): Wait_MaintainPosture (Wait without maintainPosture), Wait_Downed for
// a pawn that cannot be awake (mechanoid shutdowns and beds are outside a
// fight), expiring after the ticks, started InterruptForced resuming the
// current job.
void force_wait(World& world, AiContext& ctx, Pawn& pawn, int ticks, bool maintain_posture) {
  const TendDefs& defs = TendDefs::of(world.pack());
  const JobDef* def = maintain_posture ? &defs.wait_maintain_posture : &defs.wait;
  if (!health::can_be_awake(world, pawn)) def = &defs.wait_downed;
  Job job = make_job(ctx, *def, LocalTarget::invalid(), ticks);
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  params.resume_cur_job_afterwards = true;
  start_job(world, ctx, pawn, std::move(job), params);
}

// Toils_General.WaitWith(index, ticks, maintainPosture, maintainSleep false,
// facing): the pawn stops, and the target pawn waits with it (ForceWait); it
// fails once the target is gone or out of touch. The progress bar and the
// facing are drawing.
std::unique_ptr<Toil> wait_with(JobDriver& driver, TargetIndex index, int ticks, bool maintain_posture,
                                PathEndMode mode) {
  auto toil = make_toil("WaitWith");
  toil->init_action = [&driver, index, ticks, maintain_posture] {
    stop_path(driver.world(), driver.pawn());
    Thing* thing = job_target(driver.job(), index).thing;
    Pawn* other = thing != nullptr ? as_pawn(*thing) : nullptr;
    // The game warns when the other pawn is the actor.
    if (other != nullptr && other != &driver.pawn()) {
      force_wait(driver.world(), driver.context(), *other, ticks, maintain_posture);
    }
  };
  toil->add_end_condition(fail_on_despawned_or_null(driver, index));
  toil->add_end_condition(fail_on_cannot_touch(driver, index, mode));
  toil->default_complete_mode = ToilCompleteMode::Delay;
  toil->default_duration = ticks;
  return toil;
}

// Toils_Tend.ReserveMedicine: the job ends Incompletable when nothing of the
// stack can be reserved (the reservation itself is left out); with
// FailOnDespawnedNullOrForbidden.
std::unique_ptr<Toil> reserve_medicine(JobDriver& driver, TargetIndex index) {
  auto toil = make_toil("ReserveMedicine");
  toil->init_action = [&driver, index] {
    if (can_reserve_stack(driver.pawn(), job_target(driver.job(), index).thing) <= 0) {
      end_current_job(driver.world(), driver.context(), driver.pawn(), JobCondition::Incompletable);
    }
  };
  toil->atomic_with_previous = true;
  toil->add_end_condition(fail_on_despawned_or_null(driver, index));
  toil->add_end_condition(fail_on_forbidden(driver, index));
  return toil;
}

// Toils_Tend.PickupMedicine(index, injured): the doctor carries what the
// patient's treatments still need (Medicine.GetMedicineCountToFullyHeal, less
// what it carries already) of the stack; the job's count keeps what is still
// missing, and the target becomes the carried thing.
std::unique_ptr<Toil> pickup_medicine(JobDriver& driver, TargetIndex index, const Pawn& injured) {
  auto toil = make_toil("PickupMedicine");
  toil->init_action = [&driver, index, &injured] {
    Pawn& actor = driver.pawn();
    Job& job = driver.job();
    Thing* thing = job_target(job, index).thing;
    int needed = health::medicine_count_to_fully_heal(injured);
    if (actor.carried != nullptr) needed -= actor.carried->stack_count;
    const int taken = std::min(can_reserve_stack(actor, thing), needed);
    if (taken > 0) try_start_carry(driver.world(), actor, *thing, taken);
    job.count = needed - taken;
    // The release of a spawned stack's reservation: left out.
    set_job_target(job, index, LocalTarget(actor.carried));
  };
  return toil;
}

// CombatExtended.JobDriver_Stabilize.PickupMedicine: one dose of the stack
// unless the doctor carries it already; the job's count becomes 0 and target
// B the carried thing.
std::unique_ptr<Toil> ce_pickup_medicine(JobDriver& driver, TargetIndex index) {
  auto toil = make_toil("PickupMedicine");
  toil->init_action = [&driver, index] {
    Pawn& actor = driver.pawn();
    Job& job = driver.job();
    Thing* thing = job_target(job, index).thing;
    if (actor.carried != thing) {
      const int to_carry = std::min(1, can_reserve_stack(actor, thing));
      if (to_carry > 0) try_start_carry(driver.world(), actor, *thing, to_carry);
    }
    job.count = 0;
    set_job_target(job, TargetIndex::B, LocalTarget(actor.carried));
  };
  return toil;
}

// Toils_Haul.CheckItemCarriedByOtherPawn(item, index, jumpTo): when another
// pawn's inventory holds the item now, that pawn becomes the target and the
// driver jumps.
std::unique_ptr<Toil> check_item_carried_by_other_pawn(JobDriver& driver, Thing* item, TargetIndex index,
                                                        const Toil* jump_to) {
  auto toil = make_toil("CheckItemCarriedByOtherPawn");
  toil->init_action = [&driver, item, index, jump_to] {
    Pawn* holder = item != nullptr ? inventory_holder(*item) : nullptr;
    if (holder == nullptr || holder == &driver.pawn()) return;
    set_job_target(driver.job(), index, LocalTarget(holder));
    driver.jump_to_toil(jump_to);
  };
  toil->atomic_with_previous = true;
  return toil;
}

// Toils_Haul.CheckForGetOpportunityDuplicate(getHaulTargetToil, index, None,
// takeFromValidStorage: true): a doctor still short of medicine (the job's
// count) and not full goes for the closest stack it stacks with within 8
// cells (GenClosest.ClosestThingReachable over HaulableAlways from its cell;
// the validator asks for the carried def, so the things of that def answer
// the same in the same order), a stack not forbidden to it. The storage,
// social propriety and reservation checks pass in a fight.
std::unique_ptr<Toil> check_for_get_opportunity_duplicate(JobDriver& driver, const Toil* get_haul_target_toil,
                                                          TargetIndex index) {
  auto toil = make_toil("CheckForGetOpportunityDuplicate");
  toil->init_action = [&driver, get_haul_target_toil, index] {
    World& world = driver.world();
    Pawn& actor = driver.pawn();
    Job& job = driver.job();
    Thing* carried = actor.carried;
    // CarriedThing.def with nothing carried is the game's NullReferenceException.
    if (carried == nullptr) throw std::logic_error(describe(actor) + " looks for more of a carried thing it lacks");
    if (carried->def->stack_limit == 1 || available_stack_space(world, actor, *carried->def) <= 0 || job.count <= 0) {
      return;
    }
    const TraverseParms parms = TraverseParms::for_pawn(world, actor);
    Thing* duplicate = closest_thing_reachable(
        actor, ThingRequest::for_def(carried->def), PathEndMode::ClosestTouch, parms, kOpportunityDuplicateRadius,
        [&](Thing& thing) {
          return thing.spawned && can_stack_with(thing, *carried) && thing.stack_count < thing.def->stack_limit &&
                 !thing_is_forbidden(world, thing, actor);
        });
    if (duplicate == nullptr) return;
    set_job_target(job, index, LocalTarget(duplicate));
    driver.jump_to_toil(get_haul_target_toil);
  };
  return toil;
}

// Toils_Haul.TakeFromOtherInventory(item, taker, holder, count, index): the
// job ends Incompletable unless the holder still holds the item; else the
// doctor takes min(the stack, count) of it into its inventory
// (ThingOwner.TryTransferToContainer) and the target becomes what moved.
std::unique_ptr<Toil> take_from_other_inventory(JobDriver& driver, Thing* item, Pawn* holder, int count,
                                                TargetIndex index) {
  auto toil = make_toil("TakeFromOtherInventory");
  toil->init_action = [&driver, item, holder, count, index] {
    // A null holder is the game's NullReferenceException: the jump here came
    // from CheckItemCarriedByOtherPawn, so a pawn's inventory held the item.
    if (holder == nullptr) throw std::logic_error(describe(driver.pawn()) + " takes medicine from no holder");
    if (!in_inventory(*holder, item)) {
      end_current_job(driver.world(), driver.context(), driver.pawn(), JobCondition::Incompletable);
      return;
    }
    const int wanted = count < 0 ? driver.job().count : count;
    Thing* moved =
        transfer_inventory_thing(driver.world(), *holder, *item, driver.pawn(), std::min(item->stack_count, wanted));
    if (moved == nullptr) {
      // The game warns.
      end_current_job(driver.world(), driver.context(), driver.pawn(), JobCondition::Incompletable);
      return;
    }
    if (index != TargetIndex::None) set_job_target(driver.job(), index, LocalTarget(moved));
  };
  return toil;
}

// JobDriver_TendPatient.CollectMedicineToils and CombatExtended.JobDriver_Stabilize's
// copy (combat_extended: the jump also skips medicine the doctor carries, the
// holder becomes target A, and CE's PickupMedicine takes one dose): with the
// medicine in the doctor's inventory, straight to goto_toil; in another
// pawn's, a walk to it, 25 ticks and the take; on the ground, ReserveMedicine,
// a walk, the pickup and the duplicate check, then goto_toil. The medicine,
// its holder, the expected holder (job.targetC's pawn, CE's targetA's) and the
// count to take are read when the toils are made, as the game's closures do.
void collect_medicine_toils(JobDriver& driver, const Pawn& patient, const Toil* goto_toil, bool combat_extended,
                            std::vector<std::unique_ptr<Toil>>& toils, Toil*& reserve) {
  Job& job = driver.job();
  Pawn& doctor = driver.pawn();
  Thing* const medicine_used = job.target_b.thing;
  Pawn* const holder = medicine_used != nullptr ? inventory_holder(*medicine_used) : nullptr;
  const TargetIndex holder_index = combat_extended ? TargetIndex::A : TargetIndex::C;
  const Thing* expected = job_target(job, holder_index).thing;
  const Pawn* const expected_holder = expected != nullptr ? as_pawn(*expected) : nullptr;
  const int count_to_take = health::medicine_count_to_fully_heal(patient);

  auto reserve_toil = reserve_medicine(driver, TargetIndex::B);
  reserve = reserve_toil.get();
  // The walk to the holder fails unless it is the pawn expected when the toils
  // were made (a pawn is never forbidden).
  auto to_holder = toils::goto_thing(driver, holder_index, PathEndMode::Touch);
  to_holder->add_fail_condition([expected_holder, holder] { return expected_holder != holder; });
  const Toil* to_holder_toil = to_holder.get();

  toils.push_back(toils::jump_if(driver, goto_toil, [&doctor, medicine_used, combat_extended] {
    const bool held = medicine_used != nullptr && in_inventory(doctor, medicine_used);
    return combat_extended ? held || doctor.carried == medicine_used : held;
  }));
  toils.push_back(check_item_carried_by_other_pawn(driver, medicine_used, holder_index, to_holder_toil));
  toils.push_back(std::move(reserve_toil));
  // GotoThing(B, ClosestTouch).FailOnDespawnedNullOrForbidden(B): the goto
  // fails on a despawned target itself.
  auto to_medicine = toils::goto_thing(driver, TargetIndex::B, PathEndMode::ClosestTouch);
  to_medicine->add_end_condition(fail_on_forbidden(driver, TargetIndex::B));
  toils.push_back(std::move(to_medicine));
  auto pickup = combat_extended ? ce_pickup_medicine(driver, TargetIndex::B)
                                : pickup_medicine(driver, TargetIndex::B, patient);
  pickup->add_end_condition(fail_on_destroyed_or_null(driver, TargetIndex::B));
  toils.push_back(std::move(pickup));
  toils.push_back(check_for_get_opportunity_duplicate(driver, reserve, TargetIndex::B));
  toils.push_back(toils::jump(driver, goto_toil));
  toils.push_back(std::move(to_holder));
  toils.push_back(toils::wait(driver, kTakeFromOtherInventoryTicks));
  toils.push_back(take_from_other_inventory(driver, medicine_used, holder, count_to_take, TargetIndex::B));
}

// The patient of a stabilize job (Patient: targetA's pawn) and its medicine
// (Medicine: targetB's thing of class Medicine), read from the current job.
Pawn* stabilize_patient(const JobDriver& driver) {
  Thing* thing = driver.job().target_a.thing;
  return thing != nullptr ? as_pawn(*thing) : nullptr;
}
Thing* stabilize_medicine_of(const JobDriver& driver) {
  Thing* thing = driver.job().target_b.thing;
  return thing != nullptr && is_a(*thing, "Medicine") ? thing : nullptr;
}

// CombatExtended.JobDriver_Stabilize.MakeMedicineFilth: the medicine's
// MedicineFilthExtension (a new one's defaults without it: no filth def),
// Rand.Chance(filthSpawnChance), the count (filthSpawnQuantity.RandomInRange)
// and GenAdj.AdjacentCells8WayRandomized's GenList.Shuffle of the eight
// cells, drawn on the doctor's ai stream; FilthMaker.TryMakeFilth on the
// first cells makes no filth in the sim (filth is out of scope).
void make_medicine_filth(World& world, Pawn& doctor, const Thing& medicine) {
  const MedicineFilthExtension* extension = medicine.def->mod_extension<MedicineFilthExtension>();
  if (extension == nullptr || extension->filth_def_name == nullptr) return;
  Rand& rand = pawn_rand(world, doctor);
  if (!rand.chance(extension->filth_spawn_chance)) return;
  static_cast<void>(extension->filth_spawn_quantity.random_in_range(rand));
  for (int n = 7; n >= 1; --n) static_cast<void>(rand.range_inclusive(0, n));
}

}  // namespace

std::string_view tend_refusal_name(TendRefusal refusal) {
  switch (refusal) {
    case TendRefusal::None: return "None";
    case TendRefusal::DoctorUnable: return "DoctorUnable";
    case TendRefusal::MentalState: return "MentalState";
    case TendRefusal::NoManipulation: return "NoManipulation";
    case TendRefusal::InvalidPatient: return "InvalidPatient";
    case TendRefusal::NothingToTend: return "NothingToTend";
    case TendRefusal::DoctorDisabled: return "DoctorDisabled";
    case TendRefusal::NoPath: return "NoPath";
    case TendRefusal::SelfTendDisabled: return "SelfTendDisabled";
    case TendRefusal::PatientAggro: return "PatientAggro";
  }
  throw std::logic_error("unknown tend refusal");
}

TendRefusal field_tend_refusal(World& world, const Pawn& doctor, const Pawn& patient) {
  TendRefusal refusal = TendRefusal::None;
  static_cast<void>(make_plan(world, doctor, patient, refusal));
  return refusal;
}

TendRefusal field_tend_doctor_refusal(World& world, const Pawn& doctor) {
  const TendRefusal refusal = doctor_refusal(world, doctor);
  if (refusal != TendRefusal::None) return refusal;
  return stats::work_type_disabled(doctor, TendDefs::of(world.pack()).doctor) ? TendRefusal::DoctorDisabled
                                                                              : TendRefusal::None;
}

int field_tend_treatment_ticks(World& world, const Pawn& doctor, FieldTendOrder order) {
  const float speed = world.stats->stat_value(doctor, TendDefs::of(world.pack()).medical_tend_speed, true);
  return static_cast<int>(1.0f / speed * (order == FieldTendOrder::Stabilize ? kBaseStabilizeDuration
                                                                             : kBaseTendDuration));
}

void set_self_tend(Pawn& pawn, bool on) { pawn.ai.self_tend = on; }

std::optional<FieldTendPlan> field_tend_plan(World& world, const Pawn& doctor, const Pawn& patient) {
  TendRefusal refusal = TendRefusal::None;
  return make_plan(world, doctor, patient, refusal);
}

TendRefusal order_field_tend(World& world, AiContext& ctx, Pawn& doctor, Pawn& patient) {
  TendRefusal refusal = TendRefusal::None;
  const std::optional<FieldTendPlan> plan = make_plan(world, doctor, patient, refusal);
  if (!plan.has_value()) return refusal;
  const TendDefs& defs = TendDefs::of(world.pack());
  const LocalTarget medicine = plan->medicine != nullptr ? LocalTarget(plan->medicine) : LocalTarget::invalid();
  Job job;
  if (plan->order == FieldTendOrder::Stabilize) {
    // Stabilization_Utility.AssignStabilizeJob. Only the Combat Extended pack,
    // which its ruleset needs, has the JobDef.
    if (defs.stabilize == nullptr) throw std::logic_error("the pack has no Stabilize JobDef");
    job = make_job(ctx, *defs.stabilize, LocalTarget(&patient), medicine);
  } else {
    // The option's action.
    job = make_job(ctx, defs.tend_patient, LocalTarget(&patient), medicine);
    job.drafted_tend = true;
  }
  job.count = 1;
  // Pawn_JobTracker.TryTakeOrderedJob: the physical reservations that could
  // refuse it are left out.
  try_take_ordered_job(world, ctx, doctor, std::move(job), JobTag::Misc);
  return TendRefusal::None;
}

Thing* find_best_medicine(World& world, const Pawn& healer, const Pawn& patient, bool only_use_inventory) {
  const FactionId side = healer.faction;
  const bool settings = has_player_settings(patient, side);
  const MedicalCareCategory care = settings ? medical_care(patient, side) : MedicalCareCategory::NoMeds;
  if (settings && care <= MedicalCareCategory::NoMeds) return nullptr;
  if (health::medicine_count_to_fully_heal(patient) <= 0) return nullptr;
  // The validator: not forbidden to the healer; the physical reservations
  // (CanReserve(m, 10, 1)) are left out.
  const auto allowed = [&](const Thing& thing) {
    return !thing_is_forbidden(world, thing, healer) &&
           ((!settings && only_use_inventory) || allows_medicine(world, care, *thing.def));
  };
  // GetBestMedInInventory: OrderByDescending by potency keeps the first of equals.
  Thing* in_inventory = nullptr;
  float inventory_potency = 0.0f;
  for (Thing* thing : healer.inventory) {
    if (!thing->def->is_medicine() || !allowed(*thing)) continue;
    const float potency = potency_of(world, *thing->def);
    if (in_inventory == nullptr || potency > inventory_potency) {
      in_inventory = thing;
      inventory_potency = potency;
    }
  }
  if (only_use_inventory) return in_inventory;
  // GenClosest.ClosestThing_Global_Reachable from the patient, by priority.
  const Map& map = world.map();
  const Cell center = patient.position_held();
  const TraverseParms parms = TraverseParms::for_pawn(world, healer);
  const float max_squared = kMedicineGlobalSearchDistance * kMedicineGlobalSearchDistance;
  float best_priority = std::numeric_limits<float>::lowest();
  float closest_squared = 2.1474836e9f;
  Thing* on_map = nullptr;
  const std::vector<Thing*> group = map.lister_things().things_in_group(ThingRequestGroup::Medicine);
  for (Thing* thing : group) {
    if (!thing->spawned) continue;
    const float squared = static_cast<float>((center - thing->position_held()).length_horizontal_squared());
    if (squared > max_squared) continue;
    if (!map.reachability().can_reach(center, LocalTarget(thing), PathEndMode::ClosestTouch, parms)) continue;
    if (!allowed(*thing)) continue;
    const float priority = potency_of(world, *thing->def);
    if (priority < best_priority || (mathf::approximately(priority, best_priority) && squared >= closest_squared)) {
      continue;
    }
    on_map = thing;
    closest_squared = squared;
    best_priority = priority;
  }
  if (in_inventory != nullptr && on_map != nullptr) {
    return potency_of(world, *in_inventory->def) >= potency_of(world, *on_map->def) ? in_inventory : on_map;
  }
  // The colony animals' packs (a colonist healer with neither): the sim makes
  // no animals.
  return in_inventory != nullptr ? in_inventory : on_map;
}

// ---- JobDriver_TendPatient -------------------------------------------------------

void JobDriver_TendPatient::notify_starting() {
  JobDriver::notify_starting();
  const Job& tend = job();
  uses_medicine_ = tend.target_b.thing != nullptr;
  const Pawn* deliveree = tend.target_a.thing != nullptr ? as_pawn(*tend.target_a.thing) : nullptr;
  if (deliveree == nullptr) throw std::logic_error(describe(pawn_) + "'s tend job needs a pawn in target A");
  // Deliveree.InBed() (InteractionCell): no pawn of a fight lies in a bed.
  path_end_mode_ = deliveree == &pawn_ ? PathEndMode::OnCell : PathEndMode::ClosestTouch;
}

void JobDriver_TendPatient::notify_damage_taken(const DamageInfo& dinfo) {
  // JobDriver.Notify_DamageTaken does nothing. The game's AI tending itself
  // thinks again when external violence hits it.
  if (dinfo.def != nullptr && health::external_violence_for(*dinfo.def, pawn_) &&
      player_side(world_, pawn_, job()) == kNoFaction && job().target_a.thing == &pawn_) {
    check_for_job_override(world_, ctx_, pawn_);
  }
}

std::vector<std::unique_ptr<Toil>> JobDriver_TendPatient::make_new_toils() {
  const TendDefs& defs = TendDefs::of(world_.pack());
  Pawn& deliveree = *as_pawn(*job().target_a.thing);
  // FailOnDespawnedNullOrForbidden(A).
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  add_end_condition(fail_on_forbidden(*this, TargetIndex::A));
  // The patient's medical care refuses the medicine, or the doctor tending
  // itself is not allowed to.
  add_fail_condition([this, &deliveree] {
    const FactionId side = player_side(world_, pawn_, job());
    if (side == kNoFaction) return false;
    const Thing* medicine = job().target_b.thing;
    if (medicine != nullptr && has_player_settings(deliveree, side) &&
        !allows_medicine(world_, medical_care(deliveree, side), *medicine->def)) {
      return true;
    }
    return &pawn_ == &deliveree && has_player_settings(pawn_, side) && !pawn_.ai.self_tend;
  });
  add_end_condition([this, &deliveree] {
    const FactionId side = player_side(world_, pawn_, job());
    if (side != kNoFaction && should_be_tended_now_by_player(deliveree, side)) return JobCondition::Ongoing;
    return (job().player_forced || side == kNoFaction) && health::has_hediffs_needing_tend(deliveree)
               ? JobCondition::Ongoing
               : JobCondition::Succeeded;
  });
  add_end_condition(fail_on_aggro_mental_state(*this, TargetIndex::A));

  std::vector<std::unique_ptr<Toil>> toils;
  Toil* reserve = nullptr;
  auto go = toils::goto_thing(*this, TargetIndex::A, path_end_mode_);
  const Toil* goto_toil = go.get();
  if (uses_medicine_) collect_medicine_toils(*this, deliveree, goto_toil, false, toils, reserve);
  toils.push_back(std::move(go));

  const int ticks = field_tend_treatment_ticks(world_, pawn_, FieldTendOrder::Tend);
  std::unique_ptr<Toil> wait;
  if (!job().drafted_tend || &pawn_ == &deliveree) {
    wait = toils::wait(*this, ticks);
  } else {
    wait = wait_with(*this, TargetIndex::A, ticks, true, path_end_mode_);
    // The patient's own wait ends with the doctor's.
    wait->add_finish_action([this, &deliveree, &defs] {
      if (&deliveree == &pawn_ || !deliveree.ai.cur_job.has_value()) return;
      const JobDef* def = deliveree.ai.cur_job->def;
      if (def == &defs.wait || def == &defs.wait_maintain_posture) {
        end_current_job(world_, ctx_, deliveree, JobCondition::InterruptForced);
      }
    });
  }
  // Toil.activeSkill: the tend exercises Medicine.
  wait->active_skill = [this] { return &world_.pack().get<SkillDef>("Medicine"); };
  // Out of touch of another patient (Deliveree.SpawnedParentOrMe: a patient
  // that is not spawned failed the job first).
  wait->add_fail_condition([this, &deliveree] {
    return &pawn_ != &deliveree && !pawn_can_reach_immediate(pawn_, LocalTarget(&deliveree), path_end_mode_);
  });
  const Toil* wait_toil = wait.get();
  toils.push_back(toils::jump_if(*this, wait_toil, [this] {
    return !uses_medicine_ || !in_inventory(pawn_, job().target_b.thing);
  }));
  auto pickup = pickup_medicine(*this, TargetIndex::B, deliveree);
  pickup->add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::B));
  toils.push_back(std::move(pickup));
  toils.push_back(std::move(wait));
  // Toils_Tend.FinalizeTend(patient). The medicine skill's experience
  // (SkillRecord.Learn) is deferred.
  toils.push_back(toils::do_action([this, &deliveree] {
    Thing* medicine = job().target_b.thing;
    health::do_tend(world_, &pawn_, deliveree, medicine);
    // Tending changes nothing that ends the doctor's job.
    if (!current()) return;
    if (medicine != nullptr && medicine->destroyed) set_job_target(job(), TargetIndex::B, LocalTarget::invalid());
    if (job().end_after_tended_once) end_current_job(world_, ctx_, pawn_, JobCondition::Succeeded);
  }));
  if (uses_medicine_) {
    // FindMoreMedicineToil: a used-up stack gives way to the best medicine
    // left, fetched through ReserveMedicine (whose despawned check ends the
    // job for medicine in the doctor's own inventory).
    toils.push_back(toils::do_action([this, &deliveree, reserve] {
      const Thing* medicine = job().target_b.thing;
      if (medicine != nullptr && !medicine->destroyed) return;
      if (Thing* found = find_best_medicine(world_, pawn_, deliveree, false)) {
        set_job_target(job(), TargetIndex::B, LocalTarget(found));
        jump_to_toil(reserve);
      }
    }));
  }
  toils.push_back(toils::jump(*this, goto_toil));
  return toils;
}

// ---- CombatExtended.JobDriver_Stabilize ------------------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_Stabilize::make_new_toils() {
  add_fail_condition([this] { return stabilize_patient(*this) == nullptr || stabilize_medicine_of(*this) == nullptr; });
  // FailOnDespawnedNullOrForbidden(A) and FailOnDestroyedNullOrForbidden(B).
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  add_end_condition(fail_on_forbidden(*this, TargetIndex::A));
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::B));
  add_end_condition(fail_on_forbidden(*this, TargetIndex::B));
  add_end_condition(fail_on_aggro_mental_state(*this, TargetIndex::A));
  add_end_condition([this] {
    const Pawn& patient = *stabilize_patient(*this);
    const bool any = std::ranges::any_of(patient.health.hediffs, [&](const HediffRecord& hediff) {
      return health::tendable_now(patient, hediff) && health::can_be_stabilized(patient, hediff);
    });
    return any ? JobCondition::Ongoing : JobCondition::Incompletable;
  });
  add_finish_action([this](JobCondition) {
    if (!did_stabilize_) return;
    // MakeMedicineFilth reads the medicine's def: without medicine the
    // game's NullReferenceException, which JobDriver.Cleanup logs, ends the
    // action before any dose is used.
    Thing* medicine = stabilize_medicine_of(*this);
    if (medicine == nullptr) return;
    make_medicine_filth(world_, pawn_, *medicine);
    if (medicine->stack_count > 1) {
      --medicine->stack_count;
    } else if (!medicine->destroyed) {
      destroy(world_, *medicine);
    }
  });

  Pawn* const patient_pawn = stabilize_patient(*this);
  // CollectMedicineToils reads the patient's hediffs as the toils are made.
  if (patient_pawn == nullptr) throw std::logic_error(describe(pawn_) + "'s stabilize job needs a pawn in target A");
  Pawn& patient = *patient_pawn;
  std::vector<std::unique_ptr<Toil>> toils;
  Toil* reserve = nullptr;
  auto go = toils::goto_thing(*this, TargetIndex::A, PathEndMode::InteractionCell);
  const Toil* goto_toil = go.get();
  collect_medicine_toils(*this, patient, goto_toil, true, toils, reserve);
  toils.push_back(std::move(go));
  toils.push_back(ce_pickup_medicine(*this, TargetIndex::B));
  toils.push_back(toils::goto_thing(*this, TargetIndex::A, PathEndMode::InteractionCell));
  const int duration = field_tend_treatment_ticks(world_, pawn_, FieldTendOrder::Stabilize);
  auto wait = wait_with(*this, TargetIndex::A, duration, true, PathEndMode::Touch);
  const Toil* wait_toil = wait.get();
  toils.push_back(std::move(wait));
  // The stabilizing: of the patient's tendable hediffs by BleedRate
  // descending (a stable OrderByDescending), the first that can be
  // stabilized. The medicine skill's experience is deferred.
  toils.push_back(toils::do_action([this] {
    Pawn& target = *stabilize_patient(*this);
    int chosen = -1;
    float chosen_rate = 0.0f;
    for (const HediffRecord& hediff : target.health.hediffs) {
      if (!health::tendable_now(target, hediff) || !health::can_be_stabilized(target, hediff)) continue;
      const float rate = health::bleed_rate(target, hediff);
      if (chosen < 0 || rate > chosen_rate) {
        chosen = hediff.load_id;
        chosen_rate = rate;
      }
    }
    if (chosen < 0) return;
    health::stabilize(world_, pawn_, target, chosen, *stabilize_medicine_of(*this));
    did_stabilize_ = true;
  }));
  toils.push_back(toils::jump(*this, wait_toil));
  return toils;
}

}  // namespace rwsim
