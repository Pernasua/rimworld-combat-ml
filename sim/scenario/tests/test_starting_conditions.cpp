// rwsim-scenario-1's starting conditions (a listed pawn's injuries and a
// fire burning on it): parsed and written back in the canonical form,
// refused at load with the path and the reason, and applied to the built
// pawns once the fight is set up. A document without them means what it
// meant.
//
// Numbers from the Defs: a human's Torso has 40 hit points and a Leg 30
// (HealthScale 1); a Cut hurts 0.0125 a severity point, so 70 points pass the
// PainShockThreshold of 0.8 and down the pawn.

#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/combat/fire.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

ScenarioSpec parse(const Json& json) { return ScenarioSpec::from_json(json, *vanilla_pack()); }

// duel_pistols with the members added to the west gunner.
Json duel_with(std::string_view members) {
  Json json = read_json("data/scenarios/duel_pistols.json");
  Json& target = json.find("teams")->as_array()[0].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  // Named: a range-for over a member of a temporary would read it after its
  // end (C++20 extends only the temporary the range binds).
  const Json added = Json::parse(members);
  for (const JsonMember& member : added.as_object()) target.set(member.key, member.value);
  return json;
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

// The severity of the pawn's hediff of the def on the part, -1 for none.
float severity_on(const Pawn& pawn, std::string_view def, std::string_view part) {
  const BodyPartRecord* record = find_body_part(health::body(pawn), part);
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def->def_name == def && hediff.part_index == record->index) return hediff.severity;
  }
  return -1.0f;
}

}  // namespace

TEST_CASE("starting conditions: injuries and a fire parse and write back; other pawns keep none") {
  // The canonical form writes a severity as a float (6.0), as every float.
  const Json json = duel_with(R"({
    "injuries": [{"def": "Cut", "part": "Torso", "severity": 6.0},
                 {"def": "Gunshot", "part": "left leg", "severity": 4.5}],
    "fire_size": 0.5
  })");
  const ScenarioSpec spec = parse(json);
  CHECK(spec.to_json() == json);
  CHECK(parse(spec.to_json()) == spec);
  const PawnSpec& pawn = spec.teams[0].squads[0].pawns[0];
  CHECK((pawn.injuries == std::vector<InjurySpec>{{"Cut", "Torso", 6.0f}, {"Gunshot", "left leg", 4.5f}}));
  CHECK_EQ(pawn.fire_size, 0.5f);
  const PawnSpec& east = spec.teams[1].squads[0].pawns[0];
  CHECK(east.injuries.empty());
  CHECK_EQ(east.fire_size, 0.0f);
}

TEST_CASE("starting conditions: a bad injury or fire is refused at load with its path and the reason") {
  refuses(R"({"injuries": [{"def": "BloodLoss", "part": "Torso", "severity": 1}]})", ".injuries[0].def",
          "BloodLoss is not an injury");
  refuses(R"({"injuries": [{"def": "Cut", "part": "Tail", "severity": 1}]})", ".injuries[0].part",
          "Human has no part Tail");
  // A part with a custom label is named by it.
  refuses(R"({"injuries": [{"def": "Cut", "part": "Leg", "severity": 1}]})", ".injuries[0].part",
          "Human has no part Leg");
  refuses(R"({"injuries": [{"def": "Cut", "part": "Torso", "severity": 0}]})", ".injuries[0].severity",
          "severity is above 0");
  refuses(R"({"injuries": []})", ".injuries", "list at least one injury");
  refuses(R"({"fire_size": 0.05})", ".fire_size", "a fire's size is 0.1 to 1.75");
  refuses(R"({"fire_size": 2})", ".fire_size", "a fire's size is 0.1 to 1.75");
}

TEST_CASE("starting conditions: the built pawns start injured, downed and burning") {
  Json json = duel_with(R"({
    "injuries": [{"def": "Cut", "part": "Torso", "severity": 30}, {"def": "Cut", "part": "left leg", "severity": 20},
                 {"def": "Cut", "part": "right leg", "severity": 20}]
  })");
  Json& east = json.find("teams")->as_array()[1].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  east.set("injuries", Json::parse(R"([{"def": "Cut", "part": "Torso", "severity": 5}])"));
  east.set("fire_size", Json(0.5));
  const ScenarioSpec spec = parse(json);
  BuiltScenario built = build(spec, 11);
  Pawn& west = pawn_of(*built.sim, built.instance.teams[0].squads[0].pawns[0].pawn);
  Pawn& burning = pawn_of(*built.sim, built.instance.teams[1].squads[0].pawns[0].pawn);
  CHECK_EQ(severity_on(west, "Cut", "Torso"), 30.0f);
  CHECK_EQ(severity_on(west, "Cut", "left leg"), 20.0f);
  CHECK_EQ(severity_on(west, "Cut", "right leg"), 20.0f);
  // 70 points of cuts at 0.0125 pain each: pain shock, so the pawn starts
  // downed (and a downed pawn is not drafted).
  CHECK(west.downed());
  CHECK(!west.drafted);
  CHECK(health::bleed_rate_total(west) > 0.0f);
  CHECK_EQ(severity_on(burning, "Cut", "Torso"), 5.0f);
  CHECK(!burning.downed());
  const Fire* fire = combat::attached_fire(burning);
  REQUIRE(fire != nullptr);
  CHECK_EQ(fire->fire.fire_size, 0.5f);
  CHECK(combat::is_burning(burning));
  // The fight runs on from there.
  built.sim->run(60);
}

TEST_CASE("starting conditions: an injury the part's health would not survive is refused at build") {
  // The load refuses it first for a grown adult's health (validate_ingame_loadout),
  // so the spec gets it past the reader: the build checks the built pawn's own.
  ScenarioSpec spec = parse(duel_with(R"({})"));
  spec.teams[0].squads[0].pawns[0].injuries = {{"Cut", "Torso", 40.0f}};
  CHECK_THROWS_AS(build(spec, 11), std::invalid_argument);
}
