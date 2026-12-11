#pragma once

// Combat Extended's ammunition jobs under its ruleset (CE 1.6.7.4.0): the job
// starts its comps make (combat/ce_ammo.hpp reaches them through the
// WorldListener's CE job hooks) and the two reload givers of its think tree
// patches, CombatExtended.JobGiver_CheckReload (before every JobGiver_Orders
// and in MainColonistBehaviorCore's priority sorter) and
// JobGiver_DefenderReloadTurret (first in the Defend duty). The drivers are
// in job_drivers.hpp.

#include <optional>

#include "rwsim/ai/ai_state.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Building;
struct Pawn;
struct Thing;

// Whether a turret crew can replenish the installed magazine.
bool ce_can_reload_turret(World& world, Pawn& pawn, Building& turret);

// CompAmmoUser.TryStartReload's job (ce_start_reload_job): ReloadWeapon on
// the pawn and the gun, playerForced, StartJob(InterruptForced, resuming the
// current job afterwards unless it is a reload, cancelling busy stances).
void ai_on_ce_start_reload_job(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon);
// CompAmmoUser.DoOutOfAmmoAction's and CompInventory.SwitchToNextViableWeapon's
// job (ce_start_equip_from_inventory_job): EquipFromInventory on the carried
// weapon, StartJob(InterruptForced, resumeCurJobAfterwards).
void ai_on_ce_start_equip_from_inventory_job(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon);
// CompInventory.SwitchToNextViableWeapon putting the primary away
// (ce_suspend_current_job): Pawn_JobTracker.SuspendCurrentJob(InterruptForced).
void ai_on_ce_suspend_current_job(World& world, AiContext& ctx, Pawn& pawn);

// The wait of CombatExtended.JobDriver_Reload's reload toil for the pawn and
// the gun: the gun's reload time (CompProperties_AmmoUser.reloadTime, or its
// ReloadTime stat when its primary verb uses equipment stat values) in ticks,
// times its CE_RangedWeapon_ReloadFactor over the pawn's ReloadSpeed, rounded
// up; a gun that reloads one round at a time waits it once a round.
int ce_reload_wait_ticks(const World& world, const Pawn& pawn, const Thing& gun);

// Combat Extended's Harmony_JobGiver_ConfigurableHostilityResponse, a postfix
// of TryGetAttackNearbyEnemyJob under its ruleset: an AttackStatic job of a
// pawn whose primary gun's CompAmmoUser cannot fire now becomes a
// ReloadWeapon job on the pawn and the gun when it carries rounds of the gun's
// set and is not on a tactical job (CE's IJobDriver_Tactical), else an
// AttackMelee job on the same target.
void ce_attack_nearby_enemy_job_postfix(World& world, AiContext& ctx, Pawn& pawn, std::optional<Job>& job);

}  // namespace rwsim
