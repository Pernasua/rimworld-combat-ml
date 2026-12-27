#pragma once

// RimWorld.Building_TurretGun with its base Building_Turret, for a building
// whose TurretState world's make_thing made (Building::turret, with the gun):
// the gates of its Tick (Active, CompMannable.MannedNow, the CompStunnable
// stun), the target search on the 15-tick hash interval
// (TryStartShootSomething, TryFindNewTarget over
// AttackTargetFinder.BestShootTargetFromCurrentPosition with the turret as
// the searcher), the burst warmup (turretBurstWarmupTime), the burst through
// the gun's primary verb (the Verb cast lifecycle of combat.hpp with the
// turret as Verb.caster) and the burst cooldown (BurstComplete,
// turretBurstCooldownTime). game ticks a turret through tick_thing
// (combat.hpp).

#include <optional>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat {

// CompTurretGun.AttackVerb, absent when the turret's linked parts have been destroyed.
std::optional<VerbRef> mounted_gun(const World& world, const Pawn& pawn);

// Building_TurretGun.TryStartShootSomethingIntervalTicks.
inline constexpr int kTryStartShootSomethingIntervalTicks = 15;

// BuildingProperties.IsMortar: a turret whose gun's primary verb fires a
// projectile that flies overhead, or whose gun takes shells
// (CompChangeableProjectile). The game also asks the gun's storage filter for
// high explosive shells, which the pack does not bind; the one vanilla gun
// with the comp, the mortar's, stores them.
bool is_mortar(const ThingDef& def);

// Load one shell into an empty Vanilla mortar. CE uses the gun's CompAmmoUser.
bool mortar_accepts_shell(const Building& mortar, const ThingDef& shell);
bool load_mortar_shell(Building& mortar, const ThingDef& shell);
// A fire order on the local map. An invalid target clears the order.
bool turret_loads_shells(const Building& turret);
bool turret_projectile_overhead(const World& world, const Building& turret);
bool turret_can_target(const World& world, const Building& turret, LocalTarget target);
bool order_turret_attack(World& world, Building& turret, LocalTarget target);
bool order_mortar_attack(World& world, Building& mortar, LocalTarget target);

// Throws std::logic_error for a turret whose rules the sim does not model: a
// CompMechPowerCell (the Anomaly tactical turret's cell, which drains) and a
// CompWakeUpDormant (the mechanoid cluster turrets, woken by damage and
// signals).
void require_supported_turret(const Building& turret);

// Building_TurretGun.Active: powered (CompPowerTrader.PowerOn), awake
// (CompCanBeDormant), initiated (CompInitiatable) and not waiting for an
// activation: a CompInteractable turret (the foam turret and the rocketswarm
// launcher) is active only between TryActivateBurst and its burst, and the
// colonist interaction that calls it is not modelled, so such a turret is
// never active. No turret is hacked (CompHackable) and no tactical turret's
// cell runs out (require_supported_turret).
bool turret_active(const World& world, const Building& turret);
// Building_Turret.IsStunned: the CompStunnable's StunHandler is stunned;
// false without the comp.
bool turret_stunned(const Building& turret);
// Building_TurretGun.AttackVerb: the gun's VerbTracker.PrimaryVerb, the first
// of its verbs whose properties are primary. Throws std::logic_error for a
// gun without one.
VerbRef turret_attack_verb(const World& world, const Building& turret);
// AttackVerb.EffectiveRange (the range times the gun's
// RangedWeapon_RangeMultiplier) and AttackVerb.verbProps.EffectiveMinRange
// with adjacent shots allowed (minRange: VerbUtility.AllowAdjacentShot holds
// for any target of a caster that is not a pawn).
float turret_effective_range(const World& world, const Building& turret);
float turret_effective_min_range(const World& world, const Building& turret);
// Building_TurretGun.BurstCooldownTime in seconds: turretBurstCooldownTime
// when it is set (0 or more), else the attack verb's defaultCooldownTime.
float turret_burst_cooldown_time(const World& world, const Building& turret);

// Building_TurretGun.Tick for a spawned turret, after its bases
// (ThingWithComps.Tick: comps_tick, which burns a CompExplosive wick and
// ticks the CompStunnable stunner; Building_Turret.Tick, whose forced target
// is the player's and not modelled). Active, manned when it has a
// CompMannable, not stunned and spawned: the gun's verbs tick
// (VerbTracker.VerbsTick, which fires the burst's later shots); while the
// attack verb bursts nothing else happens; otherwise a warmup counts down to
// BeginBurst (AttackVerb.TryStartCastOn of the current target, then
// Building_Turret.OnAttackedTarget), or the burst cooldown counts down and,
// at 0 on a tick where Thing.IsHashIntervalTick(15) holds,
// TryStartShootSomething looks for a target. Otherwise the current target
// and the warmup are dropped (ResetCurrentTarget), the cooldown and a
// bursting verb stay as they are. TurretTop.TurretTopTick turns the drawn gun
// and is left out. Throws std::logic_error for an unsupported turret
// (require_supported_turret).
void turret_tick(World& world, Building& turret);

}  // namespace rwsim::combat
