// The xenotype and gene steps against the decompiled PawnGenerator. Draw
// parity with the game's whole PawnGenerator is not a goal; within each step
// the draws follow the game's order, so the distributions match, and these
// cases predict single draws by reading the stream ahead on a copy.

#include <array>
#include <cmath>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/health/health_state.hpp"
#include "rwsim/health/hemogen.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/pawn_genes.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/scenario/pawn_traits_and_genes.hpp"
#include "scenario_fixture.hpp"

namespace rwsim::scenario_test {
namespace {

using scenario::GenesInOrder;
using scenario::PawnGenerationRequest;
using scenario::TraitsAndGenes;

std::vector<std::pair<std::string, float>> named(const std::vector<XenotypeChance>& chances) {
  std::vector<std::pair<std::string, float>> out;
  for (const XenotypeChance& entry : chances) out.emplace_back(entry.xenotype->def_name, entry.chance);
  return out;
}

void check_chances(const std::vector<XenotypeChance>& chances,
                   const std::vector<std::pair<std::string, float>>& expected) {
  const auto got = named(chances);
  REQUIRE(got.size() == expected.size());
  for (std::size_t i = 0; i < got.size(); ++i) {
    CHECK(got[i].first == expected[i].first);
    CHECK_NEAR(got[i].second, expected[i].second, 1e-6f);
  }
}

TEST_CASE("XenotypesAvailableFor gives a pirate the faction's xenotypes and the Baseliner remainder") {
  // Pirate's xenotypeSet (Factions_Misc.xml) lists Dirtmole 0.1, Hussar 0.05
  // and seven at 0.025: 0.325 in all, so Baseliner gets 1 - 0.325 = 0.675,
  // added last. Mercenary_Gunner has no set of its own.
  Scene scene;
  check_chances(scenario::xenotypes_available_for(*scene.pack, scene.kind("Mercenary_Gunner"), nullptr, scene.pirates),
                {{"Dirtmole", 0.1f},
                 {"Hussar", 0.05f},
                 {"Waster", 0.025f},
                 {"Pigskin", 0.025f},
                 {"Neanderthal", 0.025f},
                 {"Impid", 0.025f},
                 {"Genie", 0.025f},
                 {"Yttakin", 0.025f},
                 {"Starjack", 0.025f},
                 {"Baseliner", 0.675f}});
  // The faction def stands in when there is no faction, and the faction wins
  // over it.
  check_chances(scenario::xenotypes_available_for(*scene.pack, scene.kind("Colonist"),
                                                  &scene.pack->get<FactionDef>("Pirate"), nullptr),
                named(scenario::xenotypes_available_for(*scene.pack, scene.kind("Colonist"), nullptr, scene.pirates)));
  check_chances(scenario::xenotypes_available_for(*scene.pack, scene.kind("Colonist"),
                                                  &scene.pack->get<FactionDef>("Pirate"), scene.colony),
                {{"Baseliner", 1.0f}});
}

TEST_CASE("XenotypesAvailableFor merges the kind's set into the faction's in first-seen order") {
  Scene scene;
  const FactionDef& empire = scene.pack->get<FactionDef>("Empire");
  // Empire: Neanderthal 0.05, Hussar 0.15, Genie 0.10, Starjack 0.025;
  // Empire_Fighter_Grenadier adds Neanderthal 0.03, Hussar 0.4, Genie 0.03,
  // Starjack 0.03: 0.08, 0.55, 0.13 and 0.055, 0.815 in all, Baseliner 0.185.
  check_chances(scenario::xenotypes_available_for(*scene.pack, scene.kind("Empire_Fighter_Grenadier"), &empire, nullptr),
                {{"Neanderthal", 0.08f}, {"Hussar", 0.55f}, {"Genie", 0.13f}, {"Starjack", 0.055f}, {"Baseliner", 0.185f}});
  // Empire_Fighter_Trooper does not use faction xenotypes: its own set only.
  check_chances(scenario::xenotypes_available_for(*scene.pack, scene.kind("Empire_Fighter_Trooper"), &empire, nullptr),
                {{"Neanderthal", 0.03f}, {"Hussar", 0.25f}, {"Genie", 0.03f}, {"Starjack", 0.03f}, {"Baseliner", 0.66f}});
  // AddOrAdjust skips a listed Baseliner (Empire_Royal_Bestower lists it at 1),
  // and a set past 1 leaves no Baseliner (Sanguophage 999).
  check_chances(scenario::xenotypes_available_for(*scene.pack, scene.kind("Empire_Royal_Bestower"), &empire, nullptr),
                {{"Baseliner", 1.0f}});
  check_chances(scenario::xenotypes_available_for(*scene.pack, scene.kind("Sanguophage"), nullptr, nullptr),
                {{"Sanguophage", 999.0f}});
}

TEST_CASE("GetXenotypeForGeneratedPawn picks a pirate's xenotype by the faction's weights") {
  // tmpXenotypeChances is a Dictionary, so TryRandomElementByWeight runs its
  // enumerable path: the first entry is the provisional pick and each of the
  // other nine draws once.
  Scene scene;
  const PawnGenerationRequest request = scene.request("Mercenary_Gunner", scene.pirates);
  constexpr int kPawns = 4000;
  std::map<std::string, int> counts;
  for (ThingId n = 0; n < kPawns; ++n) {
    Rand rand = scene.pawn_rand(n);
    ++counts[scenario::get_xenotype_for_generated_pawn(rand, *scene.pack, request).def_name];
    CHECK_EQ(rand.draws(), 9u);
  }
  // Four standard deviations of a binomial share at 4000 pawns.
  const auto near_share = [&](std::string_view name, float share) {
    const float sd = std::sqrt(share * (1.0f - share) / kPawns);
    return std::abs(static_cast<float>(counts[std::string(name)]) / kPawns - share) < 4.0f * sd;
  };
  CHECK(near_share("Baseliner", 0.675f));
  CHECK(near_share("Dirtmole", 0.1f));
  CHECK(near_share("Hussar", 0.05f));
  CHECK(near_share("Starjack", 0.025f));
  CHECK_EQ(counts.size(), 10u);
}

TEST_CASE("GetXenotypeForGeneratedPawn honours the request's forced and allowed xenotypes first") {
  Scene scene;
  const XenotypeDef& hussar = scene.pack->get<XenotypeDef>("Hussar");
  const XenotypeDef& genie = scene.pack->get<XenotypeDef>("Genie");
  const XenotypeDef& baseliner = scene.pack->get<XenotypeDef>("Baseliner");
  PawnGenerationRequest request = scene.request("Mercenary_Gunner", scene.pirates);
  request.force_baseliner_chance = 1.0f;
  request.forced_xenotype = &hussar;
  Rand rand = scene.pawn_rand(1);
  CHECK(&scenario::get_xenotype_for_generated_pawn(rand, *scene.pack, request) == &hussar);
  request.forced_xenotype = nullptr;
  request.forced_custom_xenotype.emplace();
  CHECK(&scenario::get_xenotype_for_generated_pawn(rand, *scene.pack, request) == &baseliner);
  request.forced_custom_xenotype.reset();
  // Rand.Chance at 1 is true without a draw.
  CHECK(&scenario::get_xenotype_for_generated_pawn(rand, *scene.pack, request) == &baseliner);
  CHECK_EQ(rand.draws(), 0u);
  // AllowedXenotypes.TryRandomElement: one Range(0, count).
  request.force_baseliner_chance = 0.0f;
  request.allowed_xenotypes = {&hussar, &genie};
  for (ThingId n = 0; n < 16; ++n) {
    Rand stream = scene.pawn_rand(n);
    Rand probe = stream;
    const XenotypeDef* expected = probe.range(0, 2) == 0 ? &hussar : &genie;
    CHECK(&scenario::get_xenotype_for_generated_pawn(stream, *scene.pack, request) == expected);
    CHECK_EQ(stream.draws(), 1u);
  }
}

TEST_CASE("GetXenotypeForGeneratedPawn drops non-combatant xenotypes when violence is required") {
  // A trader of an outlander town: OutlanderCivil's five xenotypes, then
  // Town_Trader's Highmate 0.04, which cannot generate as a combatant.
  Scene scene;
  const Faction& town = scene.world.make_faction(&scene.pack->get<FactionDef>("OutlanderCivil"), "Town");
  PawnGenerationRequest request = scene.request("Town_Trader", &town);
  for (const bool violent : {false, true}) {
    request.must_be_capable_of_violence = violent;
    int highmates = 0;
    for (ThingId n = 0; n < 2000; ++n) {
      Rand rand = scene.pawn_rand(n);
      highmates += scenario::get_xenotype_for_generated_pawn(rand, *scene.pack, request).def_name == "Highmate";
    }
    CHECK((highmates > 0) != violent);
  }
}

TEST_CASE("AdjustXenotypeForFactionlessPawn weighs every xenotype by factionlessGenerationWeight") {
  // Baseliner 40, Sanguophage 0, the other ten 1: 50 in all. One Range(0, 50)
  // decides the empty custom xenotype branch, then the IList
  // TryRandomElementByWeight subtracts the weights in def order from 50 * Value.
  Scene scene;
  const XenotypeDef& baseliner = scene.pack->get<XenotypeDef>("Baseliner");
  std::vector<std::pair<std::string, float>> weights;
  for (const XenotypeDef& def : scene.pack->defs<XenotypeDef>()) {
    weights.emplace_back(def.def_name, def.factionless_generation_weight);
  }
  REQUIRE(weights.size() == 12u);
  CHECK(weights[0].first == "Baseliner");
  CHECK_EQ(weights[0].second, 40.0f);
  int baseliners = 0;
  int checked = 0;
  for (ThingId n = 0; n < 400; ++n) {
    Rand rand = scene.pawn_rand(n);
    Rand probe = rand;
    static_cast<void>(probe.range(0.0f, 50.0f));
    float point = probe.value() * 50.0f;
    // Skip draws too close to a band edge for the subtraction order to matter.
    if (std::abs(point - std::round(point)) < 1e-3f) continue;
    std::size_t expected = 0;
    while (point > weights[expected].second) point -= weights[expected++].second;
    const XenotypeDef& got = scenario::adjust_xenotype_for_factionless_pawn(rand, *scene.pack, baseliner);
    CHECK(got.def_name == weights[expected].first);
    CHECK(got.def_name != "Sanguophage");
    CHECK_EQ(rand.draws(), 2u);
    baseliners += &got == &baseliner;
    ++checked;
  }
  CHECK(baseliners > checked * 7 / 10);
  CHECK(baseliners < checked * 9 / 10);
}

struct GeneScene : Scene {
  GeneScene() : pawn(make_pawn("Colonist", colony, 30.0f)), story(order, pawn) {
    for (const SkillDef& skill : pack->defs<SkillDef>()) pawn.skills.push_back(SkillRecord{&skill});
  }

