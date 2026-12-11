// The in-game loadout check (loadout_legality.hpp): a listed pawn's loadout
// is legal when a player can reach it in the game, exploits included
// so the check refuses only what no player
// path reaches and what the sim does not run, each with its path and reason.
// Every committed scenario passes it as it is; the medicine override
// round-trips and replaces the generated medicine; a team's hostile flag
// makes a faction on the player's side its enemy.

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "ce_scenario_fixture.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/scenario/loadout.hpp"
#include "rwsim/scenario/loadout_legality.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/pawn_traits_and_genes.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/stat_source.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

ScenarioSpec parse(const Json& json) { return ScenarioSpec::from_json(json, *vanilla_pack()); }

// The refusal validate_ingame_loadout gives the spec, which must hold the
// path and the reason.
void refused(const PawnSpec& spec, std::string_view path, std::string_view reason,
             const DataPack& pack = *vanilla_pack()) {
  try {
    validate_ingame_loadout(pack, spec);
    test::fail(__FILE__, __LINE__, "accepted a " + spec.kind + " spec that should be refused at " + std::string(path));
  } catch (const LoadoutRefusal& refusal) {
    if (refusal.path() != path || refusal.reason().find(reason) == std::string::npos) {
      test::fail(__FILE__, __LINE__, "expected \"" + std::string(path) + ": ..." + std::string(reason) + "\", got " +
                                         refusal.what());
    }
  }
}

void accepted(const PawnSpec& spec, const DataPack& pack = *vanilla_pack()) {
  try {
    validate_ingame_loadout(pack, spec);
  } catch (const LoadoutRefusal& refusal) {
    test::fail(__FILE__, __LINE__, std::string("refused: ") + refusal.what());
  }
}

PawnSpec pawn(std::string kind, std::string weapon = "", std::string weapon_stuff = "") {
  PawnSpec spec;
  spec.kind = std::move(kind);
  spec.weapon = std::move(weapon);
  spec.weapon_stuff = std::move(weapon_stuff);
  return spec;
}

// duel_pistols with the west gunner's members set from `members`.
Json duel_with(std::string_view members) {
  Json json = read_json("data/scenarios/duel_pistols.json");
  Json& target = json.find("teams")->as_array()[0].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  const Json added = Json::parse(members);
  for (const JsonMember& member : added.as_object()) target.set(member.key, member.value);
  return json;
}

// The message of the document's refusal at load, which must name the path.
std::string load_refusal(const Json& json, std::string_view path, const DataPack& pack = *vanilla_pack()) {
  try {
    (void)ScenarioSpec::from_json(json, pack);
  } catch (const std::invalid_argument& error) {
    const std::string what = error.what();
    if (what.find(std::string(path) + ": ") == std::string::npos) {
      test::fail(__FILE__, __LINE__, "expected a refusal at " + std::string(path) + ", got " + what);
    }
    return what;
  }
  test::fail(__FILE__, __LINE__, "accepted a document that should be refused at " + std::string(path));
  return {};
}

int carried(const Pawn& pawn, std::string_view def) {
  int count = 0;
  for (const Thing* item : pawn.inventory) {
    if (item->def->def_name == def) count += item->stack_count;
  }
  return count;
}

}  // namespace

TEST_CASE("legality: every committed scenario passes the in-game check as it is") {
  // Each file of data/scenarios on the pack set it names, every listed pawn
  // through the reader and once more through validate_ingame_loadout.
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::directory_iterator(test::source_path("data/scenarios"))) {
    if (entry.path().extension() == ".json") files.push_back(entry.path());
  }
  std::ranges::sort(files);
  int pawns = 0;
  for (const std::filesystem::path& file : files) {
    const bool ce = scenario_file_pack_set(file).ruleset == Ruleset::CombatExtended;
    const DataPack& pack = ce ? *ce_pack() : *vanilla_pack();
    const ScenarioSpec spec = load_scenario_file(file, pack);
    for (const TeamSpec& team : spec.teams) {
      for (const SquadSpec& squad : team.squads) {
        for (const PawnSpec& listed : squad.pawns) {
          accepted(listed, pack);
          ++pawns;
        }
      }
    }
  }
  CHECK(files.size() >= std::size(kLibraryScenarios) + std::size(kCeLibraryScenarios));
  CHECK(pawns > 100);
}

