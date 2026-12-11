#include <string_view>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/pawn_traits_and_genes.hpp"
#include "scenario_fixture.hpp"

namespace rwsim::scenario_test {
namespace {

using scenario::GenesInOrder;
using scenario::TraitsAndGenes;

// A 30-year-old colonist with a skill record per SkillDef, as
// Pawn_SkillTracker's constructor leaves it before GenerateGenes runs.
struct GeneScene : Scene {
  Pawn& pawn = make_pawn("Colonist", colony, 30.0f);
  GenesInOrder order{*pack};
  TraitsAndGenes state{order, pawn};

  GeneScene() {
    for (const SkillDef& skill : pack->defs<SkillDef>()) pawn.skills.push_back(SkillRecord{&skill});
  }

  const GeneDef& gene(std::string_view name) const { return pack->get<GeneDef>(name); }
  const TraitDef& trait(std::string_view name) const { return pack->get<TraitDef>(name); }
  Passion passion(std::string_view skill) const {
    for (const SkillRecord& record : pawn.skills) {
      if (record.def->def_name == skill) return record.passion;
    }
    return Passion::None;
  }
};

TEST_CASE("GenesInOrder sorts by category priority, then order within the category") {
  GeneScene s;
  // Psychic (displayPriorityInXenotype 490) sorts before Miscellaneous (270),
  // since the key is minus the priority; within Psychic, Deaf (order 0) comes
  // before Dull (10). The melanin genes are left out.
  CHECK(s.order.index_of(s.gene("PsychicAbility_Deaf")) < s.order.index_of(s.gene("PsychicAbility_Dull")));
  CHECK(s.order.index_of(s.gene("PsychicAbility_Dull")) < s.order.index_of(s.gene("Furskin")));
  CHECK_EQ(s.order.index_of(s.gene("Skin_Melanin1")), -1);
}

TEST_CASE("Between two endogenes the gene earlier in GenesInOrder overrides, and its forced trait wins") {
  GeneScene s;
  // Dull then Deaf: CheckForOverrides finds Dull does not override Deaf
  // (index 10 after 0), so Dull is overridden by Deaf. Deaf's forced trait
  // PsychicSensitivity -2 is new (Dull's -1 has another degree), suppresses
  // the -1 by trait, and RecalculateSuppression names Deaf as the suppressor
  // of Dull's trait.
  s.state.add_gene(s.gene("PsychicAbility_Dull"), false);
  s.state.add_gene(s.gene("PsychicAbility_Deaf"), false);
  REQUIRE(s.pawn.genes.size() == 2u);
  CHECK(s.pawn.genes[0].def == &s.gene("PsychicAbility_Dull"));
  CHECK(s.pawn.genes[0].overridden);
  CHECK(!s.pawn.genes[1].overridden);
  REQUIRE(s.pawn.traits.size() == 2u);
  CHECK_EQ(s.pawn.traits[0].degree, -1);
  CHECK(s.pawn.traits[0].suppressed);
  CHECK_EQ(s.pawn.traits[1].degree, -2);
  CHECK(!s.pawn.traits[1].suppressed);
  CHECK(s.state.has_trait(s.trait("PsychicSensitivity")));
}

TEST_CASE("A xenogene overrides a conflicting endogene whatever the display order") {
  GeneScene s;
  // Deaf as an endogene, then Dull as a xenogene: GenesListForReading puts
  // Dull first, and a xenogene overrides an endogene, so Deaf is overridden.
  // Deaf's trait is suppressed through its overridden source; Dull's -1 is
  // gained because Dull overrides Deaf, and it suppresses the -2 by trait.
  s.state.add_gene(s.gene("PsychicAbility_Deaf"), false);
  s.state.add_gene(s.gene("PsychicAbility_Dull"), true);
  REQUIRE(s.pawn.genes.size() == 2u);
  CHECK(s.pawn.genes[0].def == &s.gene("PsychicAbility_Dull"));
  CHECK(s.pawn.genes[0].xenogene);
  CHECK(!s.pawn.genes[0].overridden);
  CHECK(s.pawn.genes[1].overridden);
  REQUIRE(s.pawn.traits.size() == 2u);
  CHECK_EQ(s.pawn.traits[0].degree, -2);
  CHECK(s.pawn.traits[0].suppressed);
  CHECK_EQ(s.pawn.traits[1].degree, -1);
  CHECK(!s.pawn.traits[1].suppressed);
}

TEST_CASE("A trait suppressed when its gene goes is not removed (TraitSet.RemoveTrait checks the def)") {
  GeneScene s;
  // Deaf then Dull as xenogenes: Dull is overridden by Deaf, yet its -1 is
  // gained (Dull does not override Deaf) and suppresses Deaf's -2 by trait,
  // while the -1 is suppressed by Deaf through its overridden source. Both
  // are suppressed, so neither RemoveTrait call while ClearXenogenes removes
  // Dull, then Deaf, finds an unsuppressed PsychicSensitivity: both traits stay.
  s.state.add_gene(s.gene("PsychicAbility_Deaf"), true);
  s.state.add_gene(s.gene("PsychicAbility_Dull"), true);
  REQUIRE(s.pawn.traits.size() == 2u);
  CHECK(s.pawn.traits[0].suppressed);
  CHECK(s.pawn.traits[1].suppressed);
  CHECK(!s.state.has_trait(s.trait("PsychicSensitivity")));

  s.state.set_xenotype(s.pack->get<XenotypeDef>("Baseliner"));
  CHECK(s.pawn.genes.empty());
  REQUIRE(s.pawn.traits.size() == 2u);
  CHECK(s.pawn.traits[0].suppressed);
  CHECK(s.pawn.traits[1].suppressed);
}

TEST_CASE("A gene's forced trait suppresses the conflicting trait, which returns when the gene goes") {
  GeneScene s;
  // Delicate and Tough share the exclusion tag Toughness, so Delicate's
  // GainTrait(suppressConflicts) sets Tough's suppressedByTrait. Clearing
  // the xenogenes removes Delicate and, with no other trait that could
  // suppress Tough, unsuppresses it.
  s.state.gain_trait(s.trait("Tough"), 0);
  s.state.add_gene(s.gene("Delicate"), true);
  REQUIRE(s.pawn.traits.size() == 2u);
  CHECK(s.pawn.traits[0].suppressed);
  CHECK(s.pawn.traits[1].def == &s.trait("Delicate"));
  CHECK(!s.pawn.traits[1].suppressed);
  CHECK(!s.state.has_trait(s.trait("Tough")));

  s.state.set_xenotype(s.pack->get<XenotypeDef>("Baseliner"));
  REQUIRE(s.pawn.traits.size() == 1u);
  CHECK(s.pawn.traits[0].def == &s.trait("Tough"));
  CHECK(!s.pawn.traits[0].suppressed);
}

TEST_CASE("A gene's suppressed traits hide a trait of that def and degree") {
  GeneScene s;
  // FireTerror lists Pyromaniac (degree 0) under suppressedTraits; the
  // RecalculateSuppression at the end of AddGene marks it. A second GainTrait
  // then adds another Pyromaniac, since HasTrait sees none unsuppressed and
  // GainTrait without suppressConflicts does not recalculate.
  s.state.gain_trait(s.trait("Pyromaniac"), 0);
  s.state.add_gene(s.gene("FireTerror"), false);
  REQUIRE(s.pawn.traits.size() == 1u);
  CHECK(s.pawn.traits[0].suppressed);
  CHECK(!s.state.has_trait(s.trait("Pyromaniac")));
  s.state.gain_trait(s.trait("Pyromaniac"), 0);
  REQUIRE(s.pawn.traits.size() == 2u);
  CHECK(!s.pawn.traits[1].suppressed);
}

TEST_CASE("Passion mods apply on add and unwind on removal in reverse") {
  GeneScene s;
  // Remarkable adds one level (None to Minor); Terrible drops all and keeps
  // Minor as passionPreAdd. ClearXenogenes removes Terrible first (back to
  // its passionPreAdd, Minor), then Remarkable (Minor down one level, None).
  s.state.add_gene(s.gene("AptitudeRemarkable_Shooting"), true);
  CHECK(s.passion("Shooting") == Passion::Minor);
  s.state.add_gene(s.gene("AptitudeTerrible_Shooting"), true);
  CHECK(s.passion("Shooting") == Passion::None);
  s.state.set_xenotype(s.pack->get<XenotypeDef>("Baseliner"));
  CHECK(s.passion("Shooting") == Passion::None);
  s.state.add_gene(s.gene("AptitudeRemarkable_Shooting"), true);
  s.state.add_gene(s.gene("AptitudeRemarkable_Shooting"), true);
  CHECK(s.passion("Shooting") == Passion::Major);
}

TEST_CASE("An endogene is not added twice; a repeated xenogene is overridden by the first") {
  GeneScene s;
  s.state.add_gene(s.gene("Robust"), false);
  s.state.add_gene(s.gene("Robust"), false);
  CHECK_EQ(s.pawn.genes.size(), 1u);
  s.state.add_gene(s.gene("Robust"), true);
  s.state.add_gene(s.gene("Robust"), true);
  REQUIRE(s.pawn.genes.size() == 3u);
  CHECK(!s.pawn.genes[0].overridden);
  CHECK(s.pawn.genes[1].overridden);
  CHECK(s.pawn.genes[2].overridden);
}

TEST_CASE("A hybrid keeps the first xenotype's endogenes under the second's xenogenes") {
  GeneScene s;
  // GenerateGenes for a Sanguophage that rolled Neanderthal from
  // doubleXenotypeChances: Neanderthal is inheritable, so its genes are
  // endogenes, and the Sanguophage genes after them are xenogenes, listed
  // first. A xenogene overrides each conflicting endogene: MoveSpeed_Quick
  // over MoveSpeed_Slow, and Robust over Robust; Pain_Reduced conflicts with
  // no Sanguophage gene.
  const XenotypeDef& neanderthal = s.pack->get<XenotypeDef>("Neanderthal");
  const XenotypeDef& sanguophage = s.pack->get<XenotypeDef>("Sanguophage");
  s.state.set_xenotype(neanderthal);
  s.state.set_xenotype(sanguophage);
  CHECK(s.pawn.xenotype == &sanguophage);
  REQUIRE(s.pawn.genes.size() == sanguophage.genes.size() + neanderthal.genes.size());
  for (std::size_t i = 0; i < sanguophage.genes.size(); ++i) {
    CHECK(s.pawn.genes[i].def == sanguophage.genes[i]);
    CHECK(s.pawn.genes[i].xenogene);
    CHECK(!s.pawn.genes[i].overridden);
  }
  for (std::size_t i = sanguophage.genes.size(); i < s.pawn.genes.size(); ++i) {
    const GeneRecord& gene = s.pawn.genes[i];
    CHECK(!gene.xenogene);
    if (gene.def == &s.gene("MoveSpeed_Slow") || gene.def == &s.gene("Robust")) CHECK(gene.overridden);
    if (gene.def == &s.gene("Pain_Reduced")) CHECK(!gene.overridden);
  }
}

}  // namespace
}  // namespace rwsim::scenario_test
