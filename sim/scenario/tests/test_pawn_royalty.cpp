// The royal titles the pawn generator gives (pawn_royalty.hpp), with the
// numbers of Royalty's RoyalTitles_Empire.xml and PawnKinds_Empire.xml: the
// Empire's awardable titles in seniority order, the titles each Empire kind
// can hold, a cataphract's novice title one time in twenty (royalTitleChance
// 0.1, then freeholder or novice by commonality 1 each) with its level 1
// psylink, the World's royal faction for a titled kind of another faction,
// the deferred title abilities, the gear quality floor of a praetor, the
// work tags of a conceited title, and the psycasts a titled Empire raider
// can draw, which the vanilla AI never casts.

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/ai/abilities.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/royalty_defs.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/pawn_royalty.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/world/faction.hpp"
#include "scenario_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

std::vector<std::string> names(const std::vector<const RoyalTitleDef*>& titles) {
  std::vector<std::string> out;
  for (const RoyalTitleDef* title : titles) out.push_back(title->def_name);
  return out;
}

// A Simulation (whose listener gives a psylink's psycast, as the game's
// Hediff_Psylink.PostAdd does) with the colony, pirates and an Empire
// faction hostile to both.
struct EmpireScene {
  std::shared_ptr<const DataPack> pack = vanilla_pack();
  game::Simulation sim;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;
  Faction* empire = nullptr;

  explicit EmpireScene(std::uint64_t seed = 11) : sim(pack, seed) {
    World& world = sim.world();
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    empire = &world.make_faction(&pack->get<FactionDef>("Empire"), "Empire");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
    set_relation(*empire, *colony, -100, FactionRelationKind::Hostile);
    set_relation(*empire, *pirates, -100, FactionRelationKind::Hostile);
  }

  World& world() { return sim.world(); }

  Pawn& generate(std::string_view kind, const Faction* faction, ThingId n) {
    PawnGenerationRequest request;
    request.kind = &pack->get<PawnKindDef>(kind);
    request.faction = faction;
    request.must_be_capable_of_violence = true;
    Rand rand = world().rand(rng_purpose::kPawnGen, n);
    return generate_pawn(world(), request, rand);
  }
};

std::vector<const AbilityState*> psycasts(const Pawn& pawn) {
  std::vector<const AbilityState*> out;
  for (const AbilityState& ability : pawn.combat.abilities.abilities) {
    if (ability.def->is_psycast()) out.push_back(&ability);
  }
  return out;
}

}  // namespace

TEST_CASE("royal titles: the Empire's awardable titles in seniority order, and the titles each kind can hold") {
  const DataPack& pack = *vanilla_pack();
  // RoyalTitleDef.Awardable is favorCost above 0: freeholder (1) to count
  // (20); duke and up have no favorCost. Seniority 0 to 600 by 100.
  const FactionDef& empire = pack.get<FactionDef>("Empire");
  CHECK(empire.has_royal_titles());
  CHECK((names(empire.royal_titles_awardable_in_seniority_order) ==
         std::vector<std::string>{"Freeholder", "Yeoman", "Acolyte", "Knight", "Praetor", "Baron", "Count"}));
  CHECK(!pack.get<FactionDef>("Pirate").has_royal_titles());
  // ImperialFighterBase's minTitleRequired is freeholder; the cataphract adds
  // titleSelectOne freeholder and novice (Yeoman) at royalTitleChance 0.1;
  // the stellic guards draw one of four at chance 1; a royal kind names its
  // titleRequired.
  const auto can_hold = [&](std::string_view kind) { return names(titles_kind_can_hold(pack.get<PawnKindDef>(kind))); };
  CHECK((can_hold("Empire_Fighter_Trooper") == std::vector<std::string>{"Freeholder"}));
  CHECK((can_hold("Empire_Fighter_Cataphract") == std::vector<std::string>{"Freeholder", "Yeoman"}));
  CHECK((can_hold("Empire_Fighter_StellicGuardRanged") ==
         std::vector<std::string>{"Freeholder", "Yeoman", "Acolyte", "Knight"}));
  CHECK((can_hold("Empire_Royal_Knight") == std::vector<std::string>{"Knight"}));
  CHECK((can_hold("Empire_Royal_Praetor") == std::vector<std::string>{"Praetor"}));
  CHECK(can_hold("Pirate").empty());
  // The praetor's Speech is a title ability the sim does not give.
  CHECK(deferred_title_abilities(pack.get<PawnKindDef>("Empire_Royal_Praetor")).find("grants Speech") !=
        std::string::npos);
  CHECK(deferred_title_abilities(pack.get<PawnKindDef>("Empire_Royal_Knight")).empty());
}