TEST_CASE("legality: one belt-layer item, and a shield with a ranged primary only with the opt-in") {
  // ApparelUtility.CanWearTogether: the utility packs and the shield belt
  // share the Belt layer over the waist, so Pawn_ApparelTracker.Wear takes
  // the first off for the second.
  PawnSpec packs = pawn("Colonist", "Gun_AssaultRifle");
  packs.apparel = {{"Apparel_PackJump", ""}, {"Apparel_SmokepopBelt", ""}};
  refused(packs, "apparel[1]", "Apparel_PackJump and Apparel_SmokepopBelt cannot be worn together");

  // CompShield.blocksRangedWeapons: the belt beside a listed rifle, which the
  // opt-in allows to test blocked shots.
  PawnSpec belt = pawn("Colonist", "Gun_AssaultRifle");
  belt.apparel = {{"Apparel_ShieldBelt", ""}};
  refused(belt, "apparel[0]", "Apparel_ShieldBelt blocks its wearer's ranged verbs");
  belt.allow_blocked_shots = true;
  accepted(belt);
  // Without a listed weapon, the kind's generated primary decides: a pirate's
  // may be a gun, a slasher's is a blade (weaponTags).
  PawnSpec pirate = pawn("Pirate");
  pirate.apparel = {{"Apparel_ShieldBelt", ""}};
  refused(pirate, "apparel[0]", "Pirate's generated primary may be ranged");
  PawnSpec slasher_belt = pawn("Mercenary_Slasher");
  slasher_belt.apparel = {{"Apparel_ShieldBelt", ""}};
  accepted(slasher_belt);
  // A slasher wears the belt its kind requires (apparelRequired), so a listed
  // rifle makes the pair, unless a listed pack takes the belt's place.
  refused(pawn("Mercenary_Slasher", "Gun_AssaultRifle"), "weapon",
          "Mercenary_Slasher's generation gives it Apparel_ShieldBelt");
  PawnSpec slasher_pack = pawn("Mercenary_Slasher", "Gun_AssaultRifle");
  slasher_pack.apparel = {{"Apparel_PackBroadshield", ""}};
  accepted(slasher_pack);
  // The opt-in records a pair; without one it names nothing.
  PawnSpec sword = pawn("Colonist", "MeleeWeapon_LongSword", "Steel");
  sword.allow_blocked_shots = true;
  refused(sword, "allow_blocked_shots", "the pawn wears no shield with a ranged primary");
  // The document test_loadout.cpp spelled before the opt-in: the belt on the
  // duel's revolver gunner.
  const std::string what = load_refusal(
      duel_with(R"({"psycasts": {"psylink_level": 1, "abilities": []}, "apparel": [{"def": "Apparel_ShieldBelt"}],
                    "drugs": []})"),
      "teams[0].squads[0].pawns[0].apparel[0]");
  CHECK(what.find("Apparel_ShieldBelt blocks its wearer's ranged verbs") != std::string::npos);
  CHECK(what.find("set allow_blocked_shots to test blocked shots") != std::string::npos);
}

TEST_CASE("legality: the psylink's limits, and a psycast above the level is held") {
  PawnSpec caster = pawn("Colonist", "Gun_Revolver");
  caster.psycasts = PsycastsSpec{7, std::nullopt, std::nullopt};
  refused(caster, "psycasts.psylink_level", "psylink_level is 1 to 6");
  caster.psycasts = PsycastsSpec{3, 1.5f, std::nullopt};
  refused(caster, "psycasts.psyfocus", "psyfocus is 0 to 1");
  // The psytrainer teaches a level 4 psycast to a level 3 psylink after a
  // warning (CompUseEffect_GainAbility.ConfirmMessage); the pawn holds it.
  caster.psycasts = PsycastsSpec{3, std::nullopt, std::vector<std::string>{"Skip"}};
  accepted(caster);
  caster.psycasts = PsycastsSpec{6, std::nullopt, std::vector<std::string>{"Stun", "Stun"}};
  refused(caster, "psycasts.abilities[1]", "Stun is listed twice");
}

