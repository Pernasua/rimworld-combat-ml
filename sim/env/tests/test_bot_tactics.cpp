// The sweaty anchors' tactics (SIM-BUILD-PLAYBOOK Override 5) measured on
// fights against the vanilla AI: the deathball's shots go to one enemy at a
// time, the stagger kiter steps back only in the windows it waits for, the
// door peeker steps back into cells no enemy sees when aimed at and so wastes
// the enemy's warmups, the killbox camper orders no move off its posts, and a
// deathball raid breaches a sealed colony door to reach the defenders. Every
// fight runs a tick at a time with the high tier, as paired evaluation does.

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

#include "env_run_fixture.hpp"
#include "rwsim/env/replay.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/world/map.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

float gap(Cell a, Cell b) { return std::sqrt(static_cast<float>(a.distance_to_squared(b))); }

bool standing(const Pawn& pawn) { return pawn.spawned && !pawn.dead() && !pawn.downed(); }

bool same_intent(const PawnIntent& a, const PawnIntent& b) {
  return a.kind == b.kind && a.target.thing == b.target.thing && a.target.cell_of() == b.target.cell_of() &&
         a.verb == b.verb;
}

bool aims_at(const Pawn& shooter, const Thing& target) {
  return shooter.combat.stance.kind == StanceKind::Warmup && shooter.combat.stance.focus.thing == &target;
}

// Runs the fight a tick at a time to its end, calling each(env) after every
// tick.
template <class Each>
Outcome run_ticks(Env& env, std::uint64_t seed, Each each) {
  SlotBuffers buffers(env);
  const StepResult* result = &env.reset(seed, buffers.view());
  while (result->outcome.state == EpisodeState::Running) {
    result = &env.step({}, buffers.view(), 1);
    each(env);
  }
  return result->outcome;
}

std::vector<Pawn*> standing_pawns(Env& env, int team) {
  std::vector<Pawn*> out;
  for (const ThingId id : team_pawns(env, team)) {
    Pawn& pawn = pawn_of(env, id);
    if (standing(pawn)) out.push_back(&pawn);
  }
  return out;
}

Pawn* nearest_enemy(Env& env, const Pawn& pawn, int enemy_team) {
  Pawn* nearest = nullptr;
  for (Pawn* enemy : standing_pawns(env, enemy_team)) {
    if (nearest == nullptr || enemy->position.distance_to_squared(pawn.position) <
                                  nearest->position.distance_to_squared(pawn.position)) {
      nearest = enemy;
    }
  }
  return nearest;
}

// No standing pawn of the team sees the cell (ShootLeanUtility.CellCanSeeCell).
bool unseen(Env& env, Cell cell, int enemy_team) {
  const Map& map = env.simulation().world().map();
  return std::ranges::none_of(standing_pawns(env, enemy_team), [&](const Pawn* enemy) {
    return shoot_lean::cell_can_see_cell(enemy->position, cell, map);
  });
}

// The share of the shooters' shots at pawns that go to each window's most
// shot target, over the windows of `window` ticks with at least two shots.
float focus_share(const Replay& replay, const std::vector<ThingId>& shooters, int window) {
  std::vector<std::map<ThingId, int>> windows;
  for (const ReplayFrame& frame : replay.frames) {
    for (const ReplayEvent& event : frame.events) {
      const ReplayShot* shot = std::get_if<ReplayShot>(&event);
      if (shot == nullptr || shot->target == kNoThing) continue;
      if (std::ranges::find(shooters, shot->launcher) == shooters.end()) continue;
      const std::size_t w = static_cast<std::size_t>(frame.tick / window);
      if (windows.size() <= w) windows.resize(w + 1);
      ++windows[w][shot->target];
    }
  }
  int focused = 0;
  int total = 0;
  for (const std::map<ThingId, int>& counts : windows) {
    int sum = 0;
    int most = 0;
    for (const auto& [target, n] : counts) {
      sum += n;
      most = std::max(most, n);
    }
    if (sum < 2) continue;
    focused += most;
    total += sum;
  }
  return total > 0 ? static_cast<float>(focused) / static_cast<float>(total) : 0.0f;
}

}  // namespace

TEST_CASE("bot tactics: deathball_focus puts its shots on one enemy at a time, the vanilla AI spreads them") {
  // Seeds 1 to 4 of the 8v8 chokepoint, shots grouped by two seconds: the
  // deathball put 0.82 of its shots at each window's main target, the
  // vanilla team 0.63.
  float bot = 0.0f;
  float vanilla = 0.0f;
  for (std::uint64_t seed = 1; seed <= 4; ++seed) {
    Env env(world_test::vanilla_pack(),
            config_for(library_spec("team_8v8_chokepoint"), {"bot:deathball_focus", "vanilla"}, tier_preset("high")));
    env.set_recording(true, false);
    run_ticks(env, seed, [](Env&) {});
    bot += focus_share(*env.replay(), team_pawns(env, 0), 120) / 4.0f;
    vanilla += focus_share(*env.replay(), team_pawns(env, 1), 120) / 4.0f;
  }
  CHECK(bot >= 0.75f);
  CHECK(bot >= vanilla + 0.1f);
}

