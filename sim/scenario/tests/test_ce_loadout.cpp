// Combat Extended's loadouts on the vanilla pack with the Combat Extended
// overlay: a generated pawn of a kind with LoadoutPropertiesExtension gets a
// loaded gun and its kind's magazines (Harmony_PawnWeaponGenerator's
// GenerateLoadoutFor), drawn the same way for the same seed; and a
// scenario's pawn names the rounds it carries and its gun's loaded round,
// which only a Combat Extended pack set reads.

#include <algorithm>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ce_scenario_fixture.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/loadout.hpp"
#include "rwsim/scenario/loadout_legality.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using namespace rwsim::scenario;

namespace {

namespace ce = combat::ce;

using scenario_test::ce_pack;
using scenario_test::CeScene;

// What the generator gave: the primary, its loaded round and count, and the
// inventory's stacks in order.
std::vector<std::string> gear_of(const Pawn& pawn) {
  std::vector<std::string> gear;
  for (const Thing* thing : pawn.equipment) {
    std::string entry = "equipped " + thing->def->def_name;
    if (ce::has_ammo_user(*thing)) {
      const ThingDef* loaded = ce::current_ammo(*thing);
      entry += " loaded " + (loaded != nullptr ? loaded->def_name : std::string("-")) + " x" +
               std::to_string(ce::cur_mag_count(*thing));
    }
    gear.push_back(entry);
  }
  for (const Thing* thing : pawn.apparel) gear.push_back("worn " + thing->def->def_name);
  for (const Thing* thing : pawn.inventory) {
    gear.push_back("carried " + thing->def->def_name + " x" + std::to_string(thing->stack_count));
  }
  return gear;
}

// A Combat Extended duel_pistols whose west gunner has the members merged in.
Json ce_duel_with_pawn(std::string_view members) {
  Json json = scenario_test::read_json("data/scenarios/duel_pistols.json");
  json.set("ruleset", "combat_extended");
  Json mods = Json::array();
  mods.push_back(Json("mods/combat_extended.json"));
  json.set("mod_packs", std::move(mods));
  Json& pawn = json.find("teams")->as_array()[0].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  const Json parsed = Json::parse(members);
  for (const JsonMember& member : parsed.as_object()) pawn.set(member.key, member.value);
  return json;
}

std::string refusal(const Json& json, const DataPack& pack) {
  try {
    static_cast<void>(ScenarioSpec::from_json(json, pack));
  } catch (const std::invalid_argument& error) {
    return error.what();
  }
  return {};
}

}  // namespace

TEST_CASE("Simple Sidearms: generated CE sidearms do not get free ammunition") {
  CeScene scene(47);
  scene.world.simple_sidearms = true;
  bool found = false;
  for (int i = 0; i < 48 && !found; ++i) {
    const Pawn& pawn = scene.generate("Mercenary_Gunner", i);
    for (const Thing* item : pawn.inventory) {
      if (!ce::has_ammo_user(*item) || !ce::use_ammo(*item)) continue;
      if (ce::cur_mag_count(*item) != 0) continue;  // CE's own loadout can supply loaded weapons.
      CHECK(item->holder == &pawn);
      REQUIRE(primary(pawn));
      CHECK(ce::cur_mag_count(*primary(pawn)) > 0);
      found = true;
    }
  }
  CHECK(found);
}

