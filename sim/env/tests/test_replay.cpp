// rwsim-replay-4 (replay.hpp) recorded by the Env: a full fight's replay
// reads back equal, the same fight gives the same bytes, and the events
// rebuild the fight's state: every participant's cell, health, downed, dead,
// stance with its ticks left, burst and target, stun, stagger, job with its
// target, destination, mental state, intent, lord and invisibility; every
// turret's state;
// every building's hit points, every door and every fire's size; the shots
// with their impacts; the decisions, rewards and outcome the Env returned.
// Stepped a tick at a time beside a twin that does not record, the recorded
// state equals the live one after every tick and the two fights keep the
// same state hash: recording reads the fight and never changes it. The Env's
// stats (stats.hpp) agree with the replay's shots and damage.

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>

#include "env_run_fixture.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/world.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// The event type names in the ReplayEvent variant's order.
constexpr std::array<const char*, std::variant_size_v<ReplayEvent>> kEventTypes = {
    "pawn",   "spawn",    "despawn", "shot",   "impact", "explosion", "fire",  "damage",    "door",
    "lord",   "decision", "turret",  "death",  "melee",  "beam",      "blast", "fire_size", "ability",
    "shield", "gas",      "flight",  "effect", "effect_end"};

struct Recorded {
  RunLog log;
  Replay replay;
  std::string bytes;
};

Recorded record(Env& env, std::uint64_t seed, const Policy& policy = scripted_policy) {
  env.set_recording(true, false);
  Recorded out;
  out.log = run_episode(env, seed, policy);
  REQUIRE(env.replay() != nullptr);
  out.replay = *env.replay();
  out.bytes = replay_to_json(out.replay).dump();
  return out;
}

// A counter's last record and its tick, read as docs/formats.md gives it.
struct Counter {
  ReplayCountdown record;
  int tick = 0;
  int at(int now) const { return record.held ? record.value : std::max(0, record.value - (now - tick)); }
};

struct DecodedPawn {
  ReplayPawn fields;
  Counter stance_ticks;
  Counter stun;
  Counter stagger;
};

struct DecodedTurret {
  ReplayTurret fields;
  Counter warmup;
  Counter cooldown;
};

// The fight's state the events give, read event by event as the replay
// grows: participants and turrets merged change by change, things' hit points
// from the damage events, doors, fires and their sizes, what is spawned, the
// deaths, and counts of what the events hold.
struct Decoder {
  std::map<ThingId, DecodedPawn> pawns;
  std::map<ThingId, DecodedTurret> turrets;
  std::map<ThingId, int> hit_points;
  std::map<ThingId, bool> doors;
  std::map<ThingId, float> fires;
  std::set<ThingId> spawned;
  std::set<ThingId> shots;
  std::map<ThingId, ReplayDeath> deaths;
  std::map<std::string, int> counts;
  int impacts = 0;
  int unmatched_impacts = 0;
  int decisions = 0;
  int policy_decisions = 0;
  int candidates = 0;
  int held = 0;
  int staggers = 0;
  int aims = 0;
  int destinations = 0;
  int melee_hits_with_damage = 0;
  int melee_hits = 0;
  std::size_t frame = 0;
  std::size_t event = 0;
  bool started = false;

  int count_of(const std::string& type) const {
    const auto found = counts.find(type);
    return found != counts.end() ? found->second : 0;
  }

  void start(const Replay& replay) {
    for (const ReplayThing& thing : replay.things) {
      spawned.insert(thing.id);
      if (thing.hit_points >= 0) hit_points[thing.id] = thing.hit_points;
    }
    started = true;
  }

  // Reads the events added since the last call (the last frame may grow).
  void read(const Replay& replay) {
    if (!started) start(replay);
    while (frame < replay.frames.size()) {
      const ReplayFrame& f = replay.frames[frame];
      while (event < f.events.size()) apply(f, event++);
      if (frame + 1 == replay.frames.size()) break;
      ++frame;
      event = 0;
    }
  }

  static void count(Counter& counter, const std::optional<ReplayCountdown>& record, int tick, int& held) {
    if (!record) return;
    counter = {*record, tick};
    held += record->held ? 1 : 0;
  }