TEST_CASE("bot tactics: stagger_kiter steps back from a melee charger only in its windows") {
  // A bolt-action rifle against a mercenary slasher on open ground, seeds 1
  // to 6: the kiter fires while the slasher closes, and every step back it
  // orders falls in a window: the slasher is staggered (the bullet's
  // stopping power 1.5 against body size 1, StaggerHandler.
  // Notify_BulletImpact), cools down after a blow, aims at the kiter, or
  // stands within its reach. The kiter stepped back 13 times, 11 of them
  // while the slasher was staggered; the slasher follows each step on its
  // path follower's 30-tick check (Pawn_PathFollower.NeedNewPath).
  const scenario::ScenarioSpec spec = spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "kite_melee",
    "map": {"generator": "open", "size": 60},
    "teams": [
      {"faction": "Pirate", "side": "west", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_BoltActionRifle"}], "lord": "assault_colony"}]},
      {"faction": "CannibalPirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Slasher"}], "lord": "assault_colony"}]}
    ]
  })");
  int steps = 0;
  int staggered = 0;
  for (std::uint64_t seed = 1; seed <= 6; ++seed) {
    Env env(world_test::vanilla_pack(), config_for(spec, {"bot:stagger_kiter", "vanilla"}, tier_preset("high")));
    PawnIntent last;
    run_ticks(env, seed, [&](Env& e) {
      Pawn& kiter = pawn_of(e, team_pawns(e, 0).front());
      Pawn* threat = standing(kiter) ? nearest_enemy(e, kiter, 1) : nullptr;
      if (threat == nullptr) return;
      const PawnIntent intent = kiter.ai.intent;
      const float here = gap(kiter.position, threat->position);
      if (intent.kind == IntentKind::Move && !same_intent(intent, last) &&
          gap(intent.target.cell_of(), threat->position) > here + 0.5f) {
        ++steps;
        const bool window = threat->combat.stagger_ticks_left > 0 || threat->combat.stance.kind == StanceKind::Cooldown ||
                            aims_at(*threat, kiter) || here <= 1.5f;
        CHECK(window);
        staggered += threat->combat.stagger_ticks_left > 0;
      }
      last = intent;
    });
  }
  CHECK(steps >= 10);
  CHECK(staggered * 10 >= steps * 8);
}

TEST_CASE("bot tactics: door_peeker steps back into cells no enemy sees when aimed at and wastes their warmups") {
  // squad_2v2_walls, seeds 1 to 6: each Move the peekers order while an enemy
  // aims at them leads to a cell neither enemy sees, and the enemies lose
  // warmups on the peekers (Stance_Warmup.StanceTick drops a warmup whose
  // target the verb can no longer hit), more often than on the vanilla
  // pawns in the same seat.
  std::map<std::string, std::pair<int, int>> wasted;
  for (const std::string control : {"bot:door_peeker", "vanilla"}) {
    int backs = 0;
    for (std::uint64_t seed = 1; seed <= 6; ++seed) {
      Env env(world_test::vanilla_pack(),
              config_for(library_spec("squad_2v2_walls"), {control, "vanilla"}, tier_preset("high")));
      std::map<ThingId, PawnIntent> last;
      std::map<ThingId, const Thing*> aims;
      run_ticks(env, seed, [&](Env& e) {
        const std::vector<Pawn*> enemies = standing_pawns(e, 1);
        for (Pawn* pawn : standing_pawns(e, 0)) {
          const PawnIntent intent = pawn->ai.intent;
          const bool aimed = std::ranges::any_of(enemies, [&](const Pawn* enemy) { return aims_at(*enemy, *pawn); });
          if (intent.kind == IntentKind::Move && !same_intent(intent, last[pawn->id]) && aimed) {
            ++backs;
            CHECK(unseen(e, intent.target.cell_of(), 1));
          }
          last[pawn->id] = intent;
        }
        const std::vector<ThingId> seat = team_pawns(e, 0);
        for (Pawn* enemy : enemies) {
          const Thing* was = aims[enemy->id];
          const Thing* now = enemy->combat.stance.kind == StanceKind::Warmup ? enemy->combat.stance.focus.thing : nullptr;
          if (was != nullptr && now != was && std::ranges::find(seat, was->id) != seat.end()) {
            ++wasted[control].second;
            wasted[control].first += enemy->combat.stance.kind != StanceKind::Cooldown;
          }
          aims[enemy->id] = now;
        }
      });
    }
    if (control != "vanilla") CHECK(backs > 0);
  }
  CHECK(wasted["bot:door_peeker"].first > 0);
  CHECK(wasted["vanilla"].first * wasted["bot:door_peeker"].second <
        wasted["bot:door_peeker"].first * wasted["vanilla"].second);
}

