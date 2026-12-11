// Pack sets (docs/data-pack.md, "Overlay packs"): rwsim-mod-pack-1 overlays
// layered on the vanilla pack before any def is made. The committed fixture
// (mod_pack_fixture.hpp) on the real vanilla pack checks the merged order,
// Def::index and the bound values; every refusal of the overlay reader and
// the merge is checked with its message; the ruleset follows the overlays'
// declarations; load_set reads the files beside the vanilla pack.

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "mod_pack_fixture.hpp"
#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/core/json_fields.hpp"
#include "rwsim/data/bind.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::data_test;

namespace {

const Json& vanilla_json() {
  static const Json json = Json::parse(io::read_file(vanilla_pack_path()));
  return json;
}

const DataPack& vanilla() {
  static const std::shared_ptr<const DataPack> pack = DataPack::load(vanilla_json());
  return *pack;
}

std::shared_ptr<const DataPack> load_with(const std::vector<ModPack>& mod_packs, BindReport* report = nullptr) {
  return DataPack::load(vanilla_json(), mod_packs, report);
}

// The fixture made against the vanilla pack, with a member replaced.
Json fixture_with(std::string_view key, Json value) {
  Json fixture = overlay_fixture(vanilla().source_hash());
  fixture.set(key, std::move(value));
  return fixture;
}

// The message the load of these overlays refuses them with; empty when it
// loads, or throws anything but std::invalid_argument.
std::string set_refusal(const std::vector<ModPack>& mod_packs) {
  try {
    static_cast<void>(load_with(mod_packs));
  } catch (const std::invalid_argument& error) {
    return error.what();
  }
  return {};
}

std::string refusal(Json overlay) {
  return set_refusal(std::vector<ModPack>{{std::string(kFixtureName), std::move(overlay)}});
}

bool contains(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

std::vector<std::string> thing_names(const DataPack& pack) {
  std::vector<std::string> names;
  for (const ThingDef& def : pack.defs<ThingDef>()) names.push_back(def.def_name);
  return names;
}

}  // namespace

TEST_CASE("mod packs: the committed fixture's placeholder base hash is refused until it is made against the pack") {
  const std::string message = refusal(committed_overlay_fixture());
  CHECK(message.starts_with("rwsim-mod-pack-1 mods/overlay_fixture.json: base_source_hash: "));
  CHECK(contains(message, "000000000000"));
  CHECK(contains(message, vanilla().source_hash()));
  CHECK(contains(message, "regenerate the overlay"));
  CHECK(refusal(overlay_fixture(vanilla().source_hash())).empty());
}

TEST_CASE("mod packs: power roles and protection come from a mod's component and building properties") {
  Json overlay = fixture_with("defs", Json::parse(R"json({"ThingDef": [
    {"defName": "FixtureBus", "category": "Building", "selectable": "True", "useHitPoints": "False",
     "building": {"allowWireConnection": "False", "isAttachment": "True", "isPowerConduit": "True"}, "comps": [
       {"@Class": "RimWorld.CompProperties_Power", "compClass": "Fixture.CompArcLink",
        "transmitsPower": "True"}]},
    {"defName": "FixtureGenerator", "category": "Building", "comps": [
       {"@Class": "CompProperties_Power", "compClass": "Fixture.CompFluxPlant", "transmitsPower": "True",
        "basePowerConsumption": "-450"},
       {"@Class": "CompProperties_Refuelable", "fuelCapacity": "20", "initialFuelPercent": "0.25",
        "fuelConsumptionRate": "11", "consumeFuelOnlyWhenUsed": "True", "consumeFuelOnlyWhenPowered": "True",
        "externalTicking": "True"}]},
    {"defName": "FixtureStorage", "category": "Building", "comps": [
       {"@Class": "CompProperties_Battery", "compClass": "Fixture.CompFluxCell", "transmitsPower": "True",
        "storedEnergyMax": "260", "efficiency": "0.8"}]},
    {"defName": "FixtureLoad", "category": "Building", "comps": [
       {"@Class": "CompProperties_Power", "compClass": "Fixture.CompFluxConsumer", "basePowerConsumption": "70",
        "idlePowerDraw": "9"}]}
  ]})json"));
  overlay.set("removed_defs", Json::object());
  const auto pack = load_with({{"mods/grid_fixture.json", std::move(overlay)}});