  void apply(const ReplayFrame& f, std::size_t index) {
    const ReplayEvent& event = f.events[index];
    ++counts[kEventTypes[event.index()]];
    if (const auto* p = std::get_if<ReplayPawn>(&event)) {
      DecodedPawn& into = pawns[p->id];
      ReplayPawn& r = into.fields;
      r.id = p->id;
      if (p->cell) r.cell = p->cell;
      if (p->rot) r.rot = p->rot;
      if (p->health) r.health = p->health;
      if (p->downed) r.downed = p->downed;
      if (p->dead) r.dead = p->dead;
      if (p->stance) r.stance = p->stance;
      if (p->burst) r.burst = p->burst;
      if (p->aim) r.aim = p->aim;
      if (p->stagger_factor) r.stagger_factor = p->stagger_factor;
      if (p->job) r.job = p->job;
      if (p->job_target) r.job_target = p->job_target;
      if (p->destination) r.destination = p->destination;
      if (p->mental) r.mental = p->mental;
      if (p->intent) r.intent = p->intent;
      if (p->lord) r.lord = p->lord;
      if (p->invisible) r.invisible = p->invisible;
      count(into.stance_ticks, p->stance_ticks, f.tick, held);
      count(into.stun, p->stun, f.tick, held);
      count(into.stagger, p->stagger, f.tick, held);
      staggers += p->stagger && p->stagger->value > 0 ? 1 : 0;
      aims += p->aim && p->aim->is_valid() ? 1 : 0;
      destinations += p->destination && p->destination->is_valid() ? 1 : 0;
    } else if (const auto* t = std::get_if<ReplayTurret>(&event)) {
      DecodedTurret& into = turrets[t->id];
      into.fields.id = t->id;
      if (t->active) into.fields.active = t->active;
      if (t->powered) into.fields.powered = t->powered;
      if (t->stunned) into.fields.stunned = t->stunned;
      if (t->target) into.fields.target = t->target;
      count(into.warmup, t->warmup, f.tick, held);
      count(into.cooldown, t->cooldown, f.tick, held);
    } else if (const auto* spawn = std::get_if<ReplaySpawn>(&event)) {
      spawned.insert(spawn->thing.id);
      if (spawn->thing.hit_points >= 0) hit_points[spawn->thing.id] = spawn->thing.hit_points;
    } else if (const auto* despawn = std::get_if<ReplayDespawn>(&event)) {
      spawned.erase(despawn->id);
      fires.erase(despawn->id);
    } else if (const auto* shot = std::get_if<ReplayShot>(&event)) {
      shots.insert(shot->id);
    } else if (const auto* impact = std::get_if<ReplayImpact>(&event)) {
      ++impacts;
      unmatched_impacts += shots.contains(impact->id) ? 0 : 1;
    } else if (const auto* fire = std::get_if<ReplayFire>(&event)) {
      fires[fire->id] = fire->size;
    } else if (const auto* size = std::get_if<ReplayFireSize>(&event)) {
      REQUIRE(fires.contains(size->id));
      fires[size->id] = size->size;
    } else if (const auto* damage = std::get_if<ReplayDamage>(&event)) {
      if (damage->hit_points >= 0) hit_points[damage->victim] = damage->hit_points;
    } else if (const auto* door = std::get_if<ReplayDoor>(&event)) {
      doors[door->id] = door->open;
    } else if (const auto* death = std::get_if<ReplayDeath>(&event)) {
      deaths[death->id] = *death;
    } else if (const auto* melee = std::get_if<ReplayMelee>(&event)) {
      if (melee->result != "hit") return;
      ++melee_hits;
      // A hit's damage follows it in the same frame, from the attacker to
      // the target (a blow can also be absorbed whole: the damage event
      // still comes, with its amount).
      for (std::size_t j = index + 1; j < f.events.size(); ++j) {
        const auto* after = std::get_if<ReplayDamage>(&f.events[j]);
        if (after != nullptr && after->victim == melee->target && after->instigator == melee->attacker) {
          ++melee_hits_with_damage;
          break;
        }
      }
    } else if (const auto* decision = std::get_if<ReplayDecision>(&event)) {
      ++decisions;
      policy_decisions += decision->policy ? 1 : 0;
      candidates += decision->candidate ? 1 : 0;
      if (decision->candidate) {
        // The picked row's cell is where the Move goes (no execution noise
        // at the unshackled tier).
        REQUIRE(decision->intent.has_value());
        CHECK(decision->intent->cell == decision->candidate->cell);
        CHECK(std::ranges::find(decision->candidate->generators, decision->candidate->generator) !=
              decision->candidate->generators.end());
      }
    }
  }
};

ReplayTarget target_of(const LocalTarget& target) {
  if (target.thing != nullptr) return {target.thing->id, Cell::invalid()};
  if (target.cell.is_valid()) return {kNoThing, target.cell};
  return {};
}

// Verb.burstShotsLeft of the stance's verb while it bursts.
int burst_of(const Pawn& pawn) {
  for (const VerbInstance& verb : pawn.combat.verbs) {
    if (verb.ref == pawn.combat.stance.verb && pawn.combat.stance.verb.is_valid()) {
      return verb.state == VerbState::Bursting ? verb.burst_shots_left : 0;
    }
  }
  return 0;
}

std::string text_of(const ReplayTarget& t) {
  if (t.thing != kNoThing) return std::to_string(t.thing);
  return t.cell.is_valid() ? "(" + std::to_string(t.cell.x) + ", " + std::to_string(t.cell.z) + ")" : "none";
}

