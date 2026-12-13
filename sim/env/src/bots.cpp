#include "rwsim/env/bots.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

#include "bot_moves.hpp"
#include "env_internal.hpp"
#include "shared_work.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/env/mask.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/traverse_parms.hpp"

namespace rwsim::env {

namespace {

using namespace bot_moves;

// rush.
class RushBot final : public Bot {
 public:
  std::string_view name() const override { return "rush"; }
  BotChoice decide(BotSenses& s) override {
    Pawn* enemy = s.nearest_enemy();
    if (enemy == nullptr || s.keeps_aiming()) return std::nullopt;
    if (melee_only(s)) return strike(s, *enemy);
    if (std::optional<PawnIntent> attack = s.attack(*enemy, kVerbSlotPrimary)) return attack;
    return advances_.advance(s, *enemy, 1.5f);
  }

 private:
  Advances advances_;
};

// hold.
class HoldBot final : public Bot {
 public:
  std::string_view name() const override { return "hold"; }
  BotChoice decide(BotSenses& s) override {
    Pawn& pawn = s.pawn();
    const int tick = s.world().tick();
    Post& post = post_of(s);
    if (s.keeps_aiming()) {
      post.cell = pawn.position;
      post.engaged_tick = tick;
      return std::nullopt;
    }
    std::optional<PawnIntent> attack;
    if (melee_only(s)) {
      for (Pawn* enemy : s.context().enemies) {
        if (!standing(enemy)) break;
        if (enemy->position.adjacent_to_8way(pawn.position)) {
          attack = s.attack(*enemy, kVerbSlotMelee);
          break;
        }
      }
    } else {
      attack = shoot_any(s);
    }
    if (attack) {
      post.cell = pawn.position;
      post.engaged_tick = tick;
      return attack;
    }
    if (tick - post.engaged_tick >= kPatienceTicks) {
      if (Pawn* enemy = s.nearest_enemy()) return advances_.advance(s, *enemy, s.main_range());
    }
    return s.move(post.cell);
  }

 private:
  // A pawn that has had nothing to attack for this long advances until it
  // has: a hold that never meets the enemy would stall the fight.
  static constexpr int kPatienceTicks = 1200;

  // The cell a pawn holds (its start cell, then the cell it last attacked
  // from) and the tick of that attack (its first decision before any).
  struct Post {
    ThingId pawn = kNoThing;
    Cell cell;
    int engaged_tick = 0;
  };

  Post& post_of(BotSenses& s) {
    const Pawn& pawn = s.pawn();
    const auto found = std::ranges::find_if(posts_, [&](const Post& p) { return p.pawn == pawn.id; });
    if (found != posts_.end()) return *found;
    const scenario::PawnInstance* instance = s.instance().pawn(pawn.id);
    posts_.push_back({pawn.id, instance != nullptr ? instance->start.cell : pawn.position, s.world().tick()});
    return posts_.back();
  }

  std::vector<Post> posts_;
  Advances advances_;
};

// range.
class RangeBot final : public Bot {
 public:
  std::string_view name() const override { return "range"; }
  BotChoice decide(BotSenses& s) override {
    Pawn* enemy = s.nearest_enemy();
    if (enemy == nullptr || s.keeps_aiming()) return std::nullopt;
    if (melee_only(s)) return strike(s, *enemy);
    const float range = s.main_range();
    const float gap = distance(s.pawn().position, enemy->position);
    if (gap < 0.6f * range && threatens(s, *enemy)) {
      // Back to 0.8 of the range, to a cell that still has the shot.
      std::optional<PawnIntent> retreat = s.keep_distance(*enemy, 0.8f * range);
      if (retreat && !holds_cell(retreat, s.pawn()) &&
          combat::can_hit_target_from(s.world(), s.pawn(), s.context().verbs[kVerbSlotPrimary].ref,
                                      retreat->target.cell_of(), LocalTarget(enemy))) {
        return retreat;
      }
    }
    if (std::optional<PawnIntent> attack = s.attack(*enemy, kVerbSlotPrimary)) return attack;
    return advances_.advance(s, *enemy, 0.8f * range);
  }