  const ThingDef& bus = pack->get<ThingDef>("FixtureBus");
  REQUIRE(bus.building.has_value());
  CHECK(bus.selectable && !bus.use_hit_points && bus.destroyable);
  CHECK(!bus.building->allow_wire_connection);
  CHECK(bus.building->is_attachment);
  CHECK(bus.building->is_power_conduit);
  CHECK(bus.ever_transmits_power());
  const auto* transmitter = bus.comp_properties<CompProperties_Power>();
  REQUIRE(transmitter != nullptr);
  CHECK_EQ(transmitter->comp_class, "CompArcLink");
  CHECK(transmitter->is_transmitter());
  CHECK(transmitter->transmits_power);
  CHECK(!transmitter->is_consumer() && !transmitter->is_producer());

  const ThingDef& generator = pack->get<ThingDef>("FixtureGenerator");
  const auto* producer = generator.comp_properties<CompProperties_Power>();
  REQUIRE(producer != nullptr);
  CHECK(producer->is_producer());
  CHECK(!producer->is_transmitter());
  CHECK(producer->transmits_power);
  CHECK_EQ(producer->base_power_consumption, -450.0f);
  const auto* fuel = generator.comp_properties<CompProperties_Refuelable>();
  REQUIRE(fuel != nullptr);
  CHECK_EQ(fuel->fuel_capacity * fuel->initial_fuel_percent, 5.0f);
  CHECK_EQ(fuel->fuel_consumption_rate, 11.0f);
  CHECK(fuel->consume_fuel_only_when_used && fuel->consume_fuel_only_when_powered && fuel->external_ticking);

  const auto* battery = pack->get<ThingDef>("FixtureStorage").comp_properties<CompProperties_Battery>();
  REQUIRE(battery != nullptr);
  CHECK_EQ(battery->comp_class, "CompFluxCell");
  CHECK(battery->is_battery() && !battery->is_transmitter());
  CHECK_EQ(battery->stored_energy_max, 260.0f);
  CHECK_EQ(battery->efficiency, 0.8f);

  const auto* consumer = pack->get<ThingDef>("FixtureLoad").comp_properties<CompProperties_Power>();
  REQUIRE(consumer != nullptr);
  CHECK(consumer->is_consumer() && !consumer->transmits_power);
  CHECK_EQ(consumer->base_power_consumption, 70.0f);
  CHECK_EQ(consumer->idle_power_draw, 9.0f);
}

