// The replay dump (replay_dump.hpp): the header, a summary line per frame
// with its events, the tick window, the pawn filter and the event lines.

#include <set>
#include <sstream>

#include "rwsim/env/env.hpp"
#include "rwsim/tools/fight_runner.hpp"
#include "rwsim/tools/replay_dump.hpp"
#include "tools_fixture.hpp"

using namespace rwsim;
using namespace rwsim::tools;
using namespace rwsim::tools_test;

namespace {

// A recorded duel of a rushing and a holding gunner.
env::Replay duel_replay() {
  env::EnvConfig config = resolve_config(*pack(), library_config("duel_pistols", {"bot:rush", "bot:hold"}));
  config.record_replay = true;
  env::Env env(pack(), config);
  static_cast<void>(play_fight(env, 2, false, team_controllers(config), {}));
  return *env.replay();
}

std::vector<std::string> lines_of(const std::string& text) {
  std::vector<std::string> lines;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) lines.push_back(line);
  return lines;
}

std::string dump(const env::Replay& replay, const ReplayDumpOptions& options) {
  std::ostringstream out;
  dump_replay(replay, options, out);
  return out.str();
}

int count_starting(const std::vector<std::string>& lines, std::string_view prefix) {
  int n = 0;
  for (const std::string& line : lines) n += line.starts_with(prefix) ? 1 : 0;
  return n;
}

}  // namespace

TEST_CASE("replay dump: the header and a summary line per frame") {
  const env::Replay replay = duel_replay();
  const std::vector<std::string> lines = lines_of(dump(replay, {}));
  REQUIRE(lines.size() > 10u);
  CHECK_EQ(lines[0], "rwsim-replay-4: duel_pistols, seed 2");
  CHECK(lines[1].starts_with("pack " + replay.pack_source_hash));
  CHECK_EQ(lines[2], "run: update rate 1, start tick 0, timeout 10800 ticks, actions of observation schema 2");
  CHECK(lines[3].starts_with("map 40 x 40; terrain "));
  CHECK(lines[4].starts_with("team 0 Pirate (faction "));
  CHECK(lines[4].ends_with(" bot:rush"));
  CHECK(lines[5].ends_with(" bot:hold"));
  CHECK_EQ(lines[6], "things at the start: 2 (2 pawn)");
  CHECK(lines[7].starts_with("outcome: terminated, "));
  CHECK_EQ(count_starting(lines, "tick "), static_cast<int>(replay.frames.size()));
  std::size_t events = 0;
  for (const env::ReplayFrame& frame : replay.frames) events += frame.events.size();
  CHECK_EQ(count_starting(lines, "  "), static_cast<int>(events));
}

TEST_CASE("replay dump: the tick window and the summary lines alone") {
  const env::Replay replay = duel_replay();
  ReplayDumpOptions window;
  window.from = 100;
  window.to = 400;
  int frames = 0;
  for (const env::ReplayFrame& frame : replay.frames) frames += frame.tick >= 100 && frame.tick <= 400 ? 1 : 0;
  REQUIRE(frames > 0);
  const std::vector<std::string> lines = lines_of(dump(replay, window));
  CHECK_EQ(count_starting(lines, "tick "), frames);
  for (const std::string& line : lines) {
    if (!line.starts_with("tick ")) continue;
    const int tick = std::stoi(line.substr(5));
    CHECK(tick >= 100);
    CHECK(tick <= 400);
  }
  window.summary_only = true;
  CHECK_EQ(count_starting(lines_of(dump(replay, window)), "  "), 0);
}