// Where the decoded state differs from the live one at tick; empty when it
// does not.
std::string live_mismatch(Env& env, const Decoder& decoded, int tick) {
  std::ostringstream out;
  const World& world = env.simulation().world();
  const auto differ = [&](ThingId id, const char* field, const auto& recorded, const auto& live) {
    if (recorded != live) out << "tick " << tick << " thing " << id << ": " << field << " differs; ";
  };
  for (const Team& team : env.episode().teams) {
    for (const Participant& p : team.participants) {
      const Pawn& pawn = pawn_of(env, p.pawn);
      const auto found = decoded.pawns.find(p.pawn);
      if (found == decoded.pawns.end()) {
        out << "pawn " << p.pawn << " has no state; ";
        continue;
      }
      const DecodedPawn& d = found->second;
      const ReplayPawn& r = d.fields;
      const Stance& stance = pawn.combat.stance;
      differ(p.pawn, "cell", r.cell, std::optional<Cell>(pawn.position));
      differ(p.pawn, "rot", r.rot, std::optional<int>(pawn.rotation.as_int()));
      differ(p.pawn, "health", r.health, std::optional<float>(health::summary_health_percent(pawn)));
      differ(p.pawn, "downed", r.downed, std::optional<bool>(pawn.downed()));
      differ(p.pawn, "dead", r.dead, std::optional<bool>(pawn.dead()));
      differ(p.pawn, "stance ticks", d.stance_ticks.at(tick), stance.busy() ? stance.ticks_left : 0);
      differ(p.pawn, "burst", r.burst, std::optional<int>(burst_of(pawn)));
      differ(p.pawn, "aim", r.aim, std::optional<ReplayTarget>(stance.busy() ? target_of(stance.focus) : ReplayTarget{}));
      differ(p.pawn, "stun", d.stun.at(tick), pawn.combat.stunner.stun_ticks_left);
      differ(p.pawn, "stagger", d.stagger.at(tick), pawn.combat.stagger_ticks_left);
      differ(p.pawn, "stagger factor", r.stagger_factor, std::optional<float>(pawn.combat.stagger_move_speed_factor));
      const bool job = pawn.ai.cur_job.has_value();
      differ(p.pawn, "job", r.job, std::optional<std::string>(job ? pawn.ai.cur_job->def->def_name : ""));
      differ(p.pawn, "job target", r.job_target,
             std::optional<ReplayTarget>(job ? target_of(pawn.ai.cur_job->target_a) : ReplayTarget{}));
      differ(p.pawn, "destination", r.destination,
             std::optional<ReplayTarget>(pawn.pather.moving ? target_of(pawn.pather.destination) : ReplayTarget{}));
      const std::string mental =
          pawn.ai.mind.mental_state.has_value() ? pawn.ai.mind.mental_state->def->def_name : std::string();
      differ(p.pawn, "mental", r.mental, std::optional<std::string>(mental));
      differ(p.pawn, "intent kind", r.intent ? r.intent->kind : std::string("?"),
             std::string(pawn.ai.intent.kind == IntentKind::Native   ? "native"
                         : pawn.ai.intent.kind == IntentKind::Idle   ? "idle"
                         : pawn.ai.intent.kind == IntentKind::Move   ? "move"
                                                                     : "attack"));
      differ(p.pawn, "lord", r.lord, std::optional<LordId>(pawn.ai.lord));
      differ(p.pawn, "invisible", r.invisible, std::optional<bool>(is_psychologically_invisible(world, pawn)));
      differ(p.pawn, "spawned", decoded.spawned.contains(p.pawn), pawn.spawned);
      if (pawn.dead()) {
        const auto death = decoded.deaths.find(p.pawn);
        if (death == decoded.deaths.end()) {
          out << "pawn " << p.pawn << " died without a death event; ";
        } else {
          differ(p.pawn, "death cell", death->second.cell, pawn.position);
        }
      }
    }
  }
  for (const auto& owned : world.things()) {
    const Thing& thing = *owned;
    if (!thing.spawned) continue;
    if (const Building* building = as_building(thing); building != nullptr && building->turret.has_value()) {
      const auto found = decoded.turrets.find(thing.id);
      if (found == decoded.turrets.end()) {
        out << "turret " << thing.id << " has no state; ";
        continue;
      }
      const DecodedTurret& t = found->second;
      differ(thing.id, "active", t.fields.active, std::optional<bool>(combat::turret_active(world, *building)));
      differ(thing.id, "powered", t.fields.powered, std::optional<bool>(building->power_on.value_or(true)));
      differ(thing.id, "stunned", t.fields.stunned, std::optional<bool>(combat::turret_stunned(*building)));
      differ(thing.id, "warmup", t.warmup.at(tick), building->turret->burst_warmup_ticks_left);
      differ(thing.id, "cooldown", t.cooldown.at(tick), building->turret->burst_cooldown_ticks_left);
      if (t.fields.target != std::optional<ReplayTarget>(target_of(building->turret->target))) {
        out << "tick " << tick << " turret " << thing.id << ": target " << text_of(t.fields.target.value_or(ReplayTarget{}))
            << " recorded, " << text_of(target_of(building->turret->target)) << " live; ";
      }
    }
    if (const Fire* fire = as_fire(thing)) {
      const auto found = decoded.fires.find(thing.id);
      if (found == decoded.fires.end()) {
        out << "fire " << thing.id << " is not burning in the replay; ";
      } else {
        differ(thing.id, "fire size", found->second, fire->fire.fire_size);
      }
    }
  }
  return out.str();
}