TEST_CASE("mod packs: an overlay replaces in place, removes, moves to the end and appends, in the game's order") {
  BindReport report;
  const std::shared_ptr<const DataPack> merged =
      load_with({{std::string(kFixtureName), overlay_fixture(vanilla().source_hash())}}, &report);
  const DataPack& pack = *merged;

  // The pack set: the overlay by its name, the vanilla ruleset it declares,
  // the vanilla pack's header and its mods with the overlay's new one.
  CHECK(pack.mod_packs() == std::vector<std::string>{"mods/overlay_fixture.json"});
  CHECK(pack.ruleset() == Ruleset::Vanilla);
  CHECK(pack.pack_set() == (PackSet{Ruleset::Vanilla, {"mods/overlay_fixture.json"}}));
  CHECK_EQ(pack.source_hash(), vanilla().source_hash());
  CHECK_EQ(pack.game_version(), vanilla().game_version());
  std::vector<std::string> mods = vanilla().mods();
  mods.push_back("rwsim.overlayfixture");
  CHECK(pack.mods() == mods);
  CHECK(vanilla().mod_packs().empty());
  CHECK(vanilla().ruleset() == Ruleset::Vanilla);

  // The list: the vanilla list without the two removed defs, Bullet_Revolver
  // in its place, then the moved Gun_ChainShotgun and the new carbine in the
  // overlay's order. Def::index is the position.
  std::vector<std::string> expected = thing_names(vanilla());
  std::erase(expected, "Gun_PumpShotgun");
  std::erase(expected, "Gun_ChainShotgun");
  expected.push_back("Gun_ChainShotgun");
  expected.push_back("Gun_FixtureCarbine");
  CHECK(thing_names(pack) == expected);
  const Registry<ThingDef>& things = pack.defs<ThingDef>();
  for (std::size_t i = 0; i < things.size(); ++i) CHECK_EQ(things.at(i).index, i);
  const std::uint16_t pump = vanilla().get<ThingDef>("Gun_PumpShotgun").index;
  const std::uint16_t chain = vanilla().get<ThingDef>("Gun_ChainShotgun").index;
  REQUIRE(pump < chain);
  CHECK_EQ(pack.get<ThingDef>("Bullet_Revolver").index, vanilla().get<ThingDef>("Bullet_Revolver").index);
  // Every def after both removed ones moves up two places.
  const ThingDef& after = vanilla().defs<ThingDef>().at(chain + 1u);
  CHECK_EQ(pack.get<ThingDef>(after.def_name).index, after.index - 2);
  CHECK_EQ(pack.get<ThingDef>("Gun_ChainShotgun").index, things.size() - 2);
  CHECK_EQ(pack.get<ThingDef>("Gun_FixtureCarbine").index, things.size() - 1);
  CHECK(pack.find<ThingDef>("Gun_PumpShotgun") == nullptr);
  std::set<std::uint16_t> hashes;
  for (const ThingDef& def : things) hashes.insert(def.short_hash);
  CHECK_EQ(hashes.size(), things.size());
  // Other types are the vanilla pack's.
  REQUIRE(pack.defs<StatDef>().size() == vanilla().defs<StatDef>().size());
  for (const StatDef& stat : pack.defs<StatDef>()) {
    CHECK_EQ(stat.def_name, vanilla().defs<StatDef>().at(stat.index).def_name);
  }

  // A replaced def is the overlay's whole def: its stoppingPower is the C#
  // default 0.5 (ProjectileProperties.stoppingPower), not the vanilla 1.
  const ThingDef& bullet = pack.get<ThingDef>("Bullet_Revolver");
  CHECK_EQ(bullet.label, "fixture revolver bullet");
  CHECK_EQ(bullet.source, "OverlayFixture/Defs/Weapons.xml");
  REQUIRE(bullet.projectile.has_value());
  CHECK_EQ(bullet.projectile->damage_amount_base, 20);
  CHECK_EQ(bullet.projectile->speed, 70.0f);
  CHECK_EQ(bullet.projectile->stopping_power, 0.5f);
  CHECK_EQ(vanilla().get<ThingDef>("Bullet_Revolver").projectile->stopping_power, 1.0f);
  // A vanilla def's reference resolves to the replacement.
  const ThingDef& revolver = pack.get<ThingDef>("Gun_Revolver");
  REQUIRE(revolver.verbs.size() == 1u);
  CHECK(revolver.verbs[0].default_projectile == &bullet);
  // The moved def is the overlay's: a Spacer item with no verb.
  const ThingDef& moved = pack.get<ThingDef>("Gun_ChainShotgun");
  CHECK_EQ(moved.label, "fixture chain shotgun");
  CHECK(moved.tech_level == TechLevel::Spacer);
  CHECK(moved.verbs.empty());
  CHECK(!moved.is_weapon());
  // The new def binds and references the replaced bullet.
  const ThingDef& carbine = pack.get<ThingDef>("Gun_FixtureCarbine");
  CHECK(carbine.is_ranged_weapon());
  REQUIRE(carbine.verbs.size() == 1u);
  CHECK_EQ(carbine.verbs[0].range, 30.9f);
  CHECK_EQ(carbine.verbs[0].burst_shot_count, 2);
  CHECK(carbine.verbs[0].default_projectile == &bullet);
  CHECK(carbine.weapon_tags == std::vector<std::string>{"FixtureGun"});
  CHECK(report.load_errors.empty());
}

