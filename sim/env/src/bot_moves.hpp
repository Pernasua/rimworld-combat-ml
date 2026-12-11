#pragma once

// The moves and reads the scripted bots share (bots.hpp): the eight of
// bots.cpp and Combat Extended's anchors of ce_bots.cpp. Each reads the live
// state a bot may read (full map awareness) and changes nothing; a Move or
// an Attack it gives passed BotSenses' legality checks.

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "env_internal.hpp"
#include "rwsim/env/bots.hpp"
#include "rwsim/env/mask.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim::env::bot_moves {

inline float distance(Cell a, Cell b) { return std::sqrt(static_cast<float>(a.distance_to_squared(b))); }

inline bool standing(const Pawn* pawn) { return pawn != nullptr && pawn->spawned && !pawn->dead() && !pawn->downed(); }

inline PawnIntent move_intent(Cell cell) { return PawnIntent{IntentKind::Move, LocalTarget(cell), VerbRef{}}; }

inline bool holds_cell(const std::optional<PawnIntent>& intent, const Pawn& pawn) {
  return intent.has_value() && intent->kind == IntentKind::Move && intent->target.cell_of() == pawn.position;
}

// The thing the pawn's warmup aims at, null when it does not aim.
inline const Thing* aiming_at(const Pawn& pawn) {
  return pawn.combat.stance.kind == StanceKind::Warmup ? pawn.combat.stance.focus.thing : nullptr;
}

// The pawn cannot shoot for a while: it cools down after its last burst shot.
inline bool reloading(const Pawn& pawn) {
  return pawn.combat.stance.kind == StanceKind::Cooldown && detail::burst_shots_left(pawn) == 0;
}

// A pawn's live, spawned pawn by id; null when it is gone.
inline Pawn* live_pawn(World& world, ThingId id) {
  Thing* thing = id != kNoThing ? world.find(id) : nullptr;
  Pawn* pawn = thing != nullptr ? as_pawn(*thing) : nullptr;
  return standing(pawn) ? pawn : nullptr;
}

// The pawn's primary ranged verb against the target: nullopt for a pawn
// without one (a melee weapon, or none).
inline std::optional<combat::VerbInfo> ranged_verb(World& world, const Pawn& pawn, LocalTarget target) {
  const std::optional<VerbRef> ref = primary_weapon_verb(world, pawn);
  if (!ref) return std::nullopt;
  std::optional<combat::VerbInfo> info = combat::verb_info(world, pawn, *ref, target);
  if (!info || info->properties->is_melee_attack() || !info->properties->launches_projectile()) return std::nullopt;
  return info;
}

// How far the pawn's attack reaches: its primary ranged verb's effective
// range, else a melee touch.
inline float reach_of(World& world, const Pawn& pawn) {
  const std::optional<combat::VerbInfo> verb = ranged_verb(world, pawn, LocalTarget::invalid());
  return verb ? verb->effective_range : 1.5f;
}

// The observation's ranged DPS (env_internal.hpp's WeaponSummary): damage
// times burst over one warmup, burst and cooldown cycle.
inline float ranged_dps(const combat::VerbInfo& verb) {
  const int cycle = verb.warmup_ticks + verb.cooldown_ticks + (verb.burst_shot_count - 1) * verb.ticks_between_burst_shots;
  return cycle > 0 ? verb.damage_amount * static_cast<float>(verb.burst_shot_count) * 60.0f / static_cast<float>(cycle)
                   : 0.0f;
}

// The damage per second the shooter's primary ranged verb is expected to
// deal the target from where it stands: its ranged DPS times
// ShotReport.TotalEstimatedHitChance; 0 when the verb cannot hit it now.
inline float expected_dps(World& world, Pawn& shooter, Pawn& target) {
  const std::optional<combat::VerbInfo> verb = ranged_verb(world, shooter, LocalTarget(&target));
  if (!verb || !combat::verb_available(world, shooter, verb->ref) ||
      !combat::can_hit_target_from(world, shooter, verb->ref, shooter.position, LocalTarget(&target))) {
    return 0.0f;
  }
  return ranged_dps(*verb) * hit_report_for(world, shooter, LocalTarget(&target), *verb->properties,
                                            verb->equipment_source, verb->effective_range, verb->effective_min_range)
                                 .total_estimated_hit_chance;
}

