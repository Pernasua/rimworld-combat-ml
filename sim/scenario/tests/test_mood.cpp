// The mood of generated pawns (ai/needs.hpp) and rwsim-scenario-1's input
// for a pawn's life outside the fight (PawnSpec::mood and mood_offset):
// generation gives every humanlike the mood need at 0.5 and the fight's
// first need interval moves it toward the instant level; the two fields
// parse, write back, set the built pawn's mood and are refused with their
// path and reason when out of range or on a pawn without a mood; the soak's
// mood census counts the checks of the game's MentalBreaker.
//
// Numbers from the Defs and the decompile: the Mood NeedDef's baseLevel 0.32,
// seekerRisePerHour 0.12 and seekerFallPerHour 0.08 over a 150-tick need
// interval (0.06 of an hour); a raider expects ExtremelyLow (+30) and a
// colonist's expectations read the colony (life outside the fight); the
// scenario's default difficulty, Rough, has colonistMoodOffset 0.

#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/ai/needs.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/need_defs.hpp"
#include "rwsim/scenario/loadout_legality.hpp"
#include "rwsim/scenario/soak.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

constexpr float kRise = 0.12f * 0.06f;
constexpr float kFall = 0.08f * 0.06f;

ScenarioSpec parse(const Json& json) { return ScenarioSpec::from_json(json, *vanilla_pack()); }

// duel_pistols with the members added to the west gunner.
Json duel_with(std::string_view members) {
  Json json = read_json("data/scenarios/duel_pistols.json");
  Json& target = json.find("teams")->as_array()[0].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  const Json added = Json::parse(members);
  for (const JsonMember& member : added.as_object()) target.set(member.key, member.value);
  return json;
}

// duel_pistols with the members added to both gunners.
Json duel_both(std::string_view members) {
  Json json = duel_with(members);
  Json& east = json.find("teams")->as_array()[1].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  const Json added = Json::parse(members);
  for (const JsonMember& member : added.as_object()) east.set(member.key, member.value);
  return json;
}

// The census of a duel whose gunners start at the mood with the offset,
// over the ticks.
MoodTally census_of(std::string_view members, int ticks) {
  BuiltScenario built = build(parse(duel_both(members)), 5);
  MoodCensus census(*built.sim, built.instance);
  for (int i = 0; i < ticks; ++i) {
    built.sim->tick();
    census.after_tick(*built.sim);
  }
  return census.tally();
}

void refuses(std::string_view members, std::string_view path, std::string_view reason) {
  try {
    (void)parse(duel_with(members));
    test::fail(__FILE__, __LINE__, std::string("accepted ") + std::string(members));
  } catch (const std::invalid_argument& error) {
    const std::string what = error.what();
    const std::string at = "teams[0].squads[0].pawns[0]" + std::string(path) + ": ";
    if (what.find(at) == std::string::npos || what.find(reason) == std::string::npos) {
      test::fail(__FILE__, __LINE__, "expected \"" + at + "...\" with \"" + std::string(reason) + "\", got " + what);
    }
  }
}

// The stage of the pawn's situational thought of the def, -1 when inactive.
// The mood thoughts' total brings the situational thoughts up to date
// (SituationalThoughtHandler.AppendMoodThoughts on dirty thoughts).
int situational_stage(World& world, Pawn& pawn, std::string_view def) {
  (void)total_mood_offset(world, pawn);
  for (const SituationalThought& thought : pawn.ai.needs.mood->situational) {
    if (thought.def->def_name == def) return thought.cur_stage_index;
  }
  return -1;
}

}  // namespace