TEST_CASE("ce loadout: a generated mercenary gunner loads its gun and carries its kind's magazines, seed for seed") {
  CeScene scene(5);
  Pawn& pawn = scene.generate("Mercenary_Gunner", 3);
  Thing* gun = primary(pawn);
  REQUIRE(gun != nullptr);
  REQUIRE(ce::has_ammo_user(*gun));
  REQUIRE(ce::use_ammo(*gun));
  // LoadWeaponWithRandAmmo: a full magazine (CompAmmoUser.ResetAmmoCount) of
  // a round of the gun's set, which becomes the selected one.
  const ThingDef* loaded = ce::current_ammo(*gun);
  REQUIRE(loaded != nullptr);
  CHECK(ce::selected_ammo(*gun) == loaded);
  CHECK_EQ(ce::cur_mag_count(*gun), ce::mag_size(scene.world, *gun));
  // TryGenerateAmmoFor: RoundToInt(primaryMagazineCount 2 to 4) magazines of
  // the loaded round, at least the kind's minAmmoCount 20.
  const int magazine = ce::mag_size_override(scene.world, *gun) > 0 ? ce::mag_size_override(scene.world, *gun)
                                                                     : ce::mag_size(scene.world, *gun);
  const int carried = ce::ammo_count_of_def(pawn, *loaded);
  bool whole_magazines = false;
  for (int count = 2; count <= 4; ++count) whole_magazines = whole_magazines || carried == std::max(count * magazine, 20);
  CHECK(whole_magazines);
  // CompInventory weighs what the pawn holds.
  CHECK(pawn.combat.ce.inventory_weight > 0.0f);
  CHECK(pawn.combat.ce.inventory_weight <= ce::capacity_weight(scene.world, pawn));

  // The same seed draws the same gear in another world; the draws are the
  // generator's own stream.
  CeScene again(5);
  CHECK(gear_of(again.generate("Mercenary_Gunner", 3)) == gear_of(pawn));
}

TEST_CASE("ce loadout: rounds with room for less than one magazine unit stay out of the inventory") {
  CeScene scene(5);
  // This EMP grenadier's M79 (CE_GrenadeLauncher: magazine 1,
  // AmmoGenPerMagOverride 4, so a unit is 4 grenades) comes loaded, and its
  // inventory has room for fewer than 4 grenades: TryGenerateAmmoFor rounds
  // what fits down to whole units, none, and ThingOwner.TryAdd refuses the
  // empty stack (CanAcceptAnyOf).
  Pawn& pawn = scene.generate("Grenadier_EMP", 3);
  Thing* launcher = primary(pawn);
  REQUIRE(launcher != nullptr);
  REQUIRE(launcher->def->def_name == "CE_GrenadeLauncher");
  CHECK_EQ(ce::cur_mag_count(*launcher), 1);
  const ThingDef& round = *ce::current_ammo(*launcher);
  Thing& unit = make_thing(scene.world, &round);
  unit.stack_count = 4;
  CHECK(ce::can_fit_in_inventory(scene.world, pawn, unit) < 4);
  CHECK_EQ(ce::ammo_count_of_def(pawn, round), 0);
  for (const Thing* thing : pawn.inventory) CHECK(thing->stack_count > 0);
}

