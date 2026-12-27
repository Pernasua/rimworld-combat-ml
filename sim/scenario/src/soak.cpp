#include "rwsim/scenario/soak.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/resurrection.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_grid.hpp"

namespace rwsim::scenario {

namespace {

void require_finite(float value, const Thing& thing, const char* field) {
  if (!std::isfinite(value)) throw std::logic_error(describe(thing) + " has a non-finite " + field);
}

}  // namespace

ScenarioSpec map_file_raid(const DataPack& pack, std::string_view map_file, int transform) {
  Json json = Json::parse(R"({
    "format": "rwsim-scenario-1",
    "name": "map_file_raid",
    "map": {"map_file": "", "dihedral_transform": 0},
    "teams": [
      {"faction": "PlayerColony", "side": "defender", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_AssaultRifle"},
                   {"kind": "Colonist", "weapon": "Gun_BoltActionRifle"}], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "edge", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"},
                   {"kind": "Mercenary_Gunner", "weapon": "Gun_Autopistol"},
                   {"kind": "Mercenary_Slasher"}], "lord": "assault_colony"}]}],
    "raid": {}
  })");
  json.find("map")->set("map_file", std::string(map_file));
  json.find("map")->set("dihedral_transform", transform);
  return ScenarioSpec::from_json(json, pack);
}

bool team_standing(const game::Simulation& sim, const TeamInstance& team) {
  const World& world = sim.world();
  for (const SquadInstance& squad : team.squads) {
    for (const PawnInstance& instance : squad.pawns) {
      const Thing* thing = world.find(instance.pawn);
      const Pawn* pawn = thing != nullptr ? as_pawn(*thing) : nullptr;
      if (!pawn) continue;
      if (combat::revival_pending(*pawn)) return true;
      if (pawn->spawned && attack_target_available(world, *pawn)) return true;
    }
  }
  return false;
}

bool teams_hostile(const World& world, const TeamInstance& a, const TeamInstance& b) {
  if (a.faction != kNoFaction && b.faction != kNoFaction) {
    return hostile_to(world.find_faction(a.faction), world.find_faction(b.faction));
  }
  for (const SquadInstance& sa : a.squads) {
    for (const PawnInstance& ia : sa.pawns) {
      const Thing* ta = world.find(ia.pawn);
      const Pawn* pa = ta != nullptr ? as_pawn(*ta) : nullptr;
      if (pa == nullptr || !pa->spawned || pa->dead() || pa->downed()) continue;
      for (const SquadInstance& sb : b.squads) {
        for (const PawnInstance& ib : sb.pawns) {
          const Thing* tb = world.find(ib.pawn);
          const Pawn* pb = tb != nullptr ? as_pawn(*tb) : nullptr;
          if (pb == nullptr || !pb->spawned || pb->dead() || pb->downed()) continue;
          if (hostile_to(world, *pa, *pb)) return true;
        }
      }
    }
  }
  return false;
}

bool fight_decided(const game::Simulation& sim, const ScenarioInstance& instance) {
  const World& world = sim.world();
  const std::size_t count = instance.teams.size();
  std::vector<bool> standing(count);
  for (std::size_t t = 0; t < count; ++t) standing[t] = team_standing(sim, instance.teams[t]);
  for (std::size_t a = 0; a < count; ++a) {
    if (!standing[a]) continue;
    for (std::size_t b = a + 1; b < count; ++b) {
      if (standing[b] && teams_hostile(world, instance.teams[a], instance.teams[b])) {
        return false;
      }
    }
  }
  return true;
}

FightResult run_to_end(game::Simulation& sim, const ScenarioInstance& instance,
                       const std::function<void(const game::Simulation&)>& after_tick) {
  FightResult result;
  while (!fight_decided(sim, instance)) {
    if (result.ticks >= instance.timeout_ticks) {
      result.timed_out = true;
      break;
    }
    sim.tick();
    ++result.ticks;
    if (after_tick) after_tick(sim);
    if (result.ticks % kStateCheckInterval == 0) check_state(sim);
  }
  check_state(sim);
  for (std::size_t t = 0; t < instance.teams.size(); ++t) {
    if (team_standing(sim, instance.teams[t])) result.standing.push_back(static_cast<int>(t));
  }
  return result;
}

