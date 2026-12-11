// Pawn groups from points (PawnGroupMakerUtility.GeneratePawns with
// PawnGroupKindWorker_Normal for the Combat group kind): the cost limits
// derived from the faction curves, the option rules, and the groups the
// generator makes over many seeds.

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/pawn_group.hpp"
#include "scenario_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using scenario_test::Scene;

namespace {

const PawnGroupKindDef& combat_kind(const Scene& scene) { return scene.pack->get<PawnGroupKindDef>("Combat"); }

PawnGroupMakerParms combat_parms(const Scene& scene, const Faction& faction, float points,
                                 std::optional<RaidStrategy> strategy) {
  return {&combat_kind(scene), points, &faction, strategy};
}

// A pawn's PawnGenOptionWithXenotype.Cost: the kind's combatPower times the
// xenotype's combatPowerFactor.
float pawn_cost(const Pawn& pawn) {
  return pawn.kind_def->combat_power * (pawn.xenotype != nullptr ? pawn.xenotype->combat_power_factor : 1.0f);
}

// The kinds the faction's makers of the group kind list.
std::set<const PawnKindDef*> maker_kinds(const FactionDef& faction, const PawnGroupKindDef& kind) {
  std::set<const PawnKindDef*> kinds;
  for (const PawnGroupMaker& maker : faction.pawn_group_makers) {
    if (maker.kind_def != &kind) continue;
    for (const PawnGenOption& option : maker.options) kinds.insert(option.kind);
  }
  return kinds;
}

Faction& make_mechanoids(Scene& scene) {
  Faction& mechs = scene.world.make_faction(&scene.pack->get<FactionDef>("Mechanoid"), "Mechanoids");
  set_relation(mechs, *scene.colony, -100, FactionRelationKind::Hostile);
  set_relation(mechs, *scene.pirates, -100, FactionRelationKind::Hostile);
  return mechs;
}

}  // namespace

TEST_CASE("pawn groups: MaxPawnCost and the minimum group points follow the pirates' curves") {
  Scene scene;
  const FactionDef& pirate = *scene.pirates->def;
  // FactionDef.MinPointsToGeneratePawnGroup: the cheapest fighter option over
  // the Combat makers, with every xenotype of the pirates' set; no pirate
  // xenotype lowers combatPower, so the Drifter's 35.
  CHECK_EQ(scene.kind("Drifter").combat_power, 35.0f);
  CHECK_EQ(min_points_to_generate_pawn_group(scene.world, pirate, combat_kind(scene)), 35.0f);
  // MaxPawnCost(500, ImmediateAttack): maxPawnCostPerTotalPointsCurve between
  // (70, 50) and (700, 100) gives 50 + 50 * 430 / 630 = 84.12698; min with
  // 500 / minPawns 1, max with 35 * 1.2 = 42.
  CHECK_NEAR(max_pawn_cost(scene.world, scene.pirates, 500.0f, RaidStrategy::ImmediateAttack, combat_kind(scene)),
             84.12698f, 1e-4f);
  // At 30 points the curve gives 35 + 15 * 30 / 70 = 41.42857, the strategy
  // caps it at 30, and the minimum lifts it to 42.
  CHECK_NEAR(max_pawn_cost(scene.world, scene.pirates, 30.0f, RaidStrategy::StageThenAttack, combat_kind(scene)),
             42.0f, 1e-5f);
  CHECK_NEAR(max_pawn_cost(scene.world, scene.pirates, 30.0f, std::nullopt, combat_kind(scene)), 42.0f, 1e-5f);
  // Without a faction the cost is the points.
  CHECK_EQ(max_pawn_cost(scene.world, nullptr, 30.0f, std::nullopt, combat_kind(scene)), 30.0f);
}