 private:
  Advances advances_;
};

// focus.
class FocusBot final : public Bot {
 public:
  std::string_view name() const override { return "focus"; }
  BotChoice decide(BotSenses& s) override {
    std::vector<Pawn*> weakest;
    for (Pawn* enemy : s.context().enemies) {
      if (standing(enemy)) weakest.push_back(enemy);
    }
    if (weakest.empty() || s.keeps_aiming()) return std::nullopt;
    std::vector<float> health;
    for (const Pawn* enemy : weakest) health.push_back(health::summary_health_percent(*enemy));
    std::vector<std::size_t> order(weakest.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::sort(order, [&](std::size_t a, std::size_t b) {
      return health[a] != health[b] ? health[a] < health[b] : weakest[a]->id < weakest[b]->id;
    });
    Pawn& target = *weakest[order.front()];
    if (melee_only(s)) return strike(s, target);
    for (const std::size_t i : order) {
      if (std::optional<PawnIntent> attack = s.attack(*weakest[i], kVerbSlotPrimary)) return attack;
    }
    return advances_.advance(s, target, 0.7f * s.main_range());
  }

 private:
  Advances advances_;
};

// killbox_camper.
class KillboxCamperBot final : public Bot {
 public:
  std::string_view name() const override { return "killbox_camper"; }
  BotChoice decide(BotSenses& s) override {
    if (!assigned_) assign_posts(s);
    Pawn& pawn = s.pawn();
    if (s.keeps_aiming()) return std::nullopt;
    if (!defending_) return siege(s);
    const Cell post = post_of(pawn.id);
    const bool melee = melee_only(s);
    if (melee) {
      // Strike only what stands next to the choke; never chase.
      for (Pawn* enemy : s.context().enemies) {
        if (!standing(enemy)) break;
        if (enemy->position.adjacent_to_8way(pawn.position)) return s.attack(*enemy, kVerbSlotMelee);
      }
    } else if (!post.is_valid() || pawn.position == post || inside(pawn.position)) {
      // Inside the base a ranged pawn fires at whatever it can hit, on its
      // post or on the way to it.
      if (std::optional<PawnIntent> attack = shoot_any(s)) return attack;
    }
    if (!post.is_valid()) return std::nullopt;
    if (std::optional<PawnIntent> hold = s.move(post)) return hold;
    for (const Cell c : near_cells(post)) {
      if (std::optional<PawnIntent> hold = s.move(c)) return hold;
    }
    return std::nullopt;
  }

 private:
  // Away from its base (a raid or a skirmish) the camper besieges: a ranged
  // pawn holds a cell from which it hits an enemy, else takes the candidate
  // cell with the best cover from which it hits the nearest enemy, else
  // advances on it until it can; a melee pawn guards the nearest ranged
  // teammate and strikes what comes next to it, and charges once no ranged
  // teammate stands.
  std::optional<PawnIntent> siege(BotSenses& s) {
    Pawn& pawn = s.pawn();
    Pawn* nearest = s.nearest_enemy();
    if (nearest == nullptr) return std::nullopt;
    if (melee_only(s)) {
      for (Pawn* enemy : s.context().enemies) {
        if (!standing(enemy)) break;
        if (enemy->position.adjacent_to_8way(pawn.position)) return s.attack(*enemy, kVerbSlotMelee);
      }
      const Pawn* guarded = nullptr;
      for (const Pawn* mate : s.context().teammates) {
        if (standing(mate) && ranged_verb(s.world(), *mate, LocalTarget::invalid())) {
          guarded = mate;
          break;
        }
      }
      if (guarded == nullptr) return strike(s, *nearest);
      if (pawn.position.in_hor_dist_of(guarded->position, kGuardRadius)) return s.move(pawn.position);
      return s.move_near(guarded->position, kGuardRadius);
    }
    if (std::optional<PawnIntent> attack = shoot_any(s)) return attack;
    if (FiringCells::heading(s, *nearest)) return std::nullopt;
    const auto score = [](const Candidate& row) {
      return 2.0f * row.cover + row.my_hit_chance - row.their_hit_chance - static_cast<float>(row.travel_ticks) / 600.0f;
    };
    if (std::optional<PawnIntent> cell = firing_cells_.find(s, *nearest, score)) return cell;
    return advances_.advance(s, *nearest, s.main_range());
  }

  bool inside(Cell c) const { return zone_.empty() || std::ranges::find(zone_, c) != zone_.end(); }

  // Cells of the zone within two cells of the post, nearest first.
  std::vector<Cell> near_cells(Cell post) const {
    std::vector<Cell> cells;
    const int count = gen_radial::num_cells_in_radius(2.9f);
    for (int i = 1; i < count; ++i) {
      const Cell c = post + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
      if (inside(c)) cells.push_back(c);
    }
    return cells;
  }

  Cell post_of(ThingId pawn) const {
    for (const auto& [id, cell] : posts_) {
      if (id == pawn) return cell;
    }
    return Cell::invalid();
  }

