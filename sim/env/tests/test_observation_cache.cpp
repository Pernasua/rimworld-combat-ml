// The observation cache (env/observation_cache.hpp) changes nothing but the
// time: library fights played through the Env with the cache on and off give
// the same observation bytes, masks, reward events, decision events, state
// hashes and outcomes, decision for decision. The policy squads answer with a
// seeded random legal action (python/rwsim's sample_legal_action, Use ability
// included: the full-suite fights' psycasts, gene abilities, packs and
// drugs act between ticks and within them), the other
// squads are bots (some of which read the candidates through the cache) or
// the vanilla AI, and an observe call between steps stands for the Python
// bootstrap. Within one tick, damage, a door opening and a wall's
// destruction reach the next observation as they reach an uncached one.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "ce_env_fixture.hpp"
#include "env_run_fixture.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/hashing.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// Per team, the control of each squad.
using SquadControls = std::vector<std::vector<std::string>>;

struct Trace {
  // Per decision and per observe call: the slot's buffers, hashed.
  std::vector<std::uint64_t> observations;
  std::vector<std::uint64_t> states;
  std::vector<std::pair<int, ThingId>> decisions;
  std::vector<RewardEvent> rewards;
  std::vector<DecisionEventRecord> events;
  Outcome outcome;
  ObservationCache::Counters counters;
};

std::uint64_t hash_buffers(std::span<const float> features, std::span<const std::uint8_t> token_mask,
                           std::span<const std::uint8_t> action_mask) {
  Fnv1a64 hash;
  hash.bytes(features.data(), features.size() * sizeof(float));
  hash.bytes(token_mask.data(), token_mask.size());
  hash.bytes(action_mask.data(), action_mask.size());
  return hash.value();
}

Trace play_spec(const std::shared_ptr<const DataPack>& pack, const scenario::ScenarioSpec& spec,
               const SquadControls& controls, std::uint64_t seed, bool cache, std::string_view schema_name = "") {
  EnvConfig config = config_for(spec, {}, TierSettings::high());
  config.pack_set = spec.pack_set;
  config.observation_schema = std::string(schema_name);
  for (std::size_t t = 0; t < controls.size(); ++t) config.teams[t].squad_control = controls[t];
  config.truncate_after_ticks = 2000;
  config.observation_cache = cache;
  Env env(pack, config);
  CHECK_EQ(env.observation_cache() != nullptr, cache);
  SlotBuffers buffers(env);
  SlotBuffers observed(env);
  const ObservationSchema& schema = env.schema();
  SeededRand rand(static_cast<std::int32_t>(seed));
  Trace trace;
  const StepResult* result = &env.reset(seed, buffers.view());
  std::vector<ThingId> participants;
  for (std::size_t t = 0; t < env.episode().teams.size(); ++t) {
    for (const ThingId pawn : team_pawns(env, static_cast<int>(t))) participants.push_back(pawn);
  }
  const auto slot = [&](SlotBuffers& b, int s) {
    const std::size_t fs = static_cast<std::size_t>(schema.feature_size);
    const std::size_t ts = static_cast<std::size_t>(schema.token_mask_size);
    const std::size_t as = static_cast<std::size_t>(schema.action_mask_size);
    const std::size_t k = static_cast<std::size_t>(s);
    return ObservationBuffers{std::span<float>(b.features).subspan(k * fs, fs),
                              std::span<std::uint8_t>(b.token_mask).subspan(k * ts, ts),
                              std::span<std::uint8_t>(b.action_mask).subspan(k * as, as)};
  };
  for (int step = 0; result->outcome.state == EpisodeState::Running; ++step) {
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) {
      const ObservationBuffers view = slot(buffers, d.slot);
      trace.observations.push_back(hash_buffers(view.features, view.token_mask, view.action_mask));
      trace.decisions.emplace_back(result->tick, d.pawn);
      actions.push_back(env::sample_legal_action(rand, view.action_mask, schema));
    }
    // A caller's observation between steps, as the Python bootstrap makes.
    if (step % 5 == 0) {
      const ThingId pawn = participants[static_cast<std::size_t>(step / 5) % participants.size()];
      if (std::as_const(env).simulation().world().find(pawn)->spawned) {
        const ObservationBuffers view = slot(observed, 0);
        env.observe(pawn, view);
        trace.observations.push_back(hash_buffers(view.features, view.token_mask, view.action_mask));
      }
    }
    result = &env.step(actions, buffers.view());
    trace.states.push_back(std::as_const(env).simulation().state_hash());
    trace.rewards.insert(trace.rewards.end(), result->rewards.begin(), result->rewards.end());
    trace.events.insert(trace.events.end(), result->decision_events.begin(), result->decision_events.end());
  }
  trace.outcome = result->outcome;
  if (cache) trace.counters = env.observation_cache()->counters();
  return trace;
}