TEST_CASE("mood: generation gives every humanlike the mood need at 0.5, a raider its ExtremelyLow expectations") {
  BuiltScenario built = build(library_spec("bench_5v5_open"), 1);
  World& world = built.sim->world();
  for (const ThingId id : built.instance.pawns()) {
    Pawn& pawn = pawn_of(*built.sim, id);
    REQUIRE(pawn.ai.needs.mood.has_value());
    CHECK(pawn.ai.needs.mood->def == &world.pack().get<NeedDef>("Mood"));
    CHECK_EQ(mood_level(pawn), 0.5f);
    CHECK_EQ(pawn.ai.needs.mood->outside_mood_offset, 0.0f);
    // ThoughtWorker_Expectations: a pawn not of the player's faction
    // expects ExtremelyLow, the def's stage 5; the colonists' expectation
    // is the colony's, outside the fight.
    const bool raider = pawn.faction != world.player_faction()->id;
    CHECK_EQ(situational_stage(world, pawn, "Expectations"), raider ? 5 : -1);
  }
  // Seed 1's third colonist (ShootingAccuracy) and fourth raider (TooSmart)
  // have no thought but the raider's expectations: instant levels 0.32 and
  // Clamp01(0.32 + 30 / 100) = 0.62.
  Pawn& colonist = pawn_of(*built.sim, built.instance.teams[0].squads[0].pawns[2].pawn);
  Pawn& raider = pawn_of(*built.sim, built.instance.teams[1].squads[0].pawns[3].pawn);
  CHECK_EQ(total_mood_offset(world, colonist), 0.0f);
  CHECK_EQ(total_mood_offset(world, raider), 30.0f);
  CHECK_EQ(mood_instant_level(world, colonist), 0.32f);
  CHECK_EQ(mood_instant_level(world, raider), mathf::clamp01(0.32f + 30.0f / 100.0f));
}

TEST_CASE("mood: the fight's first need interval moves each generated pawn one step toward its instant level") {
  BuiltScenario built = build(library_spec("bench_5v5_open"), 1);
  World& world = built.sim->world();
  // Need_Seeker.NeedInterval: up 0.12 * 0.06 or down 0.08 * 0.06, stopping
  // at the instant level; every pawn's level is 0.5 until its interval.
  int moved = 0;
  for (int tick = 0; tick < 150; ++tick) {
    built.sim->tick();
    for (const ThingId id : built.instance.pawns()) {
      Pawn& pawn = pawn_of(*built.sim, id);
      if (pawn.dead() || mood_level(pawn) == 0.5f || pawn.ai.needs.mood->last_instant_mood_check_tick != world.tick()) {
        continue;
      }
      // The level moved this tick, read against the instant level the seek
      // read (Need_Mood caches it for the tick).
      const float instant = pawn.ai.needs.mood->last_instant_mood;
      const float expected = instant > 0.5f ? mathf::min(0.5f + kRise, instant) : mathf::max(0.5f - kFall, instant);
      CHECK_EQ(mood_level(pawn), expected);
      ++moved;
    }
  }
  CHECK_EQ(moved, static_cast<int>(built.instance.pawns().size()));
  // The raider rose to 0.5072, the colonist fell to 0.4952.
  CHECK_EQ(mood_level(pawn_of(*built.sim, built.instance.teams[1].squads[0].pawns[3].pawn)), 0.5f + kRise);
  CHECK_EQ(mood_level(pawn_of(*built.sim, built.instance.teams[0].squads[0].pawns[2].pawn)), 0.5f - kFall);
  CHECK_NEAR(0.5f + kRise, 0.5072f, 1e-6f);
  CHECK_NEAR(0.5f - kFall, 0.4952f, 1e-6f);
}

