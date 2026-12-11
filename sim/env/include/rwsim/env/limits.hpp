#pragma once

// The fixed caps of the observation schema (observation.hpp): every token
// family has a hard row cap, so the observation is a fixed-size buffer.

namespace rwsim::env {

inline constexpr int kMaxTeammates = 15;
inline constexpr int kMaxEnemies = 16;
inline constexpr int kMaxStructureTargets = 16;
inline constexpr int kMaxHazards = 8;
// Ground targets for verbs whose targetParams.canTargetLocations is set (frag
// grenades, molotovs).
inline constexpr int kMaxCellTargets = 8;
inline constexpr int kMaxCandidates = 32;
// The pawn's verbs an Attack uses, and schema v2's verb slots: slot 0 is the
// primary weapon's primary verb, slot 1 the pawn's melee attack
// (Pawn_MeleeVerbs chooses the verb of each blow, as for AttackMelee).
inline constexpr int kMaxVerbSlots = 2;
inline constexpr int kVerbSlotPrimary = 0;
inline constexpr int kVerbSlotMelee = 1;

// Schema v3_ce's verb slots, Combat Extended's ways to attack: the primary
// gun's aim modes (CombatExtended.AimMode AimedShot, Snapshot and
// SuppressFire, which the Attack sets on the gun's CompFireModes), then the
// melee attack. In both layouts the melee attack is the last slot.
inline constexpr int kCeVerbSlots = 4;
inline constexpr int kCeVerbSlotAimedShot = 0;
inline constexpr int kCeVerbSlotSnapshot = 1;
inline constexpr int kCeVerbSlotSuppressFire = 2;
inline constexpr int kCeVerbSlotMelee = 3;

// The Attack pointer's targets: enemy rows, then structure rows, then cell
// target rows; an attack option is target slot * verb slots + verb slot, 80
// options in schema v2 and 160 in v3_ce.
inline constexpr int kAttackTargetSlots = kMaxEnemies + kMaxStructureTargets + kMaxCellTargets;
inline constexpr int kMaxAttackOptions = kAttackTargetSlots * kMaxVerbSlots;
inline constexpr int kCeAttackOptions = kAttackTargetSlots * kCeVerbSlots;

// Continue, Idle, Move, Attack and Use ability.
inline constexpr int kActionKinds = 5;
inline constexpr int kCandidateGenerators = 12;

// Schema v2: the usable things a pawn may use (ability rows, usable.hpp) and
// the cells their targets point at (ability cell rows, ability_cells.hpp).
inline constexpr int kMaxAbilities = 8;
inline constexpr int kMaxAbilityCells = 32;
// A Use ability's first target: the pawn itself, a teammate row, an enemy row
// or an ability cell row, in that order; its second target (a dual-target
// usable such as Skip) is an ability cell row.
inline constexpr int kAbilityTargetSelf = 0;
inline constexpr int kAbilityTargetTeammateBase = 1;
inline constexpr int kAbilityTargetEnemyBase = kAbilityTargetTeammateBase + kMaxTeammates;
inline constexpr int kAbilityTargetCellBase = kAbilityTargetEnemyBase + kMaxEnemies;
inline constexpr int kAbilityTargets = kAbilityTargetCellBase + kMaxAbilityCells;
static_assert(kAbilityTargets == 64);

}  // namespace rwsim::env