  const XenotypeDef& xenotype(std::string_view name) const { return pack->get<XenotypeDef>(name); }

  std::vector<const GeneDef*> genes(bool xenogene) const {
    std::vector<const GeneDef*> out;
    for (const GeneRecord& gene : pawn.genes) {
      if (gene.xenogene == xenogene) out.push_back(gene.def);
    }
    return out;
  }

  Pawn& pawn;
  GenesInOrder order{*pack};
  TraitsAndGenes story;
};

TEST_CASE("GenerateGenes sets the xenotype and draws the xenogerm chance even when it is 0") {
  GeneScene scene;
  const XenotypeDef& hussar = scene.xenotype("Hussar");
  Rand rand = scene.pawn_rand(1);
  scenario::generate_genes(rand, scene.world, scene.story, hussar, scene.request("Colonist", scene.colony));
  CHECK_EQ(rand.draws(), 1u);
  CHECK(scene.pawn.xenotype == &hussar);
  // Hussar is not inheritable: its genes are xenogenes, in the def's order.
  CHECK(scene.genes(true) == hussar.genes);
  CHECK(scene.genes(false).empty());
  CHECK(scene.pawn.health.hediffs.empty());
}

TEST_CASE("GenerateGenes gives a sanguophage a second xenotype and the xenogerm by their chances") {
  // Sanguophage: doubleXenotypeChances Pigskin, Impid, Yttakin, Neanderthal,
  // Waster and Dirtmole at 0.02 (0.12 in all), all inheritable, so the
  // second xenotype's genes stay as endogenes when SetXenotype(Sanguophage)
  // clears the xenogenes; then a 0.5 chance of XenogermReplicating lasting
  // Range(0.1, 140) days, floored to ticks.
  constexpr std::array<std::string_view, 6> kSecond{"Pigskin", "Impid", "Yttakin", "Neanderthal", "Waster", "Dirtmole"};
  int seconds = 0;
  int xenogerms = 0;
  for (ThingId n = 0; n < 300; ++n) {
    GeneScene scene;
    const XenotypeDef& sanguophage = scene.xenotype("Sanguophage");
    Rand rand = scene.pawn_rand(n);
    Rand probe = rand;
    const float double_point = probe.value();
    if (std::abs(double_point - 0.12f) < 1e-4f) continue;
    const XenotypeDef* second = nullptr;
    if (double_point < 0.12f) {
      const float point = probe.value() * 6.0f;
      if (std::abs(point - std::round(point)) < 1e-3f) continue;
      second = &scene.xenotype(kSecond[static_cast<std::size_t>(point)]);
    }
    const bool xenogerm = probe.value() < 0.5f;
    const float days = xenogerm ? probe.value() * (140.0f - 0.1f) + 0.1f : 0.0f;
    scenario::generate_genes(rand, scene.world, scene.story, sanguophage, scene.request("Colonist", scene.colony));
    CHECK_EQ(rand.draws(), probe.draws());
    CHECK(scene.pawn.xenotype == &sanguophage);
    CHECK(scene.genes(true) == sanguophage.genes);
    CHECK(scene.genes(false) == (second != nullptr ? second->genes : std::vector<const GeneDef*>{}));
    REQUIRE(scene.pawn.health.hediffs.size() == (xenogerm ? 1u : 0u));
    if (xenogerm) {
      const HediffRecord& hediff = scene.pawn.health.hediffs.front();
      CHECK(hediff.def->def_name == "XenogermReplicating");
      CHECK_EQ(hediff.ticks_to_disappear, static_cast<int>(std::floor(days * 60000.0f)));
    }
    seconds += second != nullptr;
    xenogerms += xenogerm;
  }
  CHECK(seconds > 0);
  CHECK(xenogerms > 100);
}

TEST_CASE("GenerateGenes adds the custom xenotype's genes, then forced xenogenes, then forced endogenes") {
  GeneScene scene;
  const auto gene = [&](std::string_view name) { return &scene.pack->get<GeneDef>(name); };
  PawnGenerationRequest request = scene.request("Colonist", scene.colony);
  request.forced_custom_xenotype.emplace();
  request.forced_custom_xenotype->genes = {gene("Robust"), gene("Pain_Reduced")};
  request.forced_custom_xenotype->inheritable = false;
  request.forced_xenogenes = {gene("Learning_Fast")};
  request.forced_endogenes = {gene("Learning_Fast"), gene("Pain_Reduced")};
  Rand rand = scene.pawn_rand(1);
  scenario::generate_genes(rand, scene.world, scene.story, scene.xenotype("Baseliner"), request);
  CHECK(scene.pawn.xenotype == &scene.xenotype("Baseliner"));
  CHECK(scene.genes(true) == (std::vector<const GeneDef*>{gene("Robust"), gene("Pain_Reduced"), gene("Learning_Fast")}));
  CHECK(scene.genes(false) == (std::vector<const GeneDef*>{gene("Learning_Fast"), gene("Pain_Reduced")}));
}

}  // namespace
}  // namespace rwsim::scenario_test