TEST_CASE("royal titles: a generated cataphract is a freeholder, or a novice with a level 1 psylink one time in twenty") {
  EmpireScene scene;
  constexpr int kPawns = 600;
  int novices = 0;
  for (int n = 0; n < kPawns; ++n) {
    const Pawn& pawn = scene.generate("Empire_Fighter_Cataphract", scene.empire, 1000 + n);
    REQUIRE(pawn.royal_titles.size() == 1u);
    const RoyalTitleRecord& title = pawn.royal_titles.front();
    // Held in the pawn's own faction, which has royal titles; conceited, a
    // non-player's title, unless the pawn is ascetic.
    CHECK_EQ(title.faction, scene.empire->id);
    const bool ascetic = std::ranges::any_of(pawn.traits, [](const TraitRecord& t) {
      return !t.suppressed && t.def->def_name == "Ascetic";
    });
    CHECK_EQ(title.conceited, !ascetic);
    if (title.def->def_name == "Yeoman") {
      ++novices;
      // maxPsylinkLevel 1: the PsychicAmplifier at level 1 gave one random
      // level 1 psycast (Hediff_Psylink.PostAdd).
      CHECK_EQ(health::psylink_level(pawn), 1);
      const std::vector<const AbilityState*> held = psycasts(pawn);
      REQUIRE(held.size() == 1u);
      CHECK_EQ(held.front()->def->level, 1);
    } else {
      CHECK_EQ(title.def->def_name, "Freeholder");
      CHECK_EQ(health::psylink_level(pawn), 0);
      CHECK(psycasts(pawn).empty());
    }
  }
  // Rand.Chance(0.1), then freeholder or novice by commonality 1 each: 0.05,
  // so 30 of 600 expected; the bounds are about four standard deviations.
  CHECK(novices >= 10);
  CHECK(novices <= 52);
}

TEST_CASE("royal titles: a trooper is a freeholder; a titled kind of another faction takes the World's royal faction") {
  EmpireScene scene;
  for (int n = 0; n < 20; ++n) {
    const Pawn& trooper = scene.generate("Empire_Fighter_Trooper", scene.empire, 2000 + n);
    REQUIRE(trooper.royal_titles.size() == 1u);
    CHECK_EQ(trooper.royal_titles.front().def->def_name, "Freeholder");
    CHECK_EQ(current_title(trooper, scene.empire->id)->def_name, "Freeholder");
    CHECK_EQ(health::psylink_level(trooper), 0);
  }
  // A pirate trooper: PawnGenerator gives the title in a random royal faction
  // (FactionManager.RandomRoyalFaction), here the World's one Empire.
  const Pawn& turncoat = scene.generate("Empire_Fighter_Trooper", scene.pirates, 2100);
  REQUIRE(turncoat.royal_titles.size() == 1u);
  CHECK_EQ(turncoat.royal_titles.front().faction, scene.empire->id);
  CHECK(current_title(turncoat, scene.pirates->id) == nullptr);
  // Without a royal faction in the World the game's title has no faction to
  // be held in, and generation throws.
  Scene plain;
  PawnGenerationRequest request = plain.request("Empire_Fighter_Trooper", plain.pirates);
  request.must_be_capable_of_violence = true;
  Rand rand = plain.pawn_rand(7);
  CHECK_THROWS_AS(generate_pawn(plain.world, request, rand), std::logic_error);
  // A title that grants an ability (the praetor's Speech) is deferred.
  CHECK_THROWS_AS(scene.generate("Empire_Royal_Praetor", scene.empire, 2200), std::logic_error);
}

