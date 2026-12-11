#pragma once

// The NullReferenceException the game's own code raises in a fight, where the
// sim models it: a read of a queued null Job (ai's QueuedJob::null_job, which
// Combat Extended's CompAmmoUser.TryPickupAmmo queues for a gun without a
// magazine), Pawn_EquipmentTracker.AddEquipment of the null that
// ThingOwner.Take returns for a thing it no longer holds (CE's
// CompInventory.TrySwitchToWeapon, whose StopAll re-equipped the weapon
// through JobDriver_AttackOpportunistic's finish action), CE's
// SuppressionUtility.TryRequestHelp for a pawn in a jump's flyer, whose Map
// is null, CE's ProjectileCE.CheckIntercept for a projectile without a
// damage def (the turret pack's grenade) at a shield with hit points
// (damageDef.GetModExtension), Verb_MeleeAttackCE.TryCastShot at a cell
// (facing the null target thing), which JobDriver_AttackOpportunistic's cell
// attack reaches with a melee verb, CE's GenExplosionCE.DoExplosion off the
// map, where GenSpawn.Spawn returns null (ProjectileCE.CheckIntercept puts a
// projectile leaving a shield's circle on the crossing nearest its origin,
// which can lie behind its launch), and the reads of a current job Job.Clear
// emptied (world/pawn.hpp cur_job_cleared: CE's IsHunkering clears a
// HunkerDown job), among them EndCurrentJob, Notify_DamageTaken,
// Job.GetCachedDriver through TraverseParms.For of the pawn, CE_Utility.IsCrouching
// and CompTacticalManager's interval tick; the null toil CE's JobDriver_Reload
// yields for a gun its pawn no longer holds, and StartJob's next read of the
// job tracker of a pawn its cancelled busy stance got killed. The game's
// catches the sim models: ai's ThinkNode_Priority, which goes on with its
// next sub node once it has logged the exception; JobDriver's SetupToils,
// DriverTick, DriverTickInterval, CheckCurrentToilEndOrFail and toil init
// actions, and Pawn_JobTracker's DetermineNextJob and
// DetermineNextConstantThinkTreeJob, which start
// JobUtility.TryStartErrorRecoverJob (whose EndCurrentJob raises it again for
// a cleared job); a toil's or a global finish action, which is passed over;
// game's Simulation::tick, as TickList.Tick's, which ends what is left of the
// thing's DoTick; and the Env's application of a policy's or bot's command,
// as the game's UI logs one out of a player's command and goes on
// (env/env.hpp CommandError). Raised outside them it propagates as the sim's
// other exceptions do.

#include <stdexcept>
#include <string>

namespace rwsim {

class GameNullReference : public std::runtime_error {
 public:
  explicit GameNullReference(const std::string& where) : std::runtime_error("NullReferenceException in " + where) {}
};

}  // namespace rwsim