  // Ranged pawns spread over the firing line, melee pawns over the chokes
  // (the colony's doorways), in participant order; without them, the start
  // cells. The zone is the defender cells.
  void assign_posts(BotSenses& s) {
    assigned_ = true;
    const scenario::ArenaLayout& layout = s.instance().layout;
    defending_ = s.context().team->role == TeamRole::Defender;
    if (!defending_) return;
    zone_ = layout.defender_zone;
    const Team& team = s.episode().teams[static_cast<std::size_t>(s.entry().team)];
    std::vector<ThingId> ranged;
    std::vector<ThingId> melee;
    for (const Participant& participant : team.participants) {
      const Thing* thing = s.world().find(participant.pawn);
      const Pawn* pawn = thing != nullptr ? as_pawn(*thing) : nullptr;
      if (pawn == nullptr) continue;
      const Thing* weapon = primary(*pawn);
      (weapon != nullptr && weapon->def->is_ranged_weapon() ? ranged : melee).push_back(pawn->id);
    }
    const auto spread = [&](const std::vector<ThingId>& pawns, const std::vector<Cell>& cells) {
      for (std::size_t i = 0; i < pawns.size(); ++i) {
        Cell cell = Cell::invalid();
        if (!cells.empty()) {
          cell = cells[(i * cells.size() + cells.size() / 2) / std::max<std::size_t>(pawns.size(), 1) % cells.size()];
        } else if (const scenario::PawnInstance* instance = s.instance().pawn(pawns[i])) {
          cell = instance->start.cell;
        }
        posts_.emplace_back(pawns[i], cell);
      }
    };
    spread(ranged, layout.features.firing_line);
    spread(melee, layout.features.chokes);
  }

  // A melee pawn of a siege stays within this many cells of the ranged
  // teammate it guards.
  static constexpr float kGuardRadius = 2.9f;

  bool assigned_ = false;
  bool defending_ = false;
  std::vector<Cell> zone_;
  std::vector<std::pair<ThingId, Cell>> posts_;
  FiringCells firing_cells_;
  Advances advances_;
};

// door_peeker.
class DoorPeekerBot final : public Bot {
 public:
  std::string_view name() const override { return "door_peeker"; }
  BotChoice decide(BotSenses& s) override {
    Pawn& pawn = s.pawn();
    Pawn* nearest = s.nearest_enemy();
    if (nearest == nullptr) return std::nullopt;
    if (melee_only(s)) return strike(s, *nearest);
    // The enemies aiming at the peeker, and the first of them its own warmup
    // beats: its shot lands before theirs.
    bool aimed_at = false;
    Pawn* outdrawn = nullptr;
    const int own_warmup = s.context().verbs[kVerbSlotPrimary].info.warmup_ticks;
    for (Pawn* enemy : s.context().enemies) {
      if (!standing(enemy)) break;
      if (aiming_at(*enemy) != &pawn) continue;
      aimed_at = true;
      if (outdrawn == nullptr && own_warmup < detail::warmup_ticks_left(*enemy)) outdrawn = enemy;
    }
    const StanceKind own = pawn.combat.stance.kind;
    if (aimed_at && own == StanceKind::Mobile && outdrawn != nullptr) {
      if (std::optional<PawnIntent> attack = s.attack(*outdrawn, kVerbSlotPrimary)) return attack;
    }
    if (aimed_at && own != StanceKind::Warmup) {
      // Back to cover from the aim (queued behind the own cooldown).
      if (std::optional<PawnIntent> back = best_cell(s, Generator::Peek)) return back;
    }
    if (own != StanceKind::Mobile) return std::nullopt;
    if (std::optional<PawnIntent> attack = shoot_any(s)) return attack;
    // No enemy aims at the peeker: an enemy that aims at another pawn keeps
    // its target until it fires, so the step into the line is safe.
    if (!aimed_at) {
      if (std::optional<PawnIntent> step = best_cell(s, Generator::FiringLine)) return step;
    }
    return advances_.advance(s, *nearest, s.main_range());
  }

 private:
  // The generator's legal candidate nearest by travel; a peek cell with the
  // fewest enemy lines first, a firing cell with the best hit chance first.
  static std::optional<PawnIntent> best_cell(BotSenses& s, Generator generator) {
    const Candidate* best = nullptr;
    for (const Candidate& candidate : s.candidates()) {
      if ((candidate.generators & generator_bit(generator)) == 0) continue;
      if (!move_target_legal(s.context(), candidate.cell)) continue;
      const auto better = [&](const Candidate& a, const Candidate& b) {
        if (generator == Generator::FiringLine && a.my_hit_chance != b.my_hit_chance) {
          return a.my_hit_chance > b.my_hit_chance;
        }
        if (a.enemy_los != b.enemy_los) return a.enemy_los < b.enemy_los;
        return a.travel_ticks < b.travel_ticks;
      };
      if (best == nullptr || better(candidate, *best)) best = &candidate;
    }
    return best != nullptr ? std::optional<PawnIntent>(move_intent(best->cell)) : std::nullopt;
  }

