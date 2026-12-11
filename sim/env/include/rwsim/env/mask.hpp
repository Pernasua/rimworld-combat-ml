#pragma once

// Legal actions (DESIGN.md "Actions", "Masking"; SIM-BUILD-PLAYBOOK Overrides
// 1 and 2). Awareness and legality are separate: every enemy is observed and
// drives Move candidates wherever it stands, while an Attack is legal only
// when the game would carry it out:
//   - Continue is always legal; nothing else is for a dead, downed or
//     unspawned pawn (ai's apply_command refuses it).
//   - Idle is legal for a pawn that can act. A stunned pawn may only Continue
//     or Idle: it can neither move nor start an attack until the stun ends.
//   - Move(candidate) for each candidate row inside the pawn's allowed area
//     (row 0, the current cell, always).
//   - Attack(target, verb): never on a downed pawn or a disabled threat
//     (Pawn.ThreatDisabled: the fight givers search with NeedThreat), on a
//     friendly structure, or by a pawn incapable of violence. A ranged verb
//     needs Verb.Available (the adjacent melee threat lock of non-player
//     seats) and Verb.CanHitTargetFrom from the pawn's cell (range, the shot
//     line through walls and leaning, the adjacent-target minimum range, a
//     shield belt); a cell target needs a verb that targets cells. The melee
//     verb needs a thing the pawn can reach to touch, inside its allowed area.
//     A busy stance (warmup, burst, cooldown) does not mask an attack: the
//     attack job waits for the stance as in the game.
//   - Under Combat Extended (schema v3_ce) the Attack's verb slots are its
//     ways to attack (limits.hpp): each option is the legality query of its
//     way for the pawn and the target now (combat's Combat Extended query),
//     within the env's own target rules above (the downed and disabled
//     targets, friendly structures, the melee allowed area).
//   - Use ability (row, target, destination): for each ability row (a usable
//     thing, usable.hpp) its first targets (the pawn itself, a teammate row,
//     an enemy row or an ability cell row) and, for a dual-target usable,
//     its destinations (ability cell rows), each legal when the usable's own
//     legality query accepts the use, the same query its use entry point
//     runs. A usable without a target (a self pop, an ability that needs no
//     target) takes only the self slot. A pawn that cannot act, or is
//     stunned, uses nothing; a busy stance does not mask a use (the use
//     waits, as in the game). Kind 4 is legal when any row has a legal
//     target.
//   - A dual-target usable's destination depends on its first target (Skip
//     measures its range and line of sight from the thing it moves), and the
//     mask holds one destination set per row. The row's sets are chosen so
//     that every first target it allows takes every destination it allows:
//     for each first target t the query accepts, D(t) is the destinations
//     the query accepts with t; the row allows the D(t) of the t whose
//     D(t) is held whole by the most first targets times its size (ties to
//     the earlier slot), and the first targets whose D holds it. A
//     combination outside the sets may be legal yet is masked: the mask
//     never allows one the use path refuses.

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "rwsim/env/ability_cells.hpp"
#include "rwsim/env/candidates.hpp"
#include "rwsim/env/targets.hpp"
#include "rwsim/env/usable.hpp"

namespace rwsim::env {

enum class ActionKind : std::uint8_t { Continue, Idle, Move, Attack, UseAbility };
// continue, idle, move, attack, use_ability.
std::string_view action_kind_name(ActionKind kind);

struct ActionMask {
  std::array<std::uint8_t, kActionKinds> kinds{};
  std::array<std::uint8_t, kMaxCandidates> move{};
  // The attack options of the decision's verb slots (target slot *
  // verb_slots + verb slot): the first attack_options() entries, the rest 0.
  int verb_slots = kMaxVerbSlots;
  std::array<std::uint8_t, kCeAttackOptions> attack{};
  // Per ability row: whether it has a legal use, its first targets
  // (row * kAbilityTargets + target slot) and its destinations (row *
  // kMaxAbilityCells + ability cell row; all 0 for a row without one).
  std::array<std::uint8_t, kMaxAbilities> ability{};
  std::array<std::uint8_t, kMaxAbilities * kAbilityTargets> ability_target1{};
  std::array<std::uint8_t, kMaxAbilities * kMaxAbilityCells> ability_target2{};