Trace play(std::string_view scenario, const SquadControls& controls, std::uint64_t seed, bool cache) {
  return play_spec(world_test::vanilla_pack(), library_spec(scenario), controls, seed, cache);
}

bool same_rewards(const std::vector<RewardEvent>& a, const std::vector<RewardEvent>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    const RewardEvent& x = a[i];
    const RewardEvent& y = b[i];
    if (x.tick != y.tick || x.pawn != y.pawn || x.component != y.component || x.value != y.value ||
        x.subject != y.subject || x.tags != y.tags || x.subject_value != y.subject_value ||
        x.permanent_harm != y.permanent_harm || x.bleed_rate != y.bleed_rate) {
      return false;
    }
  }
  return true;
}

bool same_events(const std::vector<DecisionEventRecord>& a, const std::vector<DecisionEventRecord>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].tick != b[i].tick || a[i].pawn != b[i].pawn || a[i].event != b[i].event) return false;
  }
  return true;
}

// The first index where the sequences differ, or -1.
template <class T>
long first_difference(const std::vector<T>& a, const std::vector<T>& b) {
  for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
    if (!(a[i] == b[i])) return static_cast<long>(i);
  }
  return a.size() == b.size() ? -1 : static_cast<long>(std::min(a.size(), b.size()));
}

void check_same_fight(const std::shared_ptr<const DataPack>& pack, const scenario::ScenarioSpec& spec,
                      const SquadControls& controls, std::uint64_t seed, std::string_view schema = "") {
  const Trace on = play_spec(pack, spec, controls, seed, true, schema);
  const Trace off = play_spec(pack, spec, controls, seed, false, schema);
  std::printf("observation cache: %s seed %llu: %zu observations, %zu steps, %zu reward events, end tick %d\n",
              spec.name.c_str(), static_cast<unsigned long long>(seed), on.observations.size(), on.states.size(),
              on.rewards.size(), on.outcome.end_tick);
  REQUIRE(on.observations.size() > 50);
  CHECK_EQ(first_difference(on.observations, off.observations), -1L);
  CHECK_EQ(first_difference(on.decisions, off.decisions), -1L);
  CHECK_EQ(first_difference(on.states, off.states), -1L);
  CHECK(same_rewards(on.rewards, off.rewards));
  CHECK(same_events(on.events, off.events));
  CHECK(on.outcome.state == off.outcome.state);
  CHECK(on.outcome.reason == off.outcome.reason);
  CHECK_EQ(on.outcome.end_tick, off.outcome.end_tick);
  CHECK(on.outcome.teams == off.outcome.teams);
  // The cache shared work: sight tables across ticks, stats and summaries
  // within a world state.
  CHECK(on.counters.sight_hits > on.counters.sight_misses);
  CHECK(on.counters.stat_hits > 0);
  CHECK(on.counters.summary_hits > 0);
}

void check_same_fight(std::string_view scenario, const SquadControls& controls, std::uint64_t seed) {
  check_same_fight(world_test::vanilla_pack(), library_spec(scenario), controls, seed);
}

}  // namespace

TEST_CASE("observation cache: the killbox raid with policy squads on both sides, bots and the vanilla AI") {
  // Turrets (the arcs), doors, a melee colonist, grenadiers; two policy
  // teams decide in the same rounds.
  for (const std::uint64_t seed : {3u, 8u}) {
    check_same_fight("raid_killbox_8v5", {{"policy", "bot:stagger_kiter"}, {"policy", "bot:deathball_focus"}}, seed);
  }
  const Trace killbox = play("raid_killbox_8v5", {{"bot:killbox_camper", "vanilla"}, {"policy", "policy"}}, 5, true);
  CHECK(killbox.counters.turret_arc_hits > killbox.counters.turret_arc_misses);
}

TEST_CASE("observation cache: the bunker breach, the chokepoint and the rooms with bots and the vanilla AI") {
  check_same_fight("raid_bunker_6v4", {{"bot:door_peeker"}, {"policy"}}, 4);
  check_same_fight("team_8v8_chokepoint", {{"policy", "vanilla"}, {"bot:deathball_focus", "bot:stagger_kiter"}}, 2);
  check_same_fight("squad_4v4_rooms", {{"policy", "policy"}, {"vanilla", "bot:door_peeker"}}, 6);
}

TEST_CASE("observation cache: the full-suite squad and raid with policy squads on both sides") {
  check_same_fight("squad_4v4_full_suite", {{"policy"}, {"policy"}}, 1);
  check_same_fight("raid_killbox_full_suite", {{"policy", "policy"}, {"policy", "policy"}}, 2);
}

