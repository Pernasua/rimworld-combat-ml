// rwsim-scenario-1's pack set: the optional "ruleset" and "mod_packs" a
// scenario names its pack set with, read before any def name and checked
// against the pack it is read with; left out of the canonical form when they
// are the vanilla pack's; read without a pack by the tools that load the pack
// set first; and a fight of the overlay fixture's pack set built and run.

#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

#include "../../data/tests/mod_pack_fixture.hpp"
#include "arena_fixture.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/scenario/soak.hpp"
#include "rwsim/world/pawn.hpp"

using namespace rwsim;
using namespace rwsim::scenario;

namespace {

Json library_json(std::string_view name) {
  return scenario_test::read_json("data/scenarios/" + std::string(name) + ".json");
}

Json fixture_duel() { return data_test::fixture_duel_scenario(); }

std::string refusal(const Json& json, const DataPack& pack) {
  try {
    static_cast<void>(ScenarioSpec::from_json(json, pack));
  } catch (const std::invalid_argument& error) {
    return error.what();
  }
  return {};
}

}  // namespace

TEST_CASE("scenario pack set: a scenario names its pack set after its name, and the vanilla one not at all") {
  const ScenarioSpec spec = ScenarioSpec::from_json(fixture_duel(), *data_test::fixture_pack_set());
  CHECK(spec.pack_set == data_test::fixture_set());
  CHECK_EQ(spec.teams[0].squads[0].pawns[0].weapon, "Gun_FixtureCarbine");
  const Json written = spec.to_json();
  CHECK(written == fixture_duel());
  REQUIRE(written.as_object().size() > 3u);
  CHECK_EQ(written.as_object()[2].key, "mod_packs");
  CHECK(ScenarioSpec::from_json(written, *data_test::fixture_pack_set()) == spec);

  // A library scenario names the vanilla pack set by leaving both out; spelled
  // out, they read the same and write back without them.
  Json spelled = library_json("duel_pistols");
  spelled.set("ruleset", "vanilla");
  spelled.set("mod_packs", Json::array());
  const ScenarioSpec duel = ScenarioSpec::from_json(spelled, *scenario_test::vanilla_pack());
  CHECK(duel.pack_set == PackSet{});
  CHECK(duel.to_json() == library_json("duel_pistols"));
}

TEST_CASE("scenario pack set: a scenario read with another pack set is refused before any def name") {
  // The fixture duel on the vanilla pack: refused for its pack set, not for
  // the carbine the vanilla pack lacks.
  CHECK_EQ(refusal(fixture_duel(), *scenario_test::vanilla_pack()),
           "rwsim-scenario-1: mod_packs: the scenario runs on the pack set ruleset vanilla, mod packs "
           "[mods/overlay_fixture.json], not the loaded ruleset vanilla, mod packs []");
  // A vanilla scenario on the fixture's pack set.
  CHECK_EQ(refusal(library_json("duel_pistols"), *data_test::fixture_pack_set()),
           "rwsim-scenario-1: mod_packs: the scenario runs on the pack set ruleset vanilla, mod packs [], not the "
           "loaded ruleset vanilla, mod packs [mods/overlay_fixture.json]");
  // The right overlays under another ruleset.
  Json ce = fixture_duel();
  ce.set("ruleset", "combat_extended");
  CHECK_EQ(refusal(ce, *data_test::fixture_pack_set()),
           "rwsim-scenario-1: ruleset: the scenario runs on the pack set ruleset combat_extended, mod packs "
           "[mods/overlay_fixture.json], not the loaded ruleset vanilla, mod packs [mods/overlay_fixture.json]");
  // The members' own form.
  Json bad = library_json("duel_pistols");
  bad.set("ruleset", "modded");
  CHECK_EQ(refusal(bad, *scenario_test::vanilla_pack()),
           "rwsim-scenario-1: ruleset: expected vanilla or combat_extended");
  bad = library_json("duel_pistols");
  bad.set("mod_packs", "mods/overlay_fixture.json");
  CHECK_EQ(refusal(bad, *scenario_test::vanilla_pack()), "rwsim-scenario-1: mod_packs: expected an array");
}

TEST_CASE("scenario pack set: a tool reads a scenario file's pack set without a pack") {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / ("rwsim_scenario_pack_set_" + std::to_string(getpid()));
  std::filesystem::create_directories(dir);
  io::write_file(dir / "fixture_duel.json", fixture_duel().dump(2));
  CHECK(scenario_file_pack_set(dir / "fixture_duel.json") == data_test::fixture_set());
  CHECK(scenario_file_pack_set(test::source_path("data/scenarios/raid_killbox_8v5.json")) == PackSet{});
  Json bad = fixture_duel();
  bad.set("ruleset", "modded");
  io::write_file(dir / "bad.json", bad.dump(2));
  try {
    static_cast<void>(scenario_file_pack_set(dir / "bad.json"));
    CHECK(false);
  } catch (const std::invalid_argument& error) {
    CHECK_EQ(std::string(error.what()),
             (dir / "bad.json").string() + ": rwsim-scenario-1: ruleset: expected vanilla or combat_extended");
  }
  CHECK_THROWS_AS(scenario_file_pack_set(dir / "none.json"), std::runtime_error);
  std::filesystem::remove_all(dir);
}

TEST_CASE("scenario pack set: a fight on the overlay fixture's pack set builds and runs to its end") {
  const std::shared_ptr<const DataPack> pack = data_test::fixture_pack_set();
  const ScenarioSpec spec = ScenarioSpec::from_json(fixture_duel(), *pack);
  BuiltScenario built = make_simulation(pack, spec, 3, test::source_path("data"));
  const World& world = built.sim->world();
  CHECK(&world.pack() == pack.get());
  const Pawn& gunner = *as_pawn(*world.find(built.instance.teams[0].squads[0].pawns[0].pawn));
  REQUIRE(primary(gunner) != nullptr);
  CHECK_EQ(primary(gunner)->def->def_name, "Gun_FixtureCarbine");
  const FightResult result = run_to_end(*built.sim, built.instance);
  CHECK(result.ticks > 0);
  std::printf("scenario pack set: fixture_duel seed 3: %d ticks%s\n", result.ticks,
              result.timed_out ? " (timeout)" : "");
}