// The decoded state matches the live fight at its end: hit points, spawned
// things and doors besides every participant, turret and fire.
void check_final_state(Env& env, const Replay& replay) {
  Decoder decoded;
  decoded.read(replay);
  const World& world = env.simulation().world();
  CHECK_EQ(live_mismatch(env, decoded, world.tick()), "");
  for (const auto& [id, hit_points] : decoded.hit_points) {
    const Thing& thing = *world.find(id);
    if (thing.spawned) CHECK_EQ(hit_points, thing.hit_points);
    CHECK_EQ(decoded.spawned.contains(id), thing.spawned);
  }
  for (const auto& [id, open] : decoded.doors) {
    const Building& door = *as_building(*world.find(id));
    if (door.spawned) CHECK_EQ(open, door.door->open);
  }
}

// Steps a recording Env and a twin that does not record one tick at a time
// with the same actions (the scripted policy reads the recording Env's
// mask), checking the state hashes and the recorded state after every tick.
Decoder lockstep(const std::string& scenario, const std::vector<std::string>& control, std::uint64_t seed,
                 int max_ticks) {
  Env env(world_test::vanilla_pack(), config_for(library_spec(scenario), control));
  Env twin(world_test::vanilla_pack(), config_for(library_spec(scenario), control));
  env.set_recording(true, false);
  SlotBuffers buffers(env);
  SlotBuffers twin_buffers(twin);
  const StepResult* result = &env.reset(seed, buffers.view());
  const StepResult* twin_result = &twin.reset(seed, twin_buffers.view());
  Decoder decoder;
  decoder.read(*env.replay());
  REQUIRE(live_mismatch(env, decoder, result->tick).empty());
  int ticks = 0;
  while (result->outcome.state == EpisodeState::Running && result->tick < max_ticks) {
    REQUIRE(result->decisions.size() == twin_result->decisions.size());
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) actions.push_back(scripted_policy(env, d, buffers));
    result = &env.step(actions, buffers.view(), 1);
    twin_result = &twin.step(actions, twin_buffers.view(), 1);
    REQUIRE(result->tick == twin_result->tick);
    if (env.simulation().state_hash() != twin.simulation().state_hash()) {
      CHECK_EQ(env.simulation().state_hash(), twin.simulation().state_hash());
      break;
    }
    if (result->ticks_run == 0) continue;
    ++ticks;
    decoder.read(*env.replay());
    const std::string mismatch = live_mismatch(env, decoder, result->tick);
    if (!mismatch.empty()) {
      CHECK_EQ(mismatch, "");
      break;
    }
  }
  CHECK(ticks > 500);
  CHECK(result->outcome == twin_result->outcome);
  return decoder;
}

// The replay as rwsim-replay-3 would hold it: no gas, shield, flight or
// effect events, no invisibility and no battery.
Json as_v3(Json document) {
  Json frames = Json::array();
  for (const Json& frame : document.at("frames").as_array()) {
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
    Json entry = Json::object();
    entry.set("tick", frame.at("tick"));
    entry.set("events", std::move(events));
    frames.push_back(std::move(entry));
  }
  document.set("frames", std::move(frames));
  document.set("format", "rwsim-replay-3");
  return document;
}

// The document with the last frame's events replaced by the one event.
Json with_last_event(Json document, std::string_view event) {
  Json frames = document.at("frames");
  frames.as_array().back().set("events", Json::parse("[" + std::string(event) + "]"));
  document.set("frames", frames);
  return document;
}

}  // namespace

