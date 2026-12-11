// rwsim-replay-4's Combat Extended state (replay.hpp) recorded by the Env
// from a Combat Extended raid on a wall with three embrasures, the anchors on
// both sides (bot:ce_embrasure_defender holding the embrasures,
// bot:ce_suppress_flanker raiding with a machine gun, a pump shotgun firing
// buckshot and frag grenades): every participant's suppression, suppressed,
// hunkering, crouch, crouch walk, reload and its wait, magazine and aim and
// fire modes, rebuilt from the events, equal the live state after every
// tick; recording leaves the fight unchanged (a twin that does not record
// keeps the same state hash); the replay reads back equal and repeats byte
// for byte; buckshot's pellets, a grenade's fragments and the embrasures are
// marked; the bots' reloads are uses in their decisions. A replay of the
// format before this state (its members stripped) still reads, and a vanilla
// fight's replay refuses the state.
//
// The fight is also the replay viewer's Combat Extended fixture: with
// RWSIM_REPLAY_FIXTURES set to a directory, the test writes its replay there
// as ce_embrasure_raid.json (tools/replay/testdata/README.md).

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <string>

#include "ce_env_fixture.hpp"
#include "rwsim/ai/job_driver.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/core/io.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/env/replay.hpp"
#include "rwsim/world/world.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// Two drafted colonists (an assault rifle, a bolt-action rifle) behind the
// fixture map's embrasures against a raid of a machine gunner, a shotgunner
// with buckshot loaded and slugs carried, and a frag grenadier, from the
// east edge. The map file is named relative to the data directory, so the
// replay (the viewer's fixture) holds no path of the checkout.
scenario::ScenarioSpec embrasure_raid() {
  return ce_spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "ce_embrasure_raid",
    "map": {"map_file": "../sim/env/tests/data/ce_embrasure_line.json"},
    "teams": [
      {"faction": "PlayerColony", "side": "defender", "squads": [
        {"pawns": [
          {"kind": "Colonist", "weapon": "Gun_AssaultRifle", "ammo": [{"def": "Ammo_556x45mmNATO_FMJ", "count": 60}]},
          {"kind": "Colonist", "weapon": "Gun_BoltActionRifle", "ammo": [{"def": "Ammo_303British_FMJ", "count": 30}]}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "edge", "squads": [
        {"pawns": [
          {"kind": "Mercenary_Gunner", "weapon": "Gun_LMG", "ammo": [{"def": "Ammo_303British_FMJ", "count": 100}]},
          {"kind": "Mercenary_Gunner", "weapon": "Gun_PumpShotgun", "loaded_ammo": "Ammo_12Gauge_Buck",
           "ammo": [{"def": "Ammo_12Gauge_Buck", "count": 20}, {"def": "Ammo_12Gauge_Slug", "count": 10}]},
          {"kind": "Mercenary_Gunner", "weapon": "Weapon_GrenadeFrag",
           "ammo": [{"def": "Weapon_GrenadeFrag", "count": 3}]}],
         "lord": "assault_colony"}]}
    ],
    "raid": {},
    "ruleset": "combat_extended",
    "mod_packs": ["mods/combat_extended.json"]
  })");
}

constexpr int kFixtureTicks = 1100;

// A participant's Combat Extended state as the events give it.
struct CeState {
  ReplayPawn fields;
  ReplayCountdown reload;
  int reload_tick = 0;
};

// Reads the participants' Combat Extended state event by event as the replay
// grows, counting what the fight records.
struct CeDecoder {
  std::map<ThingId, CeState> pawns;
  std::size_t frame = 0;
  std::size_t event = 0;
  int pellets = 0;
  int fragments = 0;
  int projectiles = 0;
  int impacts = 0;
  int uses = 0;
  std::set<std::string> aim_modes;
  float most_suppression = 0.0f;
  bool suppressed = false;
  bool hunkered = false;
  bool crouch_walked = false;
  bool reloaded = false;
  int reload_waits = 0;

  void read(const Replay& replay) {
    while (frame < replay.frames.size()) {
      const ReplayFrame& f = replay.frames[frame];
      while (event < f.events.size()) apply(f.tick, f.events[event++]);
      if (frame + 1 == replay.frames.size()) break;
      ++frame;
      event = 0;
    }
  }

  void apply(int tick, const ReplayEvent& e) {
    if (const auto* pawn = std::get_if<ReplayPawn>(&e)) {
      CeState& state = pawns[pawn->id];
      ReplayPawn& f = state.fields;
      const auto take = [](auto& field, const auto& value) {
        if (value) field = value;
      };
      take(f.suppression, pawn->suppression);
      take(f.suppressed, pawn->suppressed);
      take(f.hunkered, pawn->hunkered);
      take(f.crouching, pawn->crouching);
      take(f.crouch_walking, pawn->crouch_walking);
      take(f.reloading, pawn->reloading);
      take(f.magazine, pawn->magazine);
      take(f.magazine_size, pawn->magazine_size);
      take(f.aim_mode, pawn->aim_mode);
      take(f.fire_mode, pawn->fire_mode);
      if (pawn->reload) {
        state.reload = *pawn->reload;
        state.reload_tick = tick;
        reload_waits += pawn->reload->value > 0 ? 1 : 0;
      }
      if (pawn->aim_mode && !pawn->aim_mode->empty()) aim_modes.insert(*pawn->aim_mode);
      if (pawn->suppression) most_suppression = std::max(most_suppression, *pawn->suppression);
      suppressed = suppressed || pawn->suppressed.value_or(false);
      hunkered = hunkered || pawn->hunkered.value_or(false);
      crouch_walked = crouch_walked || pawn->crouch_walking.value_or(false);
      reloaded = reloaded || pawn->reloading.value_or(false);
    } else if (const auto* shot = std::get_if<ReplayShot>(&e)) {
      REQUIRE(shot->kind.has_value());
      pellets += *shot->kind == "pellet" ? 1 : 0;
      fragments += *shot->kind == "fragment" ? 1 : 0;
      projectiles += *shot->kind == "projectile" ? 1 : 0;
    } else if (std::holds_alternative<ReplayImpact>(e)) {
      ++impacts;
    } else if (const auto* decision = std::get_if<ReplayDecision>(&e)) {
      if (decision->use) {
        CHECK(!decision->policy && !decision->action && !decision->intent);
        ++uses;
      }
    }
  }
};

// The live Combat Extended state of a participant, read from the comps.
std::string live_mismatch(const World& world, const Pawn& pawn, const CeState& state, int tick) {
  const ReplayPawn& f = state.fields;
  const std::string who = "pawn " + std::to_string(pawn.id) + " at tick " + std::to_string(tick) + ": ";
  if (combat::ce::suppressable(pawn)) {
    const CompSuppressableState& comp = combat::ce::suppressable_state(pawn);
    const float threshold = combat::ce::observed_suppression_threshold(world, pawn);
    const float ratio = threshold > 0.0f ? std::min(comp.current_suppression / threshold, 20.0f)
                        : comp.current_suppression > 0.0f ? 20.0f
                                                         : 0.0f;
    if (f.suppression != ratio) return who + "suppression";
    if (f.suppressed != comp.is_suppressed) return who + "suppressed";
    if (f.hunkered != combat::ce::observed_hunkering(world, pawn)) return who + "hunkered";
    if (f.crouch_walking != combat::ce::is_crouch_walking(world, pawn)) return who + "crouch walking";
  }
  if (f.crouching != combat::ce::observed_crouching(pawn)) return who + "crouching";
  const bool reloading = pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def != nullptr &&
                         pawn.ai.cur_job->def->def_name == "ReloadWeapon";
  if (f.reloading != reloading) return who + "reloading";
  // JobDriver_Reload's first toil waits; the counter is 0 outside it.
  const int wait = reloading && pawn.ai.cur_driver != nullptr && pawn.ai.cur_driver->state().cur_toil_index == 0
                       ? std::max(pawn.ai.cur_driver->state().ticks_left_this_toil, 0)
                       : 0;
  if (state.reload.at(state.reload_tick, tick) != wait) return who + "reload wait";
  const Thing* gun = primary(pawn);
  const bool magazine = gun != nullptr && combat::ce::has_ammo_user(*gun) && combat::ce::has_magazine(world, *gun);
  if (f.magazine != (magazine ? combat::ce::cur_mag_count(*gun) : -1)) return who + "magazine";
  if (f.magazine_size != (magazine ? combat::ce::mag_size(world, *gun) : 0)) return who + "magazine size";
  const bool modes = gun != nullptr && gun->fire_modes.has_value();
  if (f.aim_mode->empty() == modes || f.fire_mode->empty() == modes) return who + "modes";
  return {};
}

struct Lockstep {
  CeDecoder decoder;
  std::string bytes;
  Replay replay;
  int ticks = 0;
};

Lockstep run_lockstep(std::uint64_t seed) {
  const EnvConfig config = ce_config_for(embrasure_raid(), {"bot:ce_embrasure_defender", "bot:ce_suppress_flanker"});
  Env env(ce_pack(), config);
  Env twin(ce_pack(), config);
  env.set_recording(true, false);
  SlotBuffers buffers(env);
  SlotBuffers twin_buffers(twin);
  const StepResult* result = &env.reset(seed, buffers.view());
  twin.reset(seed, twin_buffers.view());
  Lockstep out;
  out.decoder.read(*env.replay());
  while (result->outcome.state == EpisodeState::Running && result->tick < kFixtureTicks) {
    result = &env.step({}, buffers.view(), 1);
    twin.step({}, twin_buffers.view(), 1);
    if (env.simulation().state_hash() != twin.simulation().state_hash()) {
      CHECK_EQ(env.simulation().state_hash(), twin.simulation().state_hash());
      break;
    }
    ++out.ticks;
    out.decoder.read(*env.replay());
    const World& world = env.simulation().world();
    std::string mismatch;
    for (const auto& [id, state] : out.decoder.pawns) {
      mismatch = live_mismatch(world, *as_pawn(*world.find(id)), state, result->tick);
      if (!mismatch.empty()) break;
    }
    if (!mismatch.empty()) {
      CHECK_EQ(mismatch, "");
      break;
    }
  }
  out.replay = *env.replay();
  out.bytes = replay_to_json(out.replay).dump();
  return out;
}

// The document without Combat Extended's members: a replay of a Combat
// Extended fight recorded before them.
Json without_ce_state(Json document) {
  Json frames = Json::array();
  for (const Json& frame : document.at("frames").as_array()) {
    Json events = Json::array();
    for (const Json& event : frame.at("events").as_array()) {
      Json copy = Json::object();
      for (const JsonMember& member : event.as_object()) {
        static const std::set<std::string> kCe = {"suppression", "suppressed",    "hunkered", "crouching",
                                                  "crouch_walking", "reloading", "reload",   "magazine",
                                                  "magazine_size",  "aim_mode",  "fire_mode", "kind"};
        if (!kCe.contains(member.key)) copy.set(member.key, member.value);
      }
      events.push_back(std::move(copy));
    }
    Json entry = Json::object();
    entry.set("tick", frame.at("tick"));
    entry.set("events", std::move(events));
    frames.push_back(std::move(entry));
  }
  document.set("frames", std::move(frames));
  Json things = Json::array();
  for (const Json& thing : document.at("things").as_array()) {
    Json copy = Json::object();
    for (const JsonMember& member : thing.as_object()) {
      if (member.key != "embrasure") copy.set(member.key, member.value);
    }
    things.push_back(std::move(copy));
  }
  document.set("things", std::move(things));
  return document;
}

void refuses(const Json& json, std::string_view message) {
  try {
    static_cast<void>(replay_from_json(json));
    CHECK(false);
  } catch (const std::invalid_argument& error) {
    if (std::string(error.what()).find(message) == std::string::npos) CHECK_EQ(std::string(error.what()), message);
  }
}

}  // namespace