namespace rwsim::scenario_test {
namespace {

TEST_CASE("generated pawns gain their genes' abilities: an impid spews fire, a sanguophage has its spine and jump") {
  // Pawn_GeneTracker.AddGene: each gene's AbilityDefs through
  // Pawn_AbilityTracker.GainAbility, overridden or not.
  Scene scene;
  PawnGenerationRequest request = scene.request("Mercenary_Gunner", scene.pirates);
  request.forced_xenotype = &scene.pack->get<XenotypeDef>("Impid");
  Rand rand = scene.pawn_rand(3);
  const Pawn& impid = scenario::generate_pawn(scene.world, request, rand);
  REQUIRE(impid.combat.abilities.abilities.size() == 1u);
  CHECK(impid.combat.abilities.abilities[0].def == &scene.pack->get<AbilityDef>("FireSpew"));
  CHECK_EQ(impid.combat.abilities.abilities[0].verb.ref.ability_id, impid.combat.abilities.abilities[0].id);

  request.forced_xenotype = &scene.pack->get<XenotypeDef>("Sanguophage");
  Rand second = scene.pawn_rand(4);
  const Pawn& sanguophage = scenario::generate_pawn(scene.world, request, second);
  // Sanguophage genes in order: Bloodfeeder (Bloodfeed), Coagulate,
  // XenogermReimplanter (ReimplantXenogerm), LongjumpLegs (Longjump),
  // PiercingSpine.
  std::vector<std::string> names;
  for (const AbilityState& ability : sanguophage.combat.abilities.abilities) names.push_back(ability.def->def_name);
  CHECK((names == std::vector<std::string>{"Bloodfeed", "Coagulate", "ReimplantXenogerm", "Longjump", "PiercingSpine"}));
  // Gene_Hemogen.PostAdd (Gene_Resource.Reset): the Hemogenic gene starts
  // full at its InitialResourceMax 1, where a generated sanguophage enters a
  // fight; HemogenDrain keeps no resource of its own.
  CHECK_EQ(health::hemogen_value(sanguophage), 1.0f);
  CHECK_EQ(health::hemogen_max(sanguophage), 1.0f);
  int resources = 0;
  for (const GeneRecord& gene : sanguophage.genes) {
    if (health::keeps_resource(*gene.def)) ++resources;
  }
  CHECK_EQ(resources, 1);
  CHECK_EQ(health::hemogen_value(impid), 0.0f);
}

}  // namespace
}  // namespace rwsim::scenario_test