TEST_CASE("mod packs: overlays apply in order, each on the lists the ones before it left") {
  // A second overlay replaces the carbine the first added, removes the moved
  // chain shotgun and adds a def of a type the vanilla pack does not
  // register, which the report lists as skipped.
  Json second = Json::parse(R"({
    "format": "rwsim-mod-pack-1", "mod_id": "second", "ruleset": "vanilla", "mods": ["rwsim.second"],
    "base_source_hash": "", "source_hash": "2222",
    "removed_defs": {"ThingDef": ["Gun_ChainShotgun"]},
    "defs": {
      "ThingDef": [{"@source": "Second/Defs/Weapons.xml", "defName": "Gun_FixtureCarbine", "label": "second carbine",
                    "category": "Item"}],
      "ResearchProjectDef": [{"defName": "Research_Second"}]
    }
  })");
  second.set("base_source_hash", vanilla().source_hash());
  BindReport report;
  const std::shared_ptr<const DataPack> pack =
      load_with({{"mods/overlay_fixture.json", overlay_fixture(vanilla().source_hash())}, {"mods/second.json", second}},
                &report);
  CHECK(pack->mod_packs() == (std::vector<std::string>{"mods/overlay_fixture.json", "mods/second.json"}));
  CHECK(pack->find<ThingDef>("Gun_ChainShotgun") == nullptr);
  const ThingDef& carbine = pack->get<ThingDef>("Gun_FixtureCarbine");
  CHECK_EQ(carbine.label, "second carbine");
  CHECK(carbine.verbs.empty());
  CHECK_EQ(carbine.index, pack->defs<ThingDef>().size() - 1);
  CHECK_EQ(pack->defs<ThingDef>().size(), vanilla().defs<ThingDef>().size() - 1);
  CHECK(std::ranges::find(report.skipped_def_types, "ResearchProjectDef") != report.skipped_def_types.end());
  CHECK_EQ(pack->mods().back(), "rwsim.second");
  // The second overlay cannot remove what the first already removed.
  Json again = second;
  again.set("removed_defs", Json::parse(R"({"ThingDef": ["Gun_PumpShotgun"]})"));
  const std::string message = set_refusal(
      {{"mods/overlay_fixture.json", overlay_fixture(vanilla().source_hash())}, {"mods/second.json", again}});
  CHECK_EQ(message, "rwsim-mod-pack-1 mods/second.json: removed_defs.ThingDef: Gun_PumpShotgun is not a def of the "
                    "pack set the overlay layers on");
}

TEST_CASE("mod packs: the pack set's ruleset is combat_extended exactly when an overlay declares it") {
  Json ce = fixture_with("ruleset", "combat_extended");
  ce.set("mod_id", "ce_fixture");
  ce.set("removed_defs", Json::object());
  ce.set("defs", Json::object());
  const std::string hash = vanilla().source_hash();
  CHECK(load_with({{"mods/ce.json", ce}})->ruleset() == Ruleset::CombatExtended);
  CHECK(load_with({{"mods/overlay_fixture.json", overlay_fixture(hash)}, {"mods/ce.json", ce}})->ruleset() ==
        Ruleset::CombatExtended);
  const std::shared_ptr<const DataPack> both =
      load_with({{"mods/ce.json", ce}, {"mods/overlay_fixture.json", overlay_fixture(hash)}});
  CHECK(both->ruleset() == Ruleset::CombatExtended);
  CHECK(both->pack_set() ==
        (PackSet{Ruleset::CombatExtended, {"mods/ce.json", "mods/overlay_fixture.json"}}));
  CHECK(load_with({{"mods/overlay_fixture.json", overlay_fixture(hash)}})->ruleset() == Ruleset::Vanilla);
  // The names the formats use.
  CHECK_EQ(ruleset_name(Ruleset::Vanilla), "vanilla");
  CHECK_EQ(ruleset_name(Ruleset::CombatExtended), "combat_extended");
  CHECK(ruleset_from_name("combat_extended") == Ruleset::CombatExtended);
  CHECK(!ruleset_from_name("ce").has_value());
}

