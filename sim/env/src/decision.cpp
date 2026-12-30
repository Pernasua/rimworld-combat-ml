#include "rwsim/env/decision.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

#include "rwsim/core/rng.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/env/rng_purposes.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::env {

std::string_view decision_event_name(DecisionEvent event) {
  switch (event) {
    case DecisionEvent::Arrived: return "arrived";
    case DecisionEvent::PathFailed: return "path_failed";
    case DecisionEvent::IntentFailed: return "intent_failed";
    case DecisionEvent::BurstEnded: return "burst_ended";
    case DecisionEvent::Hit: return "hit";
    case DecisionEvent::TargetDown: return "target_down";
    case DecisionEvent::EnemyEntered: return "enemy_entered";
    case DecisionEvent::EnemyLeft: return "enemy_left";
    case DecisionEvent::PlanChanged: return "plan_changed";
    case DecisionEvent::EffectChanged: return "effect_changed";
    case DecisionEvent::MeleeThreat: return "melee_threat";
    case DecisionEvent::Hazard: return "hazard";
    case DecisionEvent::GotUp: return "got_up";
    case DecisionEvent::AbilityReady: return "ability_ready";
    case DecisionEvent::TurretFired: return "turret_fired";
    case DecisionEvent::TurretReloading: return "turret_reloading";
    case DecisionEvent::TurretThreat: return "turret_threat";
    case DecisionEvent::TurretDamaged: return "turret_damaged";
    case DecisionEvent::TurretLost: return "turret_lost";
    case DecisionEvent::GearDone: return "gear_done";
  }
  return "unknown";
}

bool turret_crew_threatened(const World& world, const Pawn& crew, const Building& turret) {
  const Cell seat = interaction_cell(turret);
  const float minimum = combat::turret_effective_min_range(world, turret);
  for (const Pawn* enemy : turret.map->map_pawns().all_pawns_spawned()) {
    if (enemy == &crew || !attack_target_available(world, *enemy) ||
        hidden_by_invisibility(world, crew, *enemy)) {
      continue;
    }
    const bool close = enemy->position.adjacent_to_8way_or_inside(seat) ||
                       static_cast<float>(enemy->position.distance_to_squared(turret.position)) < minimum * minimum;
    if (close && hostile_to(world, crew, *enemy)) return true;
  }
  return false;
}

void DecisionScheduler::reset(int slots) {
  slots_.assign(static_cast<std::size_t>(slots), Slot{});
}

void DecisionScheduler::notify(int slot, int tick, int reaction_ticks) {
  std::vector<std::pair<int, int>>& arrivals = slots_[static_cast<std::size_t>(slot)].arrivals;
  const int arrival = tick + std::clamp(reaction_ticks, 0, std::numeric_limits<int>::max() - tick);
  const auto at = std::ranges::lower_bound(arrivals, arrival, {}, &std::pair<int, int>::first);
  if (at == arrivals.end() || at->first != arrival) arrivals.insert(at, {arrival, tick});
}

bool DecisionScheduler::due(int slot, int tick, int floor_ticks) const {
  const Slot& s = slots_[static_cast<std::size_t>(slot)];
  if (s.last < 0 || tick - s.last >= floor_ticks) return true;
  return !s.arrivals.empty() && s.arrivals.front().first <= tick;
}

int DecisionScheduler::decided(int slot, int tick) {
  Slot& s = slots_[static_cast<std::size_t>(slot)];
  s.last = tick;
  const auto used = std::ranges::upper_bound(s.arrivals, tick, {}, &std::pair<int, int>::first);
  const int earliest = used != s.arrivals.begin() ? s.arrivals.front().second : -1;
  s.arrivals.erase(s.arrivals.begin(), used);
  return earliest;
}

void DecisionScheduler::drop_events(int slot) { slots_[static_cast<std::size_t>(slot)].arrivals.clear(); }

void shuffle_turn_order(const World& world, int team, std::vector<int>& order) {
  if (order.size() < 2) return;
  Rand rand = world.rand(rng_purpose::kEnvTurnOrder, ThingId{0}, static_cast<std::uint16_t>(team));
  for (std::size_t i = order.size() - 1; i > 0; --i) {
    const int j = rand.range(0, static_cast<int>(i) + 1);
    std::swap(order[i], order[static_cast<std::size_t>(j)]);
  }
}

Action apply_execution_noise(const World& world, ThingId pawn, float noise, const ActionMask& mask, Action chosen) {
  if (noise <= 0.0f) return chosen;
  Rand rand = world.rand(rng_purpose::kEnvExecutionNoise, pawn);
  if (!rand.chance(noise)) return chosen;
  int legal = 0;
  for (std::size_t k = 0; k < 2; ++k) legal += mask.kinds[k];
  if (mask.kinds[static_cast<std::size_t>(ActionKind::Move)] != 0) {
    for (const std::uint8_t flag : mask.move) legal += flag;
  }
  if (mask.kinds[static_cast<std::size_t>(ActionKind::Attack)] != 0) {
    for (const std::uint8_t flag : mask.attack) legal += flag;
  }
  int pick = rand.range(0, legal);
  if (mask.kinds[static_cast<std::size_t>(ActionKind::Continue)] != 0 && pick-- == 0) return {ActionKind::Continue, -1};
  if (mask.kinds[static_cast<std::size_t>(ActionKind::Idle)] != 0 && pick-- == 0) return {ActionKind::Idle, -1};
  if (mask.kinds[static_cast<std::size_t>(ActionKind::Move)] != 0) {
    for (std::size_t row = 0; row < mask.move.size(); ++row) {
      if (mask.move[row] != 0 && pick-- == 0) return {ActionKind::Move, static_cast<int>(row)};
    }
  }
  for (std::size_t option = 0; option < mask.attack.size(); ++option) {
    if (mask.attack[option] != 0 && pick-- == 0) return {ActionKind::Attack, static_cast<int>(option)};
  }
  throw std::logic_error("execution noise drew past the legal actions");
}

}  // namespace rwsim::env