TEST_CASE("replay: a recorded duel reads back equal, repeats byte for byte and rebuilds the end of the fight") {
  Env env(world_test::vanilla_pack(), config_for(library_spec("duel_cover"), {"policy", "bot:rush"}));
  const Recorded first = record(env, 3);
  REQUIRE(first.log.outcome.state == EpisodeState::Terminated);
  const Replay& replay = first.replay;

  // The header names the pack, the seed, the scenario and the observation
  // schema the policy's actions refer to.
  CHECK_EQ(replay.pack_source_hash, world_test::vanilla_pack()->source_hash());
  CHECK_EQ(replay.game_version, "1.7.5028 rev893");
  CHECK_EQ(replay.seed, 3u);
  CHECK(replay.scenario == library_spec("duel_cover").to_json());
  CHECK_EQ(replay.update_rate_ticks, 1);
  CHECK_EQ(replay.timeout_ticks, 10800);
  CHECK_EQ(replay.action_schema, ObservationSchema::v2().version);
  CHECK_EQ(replay.map.width, 40);
  CHECK_EQ(replay.map.terrain.size(), 1600u);
  REQUIRE(replay.teams.size() == 2u);
  CHECK_EQ(replay.teams[0].participants[0].controller, "policy");
  CHECK_EQ(replay.teams[1].participants[0].controller, "bot:rush");
  // The library duel is mirrored mercenary squads (docs/scenario.md "Balance").
  CHECK_EQ(replay.teams[0].name, "Pirate");
  CHECK_EQ(replay.teams[1].name, "CannibalPirate");
  CHECK_EQ(replay.teams[0].seat, "raider");
  CHECK_EQ(replay.teams[0].role, "skirmisher");
  // The first frame holds each participant's whole state.
  REQUIRE(!replay.frames.empty());
  CHECK_EQ(replay.frames[0].tick, replay.start_tick);
  int full = 0;
  for (const ReplayEvent& event : replay.frames[0].events) {
    if (const auto* p = std::get_if<ReplayPawn>(&event)) {
      full += p->cell && p->rot && p->health && p->downed && p->dead && p->stance && p->stance_ticks && p->burst &&
                      p->aim && p->stun && p->stagger && p->stagger_factor && p->job && p->job_target &&
                      p->destination && p->mental && p->intent && p->lord && p->invisible
                  ? 1
                  : 0;
    }
  }
  CHECK_EQ(full, 2);

  // The fight's end, rewards and decisions are the Env's.
  CHECK(replay.outcome == first.log.outcome);
  CHECK(replay.rewards == first.log.rewards);
  Decoder state;
  state.read(replay);
  CHECK_EQ(state.policy_decisions, static_cast<int>(first.log.decisions.size()));
  CHECK_EQ(state.decisions, env.stats().teams[0].decisions + env.stats().teams[1].decisions);
  CHECK(!state.shots.empty());
  CHECK(state.impacts > 0);
  CHECK_EQ(state.unmatched_impacts, 0);
  // The scripted policy moves every third tick it decides on: its Moves name
  // the candidate row they picked.
  CHECK(state.candidates > 0);
  // The loser died where it stood, on the map.
  REQUIRE(state.deaths.size() == 1u);
  const ReplayDeath& death = state.deaths.begin()->second;
  CHECK(death.spawned);
  CHECK(death.cell == pawn_of(env, death.id).position);
  check_final_state(env, replay);

  // Written and read back, it is the same replay.
  CHECK(replay_from_json(Json::parse(first.bytes)) == replay);
  CHECK(replay_to_json(replay_from_json(Json::parse(first.bytes))).dump() == first.bytes);

  // The same fight in a fresh Env gives the same bytes; another seed does not.
  Env twin(world_test::vanilla_pack(), config_for(library_spec("duel_cover"), {"policy", "bot:rush"}));
  CHECK(record(twin, 3).bytes == first.bytes);
  CHECK(record(twin, 4).bytes != first.bytes);
  // Without recording there is no replay.
  twin.set_recording(false, false);
  run_episode(twin, 3);
  CHECK(twin.replay() == nullptr);
}

TEST_CASE("replay: the killbox raid's structures, doors and lords and the Env's stats agree with the events") {
  Env env(world_test::vanilla_pack(),
          config_for(library_spec("raid_killbox_8v5"), {"bot:killbox_camper", "bot:deathball_focus"}));
  const Recorded run = record(env, 5);
  REQUIRE(run.log.outcome.state == EpisodeState::Terminated);
  const Replay& replay = run.replay;
  check_final_state(env, replay);
  CHECK(replay_from_json(Json::parse(run.bytes)) == replay);

  int lords = 0;
  int building_damage = 0;
  std::map<ThingId, int> team_of;
  for (std::size_t t = 0; t < replay.teams.size(); ++t) {
    for (const ReplayParticipant& p : replay.teams[t].participants) team_of[p.pawn] = static_cast<int>(t);
  }
  std::vector<int> launches(2, 0);
  std::vector<int> hits(2, 0);
  std::vector<float> dealt(2, 0.0f);
  for (const ReplayFrame& frame : replay.frames) {
    for (const ReplayEvent& event : frame.events) {
      if (std::holds_alternative<ReplayLord>(event)) ++lords;
      if (const auto* shot = std::get_if<ReplayShot>(&event); shot != nullptr && team_of.contains(shot->launcher)) {
        ++launches[static_cast<std::size_t>(team_of[shot->launcher])];
      }
      if (const auto* blow = std::get_if<ReplayMelee>(&event);
          blow != nullptr && blow->result == "hit" && team_of.contains(blow->attacker)) {
        ++hits[static_cast<std::size_t>(team_of[blow->attacker])];
      }
      if (const auto* damage = std::get_if<ReplayDamage>(&event)) {
        building_damage += damage->hit_points >= 0 ? 1 : 0;
        if (team_of.contains(damage->victim) && team_of.contains(damage->instigator) &&
            team_of[damage->victim] != team_of[damage->instigator]) {
          dealt[static_cast<std::size_t>(team_of[damage->instigator])] += damage->amount;
        }
      }
    }
  }
  // The raid's lords appear at the start and when their toils change.
  CHECK(lords >= 2);
  CHECK(building_damage > 0);
  // Every shot a pawn fires launches a projectile and every blow is a melee
  // event; the stats count the casts that went off (Verb.TryCastShot true),
  // the shots and the blows that hit. The damage dealt to hostile
  // participants sums the same events in the same order.
  const EpisodeStats& stats = env.stats();
  for (std::size_t t = 0; t < 2; ++t) {
    CHECK(launches[t] > 0);
    CHECK_EQ(stats.teams[t].shots, launches[t] + hits[t]);
    CHECK_EQ(stats.teams[t].damage_dealt, dealt[t]);
    CHECK(stats.teams[t].first_shot_tick > 0);
    CHECK(stats.teams[t].active_pawn_ticks > 0);
  }
  CHECK_EQ(stats.teams[0].pawns, 5);
  CHECK_EQ(stats.teams[1].pawns, 8);
  CHECK_EQ(stats.teams[0].damage_taken, dealt[1]);
}

