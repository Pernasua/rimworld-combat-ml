// Lords (Verse.AI.Group): LordMaker.MakeNewLord, Lord.SetJob's graph and
// panic flight, LordManager.LordManagerTick, the triggers and transition
// actions of the modelled lord jobs, and the losses pawns report.
//
// Lord.SetJob reseeds the game's generator with loadID * 193 around
// LordJob.CreateGraph, so the drawn timers are the game's for the lord id.
// The hand values come from Verse.MurmurHash.GetInt(seed, n) (the n-th draw
// after the reseed) and Rand.Value = (GetInt + 2^31) / (2^32 - 1):
//   seed 0:   GetInt(0, 0) = 467335754, GetInt(0, 1) -> Value 0.8244186.
//   seed 193: GetInt(193, 0) = -2109069034, GetInt(193, 1) -> Value 0.6146071.

#include <array>
#include <memory>
#include <string>

#include "ai_fixture.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

// A drafted-colonist style tree whose last resort is a long wait, so every
// pawn holds a job a transition can end.
constexpr std::string_view kWaitTree = R"({"@Class": "ThinkNode_Priority", "subNodes": [
  {"@Class": "JobGiver_Idle", "ticks": "5000"}]})";

std::unique_ptr<LordJob_AssaultColony> assault(const Faction& faction) {
  // RaidStrategyWorker_ImmediateAttack with the kidnap and steal branches off.
  return std::make_unique<LordJob_AssaultColony>(&faction, false, true, false, false, false);
}

Lord& only_lord(Scene& scene) {
  REQUIRE(scene.ctx.lords.size() == 1U);
  return *scene.ctx.lords.front();
}

// The lord's ticks alone (LordManager.LordManagerTick), as Map.MapPostTick
// runs them, with the game tick advanced first.
void lord_ticks(Scene& scene, int count) {
  for (int i = 0; i < count; ++i) {
    scene.world.set_tick(scene.world.tick() + 1);
    lord_tick(scene.world, scene.ctx);
  }
}

std::string toil_name(const Lord& lord) { return std::string(lord.cur_lord_toil()->class_name()); }

Building& colony_wall(Scene& scene, Cell cell) {
  Thing& wall = make_thing(scene.world, &scene.def("Wall"), &scene.def("Steel"));
  wall.faction = scene.colony->id;
  spawn(scene.world, wall, cell);
  return *as_building(wall);
}

}  // namespace

TEST_CASE("an assault lord takes its pawns, gives the AssaultColony duty and builds the game's graph") {
  Scene scene;
  Pawn& first = scene.spawn_human(scene.pirates, Cell(3, 4));
  Pawn& second = scene.spawn_human(scene.pirates, Cell(4, 4));
  const std::array<Pawn*, 2> members{&first, &second};
  const LordId id = make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), members);

  Lord& lord = only_lord(scene);
  CHECK_EQ(id, 0);
  CHECK_EQ(lord.owned_pawns.size(), 2U);
  CHECK_EQ(lord.owned_pawns[0], &first);
  CHECK_EQ(lord.num_pawns_ever_gained, 2);
  CHECK_EQ(first.ai.lord, id);
  CHECK_EQ(first.ai.mind.duty->def, &scene.pack->get<DutyDef>("AssaultColony"));
  CHECK_EQ(second.ai.mind.duty->def, &scene.pack->get<DutyDef>("AssaultColony"));
  CHECK_EQ(toil_name(lord), std::string("LordToil_AssaultColony"));

  // Toils: assault, exit, then the panic flight Lord.SetJob adds for the
  // pirates (autoFlee). Transitions: the two panic transitions inserted at
  // the front in toil order (so the exit toil's first), then the give-up
  // timer, the colony damage trigger and the non-hostility trigger.
  const StateGraph& graph = lord.graph();
  REQUIRE(graph.lord_toils.size() == 3U);
  CHECK_EQ(std::string(graph.lord_toils[1]->class_name()), std::string("LordToil_ExitMap"));
  CHECK_EQ(std::string(graph.lord_toils[2]->class_name()), std::string("LordToil_PanicFlee"));
  CHECK(graph.lord_toils[1]->use_avoid_grid);
  CHECK(graph.lord_toils[2]->use_avoid_grid);
  CHECK(!graph.lord_toils[0]->use_avoid_grid);
  REQUIRE(graph.transitions.size() == 5U);
  CHECK_EQ(graph.transitions[0]->sources.front(), graph.lord_toils[1].get());
  CHECK_EQ(graph.transitions[1]->sources.front(), graph.lord_toils[0].get());
  // Seed 0 * 193 = 0: AssaultTimeBeforeGiveUp.RandomInRange is
  // 26000 + Abs(467335754 % 12001) = 26000 + 4813, and the colony damage
  // fraction 0.25 + 0.8244186 * 0.1.
  const auto& give_up = dynamic_cast<const Trigger_TicksPassed&>(*graph.transitions[2]->triggers.front());
  CHECK_EQ(give_up.duration(), 30813);
  const auto& damage = dynamic_cast<const Trigger_FractionColonyDamageTaken&>(*graph.transitions[3]->triggers.front());
  CHECK_NEAR(damage.desired_colony_damage_fraction(), 0.33244187f, 1e-6f);
  // The panic fraction is RandomInRangeSeeded(loadID) over the pirates'
  // attackersDownPercentageRangeForAutoFlee (0.4 to 0.7): 0.4 + 0.6088101 * 0.3.
  const auto& panic = dynamic_cast<const Trigger_FractionPawnsLost&>(*graph.transitions[0]->triggers.front());
  CHECK_NEAR(panic.fraction(), 0.58264303f, 1e-6f);
}

