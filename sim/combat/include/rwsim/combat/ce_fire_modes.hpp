#pragma once

// Combat Extended's fire and aim modes as choices (CE 1.6.7.4.0) under its
// ruleset: CombatExtended.CompFireModes on a weapon (the modes its def offers,
// cycling, setting and ResetModes over the weapon's FireModesState,
// world/fire_modes.hpp), the setters of CombatExtended.AI.AI_Utility that
// every change of a mode goes through (CE's fire selection, the bipod's
// automatic set up and a controller's choice), and the legality of attacking
// a target now in each of the four ways a controller chooses between: an
// aimed shot, a snapshot, suppressive fire, or melee.

#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/target.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat::ce {

// CompFireModes.AvailableFireModes and AvailableAimModes of the weapon
// (InitAvailableFireModes over its def). Throws std::logic_error for a thing
// without CompFireModes.
std::vector<FireMode> available_fire_modes(const Thing& weapon);
std::vector<AimMode> available_aim_modes(const Thing& weapon);

// CompFireModes.ToggleFireMode and ToggleAimMode: the next available mode
// after the current one (the first when the current one is not offered),
// wrapping around. The lessons they teach are tutorials.
void toggle_fire_mode(Thing& weapon);
void toggle_aim_mode(Thing& weapon);
// CompFireModes.ChangeTargetMode: torso, head, legs, automatic, in a cycle.
void change_target_mode(Thing& weapon);
// CompFireModes.ResetModes: the first available fire mode (kept when none is
// offered) and the def's aiAimMode whether or not it is offered.
void reset_modes(Thing& weapon);

// CombatExtended.AI.AI_Utility.TrySetFireMode and TrySetAimMode, the one way
// a mode changes in a fight: nothing when the mode is current or the weapon
// offers one mode only; otherwise the first offered mode from the asked one
// on, in enum order wrapping around. Throws std::logic_error for a thing
// without CompFireModes.
void try_set_fire_mode(Thing& weapon, FireMode mode);
void try_set_aim_mode(Thing& weapon, AimMode mode);

// CombatExtended.AI.AI_Utility.EdgingCloser: the other pawn moves
// (Pawn_PathFollower.moving) to a destination nearer the pawn than it stands,
// or the pawn moves to one nearer the other.
bool edging_closer(const Pawn& pawn, const Pawn& other);
// AI_Utility.VisibilityGoodAt: true by day (LightingTracker.IsNight is
// false), within 15 cells, at a combat glow of 0.5 or more for the shooter
// (LightingTracker.CombatGlowAtFor), with a night vision efficiency above
// 0.6, or on a roofed target cell. The caller reads the efficiency (CE's
// comps cache it), before the call as C# evaluates its arguments.
bool visibility_good_at(const World& world, const Pawn& shooter, Cell target, float night_vision_efficiency);

// CombatExtended.AI.CompFireSelection.OptimizeModes for a verb of the pawn
// whose weapon has CompFireModes, cast at the target: through the setters,
// an illumination device or an area weapon fires snapshots on automatic; a
// Verb_ShootCE whose defaultProjectile has ProjectilePropertiesCE aims on
// automatic without CompAmmoUser, and otherwise picks by range and target: a
// shotgun within 20 cells, a pawn the shooter and it close on each other
// (suppressive fire within 15, snapshots within 30), a target past half the
// range the shooter cannot see well (aimed bursts), the recoil times (0.6 +
// distance over range) at most 0.6 (snapshots below 0.4 of the range, aimed
// automatic beyond) or above 3.5 at 0.6 of the range or more (aimed bursts);
// a turret (aimed bursts past 40 cells, else snapshots), a shooter short of
// rounds at range (aimed single shots past 50 cells under a magazine,
// aimed bursts past 35 under one and a half), else aimed automatic.
// night_vision_efficiency is called only where the choice reads it.
void optimize_modes(World& world, Pawn& pawn, VerbRef verb, LocalTarget cast_target,
                    const std::function<float()>& night_vision_efficiency);

// The four ways a controller attacks a target under Combat Extended: the
// primary gun's aim modes (CombatExtended.AimMode AimedShot, Snapshot and
// SuppressFire, the mode its CompFireModes holds when the cast starts) and
// melee (Pawn_MeleeVerbs' blows).
enum class AttackMode : std::uint8_t { AimedShot, Snapshot, SuppressFire, Melee };
std::string_view attack_mode_name(AttackMode mode);
// The aim mode of a ranged attack mode; throws std::invalid_argument for
// Melee.
AimMode aim_mode_of(AttackMode mode);

// Why an attack mode is refused for a pawn and target now; None when legal.
enum class AttackModeRefusal : std::uint8_t {
  None,
  // The pawn is not spawned, is downed or dead.
  CannotAct,
  // WorkTags.Violent is disabled (Pawn.TryStartAttack).
  IncapableOfViolence,
  // CompSuppressable.IsHunkering: the HunkerDown job holds the pawn, and no
  // toil of it attacks.
  Hunkering,
  // An invalid target, the pawn itself, or a thing that is not spawned.
  InvalidTarget,
  // No primary weapon whose primary verb is a Combat Extended launch verb.
  NoRangedVerb,
  // The weapon does not offer the aim mode: a weapon without CompFireModes
  // only fires plain snapshots (Verb_ShootCE.ShouldAim is false without the
  // comp), and one with noSnapshot only aims.
  ModeNotOffered,
  // Verb.Available refuses the verb.
  VerbUnavailable,
  // CompAmmoUser.CanBeFiredNow fails: an empty magazine (CompReload starts
  // the reload instead of the cast), or no rounds for a gun without one.
  CannotFireNow,
  // A cell target for a verb whose targeting parameters take no location.
  CannotTargetLocation,
  // Verb.CanHitTargetFrom the pawn's cell fails.
  CannotHit,
  // Melee needs a thing that is a target of a kind that melee attacks, with
  // a melee verb usable on the target.
  NoMeleeVerb,
  // The melee target cannot be reached to touch (Reachability, ByPawn,
  // Deadly).
  CannotReach,
};
std::string_view attack_mode_refusal_name(AttackModeRefusal refusal);

// The legality query of an attack mode for a pawn and its target now, under
// the Combat Extended ruleset (a vanilla World throws std::logic_error). A
// ranged mode needs the primary weapon's primary verb to be a Combat
// Extended launch verb whose weapon offers the aim mode, available, able to
// fire (its magazine or carried rounds) and able to hit the target (a thing,
// or a cell for a verb whose targeting parameters take locations) from the
// pawn's cell. Melee needs a thing target, a kind that can melee and a melee
// verb (Pawn_MeleeVerbs' updated list, none of whose choice draws here) usable
// on it, and reach to touch it. Every mode needs a spawned pawn that is not
// downed, can be violent and is not hunkering. No random draw, no state
// change.
AttackModeRefusal attack_mode_refusal(World& world, Pawn& pawn, AttackMode mode, LocalTarget target);
bool attack_mode_legal(World& world, Pawn& pawn, AttackMode mode, LocalTarget target);

}  // namespace rwsim::combat::ce