TEST_CASE("pawn groups: a 35 point pirate raid is one drifter of a xenotype that costs no more") {
  // At 35 points only the main maker (it alone lists the Drifter) can
  // generate; MaxPawnCost is 42, so the options are the Drifter with each
  // xenotype whose combatPowerFactor is 1; the first pick spends every point.
  std::map<std::string, int> xenotypes;
  for (std::uint64_t seed = 1; seed <= 24; ++seed) {
    Scene scene(seed);
    Rand rand = scene.world.rand(rng_purpose::kPawnGroup, ThingId{0});
    const std::vector<Pawn*> pawns = generate_pawn_group(
        scene.world, combat_parms(scene, *scene.pirates, 35.0f, RaidStrategy::ImmediateAttack), rand);
    REQUIRE(pawns.size() == 1u);
    CHECK_EQ(pawns[0]->kind_def->def_name, std::string("Drifter"));
    CHECK_EQ(pawns[0]->faction, scene.pirates->id);
    REQUIRE(pawns[0]->xenotype != nullptr);
    CHECK_EQ(pawns[0]->xenotype->combat_power_factor, 1.0f);
    CHECK(!pawns[0]->spawned);
    ++xenotypes[pawns[0]->xenotype->def_name];
  }
  // Baseliner carries the chance the pirates' set leaves (0.675 of 1).
  CHECK(xenotypes["Baseliner"] >= 8);
}

TEST_CASE("pawn groups: pirate raids over seeds spend their points within MaxPawnCost on the makers' kinds") {
  constexpr float kPoints = 500.0f;
  std::set<std::string> kinds_seen;
  std::set<std::size_t> sizes_seen;
  int empty = 0;
  for (std::uint64_t seed = 1; seed <= 30; ++seed) {
    Scene scene(seed);
    const PawnGroupMakerParms parms = combat_parms(scene, *scene.pirates, kPoints, RaidStrategy::ImmediateAttack);
    const float max_cost = max_pawn_cost(scene.world, scene.pirates, kPoints, parms.raid_strategy, combat_kind(scene));
    const std::set<const PawnKindDef*> allowed = maker_kinds(*scene.pirates->def, combat_kind(scene));
    Rand rand = scene.world.rand(rng_purpose::kPawnGroup, ThingId{0});
    const std::vector<Pawn*> pawns = generate_pawn_group(scene.world, parms, rand);
    // The snipers-only maker (commonality 10 of 177.5) comes out empty; see
    // the next case.
    if (pawns.empty()) {
      ++empty;
      continue;
    }
    sizes_seen.insert(pawns.size());
    float spent = 0.0f;
    int leaders = 0;
    for (const Pawn* pawn : pawns) {
      CHECK(allowed.contains(pawn->kind_def));
      CHECK_EQ(pawn->faction, scene.pirates->id);
      CHECK(!pawn->dead() && !pawn->downed());
      // CanUseOption's maxOptionCost scales with the xenotype as the cost does.
      const float factor = pawn->xenotype != nullptr ? pawn->xenotype->combat_power_factor : 1.0f;
      CHECK(pawn_cost(*pawn) <= max_cost * factor);
      spent += pawn_cost(*pawn);
      leaders += pawn->kind_def->faction_leader ? 1 : 0;
      kinds_seen.insert(pawn->kind_def->def_name);
    }
    CHECK(spent <= kPoints);
    // A 500 point raid leaves less than the cheapest fighter of the richest
    // maker would cost twice over: the loop runs until nothing fits.
    CHECK(spent > kPoints - 2.0f * max_cost);
    // A faction leader closes the leader options (leaderChosen).
    CHECK(leaders <= 1);
  }
  CHECK(kinds_seen.size() >= 4u);
  CHECK(sizes_seen.size() >= 2u);
  CHECK(empty <= 6);
}