TEST_CASE("ce loadout: a heavy mercenary carrying two launchers asks their art and quality whether they stack") {
  // A heavy mercenary's Gun_TripleRocket (Combat Extended gives it CompQuality
  // beside its CompArt, whose minQualityForArtistic is Excellent) and the copy
  // TryGenerateAmmoFor carries as a one-use weapon's ammunition (made Normal).
  const auto carried = [](const Pawn& pawn) -> Thing* {
    for (Thing* thing : pawn.inventory) {
      if (thing->def->def_name == "Gun_TripleRocket") return thing;
    }
    return nullptr;
  };
  {
    CeScene scene(5);
    Pawn& pawn = scene.generate("Mercenary_Heavy", 20);
    Thing* launcher = primary(pawn);
    REQUIRE(launcher != nullptr);
    REQUIRE(launcher->def->def_name == "Gun_TripleRocket");
    Thing* copy = carried(pawn);
    REQUIRE(copy != nullptr);
    // PostProcessGeneratedGear rolled Normal for the kind's itemQuality
    // Normal, below the art's Excellent: no art set up on either.
    CHECK(launcher->quality == QualityCategory::Normal);
    CHECK(copy->quality == QualityCategory::Normal);
    CHECK(!launcher->art_active);
    CHECK(!copy->art_active);
    // CompArt allows it and CompQuality finds Normal on both.
    CHECK(can_stack_with(*copy, *launcher));
    // CompInventory.SwitchToNextViableWeapon puts the launcher away
    // (TryTransferEquipmentToContainer). ThingOwner.TryAdd asks the carried
    // copy, whose stack is already at the launcher's stackLimit of 1, so
    // nothing moves and the launcher is carried beside it.
    ce::transfer_equipment_to_inventory(scene.world, pawn, *launcher);
    CHECK(primary(pawn) == nullptr);
    CHECK_EQ(copy->stack_count, 1);
    CHECK(!launcher->destroyed);
    CHECK(std::ranges::find(pawn.inventory, launcher) != pawn.inventory.end());
  }
  {
    CeScene scene(9);
    Pawn& pawn = scene.generate("Mercenary_Heavy", 6);
    Thing* launcher = primary(pawn);
    REQUIRE(launcher != nullptr);
    REQUIRE(launcher->def->def_name == "Gun_TripleRocket");
    Thing* copy = carried(pawn);
    REQUIRE(copy != nullptr);
    // This launcher rolled Poor (the draw under 0.1): CompQuality refuses it
    // on the Normal copy.
    CHECK(launcher->quality == QualityCategory::Poor);
    CHECK(!can_stack_with(*copy, *launcher));
  }
}

TEST_CASE("ce loadout: gear given art quality sets its art up with TaleReference's seed draw, then stacks with nothing") {
  CeScene scene;
  Rand rand = scene.world.rand(rng_purpose::kPawnGen, 99);
  const ThingDef& def = scene.pack->get<ThingDef>("Gun_TripleRocket");
  Thing& launcher = make_thing(scene.world, &def);
  // CompQuality.SetQuality(q, Outsider), then CompArt.InitializeArt:
  // CanShowArt refuses Good, so no tale and no draw.
  set_quality_outsider(launcher, QualityCategory::Good, rand);
  CHECK(!launcher.art_active);
  CHECK_EQ(rand.draws(), 0u);
  // At Excellent, TaleManager.GetRandomTaleReferenceForArt(Outsider) gives
  // TaleReference.Taleless, whose seed is one Rand.Range(0, int.MaxValue).
  set_quality_outsider(launcher, QualityCategory::Excellent, rand);
  CHECK(launcher.art_active);
  CHECK_EQ(rand.draws(), 1u);
  // Art set up keeps its title: no second draw.
  set_quality_outsider(launcher, QualityCategory::Masterwork, rand);
  CHECK_EQ(rand.draws(), 1u);
  // CompArt.AllowStackWith reads the thing's own art: the launcher takes no
  // copy of its quality, while the copy would take the launcher.
  Thing& copy = make_thing(scene.world, &def);
  copy.quality = QualityCategory::Masterwork;
  CHECK(!can_stack_with(launcher, copy));
  CHECK(can_stack_with(copy, launcher));

  // The generator sets it up: a mechanitor's autopistol is forced to
  // Masterwork (forceWeaponQuality).
  CeScene again(5);
  Pawn& mechanitor = again.generate("Mechanitor_Basic", 1);
  REQUIRE(primary(mechanitor) != nullptr);
  CHECK(primary(mechanitor)->quality == QualityCategory::Masterwork);
  CHECK(primary(mechanitor)->art_active);
}

