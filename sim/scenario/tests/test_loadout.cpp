// rwsim-scenario-1's loadout overrides (PawnSpec: xenotype, genes, psycasts,
// apparel, drugs): parsed and written back in the canonical form, refused at
// load with the path and the reason, and applied to the generated pawn in
// the generator's order (loadout.hpp).

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/ai/abilities.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/scenario/loadout.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

ScenarioSpec parse(const Json& json) { return ScenarioSpec::from_json(json, *vanilla_pack()); }

// duel_pistols with the west gunner's members replaced by `pawn` (its kind
// and weapon kept unless `pawn` names them).
Json duel_with_pawn(const Json& pawn) {
  Json json = read_json("data/scenarios/duel_pistols.json");
  Json& target = json.find("teams")->as_array()[0].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  Json merged = Json::object();
  merged.set("kind", pawn.find("kind") != nullptr ? *pawn.find("kind") : *target.find("kind"));
  merged.set("weapon", *target.find("weapon"));
  for (const JsonMember& member : pawn.as_object()) {
    if (member.key != "kind") merged.set(member.key, member.value);
  }
  target = std::move(merged);
  return json;
}

// The parse of the duel whose west gunner has the members, which must fail
// with a message holding the path and the reason.
void refuses(std::string_view pawn_members, std::string_view path, std::string_view reason) {
  const Json json = duel_with_pawn(Json::parse(pawn_members));
  try {
    (void)parse(json);
    test::fail(__FILE__, __LINE__, std::string("accepted ") + std::string(pawn_members));
  } catch (const std::invalid_argument& error) {
    const std::string what = error.what();
    const std::string at = "teams[0].squads[0].pawns[0]" + std::string(path) + ": ";
    if (what.find(at) == std::string::npos || what.find(reason) == std::string::npos) {
      test::fail(__FILE__, __LINE__, "expected \"" + at + "...\" with \"" + std::string(reason) + "\", got " + what);
    }
  }
}

std::vector<std::string> psycast_names(const Pawn& pawn) {
  std::vector<std::string> names;
  for (const AbilityState& ability : pawn.combat.abilities.abilities) {
    if (ability.def->is_psycast()) names.push_back(ability.def->def_name);
  }
  std::ranges::sort(names);
  return names;
}

// The count of the def in the pawn's inventory and hands: the assault
// lord's duty (JobGiver_TakeCombatEnhancingDrug) can start a drug job as
// the lord takes the pawn, which carries one dose out of the inventory.
int carried(const Pawn& pawn, std::string_view def) {
  int count = 0;
  for (const Thing* item : pawn.inventory) {
    if (item->def->def_name == def) count += item->stack_count;
  }
  if (pawn.carried != nullptr && pawn.carried->def->def_name == def) count += pawn.carried->stack_count;
  return count;
}

int drug_stacks(const Pawn& pawn) {
  return static_cast<int>(std::ranges::count_if(pawn.inventory, [](const Thing* item) {
    return item->def->comp_properties<CompProperties_Drug>() != nullptr;
  }));
}

std::vector<std::string> worn(const Pawn& pawn) {
  std::vector<std::string> names;
  for (const Thing* apparel : pawn.apparel) names.push_back(apparel->def->def_name);
  return names;
}

bool wears(const Pawn& pawn, std::string_view def) {
  return std::ranges::any_of(pawn.apparel, [&](const Thing* apparel) { return apparel->def->def_name == def; });
}

Pawn& west_gunner(BuiltScenario& built) { return pawn_of(*built.sim, built.instance.teams[0].squads[0].pawns[0].pawn); }

}  // namespace