  int attack_options() const { return kAttackTargetSlots * verb_slots; }
};

// One ability row: a usable thing and its mechanics as the row shows them.
struct AbilityRow {
  Usable usable;
  UsableMechanics mechanics;
  bool dual = false;
};

// The ability rows of a decision. Rows: of the pawn's usables (usable_things
// order), those with a legal use first, then those ready, then the rest, the
// first kMaxAbilities of them in that order.
struct AbilityRows {
  std::vector<AbilityRow> rows;
  // The largest effect radius of the usables' area targets, the counts the
  // ability cells show (ability_cells.hpp).
  float area_radius = 0.0f;
};

// The target of a Use ability's first-target slot: the pawn
// (kAbilityTargetSelf), a teammate row, an enemy row or an ability cell row;
// invalid for an empty slot.
LocalTarget ability_target(const DecisionContext& ctx, const std::vector<AbilityCell>& cells, int slot);

// Picks the decision's ability rows, generates the ability cells their
// targets need, and fills the mask's ability parts (the kinds, Move and
// Attack parts are build_action_mask's).
void build_ability_rows(const DecisionContext& ctx, const Targets& targets, const std::vector<Candidate>& candidates,
                        AbilityRows& rows, std::vector<AbilityCell>& cells, ActionMask& mask);

// The attack option of a target slot (enemy row, kMaxEnemies + structure row,
// or kMaxEnemies + kMaxStructureTargets + cell target row) and a verb slot of
// a layout of verb_slots slots.
constexpr int attack_option(int target_slot, int verb_slot, int verb_slots = kMaxVerbSlots) {
  return target_slot * verb_slots + verb_slot;
}
inline constexpr int kStructureSlotBase = kMaxEnemies;
inline constexpr int kCellSlotBase = kMaxEnemies + kMaxStructureTargets;

// Whether the pawn may attack the target with its verb (kVerbSlotPrimary or
// kVerbSlotMelee) now: schema v2's option, and the bots' test on either
// ruleset.
bool attack_legal(const DecisionContext& ctx, LocalTarget target, int verb_slot);
// Whether the pawn may attack the target in schema v3_ce's verb slot
// (kCeVerbSlotAimedShot to kCeVerbSlotMelee) now: the env's target rules and
// the slot's Combat Extended legality query.
bool ce_attack_legal(const DecisionContext& ctx, LocalTarget target, int ce_verb_slot);

void build_action_mask(const DecisionContext& ctx, const std::vector<Candidate>& candidates, const Targets& targets,
                       ActionMask& mask);

// An action as the policy gives it: the kind and, for Move, the candidate
// row, for Attack, the attack option, for Use ability, the ability row with
// its first target slot (target) and destination (an ability cell row, -1
// for a usable that takes none). The unused arguments are -1.
struct Action {
  ActionKind kind = ActionKind::Continue;
  int argument = -1;
  int target = -1;
  int destination = -1;
  friend bool operator==(const Action&, const Action&) = default;
};

// What an action stands for: the destination cell of a Move, the target and
// verb of an Attack (under Combat Extended with the aim mode a ranged verb
// slot sets on the gun), the usable, target and destination of a Use
// ability.
struct ResolvedAction {
  ActionKind kind = ActionKind::Continue;
  Cell cell = Cell::invalid();
  LocalTarget target;
  VerbRef verb;
  std::optional<AimMode> aim_mode;
  Usable usable;
  LocalTarget destination = LocalTarget::invalid();
};

// Throws std::invalid_argument for an action the mask forbids, for a target
// or destination other than -1 on a kind other than Use ability, and for a
// destination other than -1 on a row that takes none.
ResolvedAction resolve_action(const DecisionContext& ctx, const std::vector<Candidate>& candidates,
                              const Targets& targets, const AbilityRows& abilities,
                              const std::vector<AbilityCell>& cells, const ActionMask& mask, Action action);

}  // namespace rwsim::env