TEST_CASE("ce loadout: a scenario pawn names its carried rounds and its gun's loaded round") {
  const DataPack& pack = *ce_pack();
  const Json json = ce_duel_with_pawn(
      R"({"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle",)"
      R"( "ammo": [{"def": "Ammo_556x45mmNATO_AP", "count": 90}], "loaded_ammo": "Ammo_556x45mmNATO_AP"})");
  const ScenarioSpec spec = ScenarioSpec::from_json(json, pack);
  const PawnSpec& gunner = spec.teams[0].squads[0].pawns[0];
  REQUIRE(gunner.ammo.has_value());
  const std::vector<AmmoSpec> named{{"Ammo_556x45mmNATO_AP", 90}};
  CHECK(*gunner.ammo == named);
  CHECK_EQ(gunner.loaded_ammo, "Ammo_556x45mmNATO_AP");
  // The canonical form keeps them, and reads back the same.
  CHECK(ScenarioSpec::from_json(spec.to_json(), pack) == spec);

  // Applied to a generated gunner: its carried rounds give way to the 90 AP
  // rounds, and the rifle comes loaded with a full magazine of them.
  CeScene scene(9);
  Pawn& pawn = scene.generate("Mercenary_Gunner", 1);
  apply_loadout(scene.world, pawn, gunner);
  Thing* rifle = primary(pawn);
  REQUIRE(rifle != nullptr);
  CHECK_EQ(rifle->def->def_name, "Gun_AssaultRifle");
  CHECK_EQ(ce::current_ammo(*rifle)->def_name, "Ammo_556x45mmNATO_AP");
  CHECK_EQ(ce::cur_mag_count(*rifle), 30);
  std::vector<std::string> rounds;
  for (const Thing* thing : pawn.inventory) {
    if (thing->def->ammo != nullptr) rounds.push_back(thing->def->def_name + " x" + std::to_string(thing->stack_count));
  }
  CHECK(rounds == std::vector<std::string>{"Ammo_556x45mmNATO_AP x90"});

  // A count past the round's stackLimit is carried as several stacks, each
  // added to the inventory (ThingOwner.TryAdd), and CompInventory weighs all.
  const ThingDef& ap = pack.get<ThingDef>("Ammo_556x45mmNATO_AP");
  PawnSpec hoarder = gunner;
  hoarder.ammo = std::vector<AmmoSpec>{{"Ammo_556x45mmNATO_AP", ap.stack_limit + 10}};
  validate_ingame_loadout(pack, hoarder);
  Pawn& loaded = scene.generate("Mercenary_Gunner", 2);
  apply_loadout(scene.world, loaded, hoarder);
  std::vector<int> stacks;
  for (const Thing* thing : loaded.inventory) {
    if (thing->def == &ap) stacks.push_back(thing->stack_count);
  }
  CHECK((stacks == std::vector<int>{ap.stack_limit, 10}));
}

TEST_CASE("ce loadout: an explicit magazine count can be the last shot or an empty gun") {
  CeScene scene(13);
  Pawn& pawn = scene.generate("Mercenary_Gunner", 1);
  for (const int count : {1, 0, 30, 31}) {
    const Json json = ce_duel_with_pawn(
        R"({"weapon":"Gun_AssaultRifle","ammo":[],"loaded_ammo":"Ammo_556x45mmNATO_AP","loaded_rounds":)" +
        std::to_string(count) + "}");
    if (count > 30) {
      CHECK_THROWS_AS(ScenarioSpec::from_json(json, scene.world.pack()), std::invalid_argument);
      PawnSpec over =
          ScenarioSpec::from_json(ce_duel_with_pawn(R"({"weapon":"Gun_AssaultRifle"})"), scene.world.pack())
              .teams[0]
              .squads[0]
              .pawns[0];
      over.loaded_rounds = count;
      CHECK_THROWS_AS(apply_loadout(scene.world, pawn, over), std::invalid_argument);
      continue;
    }
    const ScenarioSpec spec = ScenarioSpec::from_json(json, scene.world.pack());
    CHECK(ScenarioSpec::from_json(spec.to_json(), scene.world.pack()) == spec);
    const PawnSpec& gunner = spec.teams[0].squads[0].pawns[0];
    apply_loadout(scene.world, pawn, gunner);
    const Thing& rifle = *primary(pawn);
    CHECK_EQ(ce::cur_mag_count(rifle), count);
    CHECK_EQ(ce::current_ammo(rifle)->def_name, "Ammo_556x45mmNATO_AP");
    CHECK(!ce::has_ammo(scene.world, rifle));
  }
}