TEST_CASE("loadout: the overrides parse, write back member for member and leave the other pawns alone") {
  const Json json = duel_with_pawn(Json::parse(R"({
    "xenotype": "Impid", "genes": ["Robust", "FireSpew"],
    "psycasts": {"psylink_level": 4, "psyfocus": 0.9, "abilities": ["Skip", "Stun", "Wallraise"]},
    "apparel": ["Apparel_PackJump", {"def": "Apparel_Duster", "stuff": "Cloth"}],
    "drugs": [{"def": "GoJuice", "count": 2}, {"def": "Yayo", "count": 1}]
  })"));
  const ScenarioSpec spec = parse(json);
  CHECK(spec.to_json() == json);
  CHECK(parse(spec.to_json()) == spec);
  const PawnSpec& pawn = spec.teams[0].squads[0].pawns[0];
  CHECK_EQ(pawn.xenotype, "Impid");
  CHECK((pawn.genes == std::vector<std::string>{"Robust", "FireSpew"}));
  REQUIRE(pawn.psycasts.has_value());
  CHECK_EQ(pawn.psycasts->psylink_level, 4);
  CHECK(*pawn.psycasts->psyfocus == 0.9f);
  CHECK((*pawn.psycasts->abilities == std::vector<std::string>{"Skip", "Stun", "Wallraise"}));
  CHECK((pawn.apparel == std::vector<ApparelSpec>{{"Apparel_PackJump", ""}, {"Apparel_Duster", "Cloth"}}));
  CHECK((*pawn.drugs == std::vector<DrugSpec>{{"GoJuice", 2}, {"Yayo", 1}}));
  // The east gunner has none: today's documents mean what they meant.
  const PawnSpec& east = spec.teams[1].squads[0].pawns[0];
  CHECK(east.xenotype.empty());
  CHECK(east.genes.empty());
  CHECK(!east.psycasts.has_value());
  CHECK(east.apparel.empty());
  CHECK(!east.drugs.has_value());

  // An apparel without stuff spelled as an object, and an empty psycast and
  // drug list (kept: they mean none), read and write back canonically.
  const Json spelled = duel_with_pawn(Json::parse(R"({
    "psycasts": {"psylink_level": 1, "abilities": []}, "apparel": [{"def": "Apparel_ShieldBelt"}],
    "allow_blocked_shots": true, "drugs": []
  })"));
  const ScenarioSpec spelled_spec = parse(spelled);
  const PawnSpec& spelled_pawn = spelled_spec.teams[0].squads[0].pawns[0];
  CHECK((spelled_pawn.apparel == std::vector<ApparelSpec>{{"Apparel_ShieldBelt", ""}}));
  CHECK(spelled_pawn.psycasts->abilities->empty());
  CHECK(spelled_pawn.drugs->empty());
  const Json written = spelled_spec.to_json();
  const Json& written_pawn = written.find("teams")->as_array()[0].find("squads")->as_array()[0].find("pawns")->as_array()[0];
  CHECK(*written_pawn.find("apparel") == Json::parse(R"(["Apparel_ShieldBelt"])"));
  CHECK(*written_pawn.find("drugs") == Json::array());
  CHECK(parse(written) == spelled_spec);
}