TEST_CASE("replay dump: the pawn filter keeps the events concerning the pawn") {
  const env::Replay replay = duel_replay();
  const ThingId rusher = replay.teams[0].participants.at(0).pawn;
  const ThingId holder = replay.teams[1].participants.at(0).pawn;
  // By hand from the events: the rusher's state and decisions, the shots it
  // fired or took and their impacts, damage it dealt, took or wore, blows it
  // struck or took, its death and a death it caused.
  int expected = 0;
  std::set<ThingId> own_shots;
  for (const env::ReplayFrame& frame : replay.frames) {
    for (const env::ReplayEvent& event : frame.events) {
      if (const auto* p = std::get_if<env::ReplayPawn>(&event)) expected += p->id == rusher ? 1 : 0;
      if (const auto* d = std::get_if<env::ReplayDecision>(&event)) expected += d->pawn == rusher ? 1 : 0;
      if (const auto* s = std::get_if<env::ReplayShot>(&event)) {
        if (s->launcher == rusher) own_shots.insert(s->id);
        expected += s->launcher == rusher || s->target == rusher ? 1 : 0;
      }
      if (const auto* i = std::get_if<env::ReplayImpact>(&event)) expected += own_shots.contains(i->id) ? 1 : 0;
      if (const auto* g = std::get_if<env::ReplayDamage>(&event)) {
        expected += g->victim == rusher || g->instigator == rusher || g->wearer == rusher ? 1 : 0;
      }
      if (const auto* x = std::get_if<env::ReplayDespawn>(&event)) expected += x->id == rusher ? 1 : 0;
      if (const auto* m = std::get_if<env::ReplayMelee>(&event)) {
        expected += m->attacker == rusher || m->target == rusher ? 1 : 0;
      }
      if (const auto* k = std::get_if<env::ReplayDeath>(&event)) {
        expected += k->id == rusher || k->instigator == rusher ? 1 : 0;
      }
    }
  }
  REQUIRE(!own_shots.empty());
  ReplayDumpOptions only;
  only.pawns = {rusher};
  const std::vector<std::string> lines = lines_of(dump(replay, only));
  CHECK_EQ(count_starting(lines, "  "), expected);
  CHECK_EQ(count_starting(lines, "  pawn " + std::to_string(holder)), 0);
  CHECK_EQ(count_starting(lines, "  decision " + std::to_string(holder)), 0);
  CHECK(count_starting(lines, "  pawn " + std::to_string(rusher)) > 0);
  CHECK(count_starting(lines, "  shot ") > 0);
}