TEST_CASE("ce loadout: a mech can start with its live magazine and carried rounds") {
  // CompAmmoUser on the weapon holds the loaded round. CE also gives these
  // mechs CompInventory and generates spare magazines for them.
  const auto check = [](std::string_view fields, std::string_view expected, int carried) {
    CeScene scene;
    const ScenarioSpec spec = ScenarioSpec::from_json(ce_duel_with_pawn(fields), *scene.pack);
    const PawnSpec& loadout = spec.teams[0].squads[0].pawns[0];
    Pawn& mech = scene.generate(loadout.kind, 1);
    apply_loadout(scene.world, mech, loadout);
    const Thing* gun = primary(mech);
    REQUIRE(gun != nullptr);
    const ThingDef* round = ce::current_ammo(*gun);
    REQUIRE(round != nullptr);
    REQUIRE(ce::cur_ammo_projectile(*gun) != nullptr);
    CHECK_EQ(ce::cur_ammo_projectile(*gun)->def_name, expected);
    CHECK_EQ(ce::cur_mag_count(*gun), ce::mag_size(scene.world, *gun));
    if (carried > 0) CHECK_EQ(ce::ammo_count_of_def(mech, *round), carried);
  };
  check(R"({"kind":"Mech_CentipedeGunner","weapon":"CE_MechanoidMinigun","loaded_ammo":"Ammo_762x51mmNATO_Sabot"})",
        "Bullet_762x51mmNATO_Sabot", 0);
  check(R"({"kind":"Mech_Militor","weapon":"Gun_MiniShotgun","loaded_ammo":"Ammo_410Bore_Buck",)"
        R"("ammo":[{"def":"Ammo_410Bore_Buck","count":24}]})",
        "Bullet_410Bore_Buck", 24);
}

TEST_CASE("ce loadout: rounds need the Combat Extended ruleset, an AmmoDef and a round of the weapon's set") {
  const DataPack& pack = *ce_pack();
  const auto refused = [&](std::string_view members, std::string_view path, std::string_view reason) {
    const std::string what = refusal(ce_duel_with_pawn(members), pack);
    CHECK(what.find("teams[0].squads[0].pawns[0]" + std::string(path) + ": ") != std::string::npos);
    CHECK(what.find(reason) != std::string::npos);
  };
  refused(R"({"weapon":"Gun_AssaultRifle","loaded_rounds":-1})", ".loaded_rounds", "negative");
  refused(R"({"weapon":"Gun_AssaultRifle","loaded_rounds":31})", ".loaded_rounds", "does not fit");
  refused(R"({"weapon":"MeleeWeapon_Knife","weapon_stuff":"Steel","loaded_rounds":0})", ".loaded_rounds", "magazine");
  refused(R"({"ammo": [{"def": "Steel", "count": 5}]})", ".ammo[0].def", "Steel is not an AmmoDef");
  refused(R"({"ammo": [{"def": "Ammo_556x45mmNATO_FMJ", "count": 0}]})", ".ammo[0].count", "count is at least 1");
  refused(R"({"ammo": [{"def": "Ammo_556x45mmNATO_FMJ", "count": 5}, {"def": "Ammo_556x45mmNATO_FMJ", "count": 5}]})",
          ".ammo[1].def", "listed twice");
  refused(R"({"weapon": "Gun_AssaultRifle", "loaded_ammo": "Ammo_12Gauge_Buck"})", ".loaded_ammo",
          "Ammo_12Gauge_Buck is not a round of Gun_AssaultRifle's ammo set");
  // A pawn spec without a weapon of its own leaves the generated one, whose
  // set the reader cannot know.
  Json no_weapon = ce_duel_with_pawn(R"({"loaded_ammo": "Ammo_556x45mmNATO_FMJ"})");
  no_weapon.find("teams")->as_array()[0].find("squads")->as_array()[0].find("pawns")->as_array()[0] =
      Json::parse(R"({"kind": "Mercenary_Gunner", "loaded_ammo": "Ammo_556x45mmNATO_FMJ"})");
  const std::string what = refusal(no_weapon, pack);
  CHECK(what.find("loaded_ammo needs a weapon") != std::string::npos);

  // The vanilla pack set reads no rounds.
  Json vanilla = scenario_test::read_json("data/scenarios/duel_pistols.json");
  Json& pawn = vanilla.find("teams")->as_array()[0].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  pawn.set("ammo", Json::parse(R"([{"def": "Steel", "count": 5}])"));
  const std::string refused_vanilla = refusal(vanilla, *scenario_test::vanilla_pack());
  CHECK(refused_vanilla.find("teams[0].squads[0].pawns[0].ammo: rounds need the combat_extended ruleset") !=
        std::string::npos);
}