  Advances advances_;
};

// deathball_focus.
class DeathballFocusBot final : public Bot {
 public:
  std::string_view name() const override { return "deathball_focus"; }
  BotChoice decide(BotSenses& s) override {
    World& world = s.world();
    if (plan_tick_ < 0 || world.tick() - plan_tick_ >= kReplanTicks || live_pawn(world, focus_) == nullptr) plan(s);
    Pawn* focus = live_pawn(world, focus_);
    if (focus == nullptr || s.keeps_aiming()) return std::nullopt;
    if (melee_only(s)) {
      if (!contact_ && ahead_of_ball(s, *focus)) return s.move(s.pawn().position);
      return strike(s, *focus);
    }
    if (std::optional<PawnIntent> attack = s.attack(*focus, kVerbSlotPrimary)) {
      // In the open at long range, as the vanilla shooter
      // (JobGiver_AIFightEnemy holds a cell with cover), a pawn takes a
      // covered firing cell nearby first; at short range it shoots at once.
      if (distance(s.pawn().position, focus->position) > FiringCells::kCoverRange && FiringCells::exposed(s, *focus)) {
        if (FiringCells::heading(s, *focus)) return std::nullopt;
        if (std::optional<PawnIntent> cell = firing_cells_.find(s, *focus, FiringCells::covered)) return cell;
      }
      return attack;
    }
    for (const ThingId id : order_) {
      Pawn* enemy = live_pawn(world, id);
      if (enemy == nullptr || enemy == focus) continue;
      if (std::optional<PawnIntent> attack = s.attack(*enemy, kVerbSlotPrimary)) return attack;
    }
    if (contact_) {
      if (FiringCells::heading(s, *focus)) return std::nullopt;
      const auto score = [](const Candidate& row) {
        return row.cover + row.my_hit_chance - row.their_hit_chance - static_cast<float>(row.travel_ticks) / 600.0f;
      };
      if (std::optional<PawnIntent> cell = firing_cells_.find(s, *focus, score)) return cell;
    } else if (ahead_of_ball(s, *focus)) {
      return s.move(s.pawn().position);
    }
    return advances_.advance(s, *focus, 0.9f * s.main_range());
  }

 private:
  // Re-plan at most this often while the target stands: the team's choice
  // holds over a few decisions.
  static constexpr int kReplanTicks = 6;
  // A new target must beat the held one by this factor.
  static constexpr float kSwitchFactor = 1.5f;
  // Out of contact, a pawn this many cells nearer the target than the team's
  // median waits for the ball.
  static constexpr float kBallLead = 6.0f;
  // An enemy whose reach plus a few steps covers no teammate counts this
  // share of its damage per second.
  static constexpr float kReachSlack = 3.0f;
  static constexpr float kOutOfReachThreat = 0.25f;