TEST_CASE("mod packs: the reader refuses a document that is not an rwsim-mod-pack-1 overlay, naming the member") {
  const std::string hash = vanilla().source_hash();
  const auto refuses = [&](Json overlay, std::string_view expected) {
    const std::string message = refusal(std::move(overlay));
    if (!contains(message, expected)) {
      std::cerr << "expected a refusal containing \"" << expected << "\", got \"" << message << "\"\n";
    }
    CHECK(contains(message, expected));
  };
  const auto without = [&](std::string_view key) {
    Json fixture = overlay_fixture(hash);
    std::erase_if(fixture.as_object(), [&](const JsonMember& member) { return member.key == key; });
    return fixture;
  };
  const std::string where = "rwsim-mod-pack-1 mods/overlay_fixture.json: ";
  refuses(Json::array(), where + ": expected an object");
  refuses(fixture_with("format", "rwsim-defs-1"), where + "format: expected \"rwsim-mod-pack-1\"");
  refuses(vanilla_json(), where + "format: expected \"rwsim-mod-pack-1\"");
  refuses(fixture_with("pack", 1), where + "pack: unknown key");
  for (const std::string_view key :
       {"format", "mod_id", "ruleset", "mods", "base_source_hash", "source_hash", "defs"}) {
    refuses(without(key), where + std::string(key) + ": missing");
  }
  // The optional members.
  for (const std::string_view key : {"mod_version", "mod_commit", "removed_defs", "skipped_def_types"}) {
    CHECK(refusal(without(key)).empty());
  }
  refuses(fixture_with("mod_id", 7), where + "mod_id: expected a non-empty string");
  refuses(fixture_with("mod_id", ""), where + "mod_id: expected a non-empty string");
  refuses(fixture_with("ruleset", "ce"), where + "ruleset: expected vanilla or combat_extended");
  refuses(fixture_with("mods", "ludeon.rimworld"), where + "mods: expected an array");
  refuses(fixture_with("mods", Json::parse("[1]")), where + "mods[0]: expected a non-empty string");
  refuses(fixture_with("mod_version", 1), where + "mod_version: expected a string");
  refuses(fixture_with("mod_commit", Json()), where + "mod_commit: expected a string");
  refuses(fixture_with("base_source_hash", 5), where + "base_source_hash: expected a non-empty string");
  refuses(fixture_with("source_hash", ""), where + "source_hash: expected a non-empty string");
  refuses(fixture_with("removed_defs", Json::array()), where + "removed_defs: expected an object");
  refuses(fixture_with("removed_defs", Json::parse(R"({"ThingDef": "Gun_Revolver"})")),
          where + "removed_defs.ThingDef: expected an array");
  refuses(fixture_with("removed_defs", Json::parse(R"({"ThingDef": [""]})")),
          where + "removed_defs.ThingDef[0]: expected a non-empty string");
  refuses(fixture_with("removed_defs", Json::parse(R"({"ThingDef": ["Gun_Revolver", "Gun_Revolver"]})")),
          where + "removed_defs.ThingDef[1]: Gun_Revolver is listed twice");
  refuses(fixture_with("removed_defs", Json::parse(R"({"ThingDef": ["Gun_Revolver"], "ThingDef": []})")),
          where + "removed_defs.ThingDef: listed twice");
  refuses(fixture_with("defs", Json::array()), where + "defs: expected an object");
  refuses(fixture_with("defs", Json::parse(R"({"ThingDef": {}})")), where + "defs.ThingDef: expected an array");
  refuses(fixture_with("defs", Json::parse(R"({"ThingDef": [1]})")), where + "defs.ThingDef[0]: expected a def object");
  refuses(fixture_with("defs", Json::parse(R"({"ThingDef": [{"label": "x"}]})")),
          where + "defs.ThingDef[0].defName: missing");
  refuses(fixture_with("defs", Json::parse(R"({"ThingDef": [{"defName": 3}]})")),
          where + "defs.ThingDef[0].defName: expected a non-empty string");
  refuses(fixture_with("defs", Json::parse(R"({"ThingDef": [{"defName": "A"}, {"defName": "A"}]})")),
          where + "defs.ThingDef[1].defName: A is defined twice");
  refuses(fixture_with("defs", Json::parse(R"({"ThingDef": [], "ThingDef": []})")),
          where + "defs.ThingDef: listed twice");
  refuses(fixture_with("skipped_def_types", Json::parse(R"({"ResearchProjectDef": -1})")),
          where + "skipped_def_types.ResearchProjectDef: expected a count of at least 0");
  refuses(fixture_with("skipped_def_types", Json::parse(R"({"ResearchProjectDef": "2"})")),
          where + "skipped_def_types.ResearchProjectDef: expected an integer");
}

