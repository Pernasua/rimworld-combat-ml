// The computed pawn properties in world/pawn.hpp against numbers derived by
// hand from Pawn_AgeTracker, Pawn, Pawn_EquipmentTracker, Gene and
// DamageWatcher, on defs built in the test and on the vanilla pack.

#include <memory>

#include "rwsim/core/ticks.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"
#include "world_fixture.hpp"

using namespace rwsim;

namespace {

// Human.lifeStageAges: baby 0, child 3, pre-teenager 9, teenager 13, adult 18
// with the LifeStageDef factors of Core and Biotech.
struct HumanlikeRace {
  LifeStageDef baby, child, pre_teen, teen, adult;
  ThingDef def;

  HumanlikeRace() {
    baby.body_size_factor = 0.2f;
    baby.health_scale_factor = 0.2f;
    child.body_size_factor = 0.35f;
    child.health_scale_factor = 0.5f;
    pre_teen.body_size_factor = 0.58f;
    pre_teen.health_scale_factor = 0.7f;
    teen.body_size_factor = 0.8f;
    teen.health_scale_factor = 0.90f;
    def.def_name = "TestHuman";
    def.race.emplace();
    def.race->intelligence = Intelligence::Humanlike;
    def.race->life_stage_ages = {{&baby, 0.0f}, {&child, 3.0f}, {&pre_teen, 9.0f}, {&teen, 13.0f}, {&adult, 18.0f}};
  }
};

std::int64_t years(double value) { return static_cast<std::int64_t>(value * ticks::kPerYear); }

}  // namespace

TEST_CASE("a humanlike's life stage follows whole biological years") {
  HumanlikeRace human;
  World world(nullptr, 1);
  Pawn& pawn = world.make<Pawn>();
  pawn.def = &human.def;

  // 17 years and 364 days: AgeBiologicalYears truncates to 17, still a teenager.
  pawn.age_biological_ticks = years(18.0) - 1;
  CHECK_EQ(cur_life_stage(pawn), &human.teen);
  CHECK_NEAR(body_size(pawn), 0.8f, 0.0f);
  CHECK_NEAR(health_scale(pawn), 0.9f, 0.0f);

  pawn.age_biological_ticks = years(18.0);
  CHECK_EQ(cur_life_stage(pawn), &human.adult);
  CHECK_NEAR(body_size(pawn), 1.0f, 0.0f);
  CHECK_NEAR(health_scale(pawn), 1.0f, 0.0f);

  // 2.999 years truncates to 2: the first stage, not the child stage at 3.
  pawn.age_biological_ticks = years(3.0) - 1;
  CHECK_EQ(cur_life_stage(pawn), &human.baby);
  CHECK_NEAR(body_size(pawn), 0.2f, 0.0f);

  pawn.age_biological_ticks = years(9.0);
  CHECK_EQ(cur_life_stage(pawn), &human.pre_teen);
  CHECK_NEAR(body_size(pawn), 0.58f, 0.0f);
  CHECK_NEAR(health_scale(pawn), 0.7f, 0.0f);

  // A freshly made pawn has age -1 ticks: -1 / 3600000 truncates to 0 years.
  Pawn& fresh = world.make<Pawn>();
  fresh.def = &human.def;
  CHECK_EQ(age_biological_years(fresh), 0);
  CHECK_EQ(cur_life_stage(fresh), &human.baby);
}