TEST_CASE("ce loadout: a scenario pawn given a two-handed gun wears no shield, as CE's GenerateGearFor postfix leaves it") {
  // Harmony_PawnGenerator_GenerateGearFor takes the shields off a pawn whose
  // primary is two-handed (no CE_OneHandedWeapon tag); a mercenary gunner
  // generated with a one-handed gun may carry a ballistic shield
  // (LoadoutPropertiesExtension's shieldChance 0.8). The overrides are the
  // gear GenerateGearFor gives, so the postfix holds after them: given an
  // assault rifle the gunner drops the shield, which would bar every shot
  // (Apparel_Shield.AllowVerbCast), and given an autopistol keeps it.
  const auto shields = [](const Pawn& pawn) {
    return std::ranges::count_if(pawn.apparel, [](const Thing* worn) { return is_a(*worn, "Apparel_Shield"); });
  };
  const auto shielded_gunner = [&](CeScene& scene) -> Pawn* {
    for (ThingId n = 0; n < 60; ++n) {
      Pawn& pawn = scene.generate("Mercenary_Gunner", n);
      if (shields(pawn) > 0) return &pawn;
    }
    return nullptr;
  };
  PawnSpec rifle;
  rifle.kind = "Mercenary_Gunner";
  rifle.weapon = "Gun_AssaultRifle";
  CeScene two_handed(4);
  Pawn* rifleman = shielded_gunner(two_handed);
  REQUIRE(rifleman != nullptr);
  apply_loadout(two_handed.world, *rifleman, rifle);
  CHECK_EQ(primary(*rifleman)->def->def_name, "Gun_AssaultRifle");
  CHECK_EQ(shields(*rifleman), 0);

  PawnSpec pistol = rifle;
  pistol.weapon = "Gun_Autopistol";
  CeScene one_handed(4);
  Pawn* pistoleer = shielded_gunner(one_handed);
  REQUIRE(pistoleer != nullptr);
  apply_loadout(one_handed.world, *pistoleer, pistol);
  const std::vector<std::string>& tags = primary(*pistoleer)->def->weapon_tags;
  CHECK(std::ranges::find(tags, "CE_OneHandedWeapon") != tags.end());
  CHECK_EQ(shields(*pistoleer), 1);
}

