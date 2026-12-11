// Needs, expectations and thoughts in the vanilla pack, with the numbers of
// Needs.xml, Expectations.xml and the ThoughtDefs: the Mood need's flags and
// seeker rates, the C# defaults of a def that sets nothing, the expectation a
// non-player pawn holds, the stages of the pain and death thoughts, a null
// stage, trait requirements, the references the binder resolves (the
// traversed water's thought, a trait's disallowed thoughts, the needs genes
// and hediffs enable or disable).

#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/need_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

namespace {

const DataPack& vanilla() {
  static const std::shared_ptr<const DataPack> pack = [] {
    const std::string path = test::source_path("data/packs/vanilla.json");
    if (!std::filesystem::exists(path)) throw std::runtime_error(path + " is missing: run scripts/check.sh");
    return DataPack::load_file(path);
  }();
  return *pack;
}

}  // namespace

TEST_CASE("need defs: Mood is a humanlike seeker need with the game's base level and rates") {
  const DataPack& pack = vanilla();
  CHECK_EQ(pack.defs<NeedDef>().size(), 24u);
  // DefDatabase<NeedDef> order: Core's Drugs folder (the chemical needs)
  // loads before its NeedDefs folder.
  CHECK_EQ(pack.defs<NeedDef>().at(0).def_name, "Chemical_Alcohol");
  const NeedDef& mood = pack.get<NeedDef>("Mood");
  CHECK_EQ(mood.need_class, "Need_Mood");
  CHECK(mood.min_intelligence == Intelligence::Humanlike);
  CHECK_EQ(mood.base_level, 0.32f);
  CHECK_EQ(mood.seeker_rise_per_hour, 0.12f);
  CHECK_EQ(mood.seeker_fall_per_hour, 0.08f);
  CHECK(mood.freeze_while_sleeping);
  CHECK(!mood.freeze_in_mental_state);
  CHECK(!mood.colonists_only);
  CHECK(!mood.colonist_and_prisoners_only);
  CHECK(mood.developmental_stage_filter ==
        (DevelopmentalStage::Baby | DevelopmentalStage::Child | DevelopmentalStage::Adult));
  // Joy keeps the default filter's place for an adult-only need.
  const NeedDef& joy = pack.get<NeedDef>("Joy");
  CHECK(joy.colonists_only);
  CHECK(joy.never_on_prisoner);
  CHECK(joy.developmental_stage_filter == DevelopmentalStage::Adult);
}

TEST_CASE("need defs: a default NeedDef and ThoughtDef carry the C# field initializers") {
  const NeedDef need;
  CHECK_EQ(need.base_level, 0.5f);
  CHECK_EQ(need.fall_per_day, 0.5f);
  CHECK(need.show_on_need_list);
  CHECK(need.developmental_stage_filter == (DevelopmentalStage::Child | DevelopmentalStage::Adult));
  const ThoughtDef thought;
  CHECK_EQ(thought.stack_limit, 1);
  CHECK_EQ(thought.stacked_effect_multiplier, 0.75f);
  CHECK_EQ(thought.required_traits_degree, std::numeric_limits<int>::min());
  CHECK(!thought.requires_specific_traits_degree());
  CHECK_EQ(thought.stack_limit_for_same_other_pawn, -1);
  CHECK(thought.ignore_subhumans);
  CHECK_EQ(thought.duration_ticks(), 0);
  const ExpectationDef expectation;
  CHECK_EQ(expectation.order, -1);
  CHECK_EQ(expectation.thought_stage, -1);
}