TEST_CASE("another race maps its growth onto the last stage's minimum age") {
  // An animal-like race with stages at 0, 0.2 and 0.5 years: the initial
  // growth is clamp01(age years / 0.5) and the stage age is lerp(0, 0.5, growth).
  LifeStageDef young, juvenile, adult;
  young.body_size_factor = 0.3f;
  juvenile.body_size_factor = 0.6f;
  ThingDef def;
  def.race.emplace();
  def.race->intelligence = Intelligence::Animal;
  def.race->base_body_size = 2.0f;
  def.race->base_health_scale = 1.5f;
  def.race->life_stage_ages = {{&young, 0.0f}, {&juvenile, 0.2f}, {&adult, 0.5f}};
  World world(nullptr, 1);
  Pawn& pawn = world.make<Pawn>();
  pawn.def = &def;

  // 0.1 years: growth 0.2, stage age 0.1 < 0.2: the first stage.
  pawn.age_biological_ticks = years(0.1);
  CHECK_EQ(cur_life_stage(pawn), &young);
  CHECK_NEAR(body_size(pawn), 0.6f, 1e-6f);
  CHECK_NEAR(health_scale(pawn), 1.5f, 0.0f);

  // 0.25 years: growth 0.5, stage age 0.25 >= 0.2: the juvenile stage.
  pawn.age_biological_ticks = years(0.25);
  CHECK_EQ(cur_life_stage(pawn), &juvenile);
  CHECK_NEAR(body_size(pawn), 1.2f, 1e-6f);

  // 3 years: growth clamps to 1, stage age 0.5: the adult stage.
  pawn.age_biological_ticks = years(3.0);
  CHECK_EQ(cur_life_stage(pawn), &adult);
  CHECK_NEAR(body_size(pawn), 2.0f, 0.0f);

  // A growth the tracker already set wins over the age.
  pawn.age_biological_ticks = years(0.1);
  pawn.growth = 1.0f;
  CHECK_EQ(cur_life_stage(pawn), &adult);

  // The epsilon: a stage age 1E-07 below a minAge still reaches that stage.
  pawn.growth = 0.4f - 2e-7f;
  CHECK_EQ(cur_life_stage(pawn), &juvenile);
}

TEST_CASE("a single life stage at age 0 is the only stage whatever the age") {
  LifeStageDef formed;
  ThingDef def;
  def.race.emplace();
  def.race->intelligence = Intelligence::ToolUser;
  def.race->base_body_size = 3.0f;
  def.race->base_health_scale = 4.32f;
  def.race->life_stage_ages = {{&formed, 0.0f}};
  World world(nullptr, 1);
  Pawn& pawn = world.make<Pawn>();
  pawn.def = &def;
  // growth = clamp01(age / 0) is 1 for a positive age and NaN at age 0, and
  // lerp(0, 0, growth) is 0 or NaN; both resolve to the first stage.
  pawn.age_biological_ticks = 0;
  CHECK_EQ(cur_life_stage(pawn), &formed);
  pawn.age_biological_ticks = years(40.0);
  CHECK_EQ(cur_life_stage(pawn), &formed);
  CHECK_NEAR(body_size(pawn), 3.0f, 0.0f);
  CHECK_NEAR(health_scale(pawn), 4.32f, 0.0f);
}

TEST_CASE("the vanilla pack gives humans and centipedes their game body sizes") {
  auto pack = world_test::vanilla_pack();
  World world(pack, 1);
  Pawn& human = world.make<Pawn>();
  human.def = &pack->get<ThingDef>("Human");
  human.age_biological_ticks = years(30.0);
  CHECK_EQ(cur_life_stage(human), &pack->get<LifeStageDef>("HumanlikeAdult"));
  CHECK_NEAR(body_size(human), 1.0f, 0.0f);
  CHECK_NEAR(health_scale(human), 1.0f, 0.0f);
  human.age_biological_ticks = years(13.0);
  CHECK_EQ(cur_life_stage(human), &pack->get<LifeStageDef>("HumanlikeTeenager"));
  CHECK_NEAR(body_size(human), 0.8f, 0.0f);
  CHECK_NEAR(health_scale(human), 0.9f, 0.0f);
  human.age_biological_ticks = years(9.0) - 1;
  CHECK_EQ(cur_life_stage(human), &pack->get<LifeStageDef>("HumanlikeChild"));
  CHECK_NEAR(body_size(human), 0.35f, 0.0f);
  CHECK_NEAR(health_scale(human), 0.5f, 0.0f);

  // MechCentipede: baseBodySize 3.0, baseHealthScale 4.32, one MechanoidFullyFormed stage.
  Pawn& centipede = world.make<Pawn>();
  centipede.def = &pack->get<ThingDef>("Mech_CentipedeBlaster");
  centipede.age_biological_ticks = 0;
  CHECK_EQ(cur_life_stage(centipede), &pack->get<LifeStageDef>("MechanoidFullyFormed"));
  CHECK_NEAR(body_size(centipede), 3.0f, 0.0f);
  CHECK_NEAR(health_scale(centipede), 4.32f, 0.0f);
}