TEST_CASE("replay: recording leaves the fight unchanged and holds its state after every tick") {
  // The killbox raid under the game's AI on both sides, to its end: turrets
  // aiming, warming up and cooling down, melee blows at the doorway, grenades
  // whose blasts spread over several ticks, staggers and deaths.
  const Decoder killbox = lockstep("raid_killbox_8v5", {"vanilla", "vanilla"}, 2, 20000);
  CHECK(killbox.count_of("turret") > 10);
  CHECK(killbox.count_of("melee") > 0);
  CHECK_EQ(killbox.melee_hits_with_damage, killbox.melee_hits);
  CHECK(killbox.count_of("death") > 0);
  CHECK(killbox.count_of("blast") > killbox.count_of("explosion"));
  CHECK(killbox.staggers > 0);
  // A pawn that dies staggered or mid-stance keeps those counters off the
  // map: each is written once as held.
  CHECK(killbox.held > 0);
  CHECK(killbox.aims > 0);
  CHECK(killbox.destinations > 0);
  // The bunker breach under the game's AI: molotovs whose fires grow on the
  // ground.
  const Decoder bunker = lockstep("raid_bunker_6v4", {"vanilla", "vanilla"}, 7, 1500);
  CHECK(bunker.count_of("blast") > 0);
  CHECK(bunker.count_of("fire_size") > 0);
  // The policy's duel against a bot: decisions applied as a step begins and
  // inside it, Moves naming their candidate rows.
  const Decoder duel = lockstep("duel_cover", {"policy", "bot:rush"}, 3, 20000);
  CHECK(duel.candidates > 0);
  CHECK(duel.policy_decisions > 0);
  CHECK(duel.decisions > duel.policy_decisions);
}