TEST_CASE("observation cache: damage, a door opening and a wall falling within a tick reach the next observation") {
  Env env(world_test::vanilla_pack(), config_for(library_spec("raid_killbox_8v5"), {"vanilla", "policy"}));
  SlotBuffers buffers(env);
  env.reset(3, buffers.view());
  // Taking the Simulation for writing clears the cache.
  World& world = env.simulation().world();
  const Map& map = world.map();
  Pawn& raider = pawn_of(env, team_pawns(env, 1)[0]);
  Pawn& colonist = pawn_of(env, team_pawns(env, 0)[0]);
  REQUIRE(raider.spawned);
  REQUIRE(colonist.spawned);
  SlotBuffers cached(env);
  SlotBuffers reference(env);
  ObservationBuilder uncached;
  const auto view = [](SlotBuffers& b) { return ObservationBuffers{b.features, b.token_mask, b.action_mask}; };
  // The raider's observation through the Env's cache, against one built
  // without a cache on the same state.
  const auto observe_both = [&] {
    env.observe(raider.id, view(cached));
    uncached.build(world, env.episode(), raider, view(reference));
    CHECK(cached.features == reference.features);
    CHECK(cached.token_mask == reference.token_mask);
    CHECK(cached.action_mask == reference.action_mask);
    return hash_buffers(cached.features, cached.token_mask, cached.action_mask);
  };
  const int tick = world.tick();
  const std::uint64_t first = observe_both();
  CHECK_EQ(observe_both(), first);

  // A bullet in the colonist changes an enemy row's health columns.
  DamageInfo dinfo;
  dinfo.def = &world.pack().get<DamageDef>("Bullet");
  dinfo.amount = 9.0f;
  dinfo.ignore_armor = true;
  dinfo.instigator = &raider;
  REQUIRE(combat::take_damage(world, colonist, dinfo).total_damage_dealt > 0.0f);
  const std::uint64_t hit = observe_both();
  CHECK(hit != first);

  // Every door opens, then every wall next to a colony door falls.
  std::vector<Building*> doors;
  for (Thing* thing : map.lister_things().all_things()) {
    Building* building = as_building(*thing);
    if (building != nullptr && building->spawned && building->door.has_value()) doors.push_back(building);
  }
  REQUIRE(!doors.empty());
  const std::uint64_t closed_version = map.sight_version();
  for (Building* door : doors) start_manual_open_by(world, *door);
  CHECK(map.sight_version() > closed_version);
  observe_both();
  std::vector<Thing*> walls;
  for (const Building* door : doors) {
    for (const Cell offset : gen_adj::kCardinalDirections) {
      const Cell c = door->position + offset;
      Building* edifice = c.in_bounds(map.size()) ? map.edifice_grid()[c] : nullptr;
      if (edifice != nullptr && !edifice->door.has_value() && edifice->def->passability == Traversability::Impassable &&
          std::ranges::find(walls, edifice) == walls.end()) {
        walls.push_back(edifice);
      }
    }
  }
  REQUIRE(!walls.empty());
  for (Thing* wall : walls) destroy(world, *wall);
  observe_both();
  CHECK_EQ(world.tick(), tick);
}