TEST_CASE("a second lord draws its give-up time from its own id") {
  Scene scene;
  Pawn& first = scene.spawn_human(scene.pirates, Cell(3, 4));
  Pawn& second = scene.spawn_human(scene.pirates, Cell(9, 4));
  const std::array<Pawn*, 1> group_a{&first};
  const std::array<Pawn*, 1> group_b{&second};
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), group_a);
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), group_b);
  // Lord 1 reseeds with 193: 26000 + Abs(-2109069034 % 12001) = 27293.
  const StateGraph& graph = scene.ctx.lords[1]->graph();
  CHECK_EQ(dynamic_cast<const Trigger_TicksPassed&>(*graph.transitions[2]->triggers.front()).duration(), 27293);
}

TEST_CASE("the give-up timer sends the raid home on the tick after its duration") {
  Scene scene(IntVec2{30, 20}, 7, kWaitTree);
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(10, 10));
  const std::array<Pawn*, 1> members{&raider};
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), members);
  Lord& lord = only_lord(scene);
  // The fixture's tick runs the pawns and then the lord's first LordTick.
  scene.tick();
  const int job_before = raider.ai.cur_job->load_id;
  // Trigger_TicksPassed counts each LordTick's tick signal from the toil's
  // start and fires once it counts more than 30813: the 30814th lord tick.
  lord_ticks(scene, 30812);
  CHECK_EQ(toil_name(lord), std::string("LordToil_AssaultColony"));
  lord_ticks(scene, 1);
  CHECK_EQ(toil_name(lord), std::string("LordToil_ExitMap"));
  CHECK_EQ(lord.last_transition.trigger, std::string("Trigger_TicksPassed"));
  CHECK_EQ(lord.last_transition.source_toil, std::string("LordToil_AssaultColony"));
  CHECK_EQ(lord.last_transition.target_toil, std::string("LordToil_ExitMap"));
  CHECK_EQ(lord.last_transition.tick, scene.world.tick());
  CHECK_EQ(raider.ai.mind.duty->def, &scene.pack->get<DutyDef>("ExitMapBest"));
  CHECK(raider.ai.mind.duty->locomotion == LocomotionUrgency::Jog);
  // LordToil_ExitMap ends the current job (interruptCurrentJob).
  CHECK(raider.ai.cur_job->load_id != job_before);
}

TEST_CASE("colony damage past the drawn fraction or 900 sends the raid home") {
  Scene scene(IntVec2{30, 20}, 7, kWaitTree);
  Building& wall = colony_wall(scene, Cell(20, 10));
  scene.spawn_human(scene.colony, Cell(22, 5));
  scene.spawn_human(scene.colony, Cell(22, 7));
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(5, 10));
  const std::array<Pawn*, 1> members{&raider};
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), members);
  Lord& lord = only_lord(scene);
  // Lord.Init on the first LordTick: WealthWatcher.HealthTotal is the steel
  // wall's hit points plus RoundToInt(1 * 100) for each healthy colonist.
  lord_ticks(scene, 1);
  CHECK_EQ(lord.initial_colony_health_total, wall.hit_points + 200);
  // max(total * 0.3324, 900) = 900 for this small colony; the trigger needs
  // DamageTakenEver above the start (0, when the toil began) plus 900.
  const auto& trigger =
      dynamic_cast<const Trigger_FractionColonyDamageTaken&>(*lord.graph().transitions[3]->triggers.front());
  CHECK_EQ(trigger.damage_needed(lord), 900.0f);
  scene.world.notify_damage_taken(wall, 900.0f);
  lord_ticks(scene, 1);
  CHECK_EQ(toil_name(lord), std::string("LordToil_AssaultColony"));
  scene.world.notify_damage_taken(wall, 0.5f);
  lord_ticks(scene, 1);
  CHECK_EQ(toil_name(lord), std::string("LordToil_ExitMap"));
  CHECK_EQ(lord.last_transition.trigger, std::string("Trigger_FractionColonyDamageTaken"));
}