TEST_CASE("mood: a pawn's mood and mood offset parse, write back and set the built pawn's mood") {
  const Json json = duel_with(R"({"mood": 0.25, "mood_offset": -12.5})");
  const ScenarioSpec spec = parse(json);
  CHECK(spec.to_json() == json);
  CHECK(parse(spec.to_json()) == spec);
  const PawnSpec& west = spec.teams[0].squads[0].pawns[0];
  CHECK_EQ(west.mood.value(), 0.25f);
  CHECK_EQ(west.mood_offset, -12.5f);
  // Left out, they mean a freshly generated pawn's, and the canonical form
  // leaves them out.
  const PawnSpec& east = spec.teams[1].squads[0].pawns[0];
  CHECK(!east.mood.has_value());
  CHECK_EQ(east.mood_offset, 0.0f);
  const Json written = spec.to_json();
  const Json& east_json =
      written.find("teams")->as_array()[1].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  CHECK(east_json.find("mood") == nullptr);
  CHECK(east_json.find("mood_offset") == nullptr);

  BuiltScenario built = build(spec, 11);
  World& world = built.sim->world();
  Pawn& gunner = pawn_of(*built.sim, built.instance.teams[0].squads[0].pawns[0].pawn);
  Pawn& other = pawn_of(*built.sim, built.instance.teams[1].squads[0].pawns[0].pawn);
  CHECK_EQ(mood_level(gunner), 0.25f);
  CHECK_EQ(mood_level(other), 0.5f);
  // The offset joins the thoughts' total in the instant level.
  CHECK_EQ(mood_instant_level(world, gunner),
           mathf::clamp01(0.32f + (total_mood_offset(world, gunner) + -12.5f) / 100.0f));
  // The whole range is a player's to reach.
  CHECK(parse(duel_with(R"({"mood": 0.0, "mood_offset": -500.0})")).teams[0].squads[0].pawns[0].mood == 0.0f);
  CHECK(parse(duel_with(R"({"mood": 1.0, "mood_offset": 500.0})")).teams[0].squads[0].pawns[0].mood == 1.0f);
}

TEST_CASE("mood: a mood outside 0 to 1, or a mood on a pawn without one, is refused with its path") {
  refuses(R"({"mood": 1.5})", ".mood", "a mood is 0 to 1");
  refuses(R"({"mood": -0.1})", ".mood", "a mood is 0 to 1");
  PawnSpec animal;
  animal.kind = "Muffalo";
  animal.mood = 0.4f;
  try {
    validate_ingame_loadout(*vanilla_pack(), animal);
    test::fail(__FILE__, __LINE__, "accepted a Muffalo's mood");
  } catch (const LoadoutRefusal& refusal) {
    CHECK_EQ(refusal.path(), std::string("mood"));
    CHECK(refusal.reason().find("Muffalo is not humanlike") != std::string::npos);
  }
  animal.mood.reset();
  animal.mood_offset = 3.0f;
  try {
    validate_ingame_loadout(*vanilla_pack(), animal);
    test::fail(__FILE__, __LINE__, "accepted a Muffalo's mood offset");
  } catch (const LoadoutRefusal& refusal) {
    CHECK_EQ(refusal.path(), std::string("mood_offset"));
  }
}

TEST_CASE("mood: the census counts the break checks below each threshold and the breaks the game would draw") {
  // Each gunner's MentalBreaker checks once every 150 ticks: two checks each
  // in the first 300.
  CHECK_EQ(census_of(R"({"mood": 0.5})", 300).checks, 4);
  // At 1, its instant level held at 1 by the offset, no check is below a
  // threshold.
  const MoodTally high = census_of(R"({"mood": 1.0, "mood_offset": 100.0})", 3000);
  CHECK_EQ(high.pawns, 2);
  CHECK(high.checks > 0);
  for (int i = 0; i < 3; ++i) {
    CHECK_EQ(high.below[i], 0);
    CHECK_EQ(high.pawns_below[i], 0);
  }
  CHECK_EQ(high.expected_breaks, 0.0);
  // At 0, held there, every check is below all three thresholds; from the
  // 14th in a row (2100 ticks below, past 2000) each gives the extreme
  // break's chance, 150 / (0.5 * 60000) = 0.005.
  const MoodTally low = census_of(R"({"mood": 0.0, "mood_offset": -100.0})", 3000);
  CHECK(low.checks >= 20);
  for (int i = 0; i < 3; ++i) {
    CHECK_EQ(low.below[i], low.checks);
    CHECK_EQ(low.pawns_below[i], 2);
    CHECK_EQ(low.past[i], low.past[0]);
  }
  CHECK(low.past[0] > 0);
  CHECK_NEAR(low.expected_breaks, static_cast<double>(low.past[2]) * 0.005, 1e-12);
}