TEST_CASE("loadout: the built pawn wears the pack and holds the psylink, psycasts, genes and drugs asked for") {
  const ScenarioSpec spec = parse(duel_with_pawn(Json::parse(R"({
    "genes": ["FireSpew"],
    "psycasts": {"psylink_level": 4, "psyfocus": 0.9, "abilities": ["Skip", "Stun", "Wallraise"]},
    "apparel": ["Apparel_PackJump"],
    "drugs": [{"def": "GoJuice", "count": 2}, {"def": "Yayo", "count": 1}]
  })")));
  for (const std::uint64_t seed : {3u, 4u, 5u}) {
    BuiltScenario built = build(spec, seed);
    World& world = built.sim->world();
    const Pawn& pawn = west_gunner(built);
    // The pack, worn once, with its five charges; nothing else on the Belt
    // layer (Pawn_ApparelTracker.Wear took off what it cannot be worn with).
    CHECK(std::ranges::count(worn(pawn), std::string("Apparel_PackJump")) == 1);
    for (const Thing* apparel : pawn.apparel) {
      if (apparel->def->def_name == "Apparel_PackJump") {
        CHECK_EQ(combat::remaining_charges(*apparel), 5);
        continue;
      }
      for (const ApparelLayerDef* layer : apparel->def->apparel->layers) CHECK(layer->def_name != "Belt");
    }
    // The psylink at level 4 with exactly the listed psycasts, and the
    // psyfocus asked for.
    CHECK_EQ(health::psylink_level(pawn), 4);
    CHECK((psycast_names(pawn) == std::vector<std::string>{"Skip", "Stun", "Wallraise"}));
    CHECK(health::current_psyfocus(pawn) == 0.9f);
    // The forced xenogene and its ability (Pawn_GeneTracker.AddGene).
    CHECK(std::ranges::any_of(pawn.genes, [](const GeneRecord& gene) {
      return gene.def->def_name == "FireSpew" && gene.xenogene && !gene.overridden;
    }));
    CHECK(combat::get_ability(pawn, world.pack().get<AbilityDef>("FireSpew")) != nullptr);
    // Exactly the listed drugs.
    CHECK_EQ(carried(pawn, "GoJuice"), 2);
    CHECK_EQ(carried(pawn, "Yayo"), 1);
    for (const Thing* item : pawn.inventory) {
      if (item->def->comp_properties<CompProperties_Drug>() == nullptr) continue;
      CHECK(item->def->def_name == "GoJuice" || item->def->def_name == "Yayo");
    }
    // The weapon, after the apparel and drugs.
    REQUIRE(primary(pawn) != nullptr);
    CHECK_EQ(primary(pawn)->def->def_name, "Gun_Revolver");
    for (const Thing* item : pawn.apparel) CHECK(item->holder == &pawn);
    for (const Thing* item : pawn.inventory) CHECK(item->holder == &pawn);
  }
}

TEST_CASE("loadout: a psylink without a list keeps the random psycast of each level, and a xenotype gives its genes") {
  const ScenarioSpec spec = parse(duel_with_pawn(Json::parse(R"({
    "xenotype": "Impid", "psycasts": {"psylink_level": 3}
  })")));
  for (const std::uint64_t seed : {3u, 4u, 5u}) {
    BuiltScenario built = build(spec, seed);
    const Pawn& pawn = west_gunner(built);
    CHECK_EQ(health::psylink_level(pawn), 3);
    // Hediff_Psylink.TryGiveAbilityOfLevel for levels 1 (PostAdd), 2 and 3
    // (SetLevelTo): one psycast of each level.
    for (int level = 1; level <= 3; ++level) {
      CHECK(std::ranges::count_if(pawn.combat.abilities.abilities, [&](const AbilityState& ability) {
              return ability.def->is_psycast() && ability.def->level == level;
            }) == 1);
    }
    CHECK_EQ(psycast_names(pawn).size(), 3u);
    // Notify_GainedPsylink: at least 0.75 from the initial -1.
    CHECK(health::current_psyfocus(pawn) == 0.75f);
    REQUIRE(pawn.xenotype != nullptr);
    CHECK_EQ(pawn.xenotype->def_name, "Impid");
    CHECK(combat::get_ability(pawn, built.sim->world().pack().get<AbilityDef>("FireSpew")) != nullptr);
  }
  // The same seed builds the same fight.
  CHECK(build(spec, 4).sim->state_hash() == build(spec, 4).sim->state_hash());
}

TEST_CASE("loadout: worn apparel replaces what it cannot be worn with, and drugs replace the carried drugs") {
  Scene scene(31);
  PawnGenerationRequest request = scene.request("Mercenary_Gunner", scene.pirates);
  request.must_be_capable_of_violence = true;
  Rand rand = scene.pawn_rand(4);
  Pawn& pawn = generate_pawn(scene.world, request, rand);
  const std::size_t generated = pawn.apparel.size();
  // A meal the drugs leave alone, besides the generator's food.
  Thing& meal = make_thing(scene.world, &scene.pack->get<ThingDef>("MealSurvivalPack"));
  pawn.inventory.push_back(&meal);
  meal.holder = &pawn;
  const int meals = carried(pawn, "MealSurvivalPack");

  PawnSpec belt;
  belt.kind = "Mercenary_Gunner";
  belt.apparel = {{"Apparel_ShieldBelt", ""}};
  belt.drugs = std::vector<DrugSpec>{{"GoJuice", 3}};
  apply_loadout(scene.world, pawn, belt);
  REQUIRE(wears(pawn, "Apparel_ShieldBelt"));
  Thing* shield_belt = *std::ranges::find_if(pawn.apparel, [](const Thing* t) {
    return t->def->def_name == "Apparel_ShieldBelt";
  });
  CHECK_EQ(carried(pawn, "GoJuice"), 3);

  PawnSpec pack = belt;
  pack.apparel = {{"Apparel_PackBroadshield", ""}};
  pack.drugs = std::vector<DrugSpec>{{"Yayo", 1}};
  apply_loadout(scene.world, pawn, pack);
  // ApparelUtility.CanWearTogether: both on the Belt layer over the waist,
  // so Wear took the belt off (destroyed: a pawn off the map drops nothing)
  // and kept everything the generator gave that the pack does not touch.
  CHECK(!wears(pawn, "Apparel_ShieldBelt"));
  CHECK(shield_belt->destroyed);
  CHECK(wears(pawn, "Apparel_PackBroadshield"));
  CHECK_EQ(pawn.apparel.size(), generated + 1);
  CHECK_EQ(pawn.apparel.back()->def->def_name, "Apparel_PackBroadshield");
  CHECK_EQ(carried(pawn, "GoJuice"), 0);
  CHECK_EQ(carried(pawn, "Yayo"), 1);
  CHECK_EQ(carried(pawn, "MealSurvivalPack"), meals);
  CHECK(!meal.destroyed);

  PawnSpec sober = pack;
  sober.apparel.clear();
  sober.drugs = std::vector<DrugSpec>{};
  apply_loadout(scene.world, pawn, sober);
  CHECK_EQ(drug_stacks(pawn), 0);
  CHECK(wears(pawn, "Apparel_PackBroadshield"));
}

TEST_CASE("loadout: a bad override is refused at load with its path and the reason") {
  refuses(R"({"apparel": ["NoSuchApparel"]})", ".apparel[0]", "unknown ThingDef \"NoSuchApparel\"");
  refuses(R"({"apparel": ["Steel"]})", ".apparel[0]", "Steel is not apparel");
  refuses(R"({"apparel": ["Apparel_PackJump", "Apparel_ShieldBelt"]})", ".apparel[1]",
          "Apparel_PackJump and Apparel_ShieldBelt cannot be worn together");
  refuses(R"({"apparel": ["Apparel_Duster"]})", ".apparel[0]", "Apparel_Duster is made from stuff");
  refuses(R"({"apparel": [{"def": "Apparel_Duster", "stuff": "Steel"}]})", ".apparel[0].stuff",
          "Steel cannot make Apparel_Duster");
  refuses(R"({"apparel": [{"def": "Apparel_PackJump", "stuff": "Steel"}]})", ".apparel[0].stuff",
          "Apparel_PackJump is not made from stuff");
  refuses(R"({"apparel": ["Apparel_PsychicShockLance"]})", ".apparel[0]",
          "Apparel_PsychicShockLance's Verb_CastTargetEffectLances is not a utility pack's verb");
  (void)parse(duel_with_pawn(Json::parse(R"({"apparel": ["Apparel_PackTox"]})")));
  (void)parse(duel_with_pawn(Json::parse(R"({"apparel": ["Apparel_PackHunter"]})")));
  (void)parse(duel_with_pawn(Json::parse(R"({"apparel": ["Apparel_DisruptorFlarePack"]})")));
  refuses(R"({"apparel": []})", ".apparel", "list at least one apparel");
  refuses(R"({"apparel": ["Apparel_CerebrexNode"]})", ".apparel[0]", "Apparel_CerebrexNode gives abilities");
  refuses(R"({"psycasts": {"abilities": ["Stun"]}})", ".psycasts.psylink_level", "missing");
  refuses(R"({"psycasts": {"psylink_level": 7}})", ".psycasts.psylink_level", "psylink_level is 1 to 6");
  refuses(R"({"psycasts": {"psylink_level": 0}})", ".psycasts.psylink_level", "psylink_level is 1 to 6");
  refuses(R"({"psycasts": {"psylink_level": 2, "psyfocus": 1.5}})", ".psycasts.psyfocus", "psyfocus is 0 to 1");
  // A psycast above the psylink level is held, not cast: the psytrainer
  // teaches it after a warning (CompUseEffect_GainAbility.ConfirmMessage).
  CHECK((*parse(duel_with_pawn(Json::parse(R"({"psycasts": {"psylink_level": 3, "abilities": ["Skip"]}})")))
              .teams[0]
              .squads[0]
              .pawns[0]
              .psycasts->abilities == std::vector<std::string>{"Skip"}));
  refuses(R"({"psycasts": {"psylink_level": 6, "abilities": ["FireSpew"]}})", ".psycasts.abilities[0]",
          "FireSpew is not a psycast");
  refuses(R"({"psycasts": {"psylink_level": 6, "abilities": ["Flashstorm"]}})", ".psycasts.abilities[0]",
          "Flashstorm's effect is not ported");
  refuses(R"({"psycasts": {"psylink_level": 6, "abilities": ["Stun", "Stun"]}})", ".psycasts.abilities[1]",
          "Stun is listed twice");
  refuses(R"({"psycasts": {"psylink_level": 2, "entropy": 3}})", ".psycasts.entropy", "unknown key");
  refuses(R"({"xenotype": "NoSuchXenotype"})", ".xenotype", "unknown XenotypeDef \"NoSuchXenotype\"");
  refuses(R"({"genes": ["NoSuchGene"]})", ".genes[0]", "unknown GeneDef \"NoSuchGene\"");
  refuses(R"({"genes": ["Robust", "Robust"]})", ".genes[1]", "Robust is listed twice");
  refuses(R"({"genes": []})", ".genes", "list at least one gene");
  // GeneDef.prerequisite, from the list or the xenotype.
  refuses(R"({"genes": ["Robust", "PiercingSpine"]})", ".genes[1]",
          "PiercingSpine needs its prerequisite gene Hemogenic");
  (void)parse(duel_with_pawn(Json::parse(R"({"genes": ["Hemogenic", "PiercingSpine", "LongjumpLegs"]})")));
  (void)parse(duel_with_pawn(Json::parse(R"({"xenotype": "Sanguophage", "genes": ["LongjumpLegs"]})")));
  refuses(R"({"drugs": [{"def": "Beer", "count": 1}]})", ".drugs[0].def", "Beer is not a combat enhancing drug");
  refuses(R"({"drugs": [{"def": "Steel", "count": 1}]})", ".drugs[0].def", "Steel is not a combat enhancing drug");
  refuses(R"({"drugs": [{"def": "GoJuice", "count": 0}]})", ".drugs[0].count", "count is at least 1");
  refuses(R"({"drugs": [{"def": "GoJuice", "count": 1}, {"def": "GoJuice", "count": 2}]})", ".drugs[1].def",
          "GoJuice is listed twice");
  refuses(R"({"drugs": [{"def": "GoJuice"}]})", ".drugs[0].count", "missing");
  refuses(R"({"kind": "Mech_Scyther", "apparel": ["Apparel_PackJump"]})", ".apparel", "Mech_Scyther is not humanlike");
}

TEST_CASE("loadout: a gene is refused exactly when it gives an ability the vanilla AI casts and the sim does not run") {
  // JobGiver_AIFightEnemy casts the aiCanUse abilities, so a pawn holding one
  // whose effect is not ported would throw mid-fight; the other unported
  // abilities (a sanguophage's Bloodfeed) are never cast and stay allowed.
  // Each gene comes after its prerequisite.
  int refused = 0;
  for (const GeneDef& gene : vanilla_pack()->defs<GeneDef>()) {
    const bool throws_in_a_fight = std::ranges::any_of(gene.abilities, [](const AbilityDef* ability) {
      return ability->ai_can_use && !ability_cast_ported(*ability);
    });
    std::vector<std::string> names;
    if (gene.prerequisite != nullptr) names.push_back(gene.prerequisite->def_name);
    names.push_back(gene.def_name);
    Json list = Json::array();
    for (const std::string& name : names) list.push_back(Json(name));
    Json pawn = Json::object();
    pawn.set("genes", list);
    const Json json = duel_with_pawn(pawn);
    if (!throws_in_a_fight) {
      CHECK(parse(json).teams[0].squads[0].pawns[0].genes == names);
      continue;
    }
    ++refused;
    Json members = Json::object();
    members.set("genes", std::move(list));
    refuses(members.dump(), ".genes[" + std::to_string(names.size() - 1) + "]", gene.def_name + " gives ");
  }
  std::printf("loadout: %d genes refused for an ability the vanilla AI casts and the sim does not run\n", refused);
}