TEST_CASE("losing the drawn fraction of the raid makes the rest panic and flee") {
  Scene scene(IntVec2{30, 20}, 7, kWaitTree);
  std::array<Pawn*, 4> raiders{};
  for (int i = 0; i < 4; ++i) raiders[static_cast<std::size_t>(i)] = &scene.spawn_human(scene.pirates, Cell(5, 4 + 3 * i));
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), raiders);
  Lord& lord = only_lord(scene);
  scene.tick();
  // The fraction is 0.5826430 of the 4 pawns ever gained: 2.33, so the third
  // violent loss panics the lord.
  lord_notify_pawn_lost(scene.world, scene.ctx, *raiders[0], PawnLostCondition::Incapped);
  lord_notify_pawn_lost(scene.world, scene.ctx, *raiders[1], PawnLostCondition::Killed);
  CHECK_EQ(toil_name(lord), std::string("LordToil_AssaultColony"));
  CHECK_EQ(lord.num_pawns_lost_violently, 2);
  // Leaving the map is no violent loss.
  lord_notify_pawn_lost(scene.world, scene.ctx, *raiders[2], PawnLostCondition::ExitedMap);
  CHECK_EQ(toil_name(lord), std::string("LordToil_AssaultColony"));
  CHECK_EQ(raiders[2]->ai.lord, kNoLord);
  CHECK(!raiders[2]->ai.mind.duty.has_value());
  lord_notify_pawn_lost(scene.world, scene.ctx, *raiders[3], PawnLostCondition::Incapped);
  // The last pawn is gone: the lord no longer exists (Lord.Destroy).
  CHECK(scene.ctx.lords.empty());
  CHECK_EQ(scene.ctx.removed_lords.size(), 1U);
}

TEST_CASE("the panic flight puts the survivors in PanicFlee with the ExitMapRandom duty") {
  Scene scene(IntVec2{30, 20}, 7, kWaitTree);
  std::array<Pawn*, 5> raiders{};
  for (int i = 0; i < 5; ++i) raiders[static_cast<std::size_t>(i)] = &scene.spawn_human(scene.pirates, Cell(5, 2 + 3 * i));
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), raiders);
  Lord& lord = only_lord(scene);
  scene.tick();
  // 5 * 0.5826430 = 2.91: the third violent loss.
  lord_notify_pawn_lost(scene.world, scene.ctx, *raiders[0], PawnLostCondition::Killed);
  lord_notify_pawn_lost(scene.world, scene.ctx, *raiders[1], PawnLostCondition::Killed);
  CHECK_EQ(toil_name(lord), std::string("LordToil_AssaultColony"));
  lord_notify_pawn_lost(scene.world, scene.ctx, *raiders[2], PawnLostCondition::Incapped);
  CHECK_EQ(toil_name(lord), std::string("LordToil_PanicFlee"));
  CHECK_EQ(lord.last_transition.trigger, std::string("Trigger_FractionPawnsLost"));
  for (int i = 3; i < 5; ++i) {
    const Pawn& survivor = *raiders[static_cast<std::size_t>(i)];
    CHECK_EQ(survivor.mental_state_def(), &scene.pack->get<MentalStateDef>("PanicFlee"));
    CHECK_EQ(survivor.ai.mind.duty->def, &scene.pack->get<DutyDef>("ExitMapRandom"));
  }
}

