#include "rwsim/env/candidates.hpp"

#include <algorithm>
#include <stdexcept>

#include "ce_features.hpp"
#include "env_internal.hpp"
#include "shared_work.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/env/rng_purposes.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/vacuum_grid.hpp"

namespace rwsim::env {

std::string_view generator_name(Generator generator) {
  switch (generator) {
    case Generator::Current: return "current";
    case Generator::Cover: return "cover";
    case Generator::FiringLine: return "firing_line";
    case Generator::Peek: return "peek";
    case Generator::Kite: return "kite";
    case Generator::Support: return "support";
    case Generator::Crossfire: return "crossfire";
    case Generator::Breach: return "breach";
    case Generator::Retreat: return "retreat";
    case Generator::Guard: return "guard";
    case Generator::Objective: return "objective";
    case Generator::Random: return "random";
  }
  throw std::logic_error("unknown candidate generator");
}

namespace {

using PoolCell = CandidateScratch::PoolCell;

// How many rows each generator may add, in generator order after Current.
constexpr std::array<int, kCandidateGenerators> kQuota{1, 4, 4, 3, 3, 2, 2, 3, 3, 2, 2, 3};
// Ranked cells kept per generator: enough to step past cells other
// generators took first.
constexpr std::size_t kRankedPerGenerator = 8;

struct Threat {
  Pawn* pawn = nullptr;
  // The threat's primary ranged verb with its data against the deciding pawn.
  std::optional<combat::VerbInfo> verb;
  // The deciding pawn's primary ranged verb against the threat.
  std::optional<combat::VerbInfo> my_verb;
  // The threat's reach: its ranged verb's range, else melee reach.
  float range = 0.0f;
  // Lines of sight and cover from the threat's cell.
  detail::SightView view;
};

// A teammate in melee with an enemy, for the Support generator.
struct MeleeFight {
  const Pawn* ally = nullptr;
  const Pawn* enemy = nullptr;
  // Lines of sight from the enemy's cell.
  detail::SightView view;

  bool supports_from(Cell cell, bool combat_extended) const {
    if (combat::intercept_chance_factor_from_distance(cell.to_vector3_shifted(), ally->position) != 0.0f) return false;
    if (cell.distance_to_squared(enemy->position) <= ally->position.distance_to_squared(enemy->position)) return false;
    // CE can hit a close teammate even inside vanilla's five-cell protection.
    if (!combat_extended || ally->position == enemy->position) return true;
    const auto line = gen_sight::points_on_line_of_sight(cell, enemy->position);
    return std::ranges::find(line, ally->position) == line.end();
  }
};

struct Turret {
  const StructureInfo* info = nullptr;
  VerbRef verb;
  float range = 0.0f;
};

class Generation {
 public:
  Generation(const DecisionContext& ctx, const Targets& targets, CandidateScratch& scratch,
             std::optional<std::span<const Cell>> override_random = std::nullopt)
      : ctx_(ctx),
        targets_(targets),
        scratch_(scratch),
        world_(*ctx.world),
        map_(ctx.map()),
        me_(*ctx.pawn),
        override_random_(override_random),
        crossfire_refs_(scratch.crossfire_refs),
        objectives_(scratch.objectives),
        ranked_(scratch.ranked_lists) {}

  void run(std::vector<Candidate>& out);

 private:
  void collect_threats();
  void collect_turrets();
  void build_pool();
  bool seen(const PoolCell& cell, int threat) const { return (cell.seen_by & (1u << threat)) != 0; }
  // A pool cell's threat view: seen and cover, computed now for a far cell.
  PoolCell view_of(Cell c) const;
  const PoolCell* pool_cell(Cell c) const;

  // Ranks the pool cells the score accepts (score high first, then travel
  // low, then pool order) into ranked_[generator].
  template <class Score>
  void rank(Generator generator, bool near_only, Score score);
  void rank_list(Generator generator, std::vector<int> pool_indices);

  void cover();
  void firing_line();
  void peek();
  void kite();
  void support();
  void crossfire();
  void breach();
  void retreat();
  void guard();
  void objective();
  void random();

  // The turret's attack verb can hit the cell from the turret
  // (Verb.CanHitTargetFrom: range, minimum range, shot line).
  bool in_turret_arc(const Turret& turret, Cell c) const {
    const Building* b = as_building(*turret.info->thing);
    return b != nullptr && c.distance_to(b->position) <= turret.range &&
           detail::turret_can_hit_cell(ctx_, *b, turret.verb, turret.range, c);
  }
  void select(std::vector<Candidate>& out);
  void features(Candidate& candidate) const;
  // A Combat Extended launch verb under its ruleset: its hit chances are
  // CE's estimate (combat::ce::burst_hit_chance), not ShotReport's.
  bool ce_gun(const combat::VerbInfo& verb) const {
    return world_.ruleset() == Ruleset::CombatExtended && verb.properties->is_ce_launch_verb();
  }