TEST_CASE("primary is the first equipment whose def is primary equipment") {
  ThingDef shield_belt;
  shield_belt.equipment_type = EquipmentType::None;
  ThingDef rifle;
  rifle.equipment_type = EquipmentType::Primary;
  ThingDef pistol;
  pistol.equipment_type = EquipmentType::Primary;
  World world(nullptr, 1);
  Pawn& pawn = world.make<Pawn>();
  CHECK(primary(pawn) == nullptr);
  Thing& belt = world.make<Thing>();
  belt.def = &shield_belt;
  pawn.equipment.push_back(&belt);
  CHECK(primary(pawn) == nullptr);
  Thing& gun = world.make<Thing>();
  gun.def = &rifle;
  pawn.equipment.push_back(&gun);
  Thing& sidearm = world.make<Thing>();
  sidearm.def = &pistol;
  pawn.equipment.push_back(&sidearm);
  CHECK_EQ(primary(pawn), &gun);
}

TEST_CASE("the player faction is the one whose def is isPlayer and colonists are its humanlikes") {
  FactionDef colony_def;
  colony_def.is_player = true;
  FactionDef raider_def;
  HumanlikeRace human;
  ThingDef mech;
  mech.race.emplace();
  mech.race->intelligence = Intelligence::ToolUser;

  World world(nullptr, 1);
  CHECK(world.player_faction() == nullptr);
  Faction& raiders = world.make_faction(&raider_def, "Raiders");
  CHECK(world.player_faction() == nullptr);
  Faction& colony = world.make_faction(&colony_def, "Colony");
  CHECK_EQ(world.player_faction(), &colony);
  const World& const_world = world;
  CHECK_EQ(const_world.player_faction(), &colony);

  Pawn& colonist = world.make<Pawn>();
  colonist.def = &human.def;
  colonist.faction = colony.id;
  CHECK(is_colonist(world, colonist));
  colonist.faction = raiders.id;
  CHECK(!is_colonist(world, colonist));
  colonist.faction = kNoFaction;
  CHECK(!is_colonist(world, colonist));

  Pawn& colony_mech = world.make<Pawn>();
  colony_mech.def = &mech;
  colony_mech.faction = colony.id;
  CHECK(!is_colonist(world, colony_mech));
}

TEST_CASE("is_colonist is false without a player faction") {
  FactionDef raider_def;
  HumanlikeRace human;
  World world(nullptr, 1);
  Faction& raiders = world.make_faction(&raider_def, "Raiders");
  Pawn& pawn = world.make<Pawn>();
  pawn.def = &human.def;
  pawn.faction = raiders.id;
  CHECK(!is_colonist(world, pawn));
}