TEST_CASE("a staged raid defends its staging cell, then assaults after the drawn delay") {
  Scene scene(IntVec2{30, 20}, 7, kWaitTree);
  Pawn& first = scene.spawn_human(scene.pirates, Cell(3, 4));
  Pawn& second = scene.spawn_human(scene.pirates, Cell(4, 4));
  const std::array<Pawn*, 2> members{&first, &second};
  const Cell staging(8, 9);
  auto job = std::make_unique<LordJob_StageThenAttack>(*scene.pirates, staging, 12345, true, false, false);
  // Rand.RangeSeeded(5000, 15000, 12345): 5000 + Abs(GetInt(12345, 0) % 10000)
  // = 5000 + Abs(352537949 % 10000) = 12949.
  CHECK_EQ(job->tick_limit(), 12949);
  make_lord(scene.world, scene.ctx, *scene.pirates, std::move(job), members);
  Lord& lord = only_lord(scene);
  CHECK_EQ(toil_name(lord), std::string("LordToil_Stage"));
  CHECK_EQ(lord.graph().lord_toils.size(), 4U);
  CHECK_EQ(first.ai.mind.duty->def, &scene.pack->get<DutyDef>("Defend"));
  CHECK_EQ(first.ai.mind.duty->focus.cell, staging);
  CHECK_EQ(first.ai.mind.duty->radius, 28.0f);
  // The fixture's tick runs the pawns and the first LordTick; the 12950th
  // fires the stage's Trigger_TicksPassed.
  scene.tick();
  lord_ticks(scene, 12948);
  CHECK_EQ(toil_name(lord), std::string("LordToil_Stage"));
  lord_ticks(scene, 1);
  CHECK_EQ(toil_name(lord), std::string("LordToil_AssaultColony"));
  CHECK_EQ(lord.last_transition.trigger, std::string("Trigger_TicksPassed"));
  CHECK_EQ(first.ai.mind.duty->def, &scene.pack->get<DutyDef>("AssaultColony"));
  // The give-up timer started when the assault toil became active. The
  // transitions are the three panic ones (one per toil before the panic toil
  // joined), then the attached assault graph's give-up timer.
  const auto& give_up = dynamic_cast<const Trigger_TicksPassed&>(*lord.graph().transitions[3]->triggers.front());
  CHECK_EQ(give_up.ticks_passed(), 0);
}

TEST_CASE("a staged raid that loses 30 percent of its pawns assaults at once") {
  Scene scene(IntVec2{30, 20}, 7, kWaitTree);
  std::array<Pawn*, 4> raiders{};
  for (int i = 0; i < 4; ++i) raiders[static_cast<std::size_t>(i)] = &scene.spawn_human(scene.pirates, Cell(5, 4 + 3 * i));
  make_lord(scene.world, scene.ctx, *scene.pirates,
            std::make_unique<LordJob_StageThenAttack>(*scene.pirates, Cell(8, 9), 12345, true, false, false), raiders);
  Lord& lord = only_lord(scene);
  // 4 * 0.3 = 1.2: the second violent loss (the panic fraction, 2.33, is
  // not reached).
  lord_notify_pawn_lost(scene.world, scene.ctx, *raiders[0], PawnLostCondition::Killed);
  CHECK_EQ(toil_name(lord), std::string("LordToil_Stage"));
  lord_notify_pawn_lost(scene.world, scene.ctx, *raiders[1], PawnLostCondition::Incapped);
  CHECK_EQ(toil_name(lord), std::string("LordToil_AssaultColony"));
  CHECK_EQ(lord.last_transition.trigger, std::string("Trigger_FractionPawnsLost"));
}

TEST_CASE("a defend lord gives Defend at its point with the toil's radius") {
  Scene scene;
  Pawn& guard = scene.spawn_human(scene.pirates, Cell(3, 4));
  const std::array<Pawn*, 1> members{&guard};
  make_lord(scene.world, scene.ctx, *scene.pirates, std::make_unique<LordJob_DefendPoint>(Cell(6, 6), 5.0f), members);
  // The Pirate kind's defendPointRadius is -1, so the toil's 28 applies.
  CHECK_EQ(guard.ai.mind.duty->def, &scene.pack->get<DutyDef>("Defend"));
  CHECK_EQ(guard.ai.mind.duty->focus.cell, Cell(6, 6));
  CHECK_EQ(guard.ai.mind.duty->focus_second.cell, Cell(6, 6));
  CHECK_EQ(guard.ai.mind.duty->radius, 28.0f);
  CHECK_EQ(*guard.ai.mind.duty->wander_radius, 5.0f);
}