TEST_CASE("mod packs: the merge refuses an overlay made against another pack, removing what is absent or a repeated "
          "mod id") {
  const std::string hash = vanilla().source_hash();
  const std::string message = refusal(fixture_with("base_source_hash", std::string(64, 'f')));
  CHECK_EQ(message, "rwsim-mod-pack-1 mods/overlay_fixture.json: base_source_hash: the overlay was made against the "
                    "vanilla pack " +
                        std::string(64, 'f') + ", the loaded one is " + hash + "; regenerate the overlay");
  CHECK_EQ(refusal(fixture_with("removed_defs", Json::parse(R"({"ThingDef": ["Gun_Nope"]})"))),
           "rwsim-mod-pack-1 mods/overlay_fixture.json: removed_defs.ThingDef: Gun_Nope is not a def of the pack set "
           "the overlay layers on");
  // A type the lists lack holds no def to remove.
  CHECK_EQ(refusal(fixture_with("removed_defs", Json::parse(R"({"ResearchProjectDef": ["Research_X"]})"))),
           "rwsim-mod-pack-1 mods/overlay_fixture.json: removed_defs.ResearchProjectDef: Research_X is not a def of "
           "the pack set the overlay layers on");
  // The same overlay twice, or two overlays of one mod.
  CHECK_EQ(set_refusal({{"mods/a.json", overlay_fixture(hash)}, {"mods/b.json", overlay_fixture(hash)}}),
           "rwsim-mod-pack-1 mods/b.json: mod_id: overlay_fixture is also the mod id of mods/a.json");
  // A vanilla pack without a source_hash takes no overlay.
  Json bare = vanilla_json();
  std::erase_if(bare.as_object(), [](const JsonMember& member) { return member.key == "source_hash"; });
  try {
    static_cast<void>(DataPack::load(bare, std::vector<ModPack>{{"mods/x.json", overlay_fixture(hash)}}));
    CHECK(false);
  } catch (const std::invalid_argument& error) {
    CHECK(contains(error.what(), "the loaded one is a pack without a source_hash"));
  }
}