TEST_CASE("replay dump: event lines") {
  env::ReplayShot shot;
  shot.id = 41;
  shot.def = "Bullet_Revolver";
  shot.launcher = 12;
  shot.origin_x = 10.5f;
  shot.origin_z = 20.5f;
  shot.destination_x = 30.5f;
  shot.destination_z = 20.25f;
  shot.target = 13;
  shot.ticks_to_impact = 9;
  CHECK_EQ(format_replay_event(shot),
           "shot 41 Bullet_Revolver by 12 at 13 from (10.50, 20.50) to (30.50, 20.25), 9 ticks to impact");
  env::ReplayPawn pawn;
  pawn.id = 12;
  pawn.cell = Cell{5, 28};
  pawn.stance = "warmup";
  env::ReplayIntent intent;
  intent.kind = "attack";
  intent.target = 13;
  pawn.intent = intent;
  CHECK_EQ(format_replay_event(pawn), "pawn 12: cell (5, 28), stance warmup, intent attack 13");
  pawn = env::ReplayPawn{};
  pawn.id = 12;
  pawn.stance_ticks = env::ReplayCountdown{40, false};
  pawn.burst = 3;
  pawn.aim = env::ReplayTarget{13, Cell::invalid()};
  pawn.stun = env::ReplayCountdown{12, true};
  pawn.stagger = env::ReplayCountdown{95, false};
  pawn.stagger_factor = 0.17f;
  pawn.job_target = env::ReplayTarget{kNoThing, Cell{8, 9}};
  pawn.destination = env::ReplayTarget{};
  pawn.lord = 7;
  CHECK_EQ(format_replay_event(pawn),
           "pawn 12: stance ticks 40, burst 3, aim 13, stun 12 (held), stagger 95, stagger factor 0.17, job target "
           "(8, 9), destination none, lord 7");
  env::ReplayDamage damage;
  damage.victim = 30;
  damage.damage = "Bomb";
  damage.amount = 12.5f;
  damage.instigator = 12;
  damage.hit_points = 88;
  CHECK_EQ(format_replay_event(damage), "damage 30 Bomb 12.50 by 12, hit points 88");
  damage.wearer = 13;
  CHECK_EQ(format_replay_event(damage), "damage 30 Bomb 12.50 by 12, hit points 88, worn by 13");
  env::ReplayDecision decision;
  decision.pawn = 12;
  decision.policy = true;
  decision.action = env::Action{env::ActionKind::Move, 3};
  intent.kind = "move";
  intent.cell = Cell{7, 9};
  decision.intent = intent;
  decision.candidate = env::ReplayCandidate{Cell{7, 9}, "cover", {"cover", "peek"}};
  CHECK_EQ(format_replay_event(decision),
           "decision 12 policy action move 3, candidate (7, 9) by cover (cover, peek): intent move (7, 9)");
  CHECK_EQ(format_replay_event(env::ReplayDoor{30, true}), "door 30 open");
  env::ReplayTurret turret;
  turret.id = 40;
  turret.active = false;
  turret.powered = false;
  turret.cooldown = env::ReplayCountdown{50, true};
  turret.target = env::ReplayTarget{};
  CHECK_EQ(format_replay_event(turret), "turret 40: inactive, unpowered, cooldown 50 (held), target none");
  CHECK_EQ(format_replay_event(env::ReplayDeath{12, Cell{4, 5}, 2, true, 13}),
           "death 12 at (4, 5) facing south, on the map by 13");
  CHECK_EQ(format_replay_event(env::ReplayMelee{12, 13, "dodge"}), "melee 12 on 13: dodge");
  CHECK_EQ(format_replay_event(env::ReplayBeam{12, {13, Cell::invalid()}, Cell{1, 2}, {kNoThing, Cell{6, 2}}}),
           "beam by 12 at 13 from (1, 2) hitting (6, 2)");
  CHECK_EQ(format_replay_event(env::ReplayBlast{50, {Cell{3, 3}, Cell{3, 4}}}), "blast 50: (3, 3), (3, 4)");
  CHECK_EQ(format_replay_event(env::ReplayFireSize{51, 0.5f}), "fire 51 size 0.500");
  // The full suite's records.
  turret = env::ReplayTurret{};
  turret.id = 40;
  turret.battery = env::ReplayCountdown{12500, false};
  CHECK_EQ(format_replay_event(turret), "turret 40: battery 12500");
  pawn = env::ReplayPawn{};
  pawn.id = 12;
  pawn.invisible = true;
  CHECK_EQ(format_replay_event(pawn), "pawn 12: invisible");
  env::ReplayShield shield;
  shield.id = 45;
  shield.radius = 4.9f;
  shield.hit_points = -1;
  shield.active = true;
  shield.expires = env::ReplayCountdown{1800, false};
  CHECK_EQ(format_replay_event(shield), "shield 45: radius 4.90, hit points -1, active, expires 1800");
  CHECK_EQ(format_replay_event(env::ReplayGas{"BlindSmoke", {{768, 255}, {807, 0}}}), "gas BlindSmoke: 768 255, 807 0");
  CHECK_EQ(format_replay_event(env::ReplayFlight{61, 9, 6.5f, 28.5f, Cell{12, 38}, 58, 0}),
           "flight 61 of 9 from (6.50, 28.50) to (12, 38), 0 of 58 ticks flown");
  CHECK_EQ(format_replay_event(env::ReplayEffect{25, 2, "PsychicBurden", "debuff", env::ReplayCountdown{1199, false}}),
           "effect 2 on 25 PsychicBurden (debuff), ticks 1199");
  CHECK_EQ(format_replay_event(env::ReplayEffect{25, 2, std::nullopt, std::nullopt, env::ReplayCountdown{80, true}}),
           "effect 2 on 25, ticks 80 (held)");
  CHECK_EQ(format_replay_event(env::ReplayEffectEnd{25, 2}), "effect 2 on 25 ended");
}
