#pragma once

// The committed overlay pack fixture (data/overlay_fixture.json beside this
// header) and a packs folder that holds it beside the vanilla pack, for the
// tests of every area that loads a pack set. The fixture carries a
// placeholder base_source_hash: the vanilla pack is generated, so the tests
// make it against the one on disk by setting its hash.
//
// The fixture, on ThingDef: replaces Bullet_Revolver in place (damage 20,
// speed 70, no stoppingPower), removes Gun_PumpShotgun, moves
// Gun_ChainShotgun to the end (removed, then defined again as a Spacer item
// without verbs) and adds Gun_FixtureCarbine after it (two-shot bursts of
// Bullet_Revolver, range 30.9, weapon tag FixtureGun only, so no pawn kind
// draws it).

#include <unistd.h>

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/test/test.hpp"

namespace rwsim::data_test {

inline constexpr std::string_view kFixtureName = "mods/overlay_fixture.json";

inline std::string vanilla_pack_path() {
  const std::string path = test::source_path("data/packs/vanilla.json");
  if (!std::filesystem::exists(path)) {
    throw std::runtime_error(path + " is missing: run RWSIM_JOBS=2 scripts/check.sh, which builds the vanilla pack "
                                    "before the tests");
  }
  return path;
}

// The vanilla pack's source_hash, read from the manifest the pack matches.
inline std::string vanilla_source_hash() {
  return Json::parse(io::read_file(test::source_path("data/manifest.json"))).at("source_hash").as_string();
}

// The fixture as committed, with the placeholder base_source_hash.
inline Json committed_overlay_fixture() {
  return Json::parse(io::read_file(test::source_path("sim/data/tests/data/overlay_fixture.json")));
}

// The fixture made against the vanilla pack with this source_hash.
inline Json overlay_fixture(const std::string& base_source_hash) {
  Json fixture = committed_overlay_fixture();
  fixture.set("base_source_hash", base_source_hash);
  return fixture;
}

// The fixture's pack set on the vanilla pack on disk, loaded once per test
// program.
inline std::shared_ptr<const DataPack> fixture_pack_set() {
  static const std::shared_ptr<const DataPack> pack = [] {
    const std::vector<ModPack> mod_packs{{std::string(kFixtureName), overlay_fixture(vanilla_source_hash())}};
    return DataPack::load(Json::parse(io::read_file(vanilla_pack_path())), mod_packs);
  }();
  return pack;
}

// The fixture's pack set as a scenario or an env config names it.
inline PackSet fixture_set() { return {Ruleset::Vanilla, {std::string(kFixtureName)}}; }

// The library pistol duel (data/scenarios/duel_pistols.json) on the fixture's
// pack set, as an rwsim-scenario-1 document: named fixture_duel, its
// mod_packs after its name, the west pawn with the fixture's carbine, which
// only that pack set has.
inline Json fixture_duel_scenario() {
  const Json duel = Json::parse(io::read_file(test::source_path("data/scenarios/duel_pistols.json")));
  Json json = Json::object();
  for (const JsonMember& member : duel.as_object()) {
    json.set(member.key, member.value);
    if (member.key == "name") json.set("mod_packs", Json::parse(R"(["mods/overlay_fixture.json"])"));
  }
  json.set("name", "fixture_duel");
  Json& pawn = json.find("teams")->as_array()[0].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  pawn.set("weapon", "Gun_FixtureCarbine");
  return json;
}

// A packs folder in a temporary directory, removed with its contents at the
// end: vanilla.json (a link to data/packs/vanilla.json) and the fixture at
// kFixtureName made against it. root() is a data directory holding it as
// packs/.
class FixturePacks {
 public:
  explicit FixturePacks(std::string_view name)
      : root_(std::filesystem::temp_directory_path() /
              ("rwsim_packs_" + std::to_string(getpid()) + "_" + std::string(name))) {
    std::filesystem::remove_all(root_);
    std::filesystem::create_directories(packs() / "mods");
    std::filesystem::create_symlink(vanilla_pack_path(), vanilla_file());
    io::write_file(packs() / kFixtureName, overlay_fixture(vanilla_source_hash()).dump(1));
  }
  ~FixturePacks() { std::filesystem::remove_all(root_); }
  FixturePacks(const FixturePacks&) = delete;
  FixturePacks& operator=(const FixturePacks&) = delete;

  const std::filesystem::path& root() const { return root_; }
  std::filesystem::path packs() const { return root_ / "packs"; }
  std::filesystem::path vanilla_file() const { return packs() / "vanilla.json"; }

 private:
  std::filesystem::path root_;
};

}  // namespace rwsim::data_test