// A pawn without a ranged verb: it attacks in melee.
inline bool melee_only(const BotSenses& s) {
  return !s.context().verbs[kVerbSlotPrimary].present && s.context().verbs[kVerbSlotMelee].present;
}

// The pawn's attack on the first standing enemy of the context its primary
// ranged verb can hit, nearest first.
inline std::optional<PawnIntent> shoot_any(BotSenses& s) {
  if (!s.context().verbs[kVerbSlotPrimary].present) return std::nullopt;
  for (Pawn* enemy : s.context().enemies) {
    if (!standing(enemy)) break;
    if (std::optional<PawnIntent> attack = s.attack(*enemy, kVerbSlotPrimary)) return attack;
  }
  return std::nullopt;
}

// A melee attack on the target, else on the nearest standing enemy the pawn
// reaches, else a breach.
inline std::optional<PawnIntent> strike(BotSenses& s, Pawn& target) {
  if (std::optional<PawnIntent> blow = s.attack(target, kVerbSlotMelee)) return blow;
  for (Pawn* enemy : s.context().enemies) {
    if (!standing(enemy)) break;
    if (std::optional<PawnIntent> blow = s.attack(*enemy, kVerbSlotMelee)) return blow;
  }
  return s.breach();
}

// The enemy can harm the pawn where it stands: its primary ranged verb hits
// the pawn from its cell, or, without one, it reaches the pawn.
inline bool threatens(BotSenses& s, Pawn& enemy) {
  Pawn& pawn = s.pawn();
  if (const std::optional<combat::VerbInfo> verb = ranged_verb(s.world(), enemy, LocalTarget(&pawn))) {
    return combat::can_hit_target_from(s.world(), enemy, verb->ref, enemy.position, LocalTarget(&pawn));
  }
  return s.reachable(enemy);
}

// The standing participants of the pawn's team on the map, the pawn
// included, in participant order.
inline std::vector<Pawn*> standing_team(BotSenses& s) {
  std::vector<Pawn*> team;
  for (const Participant& participant : s.context().team->participants) {
    Thing* thing = s.world().find(participant.pawn);
    Pawn* mate = thing != nullptr ? as_pawn(*thing) : nullptr;
    if (standing(mate)) team.push_back(mate);
  }
  return team;
}

// The advances of a team's pawns: a pawn still walking to the cell its last
// advance on a target chose keeps walking without a new path search while
// the target stays within a quarter of the distance (at least kAdvanceDrift
// cells) of where it stood then, for up to kAdvanceHoldTicks.
class Advances {
 public:
  std::optional<PawnIntent> advance(BotSenses& s, Thing& target, float within) {
    const Pawn& pawn = s.pawn();
    const int tick = s.world().tick();
    const auto found = std::ranges::find_if(entries_, [&](const Entry& e) { return e.pawn == pawn.id; });
    if (found != entries_.end() && found->target == target.id && tick - found->tick < kAdvanceHoldTicks &&
        pawn.ai.intent.kind == IntentKind::Move && pawn.ai.intent.target.cell_of() == found->goal &&
        found->goal != pawn.position) {
      const float drift = std::max(kAdvanceDrift, 0.25f * distance(pawn.position, target.position));
      if (static_cast<float>(found->target_cell.distance_to_squared(target.position)) <= drift * drift) {
        return std::nullopt;
      }
    }
    std::optional<PawnIntent> step = s.advance(target, within);
    const Entry entry{pawn.id, target.id, target.position,
                      step && step->kind == IntentKind::Move ? step->target.cell_of() : Cell::invalid(), tick};
    if (found != entries_.end()) {
      *found = entry;
    } else {
      entries_.push_back(entry);
    }
    return step;
  }

 private:
  static constexpr int kAdvanceHoldTicks = 120;
  static constexpr float kAdvanceDrift = 2.0f;
  struct Entry {
    ThingId pawn = kNoThing;
    ThingId target = kNoThing;
    Cell target_cell;
    Cell goal;
    int tick = 0;
  };
  std::vector<Entry> entries_;
};