void PathRequestCheck::after_tick(const game::Simulation& sim) {
  // Pawn_PathFollower checks NeedNewPath every 30 ticks. The finder needs
  // two ticks per request, so sustained reissues throughout that interval
  // prevent it from returning a route. Brief replans can follow new orders.
  constexpr int kStallTicks = 30;
  const World& world = sim.world();
  for (const Pawn* pawn : world.pawns()) {
    const PathFollowerState& path = pawn->pather;
    const auto& request = path.cur_path_request;
    Wait& wait = waits_[pawn->id];
    const bool new_request =
        pawn->spawned && path.moving && request.has_value() && request->tick_created == world.tick();
    const Cell destination = path.last_pathed_target_position;
    const bool advancing = wait.position != pawn->position ||
                           (wait.next_cell == path.next_cell && path.next_cell_cost_left < wait.cost_left);
    if (advancing || wait.destination != destination) wait.ticks = 0;
    wait.ticks = new_request ? wait.ticks + 1 : 0;
    wait = {pawn->position, destination, path.next_cell, path.next_cell_cost_left, wait.ticks};
    if (wait.ticks >= kStallTicks) {
      throw std::logic_error("path request starvation for pawn " + std::to_string(pawn->id));
    }
  }
}

UseCounter::UseCounter(const game::Simulation& sim, const ScenarioInstance& instance) : pawns_(instance.pawns()) {
  const World& world = sim.world();
  for (const ThingId id : pawns_) {
    for (const Thing* apparel : as_pawn(*world.find(id))->apparel) {
      if (apparel->apparel_charges.has_value()) packs_.emplace_back(apparel->id, combat::remaining_charges(*apparel));
    }
  }
  doses_.resize(pawns_.size());
  read_drugs(sim);
}

void UseCounter::ability_activated(World&, Pawn&, const AbilityDef& ability, const LocalTarget&, const LocalTarget&) {
  ++counts_.casts[ability.def_name];
}

void UseCounter::after_tick(const game::Simulation& sim) {
  const World& world = sim.world();
  for (auto& [id, charges] : packs_) {
    // A destroyOnEmpty pack spent its last charge before it was destroyed,
    // so its charges read 0 after.
    const Thing& pack = *world.find(id);
    const int now = combat::remaining_charges(pack);
    if (now < charges) counts_.packs[pack.def->def_name] += charges - now;
    charges = now;
  }
  read_drugs(sim);
}

void UseCounter::read_drugs(const game::Simulation& sim) {
  const World& world = sim.world();
  for (std::size_t p = 0; p < pawns_.size(); ++p) {
    const Pawn& pawn = *as_pawn(*world.find(pawns_[p]));
    std::map<std::string, int> held;
    const auto hold = [&](const Thing* item) {
      const CompProperties_Drug* drug = item->def->comp_properties<CompProperties_Drug>();
      if (drug != nullptr && drug->is_combat_enhancing_drug) held[item->def->def_name] += item->stack_count;
    };
    for (const Thing* item : pawn.inventory) hold(item);
    if (pawn.carried != nullptr) hold(pawn.carried);
    // A pawn that died, fell or left drops what it carried: only a standing
    // pawn's doses go into it.
    if (pawn.spawned && !pawn.dead() && !pawn.downed() && !pawn.destroyed) {
      for (const auto& [def, count] : doses_[p]) {
        const auto now = held.find(def);
        const int left = now != held.end() ? now->second : 0;
        if (left < count) counts_.drugs[def] += count - left;
      }
    }
    doses_[p] = std::move(held);
  }
}

namespace {

// MentalBreaker's thresholds as shares of BreakThresholdMinor (the
// MentalBreakThreshold stat): minor, major (0.5714286) and extreme (1/7).
constexpr float kBreakThresholdShares[3] = {1.0f, 0.5714286f, 1.0f / 7.0f};
// MentalBreaker.TestMoodMentalBreak: the mean days between mood breaks once
// more than 2000 ticks lie below each threshold, and the check's 150 ticks.
constexpr double kBreakMtbDays[3] = {4.0, 0.8, 0.5};
constexpr int kTicksBelowForBreaks = 2000;
constexpr int kBreakerInterval = 150;

// MentalBreaker.CanDoRandomMentalBreaks.
bool can_do_random_mental_breaks(const Pawn& pawn) {
  const LifeStageDef* stage = cur_life_stage(pawn);
  if (stage == nullptr) return humanlike(pawn) && pawn.spawned;
  return stage->can_do_random_mental_breaks;
}

}  // namespace

