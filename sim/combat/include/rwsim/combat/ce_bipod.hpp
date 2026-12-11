#pragma once

// Combat Extended's bipods (CE 1.6.7.4.0) under its ruleset, with
// Settings.bipodMechanics and autosetup on by default:
// CombatExtended.BipodComp on a gun (state Thing::bipod, BipodState). The
// comp keeps the gun's primary verb properties as a clone it changes
// (AssignVerbProps): not set up (SetUpInvert), the recoil times recoilMultoff
// and the warmup times warmupPenalty; set up (SetUpEnd, on top of that), the
// range plus additionalrange, the recoil times recoilMulton and the warmup
// times warmupMult. Its stat parts (Bipod_Recoil_StatPart on Recoil and
// Bipod_Sway_StatPart on SwayFactor, stats') multiply by recoilMulton and
// swayMult while set up, recoilMultoff and swayPenalty otherwise.
//
// The set up happens only for a drafted pawn: Verb_ShootCE.VerbTickCE runs
// BipodComp.SetUpStart every tick, which on every fifth call starts
// JobDef_SetUpBipod (ai's JobDriver_SetUpBipod: a wait, then SetUpEnd) when
// the pawn is on a job whose def carries JobDefBipodCancelExtension (the Wait
// jobs), is not moving and should set up (ShouldSetUp: a comp that found its
// CompFireModes, which a spawn or a save's load gives it, sets up in its
// category's aim mode or any but Snapshot; otherwise only after the deploy
// gizmo), and undoes the set up (SetUpInvert) while the pawn moves.

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
struct CompProperties_BipodComp;
}

namespace rwsim::combat::ce {

// The weapon's CompProperties_BipodComp, null without a BipodComp.
const CompProperties_BipodComp* bipod_props(const Thing& weapon);

// BipodComp.ShouldSetUp for the gun held by the pawn.
bool should_set_up(const Thing& weapon, const Pawn& holder);
// BipodComp.SetUpStart(CasterPawn), which Verb_ShootCE.VerbTickCE runs for a
// gun with a BipodComp every tick (caster null for a turret's gun).
void set_up_start(World& world, Thing& weapon, Pawn* caster);
// BipodComp.SetUpEnd: the set up's verb properties (on top of the current
// ones), IsSetUpRn. The set-up sound is sound.
void set_up_end(Thing& weapon);
// BipodComp.SetUpInvert: the def's properties with the not-set-up penalties,
// not set up.
void set_up_invert(Thing& weapon);
// BipodComp.PostSpawnSetup (the gun spawning): the comp finds its
// CompFireModes, then SetUpInvert.
void bipod_post_spawn_setup(Thing& weapon);
// BipodComp.PostExposeData at PostLoadInit (a gun loaded from a save): the
// comp finds its CompFireModes and, with them, a gun saved set up takes its
// set-up and folded properties together (SetupFromLoad), any other the folded
// ones (SetUpInvert). The scenario runs it for a colony's guns at the start of
// a fight (scenario/loadout.hpp load_colony_gear).
void bipod_post_load_init(Thing& weapon);
// BipodComp.Notify_Unequipped: not set up, the def's properties
// (ResetVerbProps).
void bipod_notify_unequipped(Thing& weapon);
// JobDriver_SetUpBipod's wait: ticksToSetUp over half the pawn's
// ShootingAccuracyPawn (a quarter when that is 0), truncated, clamped to
// [1, ticksToSetUp * 3].
int set_up_ticks(const World& world, const Pawn& pawn, const Thing& weapon);
// BipodComp.DeployUpBipod and CloseBipod, the drafted pawn's gizmo: deploy
// makes a comp without its CompFireModes set up at the next chance; close
// undoes the set up (SetUpInvert).
void deploy_bipod(Thing& weapon);
void close_bipod(Thing& weapon);

}  // namespace rwsim::combat::ce