  void plan(BotSenses& s) {
    World& world = s.world();
    plan_tick_ = world.tick();
    const std::vector<Pawn*> mates = standing_team(s);
    std::vector<std::pair<float, ThingId>> scores;
    contact_ = false;
    Pawn* nearest = nullptr;
    float nearest_gap = 0.0f;
    for (Pawn* enemy : s.context().enemies) {
      if (!standing(enemy)) continue;
      float fire = 0.0f;
      for (Pawn* mate : mates) fire += expected_dps(world, *mate, *enemy);
      for (const Pawn* mate : mates) {
        if (aiming_at(*enemy) == mate) contact_ = true;
      }
      if (fire > 0.0f) contact_ = true;
      // An enemy that reaches no teammate threatens little yet.
      const float reach = reach_of(world, *enemy) + kReachSlack;
      const bool reaches = std::ranges::any_of(mates, [&](const Pawn* mate) {
        return mate->position.in_hor_dist_of(enemy->position, reach);
      });
      const float threat = threat_of(world, *enemy) * (reaches ? 1.0f : kOutOfReachThreat);
      const float sharp_armor = world.ruleset() != Ruleset::CombatExtended
                                    ? detail::armor_of(s.context(), *enemy).sharp
                                    : detail::overall_armor(world, *enemy, "ArmorRating_Sharp");
      const float health = health::summary_health_percent(*enemy) * (1.0f + sharp_armor);
      scores.emplace_back(fire > 0.0f ? threat * fire / std::max(health, 0.01f) : 0.0f, enemy->id);
      float gap = 0.0f;
      for (const Pawn* mate : mates) gap += distance(mate->position, enemy->position);
      if (nearest == nullptr || gap < nearest_gap) {
        nearest = enemy;
        nearest_gap = gap;
      }
    }
    std::stable_sort(scores.begin(), scores.end(), [](const auto& a, const auto& b) {
      return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    order_.clear();
    for (const auto& [score, id] : scores) order_.push_back(id);
    if (scores.empty()) {
      focus_ = kNoThing;
      return;
    }
    if (scores.front().first <= 0.0f) {
      // Nobody hits anything: close in on the enemy nearest the team, the
      // held target while it stands.
      if (live_pawn(world, focus_) == nullptr) focus_ = nearest->id;
      return;
    }
    const auto held = std::ranges::find_if(scores, [&](const auto& entry) { return entry.second == focus_; });
    if (held == scores.end() || held->first <= 0.0f || held->first * kSwitchFactor < scores.front().first) {
      focus_ = scores.front().second;
    }
  }

  // The enemy's damage per second: its primary ranged verb's, else its melee
  // DPS.
  static float threat_of(World& world, const Pawn& enemy) {
    if (const std::optional<combat::VerbInfo> verb = ranged_verb(world, enemy, LocalTarget::invalid())) {
      return ranged_dps(*verb);
    }
    return detail::stat_value(world, enemy, "MeleeDPS");
  }

  // Out of contact, the pawn is more than kBallLead cells nearer the target
  // than the team's median.
  bool ahead_of_ball(BotSenses& s, const Pawn& target) const {
    std::vector<float> gaps;
    for (const Pawn* mate : standing_team(s)) gaps.push_back(distance(mate->position, target.position));
    std::ranges::sort(gaps);
    const float median = gaps[gaps.size() / 2];
    return distance(s.pawn().position, target.position) < median - kBallLead;
  }

  int plan_tick_ = -1;
  ThingId focus_ = kNoThing;
  bool contact_ = false;
  // The standing enemies, best target first.
  std::vector<ThingId> order_;
  FiringCells firing_cells_;
  Advances advances_;
};

// stagger_kiter.
class StaggerKiterBot final : public Bot {
 public:
  std::string_view name() const override { return "stagger_kiter"; }
  BotChoice decide(BotSenses& s) override {
    Pawn* threat = s.nearest_enemy();
    if (threat == nullptr) return std::nullopt;
    if (melee_only(s)) return strike(s, *threat);
    if (s.keeps_aiming()) return std::nullopt;
    Pawn& pawn = s.pawn();
    const float range = s.main_range();
    const float reach = reach_of(s.world(), *threat);
    // A step back decided while the kiter reloads runs once its cooldown ends.
    const bool free = pawn.combat.stance.kind == StanceKind::Mobile;
    if (free || reloading(pawn)) {
      if (std::optional<PawnIntent> back = step_back(s, *threat, range, reach, free)) return back;
    }
    if (std::optional<PawnIntent> attack = s.attack(*threat, kVerbSlotPrimary)) {
      // In the open at long range, a covered firing cell nearby first.
      if (distance(pawn.position, threat->position) > FiringCells::kCoverRange && FiringCells::exposed(s, *threat)) {
        if (FiringCells::heading(s, *threat)) return std::nullopt;
        if (std::optional<PawnIntent> cell = firing_cells_.find(s, *threat, FiringCells::covered)) return cell;
      }
      return attack;
    }
    if (std::optional<PawnIntent> attack = shoot_any(s)) return attack;
    if (distance(pawn.position, threat->position) <= range + kContactMargin) {
      // In contact and nothing to hit: a firing cell on the threat inside the
      // kiter's range, beyond the threat's reach first, then by cover and the
      // hit chances both ways.
      if (FiringCells::heading(s, *threat)) return std::nullopt;
      const auto score = [&](const Candidate& row) -> std::optional<float> {
        const float d = distance(row.cell, threat->position);
        if (d > range) return std::nullopt;
        return (d > reach ? 1.0f : 0.0f) + row.cover + row.my_hit_chance - row.their_hit_chance -
               static_cast<float>(row.travel_ticks) / 600.0f;
      };
      if (std::optional<PawnIntent> cell = firing_cells_.find(s, *threat, score)) return cell;
    }
    return advances_.advance(s, *threat, kApproachRange * range);
  }

 private:
  // Within its range and this many cells of the threat the kiter is in
  // contact.
  static constexpr float kContactMargin = 8.0f;
  // The cells beyond the threat's reach the kiter keeps when it outranges it.
  static constexpr float kKiteMargin = 2.0f;
  // It closes in to this share of its range.
  static constexpr float kApproachRange = 0.95f;
  // A step back walks this far at most: about three cells.
  static constexpr int kStepTicks = 45;

  // The windows in which a step back goes unpunished: the enemy aims at the
  // kiter, cools down after its burst, or is staggered.
  static bool window(const Pawn& kiter, const Pawn& enemy) {
    return aiming_at(enemy) == &kiter || reloading(enemy) || enemy.combat.stagger_ticks_left > 0;
  }

  // A Move back, or nullopt:
  //   - the dodge: the free kiter is aimed at near the edge of the threat's
  //     reach, and a candidate cell beyond the reach lies a shorter walk away
  //     than the warmup has left (leaving the reach fails the warmup,
  //     Stance_Warmup.StanceTick);
  //   - the kite: the kiter outranges the threat by kKiteMargin, the threat
  //     stands closer than the kept distance (beyond its reach by
  //     kKiteMargin and at least half the kiter's range, as a melee threat
  //     closes several cells in one warmup, burst and cooldown cycle) and
  //     either reaches the kiter or is in a window: the candidate cell within
  //     kStepTicks that gains the most distance up to the kept one, inside
  //     the kiter's range of it (the better covered among equals), else a
  //     cell straight back.
  static std::optional<PawnIntent> step_back(BotSenses& s, const Pawn& threat, float range, float reach, bool free) {
    const Pawn& pawn = s.pawn();
    const float here = distance(pawn.position, threat.position);
    if (free && aiming_at(threat) == &pawn && here > reach - kKiteMargin) {
      if (const Candidate* cell = farthest(s, threat, detail::warmup_ticks_left(threat) - 1, reach, 1e9f)) {
        return move_intent(cell->cell);
      }
    }
    if (range < reach + kKiteMargin) return std::nullopt;
    const float keep = std::min(range - 1.0f, std::max(reach + kKiteMargin, 0.5f * range));
    if (here >= keep || !(here <= reach || window(pawn, threat))) return std::nullopt;
    if (const Candidate* cell = farthest(s, threat, kStepTicks, here, keep, range)) return move_intent(cell->cell);
    std::optional<PawnIntent> back = s.keep_distance(threat, keep);
    return back && !holds_cell(back, pawn) ? back : std::nullopt;
  }

  // The legal candidate cell within the walk that lies beyond `beyond` from
  // the threat and gains the most distance up to `cap` (the better covered
  // among equals), no farther than `limit`; null for none.
  static const Candidate* farthest(BotSenses& s, const Pawn& threat, int ticks, float beyond, float cap,
                                   float limit = 1e9f) {
    const Candidate* best = nullptr;
    float best_gap = 0.0f;
    for (const Candidate& row : s.candidates()) {
      if (row.reserved || row.travel_ticks > ticks || row.cell == s.pawn().position) continue;
      const float d = distance(row.cell, threat.position);
      if (d <= beyond || d > limit) continue;
      const float gap = std::min(d, cap);
      if (best != nullptr && (gap < best_gap || (gap == best_gap && row.cover <= best->cover))) continue;
      if (!move_target_legal(s.context(), row.cell)) continue;
      best = &row;
      best_gap = gap;
    }
    return best;
  }

  FiringCells firing_cells_;
  Advances advances_;
};

constexpr std::array<std::string_view, 8> kBotNames = {"rush",           "hold",        "range",
                                                       "focus",          "killbox_camper", "door_peeker",
                                                       "deathball_focus", "stagger_kiter"};
constexpr std::array<std::string_view, 2> kCeBotNames = {"ce_embrasure_defender", "ce_suppress_flanker"};

}  // namespace

BotSenses::BotSenses(World& world, const EpisodeView& episode, const scenario::ScenarioInstance& instance,
                     const ControlEntry& entry, Pawn& pawn, ObservationCache* cache)
    : world_(world), episode_(episode), instance_(instance), entry_(entry), pawn_(pawn), cache_(cache) {
  build_decision_context(world, episode, pawn, ctx_, false, cache_);
}

const std::vector<Candidate>& BotSenses::candidates() {
  if (!full_) {
    full_ = true;
    build_decision_context(world_, episode_, pawn_, ctx_, true, cache_);
    collect_targets(ctx_, targets_);
    targets_ready_ = true;
    generate_candidates(ctx_, targets_, scratch_, candidates_);
  }
  return candidates_;
}

const Targets& BotSenses::targets() {
  if (!targets_ready_) {
    targets_ready_ = true;
    collect_targets(ctx_, targets_);
  }
  return targets_;
}

Pawn* BotSenses::nearest_enemy() const {
  return !ctx_.enemies.empty() && standing(ctx_.enemies.front()) ? ctx_.enemies.front() : nullptr;
}

int BotSenses::main_verb_slot() const {
  if (ctx_.verbs[kVerbSlotPrimary].present) return kVerbSlotPrimary;
  return ctx_.verbs[kVerbSlotMelee].present ? kVerbSlotMelee : -1;
}

float BotSenses::main_range() const {
  const int slot = main_verb_slot();
  return slot < 0 ? 0.0f : ctx_.verbs[static_cast<std::size_t>(slot)].info.effective_range;
}

std::optional<PawnIntent> BotSenses::attack(Thing& target, int verb_slot) {
  if (!attack_legal(ctx_, LocalTarget(&target), verb_slot)) return std::nullopt;
  return PawnIntent{IntentKind::Attack, LocalTarget(&target), ctx_.verbs[static_cast<std::size_t>(verb_slot)].ref};
}

std::optional<PawnIntent> BotSenses::move(Cell cell) {
  if (!ctx_.can_act || !move_target_legal(ctx_, cell)) return std::nullopt;
  return move_intent(cell);
}

std::optional<BotChoice> BotSenses::ce_attack(LocalTarget target, int ce_verb_slot) {
  // A ground target is one of the targets' cell rows, as a policy's is.
  if (!target.has_thing() && std::ranges::none_of(targets().cells, [&](const CellTarget& row) {
        return row.cell == target.cell;
      })) {
    return std::nullopt;
  }
  if (!ce_attack_legal(ctx_, target, ce_verb_slot)) return std::nullopt;
  const CeVerbSlot& slot = ctx_.ce_verbs[static_cast<std::size_t>(ce_verb_slot)];
  BotChoice choice(PawnIntent{IntentKind::Attack, target, ctx_.verbs[static_cast<std::size_t>(slot.verb)].ref});
  choice.aim_mode = slot.aim_mode;
  return choice;
}

const std::vector<Usable>& BotSenses::usables() {
  if (!usables_ready_) {
    usables_ready_ = true;
    usable_things(world_, pawn_, usables_);
  }
  return usables_;
}

std::optional<BotChoice> BotSenses::use(const Usable& usable, LocalTarget target) {
  if (!ctx_.can_act || pawn_.combat.stunner.stunned() || !usable_legal(world_, pawn_, usable, target)) {
    return std::nullopt;
  }
  BotChoice choice;
  choice.use = BotUse{usable, target};
  return choice;
}

std::optional<PawnIntent> BotSenses::move_near(Cell goal, float radius) {
  if (!ctx_.can_act) return std::nullopt;
  const int count = gen_radial::num_cells_in_radius(radius);
  for (int i = 0; i < count; ++i) {
    const Cell c = goal + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (move_target_legal(ctx_, c)) return move_intent(c);
  }
  return std::nullopt;
}

std::optional<PawnIntent> BotSenses::keep_distance(const Pawn& threat, float distance_to_keep) {
  const Cell from = threat.position;
  float dx = static_cast<float>(pawn_.position.x - from.x);
  float dz = static_cast<float>(pawn_.position.z - from.z);
  const float length = std::sqrt(dx * dx + dz * dz);
  if (length > 0.0f) {
    dx /= length;
    dz /= length;
  } else {
    dx = 1.0f;
    dz = 0.0f;
  }
  const IntVec2 size = ctx_.map().size();
  const int x = std::clamp(from.x + static_cast<int>(std::lround(dx * distance_to_keep)), 0, size.x - 1);
  const int z = std::clamp(from.z + static_cast<int>(std::lround(dz * distance_to_keep)), 0, size.z - 1);
  return move_near(Cell(x, z), 3.0f);
}

bool BotSenses::keeps_aiming() {
  Thing* aim = pawn_.combat.stance.kind == StanceKind::Warmup ? pawn_.combat.stance.focus.thing : nullptr;
  if (aim == nullptr) return false;
  if (const Pawn* victim = as_pawn(*aim); victim != nullptr && !standing(victim)) return false;
  for (int slot = 0; slot < kMaxVerbSlots; ++slot) {
    const VerbSlot& verb = ctx_.verbs[static_cast<std::size_t>(slot)];
    if (verb.present && verb.ref == pawn_.combat.stance.verb) return attack_legal(ctx_, LocalTarget(aim), slot);
  }
  return false;
}

bool BotSenses::reachable(const Thing& target) const {
  return ctx_.map().reachability().can_reach(pawn_.position, LocalTarget(const_cast<Thing*>(&target)),
                                             PathEndMode::Touch, goto_parms(world_, pawn_));
}

std::optional<PawnIntent> BotSenses::advance(Thing& target, float within, int cells) {
  if (!ctx_.can_act) return std::nullopt;
  if (!reachable(target)) return breach();
  const std::optional<PawnPath> path =
      find_path_now(ctx_.map(), pawn_.position, LocalTarget(&target), PathEndMode::Touch, goto_parms(world_, pawn_));
  if (!path || !path->found() || path->nodes.size() < 2) return breach();
  const std::vector<Cell>& nodes = path->nodes;
  const int slot = main_verb_slot();
  const bool ranged = slot == kVerbSlotPrimary;
  const VerbRef verb = ranged ? ctx_.verbs[kVerbSlotPrimary].ref : VerbRef{};
  // Nodes run from the destination (index 0) back to the start.
  const int last = static_cast<int>(nodes.size()) - 2;
  int goal = std::max(last - cells + 1, 0);
  for (int i = last; i >= goal; --i) {
    const Cell c = nodes[static_cast<std::size_t>(i)];
    if (ranged && distance(c, target.position) <= within &&
        combat::can_hit_target_from(world_, pawn_, verb, c, LocalTarget(&target))) {
      goal = i;
      break;
    }
  }
  // A Move held to a cell still ahead on the path keeps its path.
  const PawnIntent& intent = pawn_.ai.intent;
  if (intent.kind == IntentKind::Move && intent.target.cell_of() != pawn_.position) {
    for (int i = last; i >= goal; --i) {
      if (nodes[static_cast<std::size_t>(i)] == intent.target.cell_of()) return std::nullopt;
    }
  }
  const Cell cell = nodes[static_cast<std::size_t>(goal)];
  if (std::optional<PawnIntent> step = move(cell)) return step;
  return move_near(cell, 2.9f);
}

std::optional<PawnIntent> BotSenses::breach() {
  for (const StructureInfo& info : targets().structures) {
    if (!info.path_blocker || info.relation == Relation::Friendly) continue;
    Thing& blocker = *info.thing;
    if (std::optional<PawnIntent> shot = attack(blocker, kVerbSlotPrimary)) return shot;
    if (std::optional<PawnIntent> blow = attack(blocker, kVerbSlotMelee)) return blow;
    return move_near(blocker.position, 2.9f);
  }
  return std::nullopt;
}

bool move_target_legal(const DecisionContext& ctx, Cell cell) {
  const Map& map = ctx.map();
  if (!cell.in_bounds(map.size()) || !gen_grid::standable(cell, map)) return false;
  if (const std::optional<AllowedArea>& area = ctx.self->allowed_area; area && !area->contains(cell)) return false;
  for (const Thing* thing : gen_grid::get_thing_list(cell, map)) {
    const Pawn* other = as_pawn(*thing);
    if (other != nullptr && other != ctx.pawn && !other->downed()) return false;
  }
  // Pawn_PathFollower.StartPath fails a Goto to a cell a friendly pawn
  // reserved as its destination, and the job tracker then waits 250 ticks.
  if (cell != ctx.pawn->position && !map.pawn_destination_reservation_manager().can_reserve(cell, *ctx.pawn)) {
    return false;
  }
  const TraverseParms parms =
      TraverseParms::for_pawn(*ctx.world, *ctx.pawn, Danger::Deadly, TraverseMode::ByPawn, false);
  return map.reachability().can_reach(ctx.pawn->position, LocalTarget(cell), PathEndMode::OnCell, parms);
}

std::unique_ptr<Bot> make_bot(std::string_view name) {
  if (name == "rush") return std::make_unique<RushBot>();
  if (name == "hold") return std::make_unique<HoldBot>();
  if (name == "range") return std::make_unique<RangeBot>();
  if (name == "focus") return std::make_unique<FocusBot>();
  if (name == "killbox_camper") return std::make_unique<KillboxCamperBot>();
  if (name == "door_peeker") return std::make_unique<DoorPeekerBot>();
  if (name == "deathball_focus") return std::make_unique<DeathballFocusBot>();
  if (name == "stagger_kiter") return std::make_unique<StaggerKiterBot>();
  if (bot_needs_combat_extended(name)) return make_ce_bot(name);
  throw std::invalid_argument("unknown bot: " + std::string(name));
}

std::span<const std::string_view> bot_names() { return kBotNames; }

std::span<const std::string_view> ce_bot_names() { return kCeBotNames; }

bool bot_needs_combat_extended(std::string_view name) { return std::ranges::find(kCeBotNames, name) != kCeBotNames.end(); }

}  // namespace rwsim::env
