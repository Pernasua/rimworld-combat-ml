#pragma once

// Verse.AI.AttackTargetFinder for any IAttackTargetSearcher (a pawn or a
// turret): the target validator BestAttackTarget builds (innerValidator), its
// shooting branch (the targets the searcher's ranged verb can hit from its
// cell, picked at random by score, else the closest valid one), CanSee,
// IsAutoTargetable, and PawnUtility.IsCombatant. The melee branch walks
// regions and the pawn's reservations and is ai's (ai/attack_target_finder.hpp),
// on top of the validator here. Building_TurretGun.TryFindNewTarget and the
// pawn searches of ai share this one implementation.

#include <cstdint>
#include <functional>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
struct Pawn;
struct Thing;
}  // namespace rwsim

namespace rwsim::combat {

// Verse.AI.TargetScanFlags.
enum class TargetScanFlags : std::uint32_t {
  None = 0,
  NeedLOSToPawns = 1,
  NeedLOSToNonPawns = 2,
  NeedLOSToAll = 3,
  NeedReachable = 4,
  NeedReachableIfCantHitFromMyPos = 8,
  NeedNonBurning = 0x10,
  NeedThreat = 0x20,
  NeedActiveThreat = 0x40,
  LOSBlockableByGas = 0x80,
  NeedAutoTargetable = 0x100,
  NeedNotUnderThickRoof = 0x200,
  IgnoreNonCombatants = 0x400
};
constexpr TargetScanFlags operator|(TargetScanFlags a, TargetScanFlags b) {
  return static_cast<TargetScanFlags>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
constexpr bool any_flag(TargetScanFlags flags, TargetScanFlags mask) {
  return (static_cast<std::uint32_t>(flags) & static_cast<std::uint32_t>(mask)) != 0;
}

// The arguments of AttackTargetFinder.BestAttackTarget after the searcher and
// flags, with the C# defaults.
struct AttackTargetSearch {
  TargetScanFlags flags = TargetScanFlags::None;
  std::function<bool(const Thing&)> validator;
  float min_dist = 0.0f;
  float max_dist = 9999.0f;
  Cell locus{0, 0};
  float max_travel_radius_from_locus = 3.4028235e38f;
  bool can_bash_doors = false;
  bool can_take_targets_closer_than_effective_min_range = true;
  bool can_bash_fences = false;
  bool only_ranged = false;
};

// Pawn_MindState.CombatantRecently, PawnUtility.IsPermanentCombatant and
// PawnUtility.IsCombatant.
bool combatant_recently(const World& world, const Pawn& pawn);
bool is_combatant(const World& world, const Pawn& pawn);
// AttackTargetFinder.CanSee: a line of sight from the seer's cell or a lean
// source it can see over to a shootable cell of the target, every cell of
// the line (the first skipped) passing the validator as well
// (BestAttackTarget's LOSBlockableByGas validator refuses blind smoke).
bool can_see(const World& world, const Thing& seer, const Thing& target,
             const std::function<bool(Cell)>& validator = {});
// AttackTargetFinder.IsAutoTargetable.
bool is_auto_targetable(const World& world, const Thing& target);
// AttackTargetFinder.ShouldIgnoreNoncombatant.
bool should_ignore_noncombatant(const World& world, const Thing& searcher, const Thing& target, TargetScanFlags flags);
// AttackTargetFinder.HasRangedAttack for the searcher's current effective verb.
bool has_ranged_attack(const World& world, const Thing& searcher, VerbRef verb);
// AttackTargetFinder's private CanReach: a pawn's ReachabilityUtility.CanReach
// (Touch, Danger.Some), else the map's reachability by PassDoors or
// NoPassClosedDoors.
bool attack_target_reachable(const World& world, const Thing& searcher, const Thing& target, bool can_bash_doors,
                             bool can_bash_fences);

// AttackTargetFinder.BestAttackTarget's innerValidator for the searcher, its
// current effective verb and the search. The colonist fog test passes (the
// map has no fog) and LordJob.ValidateAttackTarget refuses nothing (only the
// slave rebellion, prison break and hive lord jobs refuse targets). With
// LOSBlockableByGas (only Building_TurretGun passes it) and NeedLOSToAll, a
// target is refused when blind smoke lies on the searcher's cell, the
// target's cell or every line CanSee tries; the CompUniqueWeapon exemption
// (IgnoreAccuracyMaluses) is deferred with weapon traits.
class AttackTargetValidator {
 public:
  AttackTargetValidator(World& world, Thing& searcher, VerbRef verb, const AttackTargetSearch& search);
  bool operator()(Thing& target) const;

 private:
  World& world_;
  Thing& searcher_;
  VerbRef verb_;
  AttackTargetSearch search_;
  bool only_target_machines_ = false;
  float min_dist_squared_ = 0.0f;
  float max_locus_dist_squared_ = 0.0f;
};

// BestAttackTarget's shooting branch, which the game takes for a verb with a
// ranged attack (or onlyRanged) when the searcher is not a pawn in an aggro
// mental state: the potential targets (AttackTargetsCache.GetPotentialTargetsFor)
// without the ignored noncombatants; when one valid target within maxDist
// can be hit from the searcher's cell, GetRandomShootingTargetByScore over the
// valid ones (the pick draws from rand); otherwise the closest valid target
// (GenClosest.ClosestThing_Global), reachable or hittable from the cell as the
// reachability flags ask.
Thing* best_shooting_attack_target(World& world, Thing& searcher, VerbRef verb, const AttackTargetSearch& search,
                                   Rand& rand);

}  // namespace rwsim::combat