TEST_CASE("panic flight is added only for a fleeing faction and a lord job that allows it") {
  Scene scene;
  Pawn& guard = scene.spawn_human(scene.pirates, Cell(3, 4));
  Pawn& other = scene.spawn_human(scene.pirates, Cell(6, 4));
  const std::array<Pawn*, 1> first{&guard};
  const std::array<Pawn*, 1> second{&other};
  make_lord(scene.world, scene.ctx, *scene.pirates,
            std::make_unique<LordJob_DefendPoint>(Cell(6, 6), std::nullopt, std::nullopt, false, false), first);
  CHECK_EQ(scene.ctx.lords[0]->graph().lord_toils.size(), 1U);
  scene.pirates->never_flee = true;
  make_lord(scene.world, scene.ctx, *scene.pirates, std::make_unique<LordJob_DefendPoint>(Cell(6, 6)), second);
  CHECK_EQ(scene.ctx.lords[1]->graph().lord_toils.size(), 1U);
}

TEST_CASE("an exit lord that defends itself turns to fighting on harm and ends every job") {
  Scene scene(IntVec2{30, 20}, 7, kWaitTree);
  Pawn& first = scene.spawn_human(scene.pirates, Cell(3, 4));
  Pawn& second = scene.spawn_human(scene.pirates, Cell(6, 4));
  const std::array<Pawn*, 2> members{&first, &second};
  make_lord(scene.world, scene.ctx, *scene.pirates,
            std::make_unique<LordJob_ExitMapBest>(LocomotionUrgency::Jog, false, true), members);
  Lord& lord = only_lord(scene);
  scene.tick();
  const int second_job = second.ai.cur_job->load_id;
  CHECK_EQ(first.ai.mind.duty->def, &scene.pack->get<DutyDef>("ExitMapBest"));
  DamageInfo harm;
  harm.def = &scene.pack->get<DamageDef>("Bullet");
  harm.amount = 5.0f;
  harm.intended_target = &first;
  // Trigger_PawnHarmed: external violence, then Rand.Value < 1 on the lord's
  // stream; TransitionAction_EndAllJobs ends both pawns' jobs.
  lord_notify_pawn_damaged(scene.world, scene.ctx, first, harm);
  CHECK_EQ(toil_name(lord), std::string("LordToil_ExitMapFighting"));
  CHECK_EQ(lord.last_transition.trigger, std::string("Trigger_PawnHarmed"));
  CHECK_EQ(first.ai.mind.duty->def, &scene.pack->get<DutyDef>("ExitMapBestAndDefendSelf"));
  CHECK(second.ai.cur_job->load_id != second_job);
  CHECK_EQ(lord.last_pawn_harm_tick, scene.world.tick());
}

TEST_CASE("make_lord refuses deferred raid branches and bad members before changing anything") {
  Scene scene;
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(3, 4));
  const std::array<Pawn*, 1> members{&raider};
  // The game's defaults kidnap and steal: deferred for a humanlike raid.
  CHECK_THROWS_AS(make_lord(scene.world, scene.ctx, *scene.pirates,
                            std::make_unique<LordJob_AssaultColony>(scene.pirates), members),
                  std::invalid_argument);
  CHECK_THROWS_AS(make_lord(scene.world, scene.ctx, *scene.pirates,
                            std::make_unique<LordJob_AssaultColony>(scene.pirates, false, true, true, false, false),
                            members),
                  std::invalid_argument);
  CHECK(scene.ctx.lords.empty());
  CHECK_EQ(raider.ai.lord, kNoLord);
  const std::array<Pawn*, 2> twice{&raider, &raider};
  CHECK_THROWS_AS(make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), twice),
                  std::invalid_argument);
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), members);
  CHECK_THROWS_AS(make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), members),
                  std::invalid_argument);
}

TEST_CASE("violent harm stamps the individual danger time while non-violent damage does not") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.pirates, Cell(3, 4));
  DamageDef bullet;
  bullet.external_violence = true;
  DamageInfo violent;
  violent.def = &bullet;
  scene.world.set_tick(123);
  ai_on_mind_damage_taken(scene.world, scene.ctx, pawn, violent);
  CHECK_EQ(pawn.ai.mind.last_harm_tick, 123);
  DamageDef heat;
  DamageInfo non_violent;
  non_violent.def = &heat;
  scene.world.set_tick(456);
  ai_on_mind_damage_taken(scene.world, scene.ctx, pawn, non_violent);
  CHECK_EQ(pawn.ai.mind.last_harm_tick, 123);
}