TEST_CASE("disabled work tags combine backstories, unsuppressed traits, active genes, kind and hediff stages") {
  HumanlikeRace human;
  World world(nullptr, 1);
  Pawn& pawn = world.make<Pawn>();
  pawn.def = &human.def;
  pawn.age_biological_ticks = years(30.0);
  CHECK(combined_disabled_work_tags(pawn) == WorkTags::None);
  CHECK(!work_tag_is_disabled(pawn, WorkTags::Violent));

  BackstoryDef childhood;
  childhood.work_disables = WorkTags::Violent;
  pawn.childhood = &childhood;
  CHECK(work_tag_is_disabled(pawn, WorkTags::Violent));
  CHECK(!work_tag_is_disabled(pawn, WorkTags::Social));
  BackstoryDef adulthood;
  adulthood.work_disables = WorkTags::Social;
  pawn.adulthood = &adulthood;
  CHECK(work_tag_is_disabled(pawn, WorkTags::Social));
  pawn.childhood = nullptr;
  pawn.adulthood = nullptr;

  TraitDef pyromaniac;
  pyromaniac.disabled_work_tags = WorkTags::Firefighting;
  pawn.traits.push_back({&pyromaniac, 0, false});
  CHECK(work_tag_is_disabled(pawn, WorkTags::Firefighting));
  pawn.traits.back().suppressed = true;
  CHECK(!work_tag_is_disabled(pawn, WorkTags::Firefighting));
  pawn.traits.clear();

  // Gene.Active: not overridden, and the pawn's whole years reach minAgeActive.
  GeneDef violence_disabled;
  violence_disabled.disabled_work_tags = WorkTags::Violent;
  violence_disabled.min_age_active = 13.0f;
  pawn.genes.push_back({&violence_disabled, true, false});
  CHECK(work_tag_is_disabled(pawn, WorkTags::Violent));
  pawn.genes.back().overridden = true;
  CHECK(!work_tag_is_disabled(pawn, WorkTags::Violent));
  pawn.genes.back().overridden = false;
  pawn.age_biological_ticks = years(13.0) - 1;
  CHECK(!gene_active(pawn, pawn.genes.back()));
  CHECK(!work_tag_is_disabled(pawn, WorkTags::Violent));
  pawn.age_biological_ticks = years(13.0);
  CHECK(gene_active(pawn, pawn.genes.back()));
  CHECK(work_tag_is_disabled(pawn, WorkTags::Violent));
  pawn.genes.clear();

  PawnKindDef revenant;
  revenant.disabled_work_tags = WorkTags::Violent | WorkTags::Social;
  pawn.kind_def = &revenant;
  CHECK(combined_disabled_work_tags(pawn) == (WorkTags::Violent | WorkTags::Social));
  pawn.kind_def = nullptr;

  // HediffDef.StageAtSeverity picks the last stage whose minSeverity the
  // severity reaches; a def without stages has no current stage.
  HediffDef crumbled_mind;
  crumbled_mind.stages.resize(2);
  crumbled_mind.stages[0].min_severity = 0.0f;
  crumbled_mind.stages[1].min_severity = 0.5f;
  crumbled_mind.stages[1].disabled_work_tags = WorkTags::Violent;
  HediffRecord hediff;
  hediff.def = &crumbled_mind;
  hediff.severity = 0.3f;
  pawn.health.hediffs.push_back(hediff);
  CHECK(!work_tag_is_disabled(pawn, WorkTags::Violent));
  pawn.health.hediffs.back().severity = 0.5f;
  CHECK(work_tag_is_disabled(pawn, WorkTags::Violent));
  HediffDef stageless;
  pawn.health.hediffs.back().def = &stageless;
  CHECK(!work_tag_is_disabled(pawn, WorkTags::Violent));
}

TEST_CASE("the damage watcher counts damage to the player faction only") {
  FactionDef colony_def;
  colony_def.is_player = true;
  FactionDef raider_def;
  World world(nullptr, 1);
  CHECK_EQ(world.damage_taken_ever(), 0.0f);
  Thing& stray = world.make<Thing>();
  world.notify_damage_taken(stray, 4.0f);
  CHECK_EQ(world.damage_taken_ever(), 0.0f);

  Faction& raiders = world.make_faction(&raider_def, "Raiders");
  Faction& colony = world.make_faction(&colony_def, "Colony");
  Thing& wall = world.make<Thing>();
  wall.faction = colony.id;
  Thing& raider = world.make<Thing>();
  raider.faction = raiders.id;
  world.notify_damage_taken(wall, 10.5f);
  world.notify_damage_taken(raider, 5.0f);
  world.notify_damage_taken(stray, 5.0f);
  world.notify_damage_taken(wall, 0.25f);
  CHECK_EQ(world.damage_taken_ever(), 10.75f);
}

TEST_CASE("the new pawn, mind and world fields keep their C# defaults") {
  World world(nullptr, 1);
  CHECK(world.difficulty == nullptr);
  CHECK_EQ(world.population_intent, 0.0f);
  Pawn& pawn = world.make<Pawn>();
  CHECK_EQ(pawn.growth, -1.0f);
  CHECK(pawn.childhood == nullptr);
  CHECK(pawn.adulthood == nullptr);
  CHECK_EQ(pawn.ai.mind.last_combatant_tick, -99999);
  const TraitRecord trait;
  CHECK(!trait.suppressed);
}