TEST_CASE("legality: a gene needs its prerequisite, and genes sharing an exclusion tag pass") {
  PawnSpec spine = pawn("Pirate");
  spine.genes = {"PiercingSpine"};
  refused(spine, "genes[0]", "PiercingSpine needs its prerequisite gene Hemogenic");
  spine.genes = {"Hemogenic", "PiercingSpine"};
  accepted(spine);
  // Every pair of genes sharing an exclusionTag, neither chosen at random,
  // with no prerequisite and no unported ability, passes: the xenogerm
  // editor assembles them and the game overrides one.
  const DataPack& pack = *vanilla_pack();
  int pairs = 0;
  for (const GeneDef& a : pack.defs<GeneDef>()) {
    for (const GeneDef& b : pack.defs<GeneDef>()) {
      if (&a == &b || a.index > b.index || a.random_chosen || b.random_chosen) continue;
      if (a.prerequisite != nullptr || b.prerequisite != nullptr || !genes_conflict(a, b)) continue;
      PawnSpec both = pawn("Pirate");
      both.genes = {a.def_name, b.def_name};
      try {
        validate_ingame_loadout(pack, both);
        ++pairs;
      } catch (const LoadoutRefusal& refusal) {
        CHECK(refusal.reason().find("which the vanilla AI casts") != std::string::npos);
      }
    }
  }
  CHECK(pairs > 50);
}

TEST_CASE("legality: carried things have no cap a player cannot pass, and a count past the stack limit is stacks") {
  // Above the specification's cap of two combat drugs and the Medicine
  // stock group's three: away from home a drafted pawn picks up any count
  // (PawnUtility.GetMaxAllowedToPickUp), and a caravan's trade loads even an
  // over-encumbered pawn (CaravanInventoryUtility.FindPawnToMoveInventoryTo).
  PawnSpec loaded = pawn("Colonist", "Gun_LMG");
  loaded.drugs = std::vector<DrugSpec>{{"GoJuice", 151}, {"Yayo", 150}};
  loaded.medicine = std::vector<MedicineSpec>{{"MedicineIndustrial", 60}, {"MedicineHerbal", 25}};
  accepted(loaded);
  // A thing's stack holds at most its def's stackLimit (MedicineIndustrial
  // 25, GoJuice 150), so the pawn carries the count as several stacks.
  Scene scene(31);
  PawnGenerationRequest request = scene.request("Colonist", scene.colony);
  Rand rand = scene.pawn_rand(5);
  Pawn& colonist = generate_pawn(scene.world, request, rand);
  apply_loadout(scene.world, colonist, loaded);
  std::vector<int> industrial;
  std::vector<int> go_juice;
  for (const Thing* item : colonist.inventory) {
    if (item->def->def_name == "MedicineIndustrial") industrial.push_back(item->stack_count);
    if (item->def->def_name == "GoJuice") go_juice.push_back(item->stack_count);
  }
  CHECK((industrial == std::vector<int>{25, 25, 10}));
  CHECK((go_juice == std::vector<int>{150, 1}));
  CHECK_EQ(carried(colonist, "MedicineHerbal"), 25);
  CHECK_EQ(carried(colonist, "Yayo"), 150);
  // A count is at least 1; each def once; medicine is medicine.
  PawnSpec over = pawn("Colonist");
  over.medicine = std::vector<MedicineSpec>{{"MedicineIndustrial", 0}};
  refused(over, "medicine[0].count", "count is at least 1");
  over.medicine = std::vector<MedicineSpec>{{"Steel", 1}};
  refused(over, "medicine[0].def", "Steel is not medicine");
  over.medicine = std::vector<MedicineSpec>{{"MedicineHerbal", 1}, {"MedicineHerbal", 2}};
  refused(over, "medicine[1].def", "MedicineHerbal is listed twice");
  PawnSpec drugs = pawn("Colonist");
  drugs.drugs = std::vector<DrugSpec>{{"GoJuice", -1}};
  refused(drugs, "drugs[0].count", "count is at least 1");
  // Medicine is a humanlike's inventory, like the other loadout fields.
  PawnSpec scyther = pawn("Mech_Scyther");
  scyther.medicine = std::vector<MedicineSpec>{};
  refused(scyther, "medicine", "Mech_Scyther is not humanlike");
}

TEST_CASE("legality: a starting injury stays below what the part survives, and a fire within the game's sizes") {
  // A grown human's torso has 40 health (BodyPartDef Torso hitPoints 40
  // times HealthScale 1); injuries summing to it destroy the part.
  PawnSpec hurt = pawn("Colonist", "Gun_Revolver");
  hurt.injuries = {{"Cut", "Torso", 39.0f}};
  accepted(hurt);
  hurt.injuries = {{"Cut", "Torso", 40.0f}};
  refused(hurt, "injuries[0].severity", "a grown pawn's Torso has 40 health");
  hurt.injuries = {{"Cut", "Torso", 25.0f}, {"Gunshot", "Torso", 15.0f}};
  refused(hurt, "injuries[1].severity", "which injuries of severity 40");
  hurt.injuries = {{"Cut", "Torso", 25.0f}, {"Gunshot", "left leg", 15.0f}};
  accepted(hurt);
  hurt.injuries = {{"BloodLoss", "Torso", 0.2f}};
  refused(hurt, "injuries[0].def", "BloodLoss is not an injury");
  hurt.injuries = {{"Cut", "Tail", 1.0f}};
  refused(hurt, "injuries[0].part", "Human has no part Tail");
  hurt.injuries = {};
  hurt.fire_size = 1.8f;
  refused(hurt, "fire_size", "a fire's size is 0.1 to 1.75");
  hurt.fire_size = 1.75f;
  accepted(hurt);
}

