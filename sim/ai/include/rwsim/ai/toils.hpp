#pragma once

// The toils the ported drivers use: Verse.AI.Toils_Combat, Toils_Goto,
// Toils_General, Toils_Jump, Toils_Reserve, RimWorld.Toils_Misc and the
// inventory-drug toils of RimWorld.Toils_Ingest. Each factory builds a toil
// for one driver; the toil's actions run against that driver's job.
// Toils_Reserve.Reserve and the ingestible source reservations need the
// physical reservation manager, which the sim leaves out (a combat pawn
// ingests only its own dose, which no other pawn claims, and a chew spot is
// reserved only as a destination).

#include <functional>
#include <memory>

#include "rwsim/ai/job_driver.hpp"

namespace rwsim::toils {

// Toils_Goto.GotoThing(ind, peMode) with FailOnDespawnedOrNull.
std::unique_ptr<Toil> goto_thing(JobDriver& driver, TargetIndex index, PathEndMode mode);
// Toils_Goto.GotoCell(ind, peMode): ready at once on the target cell.
std::unique_ptr<Toil> goto_cell(JobDriver& driver, TargetIndex index, PathEndMode mode);
// Toils_Goto.GotoCell(cell, peMode): ready at once on the cell, else a path
// to it.
std::unique_ptr<Toil> goto_cell(JobDriver& driver, Cell cell, PathEndMode mode);

// Toils_General.StopDead, Wait(ticks) without facing, Do, DoAtomic and Label.
std::unique_ptr<Toil> stop_dead(JobDriver& driver);
std::unique_ptr<Toil> wait(JobDriver& driver, int ticks);
std::unique_ptr<Toil> do_action(std::function<void()> action);
std::unique_ptr<Toil> do_atomic(std::function<void()> action);
std::unique_ptr<Toil> label();

// Toils_Jump.
std::unique_ptr<Toil> jump(JobDriver& driver, const Toil* target);
std::unique_ptr<Toil> jump_if(JobDriver& driver, const Toil* target, std::function<bool()> condition);
std::unique_ptr<Toil> jump_if_target_despawned_or_null(JobDriver& driver, TargetIndex index, const Toil* target);
std::unique_ptr<Toil> jump_if_target_invalid(JobDriver& driver, TargetIndex index, const Toil* target);
std::unique_ptr<Toil> jump_if_target_not_hittable(JobDriver& driver, TargetIndex index, const Toil* target);
std::unique_ptr<Toil> jump_if_target_downed(JobDriver& driver, TargetIndex index, const Toil* target);
std::unique_ptr<Toil> jump_if_cannot_touch(JobDriver& driver, TargetIndex index, PathEndMode mode, const Toil* target);

// Toils_Reserve.ReserveDestination and ReleaseDestination. The sim's
// PawnDestinationReservationManager keeps one claim per pawn, not one per job.
std::unique_ptr<Toil> reserve_destination(JobDriver& driver, TargetIndex index);
std::unique_ptr<Toil> release_destination(JobDriver& driver);

// Toils_Combat.GotoCastPosition with closeIfDowned false and maxRangeFactor
// 1 (the other values are hunting's and executions'): a cast position for
// the job's verb within max(range, 1.42) of the target, preferring the cell
// of castPositionInd; the job ends Incompletable without one.
std::unique_ptr<Toil> goto_cast_position(JobDriver& driver, TargetIndex target,
                                         TargetIndex cast_position = TargetIndex::None);
// Toils_Ingest.CarryIngestibleToChewSpot: walk to TryFindChairOrSpot's cell.
std::unique_ptr<Toil> carry_ingestible_to_chew_spot(JobDriver& driver, TargetIndex ingestible);
// Toils_Combat.GetActiveSkillForToil: Melee for the verb of a melee weapon
// (the current job's verbToUse and its Verb.EquipmentSource), Shooting for
// a ranged weapon's, null for any other verb.
const SkillDef* active_skill_for_toil(const JobDriver& driver);
// Toils_Combat.TrySetJobToUseAttackVerb, CastVerb and FollowAndMeleeAttack.
std::unique_ptr<Toil> try_set_job_to_use_attack_verb(JobDriver& driver, TargetIndex index);
std::unique_ptr<Toil> cast_verb(JobDriver& driver, TargetIndex target, TargetIndex destination = TargetIndex::None,
                                bool can_hit_non_target_pawns = true);
std::unique_ptr<Toil> follow_and_melee_attack(JobDriver& driver, TargetIndex target, TargetIndex stand_position,
                                              std::function<void()> hit_action);

// Toils_Haul.StartCarryThing(ind) with its defaults: a thing that is not
// spawned or has no stack ends the job Incompletable, a job count of 0 or less
// becomes 1, then the pawn carries min(count, AvailableStackSpace, the stack)
// of it (pawn_util's try_start_carry, which ends the job Incompletable when
// it takes nothing) and the target becomes the carried thing. The haul record
// is out of scope.
std::unique_ptr<Toil> start_carry_thing(JobDriver& driver, TargetIndex index);

// Toils_Misc.ThrowColonistAttackingMote: an Instant toil whose only action is
// a mote, kept so the drivers' toil indices match the game's.
std::unique_ptr<Toil> throw_colonist_attacking_mote();
// Toils_Misc.TakeItemFromInventoryToCarrier.
std::unique_ptr<Toil> take_item_from_inventory_to_carrier(JobDriver& driver, TargetIndex index);

// Toils_Ingest.FindAdjacentEatSurface, ChewIngestible and FinalizeIngest for a
// combat drug (health's ingest_combat_drug applies the dose).
std::unique_ptr<Toil> find_adjacent_eat_surface(JobDriver& driver, TargetIndex surface, TargetIndex food);
std::unique_ptr<Toil> chew_ingestible(JobDriver& driver, float duration_multiplier, TargetIndex ingestible,
                                      TargetIndex eat_surface);
std::unique_ptr<Toil> finalize_ingest(JobDriver& driver, TargetIndex ingestible);

}  // namespace rwsim::toils