TEST_CASE("pawn groups: the pirates' snipers-only maker passes CanGenerateFrom at 500 points and chooses nothing") {
  // MinPointsToGenerateAnything and AnyOptions give an option any cost up to
  // the points, so the maker of the 110-point Mercenary_Sniper can generate
  // at 500; ChoosePawnGenOptionsByPoints holds options to MaxPawnCost (84.13)
  // and finds none. The game's raid then fails (IncidentWorker_Raid returns
  // false with no pawns); build_scenario draws the group again.
  Scene scene;
  const PawnGroupMaker& snipers = scene.pirates->def->pawn_group_makers[4];
  REQUIRE(snipers.options.size() == 1u);
  CHECK_EQ(snipers.options[0].kind->def_name, std::string("Mercenary_Sniper"));
  CHECK_EQ(snipers.options[0].cost(), 110.0f);
  const PawnGroupMakerParms parms = combat_parms(scene, *scene.pirates, 500.0f, RaidStrategy::ImmediateAttack);
  CHECK(pawn_group_maker_can_generate_from(scene.world, snipers, parms));
  Rand rand = scene.world.rand(rng_purpose::kPawnGroup, ThingId{0});
  CHECK(choose_pawn_gen_options_by_points(scene.world, 500.0f, snipers.options, parms, rand).empty());
  // From 1300 points the curve allows 150, and the maker fills its points.
  const PawnGroupMakerParms big = combat_parms(scene, *scene.pirates, 1300.0f, RaidStrategy::ImmediateAttack);
  const std::vector<PawnGenOptionWithXenotype> chosen =
      choose_pawn_gen_options_by_points(scene.world, 1300.0f, snipers.options, big, rand);
  CHECK(chosen.size() >= 8u);
  float spent = 0.0f;
  for (const PawnGenOptionWithXenotype& item : chosen) spent += item.cost();
  CHECK(spent <= 1300.0f);
  CHECK(spent > 1300.0f - 110.0f * 2.5f);
}

TEST_CASE("pawn groups: the same seed makes the same group, another seed another") {
  const auto group = [](std::uint64_t seed) {
    Scene scene(seed);
    Rand rand = scene.world.rand(rng_purpose::kPawnGroup, ThingId{0});
    std::vector<std::string> out;
    for (const Pawn* pawn : generate_pawn_group(
             scene.world, combat_parms(scene, *scene.pirates, 800.0f, RaidStrategy::StageThenAttack), rand)) {
      const Thing* primary = rwsim::primary(*pawn);
      out.push_back(pawn->kind_def->def_name + "/" + pawn->xenotype->def_name + "/" +
                    (primary != nullptr ? primary->def->def_name : std::string("none")));
    }
    return out;
  };
  CHECK(group(5) == group(5));
  bool differs = false;
  for (std::uint64_t seed = 6; seed < 12 && !differs; ++seed) differs = group(seed) != group(5);
  CHECK(differs);
}

TEST_CASE("pawn groups: mechanoid groups never take a bossgroup kind before its appearance tick") {
  std::set<std::string> kinds_seen;
  for (std::uint64_t seed = 1; seed <= 12; ++seed) {
    Scene scene(seed);
    Faction& mechs = make_mechanoids(scene);
    Rand rand = scene.world.rand(rng_purpose::kPawnGroup, ThingId{0});
    for (const Pawn* pawn : generate_pawn_group(
             scene.world, combat_parms(scene, mechs, 3000.0f, RaidStrategy::StageThenAttack), rand)) {
      kinds_seen.insert(pawn->kind_def->def_name);
      // Mechanoids are not humanlike: no xenotype is paired with an option.
      CHECK(pawn->xenotype == nullptr);
    }
  }
  CHECK(!kinds_seen.empty());
  for (const char* boss : {"Mech_Warqueen", "Mech_Apocriton", "Mech_Diabolus"}) CHECK(!kinds_seen.contains(boss));

  // GameComponent_Bossgroup.ReservedByBossgroup: reserved until
  // appearAfterTicks (14400000 for the war queen) is below TicksGame.
  Scene scene;
  Faction& mechs = make_mechanoids(scene);
  const PawnGroupMakerParms parms = combat_parms(scene, mechs, 3000.0f, RaidStrategy::ImmediateAttack);
  PawnGenOption queen;
  queen.kind = &scene.kind("Mech_Warqueen");
  queen.selection_weight = 1.0f;
  CHECK(!pawn_gen_option_valid(scene.world, queen, &parms, nullptr));
  scene.world.set_tick(14400000);
  CHECK(!pawn_gen_option_valid(scene.world, queen, &parms, nullptr));
  scene.world.set_tick(14400001);
  CHECK(pawn_gen_option_valid(scene.world, queen, &parms, nullptr));
  // The war queen's maxPerGroup of 3 counts the options chosen so far.
  const std::vector<PawnGenOptionWithXenotype> three(3, PawnGenOptionWithXenotype{&queen, nullptr, 1.0f});
  const std::vector<PawnGenOptionWithXenotype> two(2, PawnGenOptionWithXenotype{&queen, nullptr, 1.0f});
  CHECK_EQ(queen.kind->max_per_group, 3);
  CHECK(pawn_gen_option_valid(scene.world, queen, &parms, &two));
  CHECK(!pawn_gen_option_valid(scene.world, queen, &parms, &three));
}