TEST_CASE("legality: the medicine override round-trips, replaces the generated medicine and keeps the rest") {
  const Json json = duel_with(R"({"medicine": [{"def": "MedicineHerbal", "count": 2}]})");
  const ScenarioSpec spec = parse(json);
  CHECK(spec.to_json() == json);
  CHECK((*spec.teams[0].squads[0].pawns[0].medicine == std::vector<MedicineSpec>{{"MedicineHerbal", 2}}));
  CHECK(!spec.teams[1].squads[0].pawns[0].medicine.has_value());
  // An empty list is kept: it means none, as for drugs.
  const ScenarioSpec none = parse(duel_with(R"({"medicine": []})"));
  CHECK(none.teams[0].squads[0].pawns[0].medicine->empty());
  CHECK(*none.to_json().find("teams")->as_array()[0].find("squads")->as_array()[0].find("pawns")->as_array()[0].find(
            "medicine") == Json::array());

  // On a generated pawn: its carried medicine gives way to the listed, after
  // its other items and before the drugs (GenerateInventoryFor's order).
  Scene scene(31);
  PawnGenerationRequest request = scene.request("Mercenary_Gunner", scene.pirates);
  request.must_be_capable_of_violence = true;
  Rand rand = scene.pawn_rand(4);
  Pawn& generated = generate_pawn(scene.world, request, rand);
  for (const char* def : {"MedicineUltratech", "MealSurvivalPack"}) {
    Thing& item = make_thing(scene.world, &scene.pack->get<ThingDef>(def));
    generated.inventory.push_back(&item);
    item.holder = &generated;
  }
  const int meals = carried(generated, "MealSurvivalPack");
  PawnSpec kit = pawn("Mercenary_Gunner");
  kit.medicine = std::vector<MedicineSpec>{{"MedicineIndustrial", 3}};
  kit.drugs = std::vector<DrugSpec>{{"GoJuice", 1}};
  apply_loadout(scene.world, generated, kit);
  CHECK_EQ(carried(generated, "MedicineUltratech"), 0);
  CHECK_EQ(carried(generated, "MedicineIndustrial"), 3);
  CHECK_EQ(carried(generated, "GoJuice"), 1);
  CHECK_EQ(carried(generated, "MealSurvivalPack"), meals);
  REQUIRE(generated.inventory.size() >= 2u);
  CHECK_EQ(generated.inventory[generated.inventory.size() - 2]->def->def_name, "MedicineIndustrial");
  CHECK_EQ(generated.inventory.back()->def->def_name, "GoJuice");
  for (const Thing* item : generated.inventory) CHECK(item->holder == &generated);

  // Built from a document, the pawn carries exactly the listed medicine.
  for (const std::uint64_t seed : {3u, 4u}) {
    BuiltScenario built = build(spec, seed);
    const Pawn& west = pawn_of(*built.sim, built.instance.teams[0].squads[0].pawns[0].pawn);
    CHECK_EQ(carried(west, "MedicineHerbal"), 2);
    for (const Thing* item : west.inventory) {
      if (item->def->is_medicine()) CHECK_EQ(item->def->def_name, "MedicineHerbal");
    }
  }
}