TEST_CASE("observation cache: a stat scope answers through the memo and puts the stat source back") {
  Env env(world_test::vanilla_pack(), config_for(library_spec("duel_pistols"), {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  env.reset(1, buffers.view());
  World& world = env.simulation().world();
  const StatSource* source = world.stats;
  const Pawn& pawn = pawn_of(env, team_pawns(env, 0)[0]);
  const StatDef& accuracy = world.pack().get<StatDef>("ShootingAccuracyPawn");
  const float direct = source->stat_value(pawn, accuracy, true);
  ObservationCache cache;
  {
    const ObservationCache::StatScope scope(&cache, world);
    CHECK(world.stats != source);
    // A nested scope over the same cache leaves the memo in place.
    {
      const ObservationCache::StatScope nested(&cache, world);
      CHECK(world.stats != source);
    }
    CHECK(world.stats != source);
    CHECK_EQ(world.stats->stat_value(pawn, accuracy, true), direct);
    CHECK_EQ(world.stats->stat_value(pawn, accuracy, true), direct);
    CHECK_EQ(cache.counters().stat_misses, 1);
    CHECK_EQ(cache.counters().stat_hits, 1);
  }
  CHECK(world.stats == source);
  {
    const ObservationCache::StatScope none(nullptr, world);
    CHECK(world.stats == source);
  }
}

TEST_CASE("observation cache: Combat Extended fights with policy squads, bots and the vanilla AI") {
  // Schema v3_ce's reads (the CE armor of the parts, the crouch cover around
  // each candidate, suppression, magazines, reloads, the danger at each cell)
  // with Reload, SwitchAmmo and the CE packs used between ticks and casts
  // that unload and reload within a tick; the grenadiers' rounds and
  // grenades as hazards.
  check_same_fight(ce_pack(), ce_rifles(), {{"policy"}, {"policy"}}, 7);
  check_same_fight(ce_pack(), ce_packs(), {{"policy"}, {"policy"}}, 3);
  check_same_fight(ce_pack(), ce_grenadiers(), {{"policy"}, {"policy"}}, 2);
  check_same_fight(ce_pack(), ce_library_spec("squad_4v4_rooms"), {{"policy", "bot:rush"}, {"vanilla", "policy"}}, 6);
  // The raid's LMG gunners set up their bipods, and CE's tactical AI runs
  // for the raiders of the game's AI.
  check_same_fight(ce_pack(), ce_library_spec("raid_6_vs_4_colonists"), {{"policy"}, {"vanilla"}}, 1);
  check_same_fight(ce_pack(), ce_library_spec("raid_6_vs_4_colonists"), {{"vanilla"}, {"policy"}}, 2);
}

TEST_CASE("observation cache: the Combat Extended library with policy squads and the vanilla AI") {
  // The library's embrasures (structure and candidate rows), its loaded CE
  // turret (the arc), the fireteam's rounds and smoke, and the full suite's
  // packs and gene abilities, with and without the cache.
  const auto ce_file = [](std::string_view name) {
    return scenario::load_scenario_file(test::source_path("data/scenarios/" + std::string(name) + ".json"),
                                        *ce_pack());
  };
  check_same_fight(ce_pack(), ce_file("ce_raid_embrasure_bunker"), {{"policy"}, {"vanilla"}}, 3);
  check_same_fight(ce_pack(), ce_file("ce_squad_4v4_fireteam"), {{"policy"}, {"policy"}}, 2);
  check_same_fight(ce_pack(), ce_file("ce_raid_full_suite"), {{"vanilla", "vanilla"}, {"policy", "policy"}}, 1);
}

namespace {

// A healing drill: a stranger in black (who carries five industrial
// medicine), a sanguophage, a downed and bleeding colonist and a burning
// one, on the west of an open 40 x 40 arena, against two mercenary gunners
// from the east; on the Combat Extended pack set with ce. Every healing
// usable of schemas v4 and v4_ce has a subject.
scenario::ScenarioSpec heal_drill(bool ce) {
  const std::string json = std::string(R"({
    "format": "rwsim-scenario-1",
    "name": "heal_drill",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [
          {"kind": "StrangerInBlack", "weapon": "Gun_Revolver"},
          {"kind": "Colonist", "weapon": "Gun_Revolver", "genes": ["Hemogenic", "Coagulate"]},
          {"kind": "Colonist", "weapon": "Gun_Revolver", "injuries": [
            {"def": "Cut", "part": "Torso", "severity": 30}, {"def": "Cut", "part": "left leg", "severity": 20},
            {"def": "Cut", "part": "right leg", "severity": 20}]},
          {"kind": "Colonist", "weapon": "Gun_Revolver", "fire_size": 0.4,
           "injuries": [{"def": "Cut", "part": "Torso", "severity": 6}]}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"},
                   {"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}
    ])") + (ce ? R"(, "ruleset": "combat_extended", "mod_packs": ["mods/combat_extended.json"])" : "") + "}";
  return ce ? ce_spec_from(json) : spec_from(json);
}

}  // namespace

TEST_CASE("observation cache: v4 and v4_ce fights with the healing usables") {
  // Schemas v4's and v4_ce's reads (the medicine, the skill, the fires, the
  // hemogen, the field tend, beat, carry and Coagulate rows and their
  // queries) with the policy using them between ticks, on the drills, the
  // full-suite squad and the Combat Extended fireteam.
  check_same_fight(world_test::vanilla_pack(), heal_drill(false), {{"policy"}, {"policy"}}, 4, "v4");
  check_same_fight(ce_pack(), heal_drill(true), {{"policy"}, {"policy"}}, 5, "v4_ce");
  check_same_fight(world_test::vanilla_pack(), library_spec("squad_4v4_full_suite"), {{"policy"}, {"bot:rush"}}, 3,
                   "v4");
  check_same_fight(ce_pack(),
                   scenario::load_scenario_file(test::source_path("data/scenarios/ce_squad_4v4_fireteam.json"),
                                                *ce_pack()),
                   {{"policy"}, {"policy"}}, 2, "v4_ce");
}