TEST_CASE("bot tactics: killbox_camper orders no move off its posts") {
  // raid_killbox_8v5 defended against the vanilla raid, seeds 1 to 4: every
  // Move a ranged camper orders names a defender cell, every Move of the
  // melee blocker a cell within two of its choke, and the blocker strikes
  // only enemies next to it.
  for (std::uint64_t seed = 1; seed <= 4; ++seed) {
    Env env(world_test::vanilla_pack(),
            config_for(library_spec("raid_killbox_8v5"), {"bot:killbox_camper", "vanilla"}, tier_preset("high")));
    int moves = 0;
    std::map<ThingId, PawnIntent> last;
    run_ticks(env, seed, [&](Env& e) {
      const scenario::ArenaLayout& layout = e.instance().layout;
      for (Pawn* pawn : standing_pawns(e, 0)) {
        const PawnIntent intent = pawn->ai.intent;
        const bool fresh = !same_intent(intent, last[pawn->id]);
        last[pawn->id] = intent;
        if (!fresh) continue;
        const Thing* weapon = primary(*pawn);
        const bool ranged = weapon != nullptr && weapon->def->is_ranged_weapon();
        if (intent.kind == IntentKind::Move) {
          ++moves;
          const Cell cell = intent.target.cell_of();
          if (ranged) {
            CHECK(std::ranges::find(layout.defender_zone, cell) != layout.defender_zone.end());
          } else {
            CHECK(std::ranges::any_of(layout.features.chokes, [&](Cell choke) { return gap(choke, cell) <= 2.9f; }));
          }
        } else if (intent.kind == IntentKind::Attack && !ranged) {
          CHECK(intent.target.thing->position.adjacent_to_8way(pawn->position));
        }
      }
    });
    CHECK(moves > 0);
  }
}

TEST_CASE("bot tactics: a deathball raid breaches a sealed colony door and reaches the defenders") {
  // Two colonists inside a granite hut whose one wooden door is shut against
  // three raiders: no path the raiders may walk reaches the colonists, so the
  // ball strikes the door (the structure row PawnPathUtility.
  // FirstBlockingBuilding names), breaks it, and then fights the colonists
  // to an elimination well before the timeout (seeds 1 to 3: the door fell
  // by tick 2,103 and the raid won by tick 3,057).
  const std::string map = test::source_path("sim/env/tests/data/sealed_hut.json");
  const scenario::ScenarioSpec spec = spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "sealed_hut_raid",
    "map": {"map_file": ")" + map + R"("},
    "teams": [
      {"faction": "PlayerColony", "side": "defender", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_Autopistol"}, {"kind": "Colonist", "weapon": "Gun_Autopistol"}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "edge", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"},
                   {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"},
                   {"kind": "Mercenary_Slasher"}], "lord": "assault_colony"}]}
    ],
    "raid": {},
    "options": {"timeout_ticks": 20000}
  })");
  for (std::uint64_t seed = 1; seed <= 3; ++seed) {
    Env env(world_test::vanilla_pack(), config_for(spec, {"vanilla", "bot:deathball_focus"}, tier_preset("high")));
    env.set_recording(true, false);
    const Outcome outcome = run_ticks(env, seed, [](Env&) {});
    const Replay& replay = *env.replay();
    ThingId door = kNoThing;
    for (const ReplayThing& thing : replay.things) {
      if (thing.def == "Door") door = thing.id;
    }
    REQUIRE(door != kNoThing);
    const std::vector<ThingId> raiders = team_pawns(env, 1);
    const std::vector<ThingId> colonists = team_pawns(env, 0);
    const auto raider = [&](ThingId id) { return std::ranges::find(raiders, id) != raiders.end(); };
    float door_damage = 0.0f;
    int door_gone = -1;
    int first_hit = -1;
    for (const ReplayFrame& frame : replay.frames) {
      for (const ReplayEvent& event : frame.events) {
        if (const ReplayDamage* d = std::get_if<ReplayDamage>(&event); d != nullptr && raider(d->instigator)) {
          if (d->victim == door) door_damage += d->amount;
          if (first_hit < 0 && std::ranges::find(colonists, d->victim) != colonists.end()) first_hit = frame.tick;
        }
        if (const ReplayDespawn* gone = std::get_if<ReplayDespawn>(&event); gone != nullptr && gone->id == door) {
          door_gone = frame.tick;
        }
      }
    }
    CHECK(door_damage > 0.0f);
    CHECK(door_gone > 0);
    CHECK(first_hit > door_gone);
    CHECK(outcome.reason == EndReason::Elimination);
    CHECK(outcome.end_tick < 10000);
  }
}