TEST_CASE("legality: a team makes a faction on the player's side hostile, once per faction") {
  // The Empire is neither a natural enemy nor permanently hostile to the
  // player's colony, so a team of it is an ally unless it says hostile. An
  // ally's squad has no raid lord (LordJob_AssistColony is deferred).
  const auto empire_raid = [](bool hostile) {
    return Json::parse(std::string(R"({
      "format": "rwsim-scenario-1",
      "name": "empire_raid",
      "map": {"generator": "open", "size": 40},
      "teams": [
        {"faction": "PlayerColony", "side": "west", "squads": [
          {"pawns": [{"kind": "Colonist", "weapon": "Gun_AssaultRifle"}], "lord": "none", "drafted": true}]},
        {"faction": "Empire", )") + (hostile ? R"("hostile": true, )" : "") + R"("side": "east", "squads": [
          {"pawns": [{"kind": "Empire_Fighter_Trooper"}], "lord": )" + (hostile ? R"("assault_colony")" : R"("none")") + R"(}]}
      ]
    })");
  };
  const ScenarioSpec hostile = parse(empire_raid(true));
  CHECK(hostile.teams[1].hostile);
  CHECK(hostile.to_json() == empire_raid(true));
  BuiltScenario built = build(hostile, 5);
  World& world = built.sim->world();
  const Faction* empire = world.find_faction(built.instance.teams[1].faction);
  const Faction* colony = world.find_faction(built.instance.teams[0].faction);
  CHECK(relation_kind_with(*empire, *colony) == FactionRelationKind::Hostile);
  CHECK(built.instance.teams[1].seat == TeamSeat::Raider);
  // The trooper's freeholder title is its own faction's.
  const Pawn& trooper = pawn_of(*built.sim, built.instance.teams[1].squads[0].pawns[0].pawn);
  REQUIRE(trooper.royal_titles.size() == 1u);
  CHECK_EQ(trooper.royal_titles.front().faction, empire->id);
  // Without the flag the Empire is the colony's ally.
  BuiltScenario allied = build(parse(empire_raid(false)), 5);
  const Faction* ally = allied.sim->world().find_faction(allied.instance.teams[1].faction);
  const Faction* home = allied.sim->world().find_faction(allied.instance.teams[0].faction);
  CHECK(relation_kind_with(*ally, *home) == FactionRelationKind::Ally);
  CHECK(allied.instance.teams[1].seat == TeamSeat::Ally);
  // The flag only on a faction the player's side counts on.
  Json player = read_json("data/scenarios/raid_killbox_8v5.json");
  player.find("teams")->as_array()[0].set("hostile", true);
  CHECK(load_refusal(player, "teams[0].hostile").find("the player's faction is never hostile to itself") !=
        std::string::npos);
  Json pirates = read_json("data/scenarios/raid_killbox_8v5.json");
  pirates.find("teams")->as_array()[1].set("hostile", true);
  CHECK(load_refusal(pirates, "teams[1].hostile").find("Pirate is hostile to the player already") !=
        std::string::npos);
  // A titled kind needs a faction with royal titles in the fight.
  Json turncoat = read_json("data/scenarios/raid_killbox_8v5.json");
  Json& raider = turncoat.find("teams")->as_array()[1].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  raider.set("kind", "Empire_Fighter_Trooper");
  CHECK(load_refusal(turncoat, "teams[1].squads[0].pawns[0].kind").find("no faction of the fight has royal titles") !=
        std::string::npos);
}

TEST_CASE("legality: a raider holding a psycast above its psylink level never casts it under the vanilla AI") {
  // Psycast.CanCast asks for the level, and no psycast has aiCanUse, so
  // Ability.AICanTargetNow refuses it twice over: JobGiver_AIFightEnemy and
  // the ability think nodes never cast it.
  const ScenarioSpec spec = parse(duel_with(R"({"psycasts": {"psylink_level": 3, "abilities": ["Stun", "Skip"]}})"));
  for (const std::uint64_t seed : {3u, 4u}) {
    BuiltScenario built = build(spec, seed);
    World& world = built.sim->world();
    Pawn& raider = pawn_of(*built.sim, built.instance.teams[0].squads[0].pawns[0].pawn);
    Pawn& enemy = pawn_of(*built.sim, built.instance.teams[1].squads[0].pawns[0].pawn);
    AbilityState* skip = combat::get_ability(raider, world.pack().get<AbilityDef>("Skip"));
    REQUIRE(skip != nullptr);
    CHECK_EQ(health::psylink_level(raider), 3);
    CHECK(!combat::can_cast(world, raider, *skip));
    CHECK(!combat::ai_can_target_now(world, raider, *skip, LocalTarget(&enemy)));
    const int before = skip->last_cast_tick;
    built.sim->run(1500);
    CHECK_EQ(combat::get_ability(raider, world.pack().get<AbilityDef>("Skip"))->last_cast_tick, before);
  }
}