TEST_CASE("replay ce: a Combat Extended raid records its suppression, reloads, magazines, modes, pellets, fragments "
          "and embrasures, rebuilt after every tick; recording changes nothing, and without the state it still reads") {
  const Lockstep fight = run_lockstep(5);
  CHECK(fight.ticks >= 600);
  const CeDecoder& d = fight.decoder;
  CHECK_EQ(d.pawns.size(), std::size_t{5});
  // The machine gun's suppressive fire and the rifles' aimed shots; the
  // pawns crouch in their attack and wait jobs.
  CHECK(d.aim_modes.contains("suppress_fire"));
  CHECK(d.aim_modes.contains("aimed_shot"));
  CHECK(d.suppressed);
  CHECK(d.most_suppression > 1.0f);
  // Buckshot flies as pellets and a frag grenade's blast throws fragments
  // (CompFragments.FragRoutine), each a shot of its own; every shot ends in
  // an impact or flies on.
  CHECK(d.pellets > 0);
  CHECK(d.fragments > 0);
  CHECK(d.projectiles > 0);
  CHECK(d.impacts > 0);
  CHECK(d.reloaded);
  CHECK(d.reload_waits > 0);
  CHECK(d.uses > 0);
  // The fixture map's three embrasures, flagged among its buildings.
  int embrasures = 0;
  int buildings = 0;
  for (const ReplayThing& thing : fight.replay.things) {
    if (thing.type != "building") {
      CHECK(!thing.embrasure.has_value());
      continue;
    }
    ++buildings;
    REQUIRE(thing.embrasure.has_value());
    embrasures += *thing.embrasure ? 1 : 0;
  }
  CHECK(buildings > 3);
  CHECK_EQ(embrasures, 3);
  // The replay reads back equal and the fight repeats byte for byte.
  CHECK(replay_from_json(Json::parse(fight.bytes)) == fight.replay);
  CHECK_EQ(run_lockstep(5).bytes, fight.bytes);
  // A replay of the format before this state (its members stripped) reads
  // without it.
  const Replay old = replay_from_json(without_ce_state(Json::parse(fight.bytes)));
  const ReplayPawn& first = std::get<ReplayPawn>(old.frames.front().events.front());
  CHECK(!first.suppression.has_value());
  CHECK(!first.magazine.has_value());
  if (const char* dir = std::getenv("RWSIM_REPLAY_FIXTURES"); dir != nullptr) {
    io::write_file((std::filesystem::path(dir) / "ce_embrasure_raid.json").string(), fight.bytes);
  }
}