TEST_CASE("ce loadout: a drafted colonist's LMG sets its bipod up while waiting, a raider's stays folded") {
  // The fight-start convention (load_colony_gear): the colony's guns are as a
  // saved colony holds them, each BipodComp having run PostLoadInit (its
  // CompFireModes found, the bipod folded), so on Wait_Combat (a job with
  // JobDefBipodCancelExtension) a drafted colonist's LMG sets up
  // (BipodComp.SetUpStart, JobDef_SetUpBipod, SetUpEnd). A raider's LMG was
  // generated into its hands, never spawned, and a raider is not drafted:
  // it never sets up, as in the game. The sides stand 88 cells apart, beyond
  // the LMG's 62.
  const Json json = Json::parse(R"({"format": "rwsim-scenario-1", "name": "bipods", "ruleset": "combat_extended",
    "mod_packs": ["mods/combat_extended.json"], "map": {"generator": "open", "size": 100}, "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [{"pawns": [{"kind": "Colonist", "weapon": "Gun_LMG",
        "ammo": [{"def": "Ammo_303British_FMJ", "count": 100}]}], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [{"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_LMG",
        "ammo": [{"def": "Ammo_303British_FMJ", "count": 100}]}], "lord": "defend_point"}]}]})");
  const ScenarioSpec spec = ScenarioSpec::from_json(json, *ce_pack());
  BuiltScenario built = make_simulation(ce_pack(), spec, 3, scenario_test::data_dir());
  game::Simulation& sim = *built.sim;
  World& world = sim.world();
  Pawn& colonist = *as_pawn(*world.find(built.instance.teams[0].squads[0].pawns[0].pawn));
  Pawn& raider = *as_pawn(*world.find(built.instance.teams[1].squads[0].pawns[0].pawn));
  Thing& colony_lmg = *primary(colonist);
  Thing& raider_lmg = *primary(raider);
  REQUIRE(colony_lmg.bipod.has_value());
  REQUIRE(raider_lmg.bipod.has_value());
  CHECK(colonist.drafted);
  CHECK(colony_lmg.bipod->has_comp_fire_mode);
  CHECK(colony_lmg.bipod->verb_props_changed);
  CHECK(!raider_lmg.bipod->has_comp_fire_mode);
  CHECK(!raider_lmg.bipod->verb_props_changed);
  bool colony_set_up = false;
  bool raider_set_up = false;
  for (int tick = 0; tick < 600 && !colony_set_up; ++tick) {
    sim.tick();
    colony_set_up = colony_lmg.bipod->is_set_up_rn;
    raider_set_up = raider_set_up || raider_lmg.bipod->is_set_up_rn;
  }
  CHECK(colony_set_up);
  CHECK(!raider_set_up);
  CHECK(!raider_lmg.bipod->has_comp_fire_mode);
  // Set up, the colonist's LMG reaches additionalrange 7 farther.
  CHECK_EQ(colony_lmg.bipod->range, 62.0f + 7.0f);
}

TEST_CASE("ce loadout: replace_mech_weapon loads the magazine and spare CE ammo for a resurrected mech") {
  scenario::BuiltScenario built = scenario_test::ce_build(scenario_test::ce_library_spec("ce_duel_cover"), 5);
  World& world = built.sim->world();
  REQUIRE(static_cast<bool>(world.replace_mech_weapon));

  scenario::PawnGenerationRequest request;
  request.kind = &world.pack().get<PawnKindDef>("Mech_Militor");
  request.faction = world.find_faction(built.instance.teams[1].faction);
  request.must_be_capable_of_violence = true;
  Rand gen_rand = world.rand(rng_purpose::kPawnGen, ThingId{90});
  Pawn& mech = scenario::generate_pawn(world, request, gen_rand);
  clear_and_destroy_contents(world, mech.equipment);
  clear_and_destroy_contents(world, mech.inventory);
  REQUIRE(primary(mech) == nullptr);

  Rand replace_rand = world.rand(rng_purpose::kPawnGen, ThingId{91});
  world.replace_mech_weapon(world, mech, replace_rand);
  const Thing* gun = primary(mech);
  REQUIRE(gun != nullptr);
  REQUIRE(ce::has_ammo_user(*gun));
  CHECK(ce::cur_mag_count(*gun) > 0);
  CHECK(ce::has_ammo(world, *gun));
}