TEST_CASE("mod packs: load_set reads the overlays beside the vanilla pack and the cache loads each set once") {
  const FixturePacks packs("data_load_set");
  const std::vector<std::string> names{std::string(kFixtureName)};
  const std::shared_ptr<const DataPack> pack = DataPack::load_set(packs.vanilla_file(), names);
  CHECK(pack->mod_packs() == names);
  CHECK_EQ(pack->get<ThingDef>("Bullet_Revolver").projectile->damage_amount_base, 20);
  CHECK(DataPack::load_set(packs.vanilla_file(), {})->mod_packs().empty());

  PackSetCache cache(packs.vanilla_file());
  const std::shared_ptr<const DataPack> first = cache.get(names);
  CHECK(first == cache.get(names));
  const std::shared_ptr<const DataPack> plain = cache.get({});
  CHECK(plain != first);
  CHECK(plain == cache.get({}));
  CHECK(plain->find<ThingDef>("Gun_FixtureCarbine") == nullptr);

  // A file that is not there, not JSON, or a name that is no relative path.
  CHECK_THROWS_AS(DataPack::load_set(packs.vanilla_file(), std::vector<std::string>{"mods/none.json"}),
                  std::runtime_error);
  io::write_file(packs.packs() / "mods" / "broken.json", "{\"format\": ");
  try {
    static_cast<void>(DataPack::load_set(packs.vanilla_file(), std::vector<std::string>{"mods/broken.json"}));
    CHECK(false);
  } catch (const std::invalid_argument& error) {
    CHECK(std::string(error.what()).starts_with("rwsim-mod-pack-1 mods/broken.json: "));
  }
  CHECK_THROWS_AS(DataPack::load_set(packs.vanilla_file(), std::vector<std::string>{""}), std::invalid_argument);
  const std::vector<std::string> absolute{(packs.packs() / kFixtureName).string()};
  CHECK_THROWS_AS(DataPack::load_set(packs.vanilla_file(), absolute), std::invalid_argument);
}

TEST_CASE("pack set: the ruleset and mod_packs members read strictly and write only what differs from the default") {
  const auto read = [](std::string_view text) {
    return read_pack_set(json_fields::Field("rwsim-test-1", "", Json::parse(text)));
  };
  CHECK(read(R"({"other": 1})") == PackSet{});
  const PackSet ce = read(R"({"ruleset": "combat_extended", "mod_packs": ["mods/combat_extended.json"]})");
  CHECK(ce == (PackSet{Ruleset::CombatExtended, {"mods/combat_extended.json"}}));
  CHECK_EQ(describe_pack_set(ce), "ruleset combat_extended, mod packs [mods/combat_extended.json]");
  CHECK_EQ(describe_pack_set(PackSet{}), "ruleset vanilla, mod packs []");
  Json written = Json::object();
  write_pack_set(written, ce);
  CHECK(written == Json::parse(R"({"ruleset": "combat_extended", "mod_packs": ["mods/combat_extended.json"]})"));
  Json plain = Json::object();
  write_pack_set(plain, PackSet{});
  CHECK_EQ(plain.size(), 0u);
  // A spelled-out default reads the same.
  CHECK(read(R"({"ruleset": "vanilla", "mod_packs": []})") == PackSet{});
  const auto message = [&](std::string_view text) {
    try {
      static_cast<void>(read(text));
    } catch (const std::invalid_argument& error) {
      return std::string(error.what());
    }
    return std::string();
  };
  CHECK_EQ(message(R"({"ruleset": "ce"})"), "rwsim-test-1: ruleset: expected vanilla or combat_extended");
  CHECK_EQ(message(R"({"ruleset": 1})"), "rwsim-test-1: ruleset: expected a string");
  CHECK_EQ(message(R"({"mod_packs": "mods/x.json"})"), "rwsim-test-1: mod_packs: expected an array");
  CHECK_EQ(message(R"({"mod_packs": [""]})"),
           "rwsim-test-1: mod_packs[0]: expected the path of an overlay pack relative to data/packs");
  CHECK_EQ(message(R"({"mod_packs": ["/tmp/x.json"]})"),
           "rwsim-test-1: mod_packs[0]: expected a path relative to data/packs, not the absolute path \"/tmp/x.json\"");
}