TEST_CASE("need defs: expectations and the thoughts a fight reaches bind their stages and limits") {
  const DataPack& pack = vanilla();
  // ExpectationsUtility.CurrentExpectationFor gives a pawn not of the
  // player's faction ExtremelyLow, whose thought stage is the Expectations
  // thought's +30.
  const ExpectationDef& extremely_low = pack.get<ExpectationDef>("ExtremelyLow");
  CHECK_EQ(extremely_low.order, 0);
  CHECK_EQ(extremely_low.thought_stage, 5);
  CHECK_EQ(extremely_low.max_map_wealth, 15000.0f);
  const ThoughtDef& expectations = pack.get<ThoughtDef>("Expectations");
  CHECK_EQ(expectations.worker_class, "ThoughtWorker_Expectations");
  REQUIRE(expectations.stages.size() == 10u);
  CHECK_EQ(expectations.stages[5]->base_mood_effect, 30.0f);
  CHECK(expectations.developmental_stage_filter ==
        (DevelopmentalStage::Baby | DevelopmentalStage::Child | DevelopmentalStage::Adult));

  const ThoughtDef& pain = pack.get<ThoughtDef>("Pain");
  CHECK_EQ(pain.worker_class, "ThoughtWorker_Pain");
  CHECK(pain.valid_while_despawned);
  REQUIRE(pain.stages.size() == 4u);
  CHECK_EQ(pain.stages[0]->base_mood_effect, -5.0f);
  CHECK_EQ(pain.stages[3]->base_mood_effect, -20.0f);
  REQUIRE(pain.nullifying_traits.size() == 1u);
  CHECK_EQ(pain.nullifying_traits[0]->def_name, "Masochist");
  REQUIRE(pain.nullifying_precepts.size() == 1u);
  CHECK_EQ(pain.nullifying_precepts[0], "Pain_Idealized");

  // A witnessed ally's death: -5 for two days, five at most, each after the
  // first counted at 0.75 of the one before.
  const ThoughtDef& witnessed = pack.get<ThoughtDef>("WitnessedDeathAlly");
  CHECK(witnessed.thought_class.empty());
  CHECK(witnessed.worker_class.empty());
  CHECK_EQ(witnessed.duration_days, 2.0f);
  CHECK_EQ(witnessed.duration_ticks(), 120000);
  CHECK_EQ(witnessed.stack_limit, 5);
  CHECK_EQ(witnessed.stacked_effect_multiplier, 0.75f);
  CHECK_EQ(witnessed.stages.at(0)->base_mood_effect, -5.0f);
  REQUIRE(witnessed.nullifying_hediffs.size() == 1u);
  CHECK_EQ(witnessed.nullifying_hediffs[0]->def_name, "Inhumanized");

  // The natural mood degrees: one def per degree, the trait required at it.
  const ThoughtDef& sanguine = pack.get<ThoughtDef>("MoodOffsetSanguine");
  REQUIRE(sanguine.required_traits.size() == 1u);
  CHECK_EQ(sanguine.required_traits[0]->def_name, "NaturalMood");
  CHECK(sanguine.requires_specific_traits_degree());
  CHECK_EQ(sanguine.required_traits_degree, 2);
  CHECK_EQ(sanguine.stages.at(0)->base_mood_effect, 12.0f);

  // Null stages: the deathrest chamber's dull and mediocre qualities.
  const ThoughtDef& chamber = pack.get<ThoughtDef>("DeathrestChamber");
  REQUIRE(chamber.stages.size() > 3u);
  CHECK(chamber.stages[0].has_value());
  CHECK(!chamber.stages[2].has_value());
  CHECK(!chamber.stages[3].has_value());
}

TEST_CASE("need defs: the references to needs and thoughts resolve") {
  const DataPack& pack = vanilla();
  // Shallow and deep water leave the pawn soaking wet.
  const ThoughtDef* soaking_wet = &pack.get<ThoughtDef>("SoakingWet");
  CHECK(pack.get<TerrainDef>("WaterShallow").traversed_thought == soaking_wet);
  CHECK(pack.get<TerrainDef>("Soil").traversed_thought == nullptr);
  // Void fascination disallows the thoughts of an entity in the room.
  const TraitDef& void_fascination = pack.get<TraitDef>("VoidFascination");
  REQUIRE(void_fascination.degree_datas.size() == 1u);
  const std::vector<const ThoughtDef*>& disallowed = void_fascination.degree_datas[0].disallowed_thoughts;
  REQUIRE(disallowed.size() == 2u);
  CHECK(disallowed[0] == &pack.get<ThoughtDef>("ImprisonedWithEntity"));
  CHECK(disallowed[1] == &pack.get<ThoughtDef>("EntityInRoom"));
  // The never-sleep gene disables the rest need; no def disables Mood.
  const GeneDef& neversleep = pack.get<GeneDef>("Neversleep");
  REQUIRE(neversleep.disables_needs.size() == 1u);
  CHECK(neversleep.disables_needs[0] == &pack.get<NeedDef>("Rest"));
  const NeedDef* mood = &pack.get<NeedDef>("Mood");
  for (const HediffDef& hediff : pack.defs<HediffDef>()) {
    CHECK(hediff.chemical_need != mood);
    for (const HediffStage& stage : hediff.stages) {
      for (const NeedDef* need : stage.disables_needs) CHECK(need != mood);
    }
  }
  CHECK(pack.get<HediffDef>("GoJuiceAddiction").chemical_need == &pack.get<NeedDef>("Chemical_GoJuice"));
}
