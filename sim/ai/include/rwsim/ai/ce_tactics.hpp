#pragma once

// Combat Extended's tactical AI (CE 1.6.7.4.0) under its ruleset:
// CombatExtended.CompTacticalManager, which every pawn whose def has
// CompProperties_TacticalManager carries (CE's patch gives every BasePawn
// one), and the CombatExtended.AI.ICompTactics it runs in CE's order (by
// Priority descending): CompOpportunisticSwitch, CompTend, CompReload,
// CompGasMask, CompUrgentWeaponPickup and CompFireSelection. Their state is
// AiState::ce_tactics (ai_state.hpp).
//
// - TryStartCastChecks, which Harmony_Verb_TryStartCastOn runs in
//   Verb.TryStartCastOn before the warmup for a pawn's Verb_ShootCE (the
//   listener's ce_try_start_cast_checks): unless the pawn has no
//   CompSuppressable, is in a mental state or hunkers, each comp's
//   StartCastChecks in order (a pawn on a tactical job,
//   JobDriver_AttackOpportunistic, skips them). CompOpportunisticSwitch may
//   start a flare or grenade job (OpportunisticAttack) instead of the cast,
//   CompReload starts the reload of an empty magazine (or switches weapons
//   out of rounds) instead; once every comp passes, CompFireSelection sets
//   the weapon's modes for the cast (CompFireSelection.OptimizeModes,
//   combat/ce_fire_modes.hpp) and CompOpportunisticSwitch records a flare or
//   an area weapon used.
// - CompTickRare (Pawn.TickRare's comps, every 250 hash ticks):
//   CompTend's tactical job (a bleeding pawn under fire runs for cover, else
//   tends itself), then on every other call CompGasMask's mask check.
// - Notify_BulletImpactNearby (BulletCE.NotifyImpact): CompUrgentWeaponPickup
//   looks for a weapon for a pawn without one.
// - CompGasMask.Notify_ShouldEquipGasMask, which CE's smoke and its transpiler
//   of GasUtility.PawnGasEffectsTickInterval (tox gas) send a humanlike.
//
// CE runs CompFireSelection, CompOpportunisticSwitch, CompTend, CompGasMask
// and CompUrgentWeaponPickup only for pawns that are not the player's; a
// pawn a controller drives (ThinkTreeInsert::drives_pawns: the env's policy
// and bots) is left to its controller the same way, as CE leaves the
// player's pawns to the player: its controller chooses its modes, its moves
// and its weapons. CompReload runs for every pawn (docs/ARCHITECTURE.md,
// Combat Extended tactical AI (ai)).
//
// Randomness: CompOpportunisticSwitch's Rand.Chance(0.1) and
// CompInventory.TryFindRandomAOEWeapon's InRandomOrder draw on the pawn's ai
// stream (pawn_rand), in the order the game draws them.

#include <optional>

#include "rwsim/ai/ai_state.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct Thing;

// CompTacticalManager.TryStartCastChecks (the listener's
// ce_try_start_cast_checks): whether the cast may start.
bool ai_on_ce_try_start_cast_checks(World& world, AiContext& ctx, Pawn& pawn, VerbRef verb, LocalTarget cast_target,
                                    LocalTarget destination);
// CompTacticalManager.Notify_BulletImpactNearby (the listener's
// ce_bullet_impact_nearby): each comp's Notify_BulletImpactNearBy while the
// manager is active.
void ai_on_ce_bullet_impact_nearby(World& world, AiContext& ctx, Pawn& pawn);
// CompTacticalManager.CompTickRare, from Pawn.TickRare's comps (game, every
// 250 hash ticks after the comps' CompTick): while active (the pawn is not
// crawling; mutants are not modelled), TryGiveTacticalJobs, then on every
// other call the comps' TickRarer.
void ce_tactical_manager_tick_rare(World& world, AiContext& ctx, Pawn& pawn);
// CompGasMask.Notify_ShouldEquipGasMask through
// CompTacticalManager.GetTacticalComp (the listener's
// ce_notify_should_equip_gas_mask), nothing for a pawn without the manager: a
// pawn of the game's AI not downed puts on a gas mask from its inventory, and
// while it wears one the mask stays on until 800 ticks (3500 with
// long_offset) after the last notification.
void ai_on_ce_notify_should_equip_gas_mask(World& world, AiContext& ctx, Pawn& pawn, bool long_offset);
// SuppressionUtility.TryRequestHelp's job (the listener's
// ce_start_opportunistic_attack_job): OpportunisticAttack with the weapon at
// the target, maxNumStaticAttacks 1, StartJob(InterruptForced).
void ai_on_ce_start_opportunistic_attack_job(World& world, AiContext& ctx, Pawn& helper, Thing& weapon,
                                             LocalTarget target);
// BipodComp.SetUpStart's job (the listener's ce_start_set_up_bipod_job):
// Pawn_JobTracker.StopAll, then StartJob of a JobDef_SetUpBipod job on the
// weapon (made with new Job(): load id 0), InterruptForced.
void ai_on_ce_start_set_up_bipod_job(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon);
// CompAmmoUser.TryPickupAmmo's jobs (the listener's ce_pickup_ammo_jobs):
// with fetch, StartJob of a TakeInventory job of count of the rounds
// (InterruptForced, not resuming); then the gun's reload job
// (TryMakeReloadJob: ReloadWeapon on the holder and the gun) first in the
// queue; a drafted holder's current job then ends InterruptForced. A gun
// without a magazine makes no reload job and the game queues the null, which
// its think tree then fails on at each think (ThinkNode_QueuedJob's
// NullReferenceException, logged): the sim throws there instead.
void ai_on_ce_pickup_ammo_jobs(World& world, AiContext& ctx, Pawn& holder, Thing* fetch, int count, Thing& weapon);

}  // namespace rwsim