// Firing cells: a pawn that cannot hit its target takes a candidate cell
// from which its primary verb does. A search that found nothing waits
// kSearchRetryTicks before the pawn searches again (the candidates cost about
// a millisecond).
class FiringCells {
 public:
  // The pawn walks to the cell of its Move intent, from which its primary
  // verb hits the target.
  static bool heading(BotSenses& s, Pawn& target) {
    const Pawn& pawn = s.pawn();
    const PawnIntent& intent = pawn.ai.intent;
    if (intent.kind != IntentKind::Move || intent.target.cell_of() == pawn.position || !pawn.pather.moving) return false;
    return combat::can_hit_target_from(s.world(), s.pawn(), s.context().verbs[kVerbSlotPrimary].ref,
                                       intent.target.cell_of(), LocalTarget(&target));
  }

  // The pawn stands in the open before the target: its cell's cover from the
  // target (CoverUtility.CalculateOverallBlockChance) is under kMinCover and
  // the target's primary ranged verb hits it from there.
  static bool exposed(BotSenses& s, Pawn& target) {
    Pawn& pawn = s.pawn();
    if (calculate_overall_block_chance(LocalTarget(pawn.position), target.position, s.context().map()) >= kMinCover) {
      return false;
    }
    const std::optional<combat::VerbInfo> verb = ranged_verb(s.world(), target, LocalTarget(&pawn));
    return verb && combat::can_hit_target_from(s.world(), target, verb->ref, target.position, LocalTarget(&pawn));
  }

  // The cover a firing cell must give to be worth leaving an open cell for,
  // and the walk to it.
  static constexpr float kMinCover = 0.2f;
  static constexpr int kCoverWalkTicks = 90;
  // Beyond this distance from its target a pawn in the open seeks cover; at
  // shorter range it shoots at once.
  static constexpr float kCoverRange = 15.0f;

  // A covered firing cell within kCoverWalkTicks, best by cover and the hit
  // chances both ways.
  static std::optional<float> covered(const Candidate& row) {
    if (row.cover < kMinCover || row.travel_ticks > kCoverWalkTicks) return std::nullopt;
    return row.cover + row.my_hit_chance - row.their_hit_chance - static_cast<float>(row.travel_ticks) / 600.0f;
  }

  // The legal candidate cell, neither the pawn's own nor one a teammate heads
  // for, from which the primary verb hits the target: of the
  // kFiringCellChecks best rows by the score (nullopt skips a row) whose
  // primary verb hits a threat, the first that sees the target.
  template <class Score>
  std::optional<PawnIntent> find(BotSenses& s, Pawn& target, Score score) {
    const int tick = s.world().tick();
    std::erase_if(searched_, [&](const auto& entry) { return tick - entry.second >= kSearchRetryTicks; });
    if (std::ranges::any_of(searched_, [&](const auto& entry) { return entry.first == s.pawn().id; })) {
      return std::nullopt;
    }
    const std::vector<Candidate>& rows = s.candidates();
    std::vector<std::pair<float, std::size_t>> ranked;
    for (std::size_t i = 1; i < rows.size(); ++i) {
      if (rows[i].reserved || rows[i].my_hit_chance <= 0.0f) continue;
      if (const std::optional<float> value = score(rows[i])) ranked.emplace_back(*value, i);
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    const VerbRef verb = s.context().verbs[kVerbSlotPrimary].ref;
    for (std::size_t k = 0; k < ranked.size() && k < kFiringCellChecks; ++k) {
      const Cell cell = rows[ranked[k].second].cell;
      if (!combat::can_hit_target_from(s.world(), s.pawn(), verb, cell, LocalTarget(&target))) continue;
      if (std::optional<PawnIntent> move = s.move(cell)) return move;
    }
    searched_.emplace_back(s.pawn().id, tick);
    return std::nullopt;
  }

 private:
  static constexpr std::size_t kFiringCellChecks = 8;
  static constexpr int kSearchRetryTicks = 90;
  // The pawns whose last search found nothing, with its tick.
  std::vector<std::pair<ThingId, int>> searched_;
};

// The traverse parameters of the pawn's Goto (JobGiver_AIFightEnemy's: Deadly
// danger, ByPawn, no door or fence bashing).
inline TraverseParms goto_parms(World& world, Pawn& pawn) {
  return TraverseParms::for_pawn(world, pawn, Danger::Deadly, TraverseMode::ByPawn, false);
}

// Combat Extended's anchors by name (ce_bots.cpp; one of ce_bot_names()).
std::unique_ptr<Bot> make_ce_bot(std::string_view name);

}  // namespace rwsim::env::bot_moves