TEST_CASE("pawn groups: a staging raid takes no animals and a humanlike raid none before a humanlike") {
  Scene scene;
  PawnGenOption wolf;
  wolf.kind = &scene.kind("Wolf_Timber");
  PawnGenOption gunner;
  gunner.kind = &scene.kind("Mercenary_Gunner");
  const std::vector<PawnGenOptionWithXenotype> none;
  const std::vector<PawnGenOptionWithXenotype> with_gunner{{&gunner, nullptr, 1.0f}};
  const std::vector<PawnGenOptionWithXenotype> with_wolf{{&wolf, nullptr, 1.0f}};
  // RaidStrategyWorker_StageThenAttack.CanUsePawnGenOption.
  CHECK(!raid_strategy_can_use_pawn_gen_option(RaidStrategy::StageThenAttack, wolf, &with_gunner, scene.pirates));
  CHECK(raid_strategy_can_use_pawn_gen_option(RaidStrategy::StageThenAttack, gunner, &none, scene.pirates));
  // RaidStrategyWorker.CanUsePawnGenOption: a humanlike faction's animal
  // needs a humanlike among the chosen; without a chosen list it passes.
  CHECK(!raid_strategy_can_use_pawn_gen_option(RaidStrategy::ImmediateAttack, wolf, &none, scene.pirates));
  CHECK(!raid_strategy_can_use_pawn_gen_option(RaidStrategy::ImmediateAttack, wolf, &with_wolf, scene.pirates));
  CHECK(raid_strategy_can_use_pawn_gen_option(RaidStrategy::ImmediateAttack, wolf, &with_gunner, scene.pirates));
  CHECK(raid_strategy_can_use_pawn_gen_option(RaidStrategy::ImmediateAttack, wolf, nullptr, scene.pirates));
}

TEST_CASE("pawn groups: the request is the group worker's, and listed pawns share it") {
  Scene scene;
  const PawnGenerationRequest raid =
      group_member_request(scene.world, scene.kind("Mercenary_Gunner"), scene.pirates, RaidStrategy::ImmediateAttack,
                           &scene.pack->get<XenotypeDef>("Hussar"));
  CHECK(raid.context == PawnGenerationContext::NonPlayer);
  CHECK(raid.must_be_capable_of_violence);
  CHECK(!raid.allow_downed);
  // Neither strategy's pawns bring food to a fight against the player.
  CHECK(!raid.allow_food);
  CHECK(raid.forced_xenotype == &scene.pack->get<XenotypeDef>("Hussar"));
  // Medium allows no child raiders.
  CHECK(raid.allowed_developmental_stages == DevelopmentalStage::Adult);
  const PawnGenerationRequest colonist =
      group_member_request(scene.world, scene.kind("Colonist"), scene.colony, std::nullopt, nullptr);
  CHECK(colonist.allow_food);
  CHECK(colonist.forced_xenotype == nullptr);
}

TEST_CASE("pawn groups: a missing faction, too few points or another worker throw") {
  Scene scene;
  Rand rand = scene.world.rand(rng_purpose::kPawnGroup, ThingId{0});
  CHECK_THROWS_AS(generate_pawn_group(scene.world, {&combat_kind(scene), 300.0f, nullptr, std::nullopt}, rand),
                  std::invalid_argument);
  // Below the Drifter's 35 no maker can generate.
  CHECK_THROWS_AS(generate_pawn_group(scene.world, combat_parms(scene, *scene.pirates, 34.0f, std::nullopt), rand),
                  std::invalid_argument);
  CHECK_THROWS_AS(generate_pawn_group(scene.world,
                                      {&scene.pack->get<PawnGroupKindDef>("Trader"), 300.0f, scene.pirates, std::nullopt},
                                      rand),
                  std::invalid_argument);
  // The colony has no pawn group makers.
  CHECK_THROWS_AS(generate_pawn_group(scene.world, combat_parms(scene, *scene.colony, 300.0f, std::nullopt), rand),
                  std::invalid_argument);
}
