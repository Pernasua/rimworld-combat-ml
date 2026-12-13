#pragma once

// What one deciding pawn works from at one tick, shared by the observation,
// candidate, target and mask builders. Awareness is the full map (DESIGN.md
// "Perception", SIM-BUILD-PLAYBOOK Override 1): every hostile pawn on the map
// is known with its current state, whatever stands between; only attention
// (the tier's max_enemies) bounds how many become tokens. Legality is the
// game's, checked where an action is masked (mask.hpp).

#include <array>
#include <vector>

#include "rwsim/combat/combat.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/env/episode.hpp"
#include "rwsim/env/limits.hpp"
#include "rwsim/env/observation_cache.hpp"
#include "rwsim/env/usable.hpp"
#include "rwsim/world/path_finder.hpp"

namespace rwsim::env {

// One verb slot of the Attack action (limits.hpp): the primary weapon's
// primary verb (VerbTracker.PrimaryVerb of Pawn_EquipmentTracker.Primary) in
// slot 0, a melee verb of the pawn in slot 1 standing for its melee attack
// (Verb.OrderForceTarget's AttackMelee job leaves the verb of each blow to
// Pawn_MeleeVerbs).
struct VerbSlot {
  bool present = false;
  VerbRef ref;
  bool melee = false;
  // targetParams.canTargetLocations: the verb takes cell targets.
  bool can_target_locations = false;
  // combat's verb data with no target (no target-specific minimum range).
  combat::VerbInfo info;
};

// One verb slot of schema v3_ce's Attack (limits.hpp, Combat Extended's ways
// to attack): the pawn's verb it attacks with (kVerbSlotPrimary for the
// primary gun's three aim modes, kVerbSlotMelee for melee) and the aim mode
// the Attack sets on the gun. A ranged slot is present when the primary verb
// is a Combat Extended launch verb whose gun offers the aim mode
// (CompFireModes.AvailableAimModes); a gun without the comp fires only
// snapshots (Verb_ShootCE.ShouldAim needs the comp, and suppressive fire
// reads its mode). The melee slot is present with the melee verb.
struct CeVerbSlot {
  bool present = false;
  int verb = kVerbSlotPrimary;
  std::optional<AimMode> aim_mode;
};

struct DecisionContext {
  World* world = nullptr;
  const EpisodeView* episode = nullptr;
  Pawn* pawn = nullptr;
  int team_index = -1;
  const Team* team = nullptr;
  const Participant* self = nullptr;
  // Spawned, neither dead nor downed: the pawn can take an action other than
  // Continue (ai's apply_command refuses the rest).
  const TierSettings& tier() const { return self->tactical_tier ? *self->tactical_tier : team->tier; }
  bool can_act = false;
  // The team's other participants on the map, nearest first (ties by id), at
  // most kMaxTeammates. teammate_participants holds the parallel Participant
  // pointer for each entry in teammates so hot loops avoid linear scans.
  std::vector<Pawn*> teammates;
  std::vector<const Participant*> teammate_participants;
  const Participant* teammate_participant(std::size_t index) const {
    if (index < teammate_participants.size()) return teammate_participants[index];
    return episode != nullptr && index < teammates.size() ? episode->participant(teammates[index]->id) : nullptr;
  }
  // The spawned pawns hostile to the pawn (GenHostility.HostileTo) that
  // their invisibility does not hide from it (world's
  // hidden_by_invisibility), standing ones nearest first, then downed ones
  // nearest first (ties by id), at most the tier's max_enemies.
  std::vector<Pawn*> enemies;
  // Every such pawn that is not downed, before the attention cap.
  int standing_enemies = 0;
  // The team's participants on the map that are not downed, the pawn included.
  int standing_teammates = 0;
  std::array<VerbSlot, kMaxVerbSlots> verbs;
  // The world plays the Combat Extended ruleset: the decision follows schema
  // v3_ce or v4_ce, whose Attack takes the ce_verbs slots.
  bool combat_extended = false;
  std::array<CeVerbSlot, kCeVerbSlots> ce_verbs;
  // Schema v10's crew orders and schema v12's gear orders, which the
  // observation builder sets from its schema.
  bool mount = false;
  bool gear = false;
  // The usables the decision's schema exposes (usable.hpp): V4 in schemas v4
  // and v4_ce, which list the drafted orders and Coagulate. The observation
  // builder sets it from its schema after build_decision_context, which
  // leaves Base.
  UsableSet usables = UsableSet::Base;
  // world's path_cost_flood from the pawn's cell with its Goto traverse
  // parameters (Danger.Deadly, no door or fence bashing), up to
  // kTravelFloodMaxCost; -1 where unreached. travel_box bounds the cells
  // reached by the latest flood on travel_map so callers skip untouched cells.
  std::vector<int> travel;
  CellBox travel_box{};
  const Map* travel_map = nullptr;
  // The env's observation cache the builders read shared work through, or
  // null to compute everything for this pawn (observation_cache.hpp).
  ObservationCache* cache = nullptr;

  // The Attack's verb slots: kCeVerbSlots under Combat Extended, else
  // kMaxVerbSlots.
  int verb_slots() const { return combat_extended ? kCeVerbSlots : kMaxVerbSlots; }
  int travel_ticks(Cell c) const;
  const Map& map() const;
  // The cells the team fights toward: its objectives, else the nearest
  // standing enemy's cell; empty without either.
  std::vector<Cell> objective_cells() const;
};

// The travel flood's cap: about fifteen seconds of walking.
inline constexpr int kTravelFloodMaxCost = 900;

// Fills ctx for the pawn (the vectors are reused between calls). The pawn must
// take part in the episode; throws std::invalid_argument otherwise. Without
// the travel flood (the scripted bots' cheap view) travel stays empty:
// travel_ticks is -1 everywhere and melee legality asks Reachability. A cache
// is brought to the world's state first.
void build_decision_context(World& world, const EpisodeView& episode, Pawn& pawn, DecisionContext& ctx,
                            bool travel_flood = true, ObservationCache* cache = nullptr);

// VerbTracker.PrimaryVerb of the pawn's primary equipment: the first verb of
// its def (VerbUtility.GetAllVerbProperties order) marked isPrimary.
std::optional<VerbRef> primary_weapon_verb(const World& world, const Pawn& pawn);
// The melee verb standing for the pawn's melee attack in the Attack's melee
// slot: its first in VerbTracker order, its own (race tools) first, then
// each equipment's.
std::optional<VerbRef> first_melee_verb(const World& world, const Pawn& pawn);

}  // namespace rwsim::env