TEST_CASE("replay: the reader refuses what the format does not hold") {
  Env env(world_test::vanilla_pack(), config_for(library_spec("duel_pistols"), {"bot:rush", "bot:hold"}));
  const Json good = replay_to_json(record(env, 2).replay);
  const auto refuses = [](const Json& json, std::string_view message) {
    try {
      static_cast<void>(replay_from_json(json));
      CHECK(false);
    } catch (const std::invalid_argument& error) {
      CHECK(std::string(error.what()).find(message) != std::string::npos);
    }
  };
  const auto with_frame_event = [&](std::string_view event) { return with_last_event(good, event); };
  Json earlier = good;
  earlier.set("format", "rwsim-replay-1");
  refuses(earlier, "rwsim-replay-1 is the earlier format");
  Json later = good;
  later.set("format", "rwsim-replay-5");
  refuses(later, "expected \"rwsim-replay-4\", \"rwsim-replay-3\" or \"rwsim-replay-2\"");
  // rwsim-replay-3 holds no gas, shield, flight or effect, no invisibility
  // and no battery; otherwise it reads as rwsim-replay-4.
  const Json v3 = as_v3(good);
  const Replay read_v3 = replay_from_json(v3);
  CHECK_EQ(read_v3.frames.size(), replay_from_json(good).frames.size());
  CHECK(!std::get<ReplayPawn>(read_v3.frames.front().events.front()).invisible.has_value());
  refuses(with_last_event(v3, R"({"type": "pawn", "id": 1, "invisible": true})"),
          "rwsim-replay-3 records no invisibility");
  // rwsim-replay-2 holds no ability use and an action of a kind and an
  // argument either.
  Json v2 = v3;
  v2.set("format", "rwsim-replay-2");
  CHECK(replay_from_json(v2) == read_v3);
  const char* ability = R"({"type": "ability", "caster": 1, "ability": "Stun", "effects": ["stun"],
                            "target": 2, "destination": -1})";
  const ReplayAbility expected{1, "Stun", {"stun"}, ReplayTarget{2, Cell::invalid()}, ReplayTarget{}};
  const Replay with_ability = replay_from_json(with_frame_event(ability));
  CHECK(std::get<ReplayAbility>(with_ability.frames.back().events.front()) == expected);
  CHECK(replay_from_json(replay_to_json(with_ability)) == with_ability);
  Json v2_ability = with_last_event(v3, ability);
  v2_ability.set("format", "rwsim-replay-2");
  refuses(v2_ability, "rwsim-replay-2 records no ability use");
  refuses(with_frame_event(R"({"type": "ability", "caster": 1, "ability": "Stun", "effects": ["sleep"],
                               "target": 2, "destination": -1})"),
          "not an effect family");
  Json extra = good;
  extra.set("viewer", true);
  refuses(extra, "viewer");
  Json short_map = good;
  Json map = good.at("map");
  map.set("terrain", Json::parse("[5, 0]"));
  short_map.set("map", map);
  refuses(short_map, "covers 5 cells");
  refuses(with_frame_event(R"({"type": "teleport", "id": 1})"), "unknown event type");
  // The full suite's records.
  const char* gas = R"({"type": "gas", "gas": "BlindSmoke", "cells": [3, 255, 9, 0]})";
  const Replay with_gas = replay_from_json(with_frame_event(gas));
  CHECK(std::get<ReplayGas>(with_gas.frames.back().events.front()) ==
        (ReplayGas{"BlindSmoke", {{3, 255}, {9, 0}}}));
  CHECK(replay_from_json(replay_to_json(with_gas)) == with_gas);
  refuses(with_last_event(v3, gas), "rwsim-replay-3 records no gas");
  refuses(with_last_event(v3, R"({"type": "turret", "id": 1, "battery": 3})"), "rwsim-replay-3 records no battery");
  refuses(with_frame_event(R"({"type": "gas", "gas": "Steam", "cells": [3, 255]})"), "not a GasType");
  refuses(with_frame_event(R"({"type": "gas", "gas": "ToxGas", "cells": [9, 1, 3, 2]})"),
          "expected ascending cell indices");
  refuses(with_frame_event(R"({"type": "gas", "gas": "ToxGas", "cells": [9, 256]})"), "expected a density of 0 to 255");
  refuses(with_frame_event(R"({"type": "gas", "gas": "ToxGas", "cells": [9]})"), "expected index, density pairs");
  const char* shield = R"({"type": "shield", "id": 4, "radius": 4.9, "hit_points": -1, "max_hit_points": -1,
                           "active": true, "charging": 0, "disarmed": 0, "expires": 1800})";
  const Replay with_shield = replay_from_json(with_frame_event(shield));
  const ReplayShield& read_shield = std::get<ReplayShield>(with_shield.frames.back().events.front());
  CHECK_EQ(read_shield.expires, std::optional<ReplayCountdown>(ReplayCountdown{1800, false}));
  CHECK(replay_from_json(replay_to_json(with_shield)) == with_shield);
  refuses(with_frame_event(R"({"type": "shield", "id": 4, "radius": 0})"), "expected a positive radius");
  const char* flight = R"({"type": "flight", "id": 7, "pawn": 1, "origin_x": 6.5, "origin_z": 28.5, "x": 20,
                           "z": 28, "ticks": 70, "flying": 0})";
  const Replay with_flight = replay_from_json(with_frame_event(flight));
  CHECK(std::get<ReplayFlight>(with_flight.frames.back().events.front()) ==
        (ReplayFlight{7, 1, 6.5f, 28.5f, Cell(20, 28), 70, 0}));
  CHECK(replay_from_json(replay_to_json(with_flight)) == with_flight);
  refuses(with_frame_event(R"({"type": "flight", "id": 7, "pawn": 1, "origin_x": 6.5, "origin_z": 28.5, "x": 20,
                               "z": 28, "ticks": 0, "flying": 0})"),
          "a flight lasts at least one tick");
  const char* effect = R"({"type": "effect", "pawn": 1, "hediff": 12, "def": "PsychicBurden", "family": "debuff",
                           "ticks": 1200})";
  const Replay with_effect = replay_from_json(with_frame_event(effect));
  CHECK(std::get<ReplayEffect>(with_effect.frames.back().events.front()) ==
        (ReplayEffect{1, 12, "PsychicBurden", "debuff", ReplayCountdown{1200, false}}));
  CHECK(replay_from_json(replay_to_json(with_effect)) == with_effect);
  refuses(with_frame_event(R"({"type": "effect", "pawn": 1, "hediff": 12, "def": "PsychicBurden", "ticks": 3})"),
          "give both def and family");
  refuses(with_frame_event(R"({"type": "effect", "pawn": 1, "hediff": 12, "def": "PsychicBurden", "family": "stun",
                               "ticks": 3})"),
          "expected buff, debuff or invisibility");
  CHECK(std::get<ReplayEffectEnd>(
            replay_from_json(with_frame_event(R"({"type": "effect_end", "pawn": 1, "hediff": 12})"))
                .frames.back()
                .events.front()) == (ReplayEffectEnd{1, 12}));
  refuses(with_frame_event(R"({"type": "turret", "id": 1, "battery": -2})"), "a counter is at least 0");
  // A command that raised the game's NullReferenceException, which the Env
  // logged and went on from.
  const char* command_error = R"({"type": "command_error", "pawn": 1, "command": "reload",
                                  "exception": "NullReferenceException in Pawn_JobTracker.StartJob"})";
  const Replay with_error = replay_from_json(with_frame_event(command_error));
  CHECK(std::get<ReplayCommandError>(with_error.frames.back().events.front()) ==
        (ReplayCommandError{1, "reload", "NullReferenceException in Pawn_JobTracker.StartJob"}));
  CHECK(replay_from_json(replay_to_json(with_error)) == with_error);
  refuses(with_last_event(v3, command_error), "rwsim-replay-3 records no command error");
  refuses(with_frame_event(R"({"type": "command_error", "pawn": 1, "command": "dance", "exception": ""})"),
          "expected idle, move, attack or a usable's kind");
  refuses(with_frame_event(R"({"type": "command_error", "pawn": 1, "command": "carry", "exception": ""})"),
          "expected idle, move, attack or a usable's kind");
  // A policy's use names the usable's kind: an ability, a pack or a carried drug.
  const auto drug_use = [](std::string_view usable) {
    return R"({"type": "decision", "pawn": 1, "policy": true,
               "action": {"kind": "use_ability", "argument": 0, "target": 0, "destination": -1},
               "use": {"usable": ")" + std::string(usable) + R"(", "def": "GoJuice", "effects": ["buff"],
                       "target": 1, "destination": -1}, "intent": null})";
  };
  const Replay with_drug = replay_from_json(with_frame_event(drug_use("drug")));
  CHECK_EQ(std::get<ReplayDecision>(with_drug.frames.back().events.front()).use->usable, "drug");
  CHECK(replay_from_json(replay_to_json(with_drug)) == with_drug);
  refuses(with_frame_event(drug_use("potion")), "expected ability, pack or drug");
  Json backwards = good;
  Json reversed = good.at("frames");
  std::ranges::reverse(reversed.as_array());
  backwards.set("frames", reversed);
  refuses(backwards, "ticks must ascend");
  Json bad_outcome = good;
  Json outcome = good.at("outcome");
  outcome.set("reason", "boredom");
  bad_outcome.set("outcome", outcome);
  refuses(bad_outcome, "boredom");
  // The additions: counters, targets, turrets, blows, beams, blasts, decisions.
  refuses(with_frame_event(R"({"type": "pawn", "id": 1, "stun": -3})"), "a counter is at least 0");
  refuses(with_frame_event(R"({"type": "pawn", "id": 1, "stagger": {"held": 4, "more": 1}})"), "unknown key");
  refuses(with_frame_event(R"({"type": "pawn", "id": 1, "aim": [3]})"), "expected a thing id, [x, z] or -1");
  refuses(with_frame_event(R"({"type": "turret", "id": 1, "warmup": true})"), "expected an integer");
  refuses(with_frame_event(R"({"type": "melee", "attacker": 1, "target": 2, "result": "parry"})"),
          "expected hit, miss or dodge");
  refuses(with_frame_event(R"({"type": "beam", "caster": 1, "target": 2, "x": 0, "z": 0, "hit": 5})"),
          "expected a cell [x, z] or -1");
  refuses(with_frame_event(R"({"type": "blast", "id": 1, "cells": [1, 2, 3]})"), "expected x, z pairs");
  refuses(with_frame_event(R"({"type": "decision", "pawn": 1, "policy": false, "action": null,
                               "candidate": {"x": 1, "z": 1, "generator": "cover", "generators": ["cover"]},
                               "intent": null})"),
          "only a Move picks a candidate row");
  refuses(with_frame_event(R"({"type": "decision", "pawn": 1, "policy": true,
                               "action": {"kind": "move", "argument": 2, "target": -1, "destination": -1},
                               "candidate": {"x": 1, "z": 1, "generator": "cover", "generators": ["peek"]},
                               "intent": null})"),
          "lacks the row's generator");
  refuses(with_frame_event(R"({"type": "decision", "pawn": 1, "policy": true,
                               "action": {"kind": "move", "argument": 2, "target": -1, "destination": -1},
                               "candidate": {"x": 1, "z": 1, "generator": "flank", "generators": ["flank"]},
                               "intent": null})"),
          "unknown candidate generator");
  Json no_schema = good;
  no_schema.set("action_schema", 0);
  refuses(no_schema, "expected a schema version");
}