MoodCensus::MoodCensus(const game::Simulation& sim, const ScenarioInstance& instance) {
  const World& world = sim.world();
  if (world.stats == nullptr) throw std::logic_error("the mood census reads the MentalBreakThreshold stat");
  const StatDef& stat = stats::StatDefOf::of(world.pack()).mental_break_threshold;
  for (const ThingId id : instance.pawns()) {
    const Pawn& pawn = *as_pawn(*world.find(id));
    if (!pawn.ai.needs.mood.has_value()) continue;
    Tracked tracked;
    tracked.id = id;
    // No rule of a fight changes the stat (traits and a disease offset it).
    const float minor = world.stats->stat_value(pawn, stat, true);
    for (int i = 0; i < 3; ++i) tracked.thresholds[i] = minor * kBreakThresholdShares[i];
    tracked.level = pawn.ai.needs.mood->cur_level;
    pawns_.push_back(tracked);
  }
  tally_.pawns = static_cast<int>(pawns_.size());
}

void MoodCensus::after_tick(const game::Simulation& sim) {
  const World& world = sim.world();
  for (Tracked& tracked : pawns_) {
    const Pawn& pawn = *as_pawn(*world.find(tracked.id));
    if (!pawn.ai.needs.mood.has_value()) continue;
    if (pawn.spawned && !pawn.dead() && !pawn.in_mental_state() && can_do_random_mental_breaks(pawn) &&
        gen::is_hash_interval_tick(world.tick(), pawn.id, kBreakerInterval)) {
      check(tracked);
    }
    tracked.level = pawn.ai.needs.mood->cur_level;
  }
}

void MoodCensus::check(Tracked& tracked) {
  ++tally_.checks;
  for (int i = 0; i < 3; ++i) {
    const bool below = tracked.level < tracked.thresholds[i];
    tracked.ticks_below[i] = below ? tracked.ticks_below[i] + kBreakerInterval : 0;
    if (below) {
      ++tally_.below[i];
      if (!tracked.was_below[i]) ++tally_.pawns_below[i];
      tracked.was_below[i] = true;
    }
    if (tracked.ticks_below[i] > kTicksBelowForBreaks) {
      ++tally_.past[i];
      if (!tracked.was_past[i]) ++tally_.pawns_past[i];
      tracked.was_past[i] = true;
    }
  }
  // The most severe threshold past 2000 ticks sets the chance: the check's
  // 150 ticks over the mean time between breaks (no fight's chance is below
  // MTBEventOccurs' 0.0001, where it rescales).
  for (int i = 2; i >= 0; --i) {
    if (tracked.ticks_below[i] > kTicksBelowForBreaks) {
      tally_.expected_breaks += kBreakerInterval / (kBreakMtbDays[i] * 60000.0);
      break;
    }
  }
}

void check_state(const game::Simulation& sim) {
  const Map& map = sim.world().map();
  for (const auto& owned : sim.world().things()) {
    const Thing& thing = *owned;
    if (thing.destroyed) {
      if (thing.spawned) throw std::logic_error(describe(thing) + " is destroyed but still spawned");
      continue;
    }
    if (thing.spawned) {
      const CellRect rect = gen_adj::occupied_rect(thing);
      for (const Cell c : rect) {
        if (!c.in_bounds(map.size())) throw std::logic_error(describe(thing) + " is spawned out of bounds");
        if (std::ranges::find(map.thing_grid().things_at(c), &thing) == map.thing_grid().things_at(c).end()) {
          throw std::logic_error(describe(thing) + " is spawned but missing from the thing list of " + to_string(c));
        }
      }
    }
    if (const Building* building = as_building(thing); building != nullptr && building->fuel.has_value()) {
      require_finite(*building->fuel, thing, "fuel");
    }
    if (const Pawn* pawn = as_pawn(thing)) {
      if (pawn->dead() && pawn->spawned) throw std::logic_error(describe(thing) + " is dead but still spawned");
      for (const HediffRecord& hediff : pawn->health.hediffs) require_finite(hediff.severity, thing, "hediff severity");
      require_finite(pawn->combat.stagger_move_speed_factor, thing, "stagger move speed factor");
      if (pawn->combat.shield.has_value()) require_finite(pawn->combat.shield->energy, thing, "shield energy");
      require_finite(pawn->pather.next_cell_cost_left, thing, "next cell cost left");
      require_finite(pawn->pather.next_cell_cost_total, thing, "next cell cost total");
    } else if (const Projectile* projectile = as_projectile(thing)) {
      const ProjectileState& state = projectile->projectile;
      for (const float value : {state.origin.x, state.origin.y, state.origin.z, state.destination.x,
                                state.destination.y, state.destination.z}) {
        require_finite(value, thing, "projectile origin or destination");
      }
    } else if (const Fire* fire = as_fire(thing)) {
      require_finite(fire->fire.fire_size, thing, "fire size");
    }
  }
}

}  // namespace rwsim::scenario