TEST_CASE("royal titles: a praetor's gear is at least Normal, and a conceited acolyte does no cleaning") {
  Scene scene;
  const DataPack& pack = *scene.pack;
  Faction* empire = &scene.world.make_faction(&pack.get<FactionDef>("Empire"), "Empire");
  Pawn& pawn = scene.make_pawn("Empire_Fighter_Trooper", empire, 30.0f);
  // No title: PostProcessGeneratedGear keeps the drawn quality.
  CHECK(title_gear_quality(pawn, QualityCategory::Poor) == QualityCategory::Poor);
  // Praetor: requiredMinimumApparelQuality Normal raises Awful and Poor.
  pawn.royal_titles.push_back({empire->id, &pack.get<RoyalTitleDef>("Praetor"), true});
  CHECK(title_gear_quality(pawn, QualityCategory::Awful) == QualityCategory::Normal);
  CHECK(title_gear_quality(pawn, QualityCategory::Poor) == QualityCategory::Normal);
  CHECK(title_gear_quality(pawn, QualityCategory::Good) == QualityCategory::Good);
  CHECK(title_gear_quality(pawn, QualityCategory::Legendary) == QualityCategory::Legendary);
  // A title held in another faction sets no floor (GetCurrentTitle of the
  // pawn's own faction).
  pawn.royal_titles.front().faction = scene.pirates->id;
  CHECK(title_gear_quality(pawn, QualityCategory::Poor) == QualityCategory::Poor);
  // Knight: no minimum.
  pawn.royal_titles = {{empire->id, &pack.get<RoyalTitleDef>("Knight"), true}};
  CHECK(title_gear_quality(pawn, QualityCategory::Poor) == QualityCategory::Poor);
  // Pawn.CombinedDisabledWorkTags takes a conceited title's disabledWorkTags
  // (an acolyte does no cleaning), not a humble one's.
  pawn.royal_titles = {{empire->id, &pack.get<RoyalTitleDef>("Acolyte"), false}};
  CHECK(!work_tag_is_disabled(pawn, WorkTags::Cleaning));
  pawn.royal_titles.front().conceited = true;
  CHECK(work_tag_is_disabled(pawn, WorkTags::Cleaning));
  CHECK(!work_tag_is_disabled(pawn, WorkTags::Violent));
}

TEST_CASE("royal titles: the psycasts a titled Empire raider can draw, none of which the vanilla AI casts") {
  const DataPack& pack = *vanilla_pack();
  // The kinds of the Empire's Combat pawn groups and the highest psylink
  // their titles give: novice's 1 (the cataphract's).
  const FactionDef& empire = pack.get<FactionDef>("Empire");
  int max_level = 0;
  for (const PawnGroupMaker& maker : empire.pawn_group_makers) {
    if (maker.kind_def == nullptr || maker.kind_def->def_name != "Combat") continue;
    for (const PawnGenOption& option : maker.options) {
      for (const RoyalTitleDef* title : titles_kind_can_hold(*option.kind)) {
        max_level = std::max(max_level, title->max_psylink_level);
      }
    }
  }
  CHECK_EQ(max_level, 1);
  // Hediff_Psylink.TryGiveAbilityOfLevel draws among every psycast of the
  // level (Royalty Abilities.xml's six of level 1).
  std::set<std::string> drawable;
  std::set<std::string> ported;
  for (const AbilityDef& def : pack.defs<AbilityDef>()) {
    if (!def.is_psycast() || def.level < 1 || def.level > max_level) continue;
    drawable.insert(def.def_name);
    // No psycast has aiCanUse, so Ability.AICanTargetNow is false and
    // JobGiver_AIFightEnemy casts none, in the game and in the sim.
    CHECK(!def.ai_can_use);
    if (ability_cast_ported(def)) ported.insert(def.def_name);
  }
  CHECK((drawable == std::set<std::string>{"Burden", "Chunkskip", "Painblock", "SolarPinhole", "Stun", "WordOfTrust"}));
  // The sim runs four; Chunkskip and WordOfTrust a controller is never
  // offered (env's ability_covered), and the vanilla AI never casts them.
  CHECK((ported == std::set<std::string>{"Burden", "Painblock", "SolarPinhole", "Stun"}));
}

TEST_CASE("royal titles: a conceited praetor's title disables its work types, not for a slave or a humble holder") {
  // Pawn.GetDisabledWorkTypes takes RoyalTitleDef.DisabledWorkTypes of each
  // conceited title (not for a slave, and not among the permanent ones): the
  // praetor's ManualDumb, PlantWork and Mining disable the Mining work type
  // (workTags ManualSkilled, Mining, Commoner).
  Scene scene;
  const DataPack& pack = *scene.pack;
  Faction* empire = &scene.world.make_faction(&pack.get<FactionDef>("Empire"), "Empire");
  Pawn& pawn = scene.make_pawn("Empire_Fighter_Trooper", empire, 30.0f);
  const WorkTypeDef& mining = pack.get<WorkTypeDef>("Mining");
  CHECK(!stats::work_type_disabled(pawn, mining));
  pawn.royal_titles = {{empire->id, &pack.get<RoyalTitleDef>("Praetor"), true}};
  CHECK(stats::work_type_disabled(pawn, mining));
  CHECK(!stats::work_type_disabled(pawn, mining, true));
  CHECK(stats::skill_totally_disabled(pack, pawn, pack.get<SkillDef>("Mining")));
  pawn.royal_titles.front().conceited = false;
  CHECK(!stats::work_type_disabled(pawn, mining));
  pawn.royal_titles.front().conceited = true;
  pawn.guest_status = GuestStatus::Slave;
  CHECK(!stats::work_type_disabled(pawn, mining));
}