TEST_CASE("replay ce: no pawn of the seed 5 raid waits on a path request made again every tick") {
  // A path's last step ends with TryEnterNextPathCell's TrySetNewPathRequest,
  // which keeps a pending request. Seed 5 is the fight where a grenadier
  // whose destination changed on its path's last step was found re-making
  // its request on every tick, never to move again. A pawn makes requests on
  // two ticks in a row only when a path starts on the first and NeedNewPath's
  // hash interval falls on the second (test_path_requests.cpp).
  Env env(ce_pack(), ce_config_for(embrasure_raid(), {"bot:ce_embrasure_defender", "bot:ce_suppress_flanker"}));
  const RequestRun run = longest_request_run(env, 5, kFixtureTicks);
  CHECK(run.fight_ticks >= 600);
  if (run.ticks > 2) CHECK_EQ("pawn " + std::to_string(run.pawn) + " to tick " + std::to_string(run.last_tick), "");
  CHECK(run.ticks <= 2);
}

TEST_CASE("replay ce: the reader refuses Combat Extended state outside a Combat Extended fight") {
  Env env(world_test::vanilla_pack(), config_for(library_spec("duel_pistols"), {"bot:rush", "bot:hold"}));
  env.set_recording(true, false);
  static_cast<void>(run_episode(env, 2));
  const Json vanilla = replay_to_json(*env.replay());
  const auto with_event = [](Json document, std::string_view event) {
    Json frames = document.at("frames");
    Json last = frames.as_array().back();
    Json events = last.at("events");
    events.push_back(Json::parse(event));
    last.set("events", std::move(events));
    frames.as_array().back() = std::move(last);
    document.set("frames", std::move(frames));
    return document;
  };
  const ThingId pawn = std::get<ReplayPawn>(replay_from_json(vanilla).frames.front().events.front()).id;
  const std::string id = std::to_string(pawn);
  refuses(with_event(vanilla, R"({"type": "pawn", "id": )" + id + R"(, "suppression": 1.5})"),
          "a fight of the vanilla ruleset records no Combat Extended state");
  refuses(with_event(vanilla, R"({"type": "shot", "id": 900, "def": "Bullet_Pistol", "launcher": )" + id +
                                  R"(, "origin_x": 1, "origin_z": 1, "destination_x": 2, "destination_z": 2,
                                  "target": -1, "ticks_to_impact": 3, "kind": "pellet"})"),
          "a fight of the vanilla ruleset records no Combat Extended state");
  Json thing_document = vanilla;
  Json things = thing_document.at("things");
  Json building = things.as_array().front();
  building.set("embrasure", true);
  things.as_array().front() = building;
  thing_document.set("things", std::move(things));
  refuses(thing_document, "a fight of the vanilla ruleset records no Combat Extended state");
  // A Combat Extended fight's replay: the names of the modes and kinds, a
  // building's flag, and the earlier format.
  Json ce = vanilla;
  Json scenario = ce.at("scenario");
  scenario.set("ruleset", "combat_extended");
  ce.set("scenario", std::move(scenario));
  const Replay with_state =
      replay_from_json(with_event(ce, R"({"type": "pawn", "id": )" + id + R"(, "suppression": 1.5, "hunkered": true,
                                           "reload": {"held": 40}, "aim_mode": "snapshot", "fire_mode": ""})"));
  const ReplayPawn& read = std::get<ReplayPawn>(with_state.frames.back().events.back());
  CHECK_EQ(read.suppression, std::optional<float>(1.5f));
  CHECK_EQ(read.reload, std::optional<ReplayCountdown>(ReplayCountdown{40, true}));
  CHECK(replay_from_json(replay_to_json(with_state)) == with_state);
  refuses(with_event(ce, R"({"type": "pawn", "id": )" + id + R"(, "aim_mode": "burst"})"),
          "expected aimed_shot, snapshot, suppress_fire or \"\"");
  refuses(with_event(ce, R"({"type": "pawn", "id": )" + id + R"(, "magazine": -2})"), "expected -1 or more");
  refuses(with_event(ce, R"({"type": "shot", "id": 900, "def": "Bullet_Pistol", "launcher": )" + id +
                             R"(, "origin_x": 1, "origin_z": 1, "destination_x": 2, "destination_z": 2,
                             "target": -1, "ticks_to_impact": 3, "kind": "shell"})"),
          "expected projectile, pellet, fragment");
  // rwsim-replay-3 (the full suite's records of -4 dropped) holds no Combat
  // Extended state either.
  Json v3 = with_event(ce, R"({"type": "pawn", "id": )" + id + R"(, "hunkered": true})");
  Json v3_frames = v3.at("frames");
  for (Json& frame : v3_frames.as_array()) {
    Json events = Json::array();
    for (const Json& event : frame.at("events").as_array()) {
      const std::string type = event.at("type").as_string();
      if (type == "gas" || type == "shield" || type == "flight" || type == "effect" || type == "effect_end") continue;
      Json copy = Json::object();
      for (const JsonMember& member : event.as_object()) {
        if (member.key != "invisible" && member.key != "battery") copy.set(member.key, member.value);
      }
      events.push_back(std::move(copy));
    }
    frame.set("events", std::move(events));
  }
  v3.set("frames", std::move(v3_frames));
  v3.set("format", "rwsim-replay-3");
  refuses(v3, "rwsim-replay-3 records no Combat Extended state");
  Json pawn_flag = ce;
  Json ce_things = pawn_flag.at("things");
  for (Json& thing : ce_things.as_array()) {
    if (thing.at("type").as_string() == "pawn") {
      thing.set("embrasure", false);
      break;
    }
  }
  pawn_flag.set("things", std::move(ce_things));
  refuses(pawn_flag, "only a building is an embrasure");
}