TEST_CASE("legality: two genes sharing an exclusion tag load, and the earlier in GenesInOrder overrides the other") {
  // MoveSpeed_Slow and MoveSpeed_Quick share the MoveSpeed tag; both are
  // xenogenes, so GeneUtility.Overrides keeps the one earlier in GenesInOrder
  // (Movement's displayOrderInCategory 0 before 10). The overridden gene is
  // inactive (Gene.Active), so the pawn moves as with Slow alone: the same
  // seed gives the same pawn, and the stats read only active genes.
  const ScenarioSpec both = parse(duel_with(R"({"genes": ["MoveSpeed_Slow", "MoveSpeed_Quick"]})"));
  const ScenarioSpec slow = parse(duel_with(R"({"genes": ["MoveSpeed_Slow"]})"));
  for (const std::uint64_t seed : {3u, 4u}) {
    BuiltScenario a = build(both, seed);
    BuiltScenario b = build(slow, seed);
    const Pawn& with_both = pawn_of(*a.sim, a.instance.teams[0].squads[0].pawns[0].pawn);
    const Pawn& with_slow = pawn_of(*b.sim, b.instance.teams[0].squads[0].pawns[0].pawn);
    bool slow_active = false;
    bool quick_overridden = false;
    for (const GeneRecord& gene : with_both.genes) {
      if (gene.def->def_name == "MoveSpeed_Slow") slow_active = gene.xenogene && gene_active(with_both, gene);
      if (gene.def->def_name == "MoveSpeed_Quick") quick_overridden = gene.overridden && !gene_active(with_both, gene);
    }
    CHECK(slow_active);
    CHECK(quick_overridden);
    const StatDef& move_speed = a.sim->world().pack().get<StatDef>("MoveSpeed");
    CHECK_EQ(a.sim->world().stats->stat_value(with_both, move_speed, true),
             b.sim->world().stats->stat_value(with_slow, move_speed, true));
  }
}

TEST_CASE("legality: the sidearms override round-trips, is any weapon, and replaces the carried weapons") {
  const Json json =
      duel_with(R"({"sidearms": ["Gun_Autopistol", {"def": "MeleeWeapon_Knife", "stuff": "Steel"}]})");
  const ScenarioSpec spec = parse(json);
  CHECK(spec.to_json() == json);
  CHECK((*spec.teams[0].squads[0].pawns[0].sidearms ==
         std::vector<SidearmSpec>{{"Gun_Autopistol", ""}, {"MeleeWeapon_Knife", "Steel"}}));
  CHECK(!spec.teams[1].squads[0].pawns[0].sidearms.has_value());
  // An empty list is kept: the pawn carries no weapon.
  CHECK(parse(duel_with(R"({"sidearms": []})")).teams[0].squads[0].pawns[0].sidearms->empty());

  // A weapon made as the game makes it, any number of them; nothing else.
  PawnSpec armed = pawn("Mercenary_Gunner");
  armed.sidearms = std::vector<SidearmSpec>{{"Gun_LMG", ""}, {"Gun_LMG", ""}, {"Gun_LMG", ""}};
  accepted(armed);
  armed.sidearms = std::vector<SidearmSpec>{{"MedicineIndustrial", ""}};
  refused(armed, "sidearms[0]", "MedicineIndustrial is not a weapon");
  armed.sidearms = std::vector<SidearmSpec>{{"Gun_Autopistol", ""}, {"MeleeWeapon_Knife", ""}};
  refused(armed, "sidearms[1]", "is made from stuff");
  armed.sidearms = std::vector<SidearmSpec>{{"MeleeWeapon_Knife", "WoodLog"}};
  refused(armed, "sidearms[0].stuff", "WoodLog cannot make MeleeWeapon_Knife");
  armed.sidearms = std::vector<SidearmSpec>{{"Gun_Autopistol", "Steel"}};
  refused(armed, "sidearms[0].stuff", "Gun_Autopistol is not made from stuff");
  PawnSpec animal = pawn("Muffalo");
  animal.sidearms = std::vector<SidearmSpec>{};
  refused(animal, "sidearms", "Muffalo is not humanlike");

  // Built from a document, the pawn carries exactly the listed weapons, its
  // primary unchanged.
  for (const std::uint64_t seed : {3u, 4u}) {
    BuiltScenario built = build(spec, seed);
    const Pawn& west = pawn_of(*built.sim, built.instance.teams[0].squads[0].pawns[0].pawn);
    std::vector<std::string> weapons;
    for (const Thing* item : west.inventory) {
      if (item->def->is_weapon()) weapons.push_back(item->def->def_name);
      CHECK(item->holder == &west);
    }
    CHECK((weapons == std::vector<std::string>{"Gun_Autopistol", "MeleeWeapon_Knife"}));
    CHECK(primary(west)->def->def_name == "Gun_Revolver");
  }
}