  const DecisionContext& ctx_;
  const Targets& targets_;
  CandidateScratch& scratch_;
  World& world_;
  const Map& map_;
  Pawn& me_;
  std::optional<std::span<const Cell>> override_random_;
  const VerbSlot* ranged_ = nullptr;
  std::vector<Threat> threats_;
  std::vector<MeleeFight> fights_;
  std::vector<Turret> turrets_;
  // The crossfire target and the cells its firing lines come from.
  Pawn* crossfire_target_ = nullptr;
  std::vector<Cell>& crossfire_refs_;
  std::vector<Cell>& objectives_;
  // Lines of sight from each active enemy row's cell, in row order.
  std::vector<detail::SightView> enemy_views_;
  std::array<std::vector<int>, kCandidateGenerators>& ranked_;
};

void Generation::collect_threats() {
  threats_.clear();
  for (Pawn* enemy : ctx_.enemies) {
    if (!attack_target_available(world_, *enemy)) continue;
    if (static_cast<int>(threats_.size()) >= kCandidateThreats) break;
    Threat threat;
    threat.pawn = enemy;
    threat.range = 1.42f;
    threat.view = detail::SightView(ctx_, enemy->position);
    if (const std::optional<VerbRef> ref = detail::observed_weapon_verb(world_, *enemy)) {
      const std::optional<combat::VerbInfo> info = combat::verb_info(world_, *enemy, *ref, LocalTarget(&me_));
      if (info && info->properties->ranged()) {
        threat.verb = info;
        threat.range = info->effective_range;
      }
    }
    if (ranged_ != nullptr) {
      threat.my_verb = combat::verb_info(world_, me_, ranged_->ref, LocalTarget(enemy));
    }
    threats_.push_back(threat);
  }
}

void Generation::collect_turrets() {
  turrets_.clear();
  for (const StructureInfo& info : targets_.structures) {
    const Building* b = as_building(*info.thing);
    if (!info.turret || b == nullptr || info.relation == Relation::Neutral || !detail::turret_can_fire(world_, *b)) {
      continue;
    }
    turrets_.push_back({&info, combat::turret_attack_verb(world_, *b), combat::turret_effective_range(world_, *b)});
  }
}

PoolCell Generation::view_of(Cell c) const {
  PoolCell cell;
  cell.cell = c;
  cell.travel = ctx_.travel_ticks(c);
  cell.distance = c.distance_to(me_.position);
  for (std::size_t k = 0; k < threats_.size(); ++k) {
    const detail::SightView& view = threats_[k].view;
    if (view.sees(c)) {
      cell.seen_by = static_cast<std::uint8_t>(cell.seen_by | (1u << k));
      cell.cover[k] = view.cover_at(c);
    } else {
      cell.cover[k] = 1.0f;
    }
  }
  return cell;
}

const PoolCell* Generation::pool_cell(Cell c) const {
  if (!c.in_bounds(map_.size())) return nullptr;
  const int index = scratch_.lookup_pool_index(static_cast<std::size_t>(map_.cell_indices().cell_to_index(c)));
  return index >= 0 ? &scratch_.pool[static_cast<std::size_t>(index)] : nullptr;
}

void Generation::build_pool() {
  scratch_.pool.clear();
  const CellIndices& indices = map_.cell_indices();
  scratch_.reset_pool_index(static_cast<std::size_t>(indices.num_grid_cells()));
  const std::optional<AllowedArea>& area = ctx_.self->allowed_area;

  const auto visit_index = [&](int index, Cell c) {
    const int travel = ctx_.travel[static_cast<std::size_t>(index)];
    if (travel < 0) return;
    if (!gen_grid::standable(c, map_)) return;
    if (area && !area->contains(c)) return;
    const Pawn* occupant = gen_grid::get_first_pawn(c, map_);
    if (occupant != nullptr && occupant != &me_ && !occupant->downed() &&
        !hidden_by_invisibility(world_, me_, *occupant)) {
      return;
    }
    const float distance = c.distance_to(me_.position);
    scratch_.set_pool_index(static_cast<std::size_t>(index), static_cast<int>(scratch_.pool.size()));
    if (distance <= kCandidateRadius) {
      PoolCell cell = view_of(c);
      cell.near = true;
      scratch_.pool.push_back(cell);
    } else {
      PoolCell cell;
      cell.cell = c;
      cell.travel = travel;
      cell.distance = distance;
      scratch_.pool.push_back(cell);
    }
  };

  if (ctx_.travel_map == &map_ && ctx_.travel_map_size == map_.size()) {
    if (ctx_.travel_box.empty()) return;
    const int sx = indices.size_x();
    const int x0 = std::max(0, ctx_.travel_box.min_x);
    const int x1 = std::min(sx - 1, ctx_.travel_box.max_x);
    const int z0 = std::max(0, ctx_.travel_box.min_z);
    const int z1 = std::min(indices.size_z() - 1, ctx_.travel_box.max_z);
    for (int z = z0; z <= z1; ++z) {
      const int row = z * sx;
      for (int x = x0; x <= x1; ++x) {
        visit_index(row + x, Cell{x, z});
      }
    }
  } else {
    for (int index = 0; index < indices.num_grid_cells(); ++index) {
      visit_index(index, indices.index_to_cell(index));
    }
  }
}

template <class Score>
void Generation::rank(Generator generator, bool near_only, Score score) {
  std::vector<std::pair<float, int>>& ranked = scratch_.ranked;
  ranked.clear();
  for (std::size_t i = 0; i < scratch_.pool.size(); ++i) {
    const PoolCell& cell = scratch_.pool[i];
    if ((near_only && !cell.near) || cell.cell == me_.position) continue;
    const std::optional<float> value = score(cell);
    if (value) ranked.emplace_back(*value, static_cast<int>(i));
  }
  // The first cells a stable sort by score and travel would give: pool order
  // breaks the remaining ties, so the order is total and a partial sort of
  // the kept cells gives them exactly.
  const std::size_t keep = std::min(ranked.size(), kRankedPerGenerator);
  std::partial_sort(ranked.begin(), ranked.begin() + static_cast<std::ptrdiff_t>(keep), ranked.end(),
                    [&](const auto& a, const auto& b) {
                      if (a.first != b.first) return a.first > b.first;
                      const int ta = scratch_.pool[static_cast<std::size_t>(a.second)].travel;
                      const int tb = scratch_.pool[static_cast<std::size_t>(b.second)].travel;
                      return ta != tb ? ta < tb : a.second < b.second;
                    });
  std::vector<int>& list = ranked_[static_cast<std::size_t>(generator)];
  list.clear();
  list.reserve(keep);
  for (std::size_t i = 0; i < keep; ++i) list.push_back(ranked[i].second);
}

void Generation::rank_list(Generator generator, std::vector<int> pool_indices) {
  ranked_[static_cast<std::size_t>(generator)] = std::move(pool_indices);
}

void Generation::cover() {
  if (threats_.empty()) return;
  // Cover that still sees a threat ranks above hidden cells.
  rank(Generator::Cover, true, [&](const PoolCell& cell) -> std::optional<float> {
    float total = 0.0f;
    for (std::size_t k = 0; k < threats_.size(); ++k) total += cell.cover[k];
    return total / static_cast<float>(threats_.size()) + (cell.seen_by != 0 ? 0.5f : 0.0f);
  });
}

void Generation::firing_line() {
  if (ranged_ == nullptr || threats_.empty()) return;
  const detail::WeaponSummary weapon = detail::weapon_summary(ctx_, me_);
  // The distance band where the weapon is most accurate (VerbProperties
  // accuracyTouch, Short, Medium and Long hold at 3, 12, 25 and 40 cells).
  const std::array<std::pair<float, float>, 4> bands{{{3.0f, weapon.accuracy_touch},
                                                      {12.0f, weapon.accuracy_short},
                                                      {25.0f, weapon.accuracy_medium},
                                                      {40.0f, weapon.accuracy_long}}};
  float ideal = 3.0f;
  float best_accuracy = -1.0f;
  for (const auto& [distance, accuracy] : bands) {
    if (distance <= weapon.range + 3.0f && accuracy > best_accuracy) {
      best_accuracy = accuracy;
      ideal = mathf::min(distance, weapon.range);
    }
  }
  rank(Generator::FiringLine, true, [&](const PoolCell& cell) -> std::optional<float> {
    std::optional<float> best;
    for (std::size_t k = 0; k < threats_.size(); ++k) {
      if (!seen(cell, static_cast<int>(k)) || !threats_[k].my_verb) continue;
      const float distance = cell.cell.distance_to(threats_[k].pawn->position);
      if (distance > threats_[k].my_verb->effective_range || distance < threats_[k].my_verb->effective_min_range) continue;
      const float block = calculate_overall_block_chance(LocalTarget(threats_[k].pawn), cell.cell, map_);
      const float value = (1.0f - mathf::abs(distance - ideal) / mathf::max(weapon.range, 1.0f)) * (1.0f - block);
      if (!best || value > *best) best = value;
    }
    return best;
  });
}

void Generation::peek() {
  if (threats_.empty()) return;
  rank(Generator::Peek, true, [&](const PoolCell& cell) -> std::optional<float> {
    if (cell.seen_by != 0) return std::nullopt;
    float best = -1.0f;
    for (const Cell offset : gen_adj::kAdjacentCells) {
      const Cell next = cell.cell + offset;
      if (!next.in_bounds(map_.size())) continue;
      int sees = 0;
      bool through_door = false;
      if (const Building* door = gen_grid::get_door(next, map_)) {
        if (!pawn_can_open(world_, *door, me_)) continue;
        // Standing in the doorway opens the door: the line starts past it.
        for (const Threat& threat : threats_) {
          if (gen_sight::line_of_sight(next, threat.pawn->position, map_, true)) ++sees;
        }
        through_door = true;
      } else if (const PoolCell* step = pool_cell(next); step != nullptr && step->near) {
        for (std::size_t k = 0; k < threats_.size(); ++k) sees += seen(*step, static_cast<int>(k)) ? 1 : 0;
      }
      if (sees > 0) best = mathf::max(best, static_cast<float>(sees) + (through_door ? 0.5f : 0.0f));
    }
    if (best < 0.0f) return std::nullopt;
    return best;
  });
}

void Generation::kite() {
  if (ranged_ == nullptr || threats_.empty() || !threats_.front().my_verb) return;
  const Threat& threat = threats_.front();
  const float my_range = threat.my_verb->effective_range;
  if (my_range <= 0.0f) return;
  rank(Generator::Kite, true, [&](const PoolCell& cell) -> std::optional<float> {
    if (!seen(cell, 0)) return std::nullopt;
    const float distance = cell.cell.distance_to(threat.pawn->position);
    if (distance > my_range || distance < threat.my_verb->effective_min_range) return std::nullopt;
    // Outside the threat's reach first; else as far as the pawn's range allows.
    return (distance > threat.range ? 1.0f : 0.0f) + distance / my_range;
  });
}

void Generation::support() {
  if (ranged_ == nullptr) return;
  fights_.clear();
  for (const Pawn* ally : ctx_.teammates) {
    if (ally->downed()) continue;
    const detail::WeaponSummary weapon = detail::weapon_summary(ctx_, *ally);
    const JobDef* job = cur_job_def(*ally);
    if (weapon.ranged && (job == nullptr || job->def_name != "AttackMelee")) continue;
    const Pawn* enemy = nullptr;
    if (const Thing* aim = detail::aim_target(*ally)) {
      if (const Pawn* aimed = as_pawn(*aim); aimed != nullptr && std::ranges::find(ctx_.enemies, aimed) != ctx_.enemies.end()) {
        enemy = aimed;
      }
    }
    if (enemy == nullptr) {
      for (const Pawn* candidate : ctx_.enemies) {
        if (attack_target_available(world_, *candidate) &&
            candidate->position.adjacent_to_8way_or_inside(ally->position)) {
          enemy = candidate;
          break;
        }
      }
    }
    if (enemy && attack_target_available(world_, *enemy)) {
      fights_.push_back({ally, enemy, detail::SightView(ctx_, enemy->position)});
    }
  }
  if (fights_.empty()) return;
  rank(Generator::Support, true, [&](const PoolCell& cell) -> std::optional<float> {
    for (const MeleeFight& fight : fights_) {
      const Cell enemy = fight.enemy->position;
      if (!fight.supports_from(cell.cell, ctx_.combat_extended)) continue;
      if (cell.cell.distance_to(enemy) > ranged_->info.effective_range) continue;
      if (!fight.view.sees(cell.cell)) continue;
      return 1.0f;
    }
    return std::nullopt;
  });
}

void Generation::crossfire() {
  crossfire_target_ = nullptr;
  crossfire_refs_.clear();
  int best_count = 0;
  for (Pawn* enemy : ctx_.enemies) {
    if (!attack_target_available(world_, *enemy)) continue;
    int count = 0;
    for (const Pawn* ally : ctx_.teammates) {
      if (detail::teammate_target(ctx_, *ally) == enemy) ++count;
    }
    if (count > best_count) {
      best_count = count;
      crossfire_target_ = enemy;
    }
  }
  if (crossfire_target_ != nullptr) {
    for (const Pawn* ally : ctx_.teammates) {
      if (detail::teammate_target(ctx_, *ally) == crossfire_target_) crossfire_refs_.push_back(ally->position);
    }
  } else if (!threats_.empty()) {
    crossfire_target_ = threats_.front().pawn;
    crossfire_refs_.push_back(me_.position);
  }
  if (crossfire_target_ == nullptr) return;
  const Cell target = crossfire_target_->position;
  const detail::SightView target_view(ctx_, target);
  float reach = kCandidateRadius;
  float min_reach = 0.0f;
  if (ranged_ != nullptr) {
    // The verb's ranges against this target: an adjacent standing hostile is
    // inside a projectile verb's minimum range (VerbProperties.EffectiveMinRange).
    const std::optional<combat::VerbInfo> info =
        combat::verb_info(world_, me_, ranged_->ref, LocalTarget(crossfire_target_));
    if (!info) return;
    reach = info->effective_range;
    min_reach = info->effective_min_range;
  }
  std::vector<float> ref_angles;
  ref_angles.reserve(crossfire_refs_.size());
  for (const Cell ref : crossfire_refs_) ref_angles.push_back((ref - target).angle_flat());
  rank(Generator::Crossfire, true, [&](const PoolCell& cell) -> std::optional<float> {
    const float distance = cell.cell.distance_to(target);
    if (distance > reach || distance < min_reach || !target_view.sees(cell.cell)) {
      return std::nullopt;
    }
    const float angle = (cell.cell - target).angle_flat();
    float smallest = 180.0f;
    for (const float ref_angle : ref_angles) {
      float delta = mathf::abs(angle - ref_angle);
      if (delta > 180.0f) delta = 360.0f - delta;
      smallest = mathf::min(smallest, delta);
    }
    return smallest;
  });
}

void Generation::breach() {
  std::array<std::vector<std::pair<float, int>>, 3> kinds;
  for (std::size_t i = 0; i < scratch_.pool.size(); ++i) {
    const PoolCell& cell = scratch_.pool[i];
    if (!cell.near || cell.cell == me_.position) continue;
    for (const Cell offset : gen_adj::kCardinalDirections) {
      const Cell next = cell.cell + offset;
      if (!next.in_bounds(map_.size())) continue;
      const Building* edifice = map_.edifice_grid()[next];
      if (edifice == nullptr) continue;
      const auto found = std::ranges::find_if(targets_.structures, [&](const StructureInfo& s) { return s.thing == edifice; });
      if (found == targets_.structures.end()) continue;
      if (found->path_blocker || (found->door && found->relation == Relation::Hostile)) {
        kinds[0].emplace_back(-static_cast<float>(cell.travel), static_cast<int>(i));
        break;
      }
    }
    for (const Turret& turret : turrets_) {
      const Cell at = turret.info->thing->position;
      const float distance = cell.cell.distance_to(at);
      if (distance > turret.range + 2.0f) continue;
      const bool in_arc = in_turret_arc(turret, cell.cell);
      if (turret.info->relation == Relation::Hostile) {
        if (!in_arc) kinds[1].emplace_back(-distance, static_cast<int>(i));
      } else if (in_arc) {
        kinds[2].emplace_back(static_cast<float>(cell.seen_by != 0) - distance * 0.01f, static_cast<int>(i));
      }
    }
  }
  // Each kind in the order a stable sort by score gives: the cells were added
  // in pool order, so the pool index breaks ties (equal pairs are the same
  // cell) and the order is total. Only the ranks the round robin reads are
  // sorted, a growing prefix at a time.
  const auto before = [](const std::pair<float, int>& a, const std::pair<float, int>& b) {
    return a.first != b.first ? a.first > b.first : a.second < b.second;
  };
  std::array<std::size_t, 3> sorted{};
  std::vector<int> list;
  for (std::size_t rank_index = 0; list.size() < kRankedPerGenerator; ++rank_index) {
    bool any = false;
    for (std::size_t k = 0; k < kinds.size(); ++k) {
      std::vector<std::pair<float, int>>& kind = kinds[k];
      if (rank_index >= kind.size()) continue;
      if (rank_index >= sorted[k]) {
        const std::size_t next = std::min(kind.size(), std::max({rank_index + 1, 2 * sorted[k], kRankedPerGenerator}));
        std::partial_sort(kind.begin() + static_cast<std::ptrdiff_t>(sorted[k]),
                          kind.begin() + static_cast<std::ptrdiff_t>(next), kind.end(), before);
        sorted[k] = next;
      }
      any = true;
      const int index = kind[rank_index].second;
      if (std::ranges::find(list, index) == list.end()) list.push_back(index);
    }
    if (!any) break;
  }
  rank_list(Generator::Breach, std::move(list));
}

void Generation::retreat() {
  if (threats_.empty()) return;
  const auto nearest_threat = [&](Cell c) {
    float nearest = 1e9f;
    for (const Threat& threat : threats_) nearest = mathf::min(nearest, c.distance_to(threat.pawn->position));
    return nearest;
  };
  const float here = nearest_threat(me_.position);
  rank(Generator::Retreat, true, [&](const PoolCell& cell) -> std::optional<float> {
    const float away = nearest_threat(cell.cell);
    if (away <= here) return std::nullopt;
    return away + (cell.seen_by == 0 ? 4.0f : 0.0f) - static_cast<float>(cell.travel) * 0.002f;
  });
}

void Generation::guard() {
  std::vector<const Pawn*> guarded;
  for (std::size_t i = 0; i < ctx_.teammates.size(); ++i) {
    const Pawn* ally = ctx_.teammates[i];
    const Participant* participant = ctx_.teammate_participant(i);
    if (participant != nullptr && (participant->vip_value > 0.0f || participant->is_carrying_objective)) {
      guarded.push_back(ally);
    }
  }
  if (guarded.empty()) {
    for (const Pawn* ally : ctx_.teammates) {
      if (ally->downed()) guarded.push_back(ally);
    }
  }
  if (guarded.empty()) return;
  rank(Generator::Guard, true, [&](const PoolCell& cell) -> std::optional<float> {
    for (const Pawn* ally : guarded) {
      if (!cell.cell.in_hor_dist_of(ally->position, 2.0f)) continue;
      float toward = 0.0f;
      if (!threats_.empty()) toward = -cell.cell.distance_to(threats_.front().pawn->position);
      return toward - static_cast<float>(cell.travel) * 0.001f;
    }
    return std::nullopt;
  });
}

void Generation::objective() {
  objectives_ = ctx_.objective_cells();
  if (objectives_.empty()) return;
  const auto distance_to_objective = [&](Cell c) {
    float nearest = 1e9f;
    for (const Cell o : objectives_) nearest = mathf::min(nearest, c.distance_to(o));
    return nearest;
  };
  const float here = distance_to_objective(me_.position);
  rank(Generator::Objective, false, [&](const PoolCell& cell) -> std::optional<float> {
    const float distance = distance_to_objective(cell.cell);
    if (distance >= here) return std::nullopt;
    return -distance;
  });
  std::vector<int>& list = ranked_[static_cast<std::size_t>(Generator::Objective)];
  if (list.empty()) return;
  // Half as far along: the progressing cell nearest the midpoint.
  const Cell best = scratch_.pool[static_cast<std::size_t>(list.front())].cell;
  const Cell middle((me_.position.x + best.x) / 2, (me_.position.z + best.z) / 2);
  int half = -1;
  int half_distance = 0;
  for (std::size_t i = 0; i < scratch_.pool.size(); ++i) {
    const PoolCell& cell = scratch_.pool[i];
    if (cell.cell == me_.position || cell.cell == best || distance_to_objective(cell.cell) >= here) continue;
    const int distance = cell.cell.distance_to_squared(middle);
    if (half < 0 || distance < half_distance) {
      half = static_cast<int>(i);
      half_distance = distance;
    }
  }
  if (half >= 0) {
    std::erase(list, half);
    list.insert(list.begin() + 1, half);
  }
}

void Generation::random() {
  std::vector<int> list;
  if (scratch_.pool.size() <= 1) return;
  if (override_random_.has_value()) {
    for (const Cell cell : *override_random_) {
      if (cell == me_.position || !cell.in_bounds(map_.size())) continue;
      const int idx = scratch_.lookup_pool_index(static_cast<std::size_t>(map_.cell_indices().cell_to_index(cell)));
      if (idx >= 0 && std::ranges::find(list, idx) == list.end()) list.push_back(idx);
    }
    rank_list(Generator::Random, std::move(list));
    return;
  }
  Rand rand = world_.rand(rng_purpose::kEnvRandomCandidates, me_.id);
  for (std::size_t draw = 0; draw < kRankedPerGenerator; ++draw) {
    const int index = rand.range(0, static_cast<int>(scratch_.pool.size()));
    if (scratch_.pool[static_cast<std::size_t>(index)].cell == me_.position) continue;
    if (std::ranges::find(list, index) == list.end()) list.push_back(index);
  }
  rank_list(Generator::Random, std::move(list));
}

void Generation::select(std::vector<Candidate>& out) {
  const int cap = std::clamp(ctx_.tier().max_candidates, 1, kMaxCandidates);
  const VacuumGrid* vacuum = map_.vacuum();
  if (cap > 1 && vacuum != nullptr && vacuum->at(me_.position) >= kVacuumExposureThreshold &&
      health::first_hediff_of_def(me_, world_.pack().get<HediffDef>("VacuumExposure")) != nullptr &&
      harmed_by_vacuum(me_)) {
    // The pool includes the entire travel flood, including cells outside
    // the near-cover radius. Give breathable air one of the retreat slots.
    const PoolCell* refuge = nullptr;
    for (const PoolCell& cell : scratch_.pool) {
      if ((refuge == nullptr || cell.travel < refuge->travel) && vacuum->at(cell.cell) < kVacuumExposureThreshold) {
        refuge = &cell;
      }
    }
    if (refuge != nullptr) {
      Candidate candidate;
      candidate.cell = refuge->cell;
      candidate.generator = Generator::Retreat;
      candidate.generators = generator_bit(Generator::Retreat);
      out.push_back(candidate);
    }
  }
  std::array<std::size_t, kCandidateGenerators> next{};
  std::array<int, kCandidateGenerators> taken{};
  if (out.size() > 1) taken[static_cast<std::size_t>(Generator::Retreat)] = 1;
  while (static_cast<int>(out.size()) < cap) {
    bool any = false;
    for (int g = 1; g < kCandidateGenerators && static_cast<int>(out.size()) < cap; ++g) {
      const std::size_t gi = static_cast<std::size_t>(g);
      if (taken[gi] >= kQuota[gi]) continue;
      const std::vector<int>& list = ranked_[gi];
      while (next[gi] < list.size()) {
        const Cell c = scratch_.pool[static_cast<std::size_t>(list[next[gi]++])].cell;
        const auto row = std::ranges::find_if(out, [&](const Candidate& candidate) { return candidate.cell == c; });
        const Generator generator = static_cast<Generator>(g);
        if (row != out.end()) {
          row->generators = static_cast<std::uint16_t>(row->generators | generator_bit(generator));
          continue;
        }
        Candidate candidate;
        candidate.cell = c;
        candidate.generator = generator;
        candidate.generators = generator_bit(generator);
        out.push_back(candidate);
        ++taken[gi];
        any = true;
        break;
      }
    }
    if (!any) break;
  }
}

void Generation::features(Candidate& candidate) const {
  const Cell c = candidate.cell;
  candidate.travel_ticks = mathf::max(ctx_.travel_ticks(c), 0);
  const PoolCell* pooled = pool_cell(c);
  const PoolCell view = pooled != nullptr && pooled->near ? *pooled : view_of(c);
  if (!threats_.empty()) {
    float total = 0.0f;
    for (std::size_t k = 0; k < threats_.size(); ++k) total += view.cover[k];
    candidate.cover = total / static_cast<float>(threats_.size());
  }
  std::size_t standing = 0;
  for (const Pawn* enemy : ctx_.enemies) {
    if (!attack_target_available(world_, *enemy)) continue;
    if (enemy_views_[standing++].sees(c)) ++candidate.enemy_los;
    const float distance = c.distance_to(enemy->position);
    if (candidate.nearest_enemy_distance < 0.0f || distance < candidate.nearest_enemy_distance) {
      candidate.nearest_enemy_distance = distance;
    }
  }
  for (std::size_t k = 0; k < threats_.size(); ++k) {
    const Threat& threat = threats_[k];
    const float distance = c.distance_to(threat.pawn->position);
    if (threat.my_verb) {
      // The game's line from the cell (Verb.TryFindShootLineFromTo), then the
      // chance: under Combat Extended a CE gun's is CE's estimate from the
      // cell in the gun's aim mode, else ShotReport's.
      const combat::VerbInfo& verb = *threat.my_verb;
      const LocalTarget target(threat.pawn);
      if (ce_gun(verb)) {
        if (find_shoot_line_from_to(world_, me_, c, target, *verb.properties, verb.effective_range,
                                    verb.effective_min_range)) {
          candidate.my_hit_chance = mathf::max(
              candidate.my_hit_chance,
              combat::ce::burst_hit_chance(world_, me_, verb.ref, detail::current_aim_mode(world_, verb.ref), c,
                                           *threat.pawn, threat.pawn->position,
                                           combat::ce::bounds_for(world_, threat.pawn),
                                           combat::ce::collision_vertical(world_, threat.pawn)));
          if (distance > threat.range) candidate.range_advantage = true;
        }
      } else {
        const ShotReport mine = hit_report_for(world_, me_, c, target, threat.pawn->position, *verb.properties,
                                               verb.equipment_source, verb.effective_range, verb.effective_min_range);
        if (mine.shoot_line.is_valid()) {
          candidate.my_hit_chance = mathf::max(candidate.my_hit_chance, mine.total_estimated_hit_chance);
          if (distance > threat.range) candidate.range_advantage = true;
        }
      }
    }
    if (threat.verb) {
      const combat::VerbInfo& verb = *threat.verb;
      if (ce_gun(verb)) {
        // CE's estimate at the deciding pawn crouched on the cell as it
        // would hold or shoot there (Wait_Combat and AttackStatic are CE's
        // crouch jobs: a humanlike rises only to the cover around it), on
        // the line to ShotReport's geometry: the pawn itself on its own
        // cell, else the cell.
        const LocalTarget placed = c == me_.position ? LocalTarget(&me_) : LocalTarget(c);
        if (find_shoot_line_from_to(world_, *threat.pawn, threat.pawn->position, placed, *verb.properties,
                                    verb.effective_range, verb.effective_min_range)) {
          const bool crouches = race_props(me_).humanlike() && !me_.downed();
          const combat::ce::CollisionVertical body =
              combat::ce::pawn_collision_vertical(world_, me_, &map_, c, crouches);
          const float width = combat::ce::collision_width(world_, me_);
          const Bounds box(c.to_vector3_shifted(),
                           Vector3(width, body.height_range.max - body.height_range.min, width));
          candidate.their_hit_chance = mathf::max(
              candidate.their_hit_chance,
              combat::ce::burst_hit_chance(world_, *threat.pawn, verb.ref,
                                           detail::current_aim_mode(world_, verb.ref), threat.pawn->position, me_, c,
                                           box, body));
        }
      } else {
        const ShotReport theirs = hit_report_for(world_, *threat.pawn, threat.pawn->position, LocalTarget(&me_), c,
                                                 *verb.properties, verb.equipment_source, verb.effective_range,
                                                 verb.effective_min_range);
        if (theirs.shoot_line.is_valid()) {
          candidate.their_hit_chance = mathf::max(candidate.their_hit_chance, theirs.total_estimated_hit_chance);
        }
      }
    }
  }
  if (crossfire_target_ != nullptr && !crossfire_refs_.empty()) {
    const Cell target = crossfire_target_->position;
    const float angle = (c - target).angle_flat();
    float smallest = 180.0f;
    for (const Cell ref : crossfire_refs_) {
      float delta = mathf::abs(angle - (ref - target).angle_flat());
      if (delta > 180.0f) delta = 360.0f - delta;
      smallest = mathf::min(smallest, delta);
    }
    candidate.crossfire_angle = smallest;
  }
  for (const MeleeFight& fight : fights_) {
    if (fight.supports_from(c, ctx_.combat_extended)) {
      candidate.friendly_fire_free = true;
      break;
    }
  }
  for (const Turret& turret : turrets_) {
    if (!in_turret_arc(turret, c)) continue;
    if (turret.info->relation == Relation::Friendly) candidate.in_friendly_turret_arc = true;
    if (turret.info->relation == Relation::Hostile) candidate.in_hostile_turret_arc = true;
  }
  for (const Cell offset : gen_adj::kCardinalDirections) {
    const Cell next = c + offset;
    if (!next.in_bounds(map_.size())) continue;
    const Building* edifice = map_.edifice_grid()[next];
    if (edifice == nullptr) continue;
    if (edifice->door.has_value()) {
      const Relation relation = relation_of(ctx_, *edifice);
      if (relation == Relation::Friendly) candidate.adjacent_to_friendly_door = true;
      if (relation == Relation::Hostile) {
        candidate.adjacent_to_hostile_door = true;
        candidate.adjacent_to_breach = true;
      }
    }
    const auto found = std::ranges::find_if(targets_.structures, [&](const StructureInfo& s) { return s.thing == edifice; });
    if (found != targets_.structures.end() && found->path_blocker) candidate.adjacent_to_breach = true;
  }
  for (std::size_t i = 0; i < ctx_.teammates.size(); ++i) {
    const Pawn* ally = ctx_.teammates[i];
    const float distance = c.distance_to(ally->position);
    if (candidate.nearest_teammate_distance < 0.0f || distance < candidate.nearest_teammate_distance) {
      candidate.nearest_teammate_distance = distance;
    }
    const Participant* participant = ctx_.teammate_participant(i);
    if (participant != nullptr && (participant->vip_value > 0.0f || participant->is_carrying_objective) &&
        (candidate.nearest_vip_distance < 0.0f || distance < candidate.nearest_vip_distance)) {
      candidate.nearest_vip_distance = distance;
    }
    if (ally->ai.intent.kind == IntentKind::Move && detail::intent_visible(ctx_, participant) &&
        detail::target_cell(ally->ai.intent.target) == c) {
      candidate.reserved = true;
    }
  }
  for (const Cell o : objectives_) {
    const float distance = c.distance_to(o);
    if (candidate.objective_distance < 0.0f || distance < candidate.objective_distance) candidate.objective_distance = distance;
  }
  const Pawn* reserver = map_.pawn_destination_reservation_manager().reserver_of(c);
  if (reserver != nullptr && reserver != &me_) candidate.reserved = true;
  candidate.avoid_weight = map_.avoid_grid()[c];
}

void Generation::run(std::vector<Candidate>& out) {
  out.clear();
  if (!me_.spawned) return;
  // Regenerate a dirty AvoidGrid (e.g. right after a wall or turret is destroyed)
  // so candidate.avoid_weight matches RimWorld's AvoidGrid.Grid.
  ctx_.world->map().avoid_grid().grid();
  for (std::vector<int>& list : ranked_) list.clear();
  const VerbSlot& primary = ctx_.verbs[kVerbSlotPrimary];
  ranged_ = primary.present && !primary.melee ? &primary : nullptr;
  collect_threats();
  collect_turrets();
  fights_.clear();
  crossfire_target_ = nullptr;
  crossfire_refs_.clear();
  objectives_.clear();
  enemy_views_.clear();
  for (const Pawn* enemy : ctx_.enemies) {
    if (attack_target_available(world_, *enemy)) enemy_views_.emplace_back(ctx_, enemy->position);
  }

  Candidate current;
  current.cell = me_.position;
  current.generator = Generator::Current;
  current.generators = generator_bit(Generator::Current);
  out.push_back(current);
  if (ctx_.can_act) {
    build_pool();
    cover();
    firing_line();
    peek();
    kite();
    support();
    crossfire();
    breach();
    retreat();
    guard();
    objective();
    random();
    select(out);
  } else {
    scratch_.pool.clear();
    scratch_.reset_pool_index(static_cast<std::size_t>(map_.cell_indices().num_grid_cells()));
    objectives_ = ctx_.objective_cells();
  }
  for (Candidate& candidate : out) features(candidate);
}

}  // namespace

void generate_candidates(const DecisionContext& ctx, const Targets& targets, CandidateScratch& scratch,
                         std::vector<Candidate>& out,
                         std::optional<std::span<const Cell>> override_random_candidates) {
  Generation(ctx, targets, scratch, override_random_candidates).run(out);
}

}  // namespace rwsim::env
