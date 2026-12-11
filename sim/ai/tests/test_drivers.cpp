// The job drivers: Wait_Combat's auto attack and fire beating, Ignite,
// AttackStatic, AttackMelee, Goto, Flee, FleeAndCower and Ingest of a carried
// drug.

#include <algorithm>

#include "ai_fixture.hpp"
#include "rwsim/ai/job_drivers.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/world/terrain_grid.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

StartJobParams interrupt_forced() {
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  return params;
}

bool has_hediff(const Pawn& pawn, std::string_view def_name) {
  return std::ranges::any_of(pawn.health.hediffs,
                             [def_name](const HediffRecord& hediff) { return hediff.def->def_name == def_name; });
}

}  // namespace

TEST_CASE("a drafted pawn in Wait_Combat melees an adjacent hostile") {
  Scene scene;
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(6, 5));
  set_drafted(scene.world, scene.ctx, colonist, true);
  scene.tick();
  REQUIRE(Scene::job_name(colonist) == std::string("Wait_Combat"));
  // JobDriver_Wait.CheckForAutoAttack from the toil's init: an adjacent
  // hostile that is an active threat gets Pawn_MeleeVerbs.TryMeleeAttack.
  CHECK_EQ(pirate.ai.mind.melee_threat, &colonist);
  CHECK(colonist.combat.stance.kind == StanceKind::Cooldown);
  CHECK(colonist.ai.driver.collide_with_pawns);
}

TEST_CASE("a drafted pawn in Wait_Combat aims at a hostile in range, and not when fire at will is off") {
  Scene scene;
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.equip(colonist, "Gun_AssaultRifle");
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(15, 5));
  set_drafted(scene.world, scene.ctx, colonist, true);
  scene.tick();
  REQUIRE(Scene::job_name(colonist) == std::string("Wait_Combat"));
  // The ranged branch: AttackTargetFinder.BestShootTargetFromCurrentPosition
  // finds the pirate and Pawn.TryStartAttack aims.
  CHECK(colonist.combat.stance.kind == StanceKind::Warmup);
  CHECK_EQ(colonist.combat.stance.focus.thing, &pirate);

  // Pawn_DraftController.FireAtWill = false ends the aim (CancelBusyStanceSoft)
  // and the Wait_Combat checks every 4 ticks start no new one.
  set_fire_at_will(scene.world, colonist, false);
  CHECK(colonist.combat.stance.kind == StanceKind::Mobile);
  scene.tick(20);
  CHECK(colonist.combat.stance.kind == StanceKind::Mobile);
  CHECK_EQ(Scene::job_name(colonist), std::string("Wait_Combat"));
}

TEST_CASE("a drafted pawn in Wait_Combat beats out a fire in reach instead of looking for a target") {
  Scene scene;
  scene.map->terrain_grid().set_terrain(Cell(6, 5), &scene.pack->get<TerrainDef>("StrawMatting"));
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.equip(colonist, "Gun_AssaultRifle");
  scene.spawn_human(scene.pirates, Cell(15, 5));
  REQUIRE(combat::try_start_fire_in(scene.world, Cell(6, 5), 1.0f, nullptr));
  Fire* fire = nullptr;
  for (Thing* thing : scene.map->thing_grid().things_at(Cell(6, 5))) {
    if (as_fire(*thing) != nullptr) fire = as_fire(*thing);
  }
  REQUIRE(fire != nullptr);
  fire->fire.ticks_since_spawn = 15;
  set_drafted(scene.world, scene.ctx, colonist, true);
  scene.tick();
  REQUIRE(Scene::job_name(colonist) == std::string("Wait_Combat"));
  // JobDriver_Wait.CheckForAutoAttack: a player tool user that may fight
  // fires beats the fire in reach (Pawn_NativeVerbs.TryBeatFire: Extinguish
  // 32, 0.32 off the fire) and does not aim at the pirate in range.
  CHECK_NEAR(fire->fire.fire_size, 0.68f, 1e-6f);
  CHECK(colonist.combat.stance.kind == StanceKind::Cooldown);
  CHECK(colonist.combat.stance.verb == *combat::beat_fire_verb(colonist));
}

TEST_CASE("Ignite walks to touch its target, aims and sets it alight, then ends after the cooldown") {
  Scene scene;
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(5, 5));
  Building& wall = scene.spawn_building("Wall", Cell(9, 5), "WoodLog");
  start_job(scene.world, scene.ctx, raider, make_job(scene.ctx, scene.job("Ignite"), LocalTarget(&wall)));
  int aim_tick = -1;
  for (int i = 0; i < 600 && Scene::job_name(raider) == "Ignite"; ++i) {
    scene.tick();
    if (aim_tick < 0 && raider.combat.stance.kind == StanceKind::Warmup) aim_tick = scene.world.tick();
  }
  // Toils_Goto.GotoThing to touch the wall, then Pawn_NativeVerbs.TryStartIgnite:
  // 180 ticks of aim, a 0.3 fire on the wall's cell, then the 78-tick
  // cooldown, during which the busy stance holds the job (JobDriver waits to
  // start its next toil while full-body busy).
  REQUIRE(aim_tick >= 0);
  CHECK(raider.position.adjacent_to_8way(wall.position));
  Fire* fire = nullptr;
  for (Thing* thing : scene.map->thing_grid().things_at(Cell(9, 5))) {
    if (as_fire(*thing) != nullptr) fire = as_fire(*thing);
  }
  REQUIRE(fire != nullptr);
  CHECK_EQ(fire->fire.instigator, static_cast<Thing*>(&raider));
  CHECK(Scene::job_name(raider) != std::string("Ignite"));
}

TEST_CASE("AttackStatic aims, fires its burst, cools down and ends after maxNumStaticAttacks") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, Cell(5, 5));
  Thing& rifle = scene.equip(shooter, "Gun_BoltActionRifle");
  Pawn& target = scene.spawn_human(scene.pirates, Cell(15, 5));
  Job job = make_job(scene.ctx, scene.job("AttackStatic"), LocalTarget(&target));
  job.max_num_static_attacks = 1;
  start_job(scene.world, scene.ctx, shooter, std::move(job));
  const int start = scene.world.tick();
  const VerbRef verb{rifle.id, VerbSource::Equipment, 0};
  const std::optional<combat::VerbInfo> info = combat::verb_info(scene.world, shooter, verb, LocalTarget(&target));
  REQUIRE(info.has_value());
  const int warmup = info->warmup_ticks;
  const int cooldown = info->cooldown_ticks;
  REQUIRE(warmup > 0);
  REQUIRE(cooldown > 0);
  // Tick start + 1: the toil's TickInterval calls Pawn.TryStartAttack, a
  // Stance_Warmup of the verb's warmup. The stance counts down in pawn_tick,
  // so the shot goes off on tick start + 1 + warmup and starts the cooldown;
  // the cooldown expires on start + 1 + warmup + cooldown, and that tick's
  // TickInterval ends the job Succeeded, starting Wait_MaintainPosture.
  scene.tick();
  CHECK(shooter.combat.stance.kind == StanceKind::Warmup);
  CHECK_EQ(shooter.combat.stance.ticks_left, warmup);
  while (scene.world.tick() < start + warmup) scene.tick();
  CHECK(shooter.combat.stance.kind == StanceKind::Warmup);
  scene.tick();
  CHECK(shooter.combat.stance.kind == StanceKind::Cooldown);
  const auto instance = std::ranges::find_if(shooter.combat.verbs, [&](const VerbInstance& v) { return v.ref == verb; });
  REQUIRE(instance != shooter.combat.verbs.end());
  CHECK_EQ(instance->last_shot_tick, start + 1 + warmup);
  while (scene.world.tick() < start + warmup + cooldown) scene.tick();
  CHECK_EQ(Scene::job_name(shooter), std::string("AttackStatic"));
  scene.tick();
  CHECK(shooter.combat.stance.kind == StanceKind::Mobile);
  CHECK_EQ(Scene::job_name(shooter), std::string("Wait_MaintainPosture"));
}

TEST_CASE("AttackStatic ends when its target is destroyed") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.equip(shooter, "Gun_BoltActionRifle");
  Pawn& target = scene.spawn_human(scene.pirates, Cell(15, 5));
  start_job(scene.world, scene.ctx, shooter, make_job(scene.ctx, scene.job("AttackStatic"), LocalTarget(&target)));
  scene.tick();
  REQUIRE(shooter.combat.stance.kind == StanceKind::Warmup);
  destroy(scene.world, target, DestroyMode::Vanish);
  scene.tick();
  // Stance_Warmup ends the aim at a despawned target; the toil's
  // TickInterval ends the job Succeeded for a destroyed target.
  CHECK(shooter.combat.stance.kind == StanceKind::Mobile);
  CHECK_EQ(Scene::job_name(shooter), std::string("Wait_MaintainPosture"));
}

TEST_CASE("AttackStatic with endIfCantShootTargetFromCurPos ends Incompletable behind a wall") {
  Scene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.equip(shooter, "Gun_BoltActionRifle");
  Pawn& target = scene.spawn_human(scene.pirates, Cell(15, 5));
  for (int z = 0; z < 20; ++z) scene.spawn_building("Wall", Cell(10, z), "Steel");
  Job job = make_job(scene.ctx, scene.job("AttackStatic"), LocalTarget(&target));
  job.end_if_cant_shoot_target_from_cur_pos = true;
  start_job(scene.world, scene.ctx, shooter, std::move(job));
  scene.tick();
  // TryStartAttack fails (no shot line) and the verb cannot hit from here:
  // EndJobWith(Incompletable), then the tree's idle wait.
  CHECK(shooter.combat.stance.kind == StanceKind::Mobile);
  CHECK_EQ(Scene::job_name(shooter), std::string("Wait"));
  CHECK_EQ(shooter.ai.cur_job->expiry_interval, 1000);
}

TEST_CASE("AttackMelee walks up to its target and strikes") {
  Scene scene;
  Pawn& attacker = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& victim = scene.spawn_human(scene.pirates, Cell(10, 5));
  Job job = make_job(scene.ctx, scene.job("AttackMelee"), LocalTarget(&victim));
  job.max_num_melee_attacks = 1;
  start_job(scene.world, scene.ctx, attacker, std::move(job));
  // The attack target is reserved for the job (TryMakePreToilReservations).
  CHECK(scene.map->attack_target_reservation_manager().is_reserved_by(attacker, victim));
  for (int i = 0; i < 300 && Scene::job_name(attacker) == "AttackMelee"; ++i) scene.tick();
  // Toils_Combat.FollowAndMeleeAttack paths to touch the target, then hits;
  // the first attack reaches maxNumMeleeAttacks and ends the job Succeeded.
  CHECK(attacker.position.adjacent_to_8way(victim.position));
  CHECK_EQ(victim.ai.mind.melee_threat, &attacker);
  CHECK(Scene::job_name(attacker) != std::string("AttackMelee"));
  // CleanupCurrentJob released the job's reservation.
  CHECK(!scene.map->attack_target_reservation_manager().is_reserved_by(attacker, victim));
}

TEST_CASE("Goto walks to its cell and the tree starts the next job on arrival") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Goto"), LocalTarget(Cell(12, 7))));
  for (int i = 0; i < 400 && Scene::job_name(pawn) == "Goto"; ++i) scene.tick();
  CHECK_EQ(pawn.position, Cell(12, 7));
  CHECK(std::ranges::find(scene.listener.events, "arrived " + std::to_string(pawn.id)) != scene.listener.events.end());
  // A Goto that succeeds goes straight to the tree (no Wait_MaintainPosture).
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait"));
}

TEST_CASE("Goto with exitMapOnArrival leaves the map from an edge cell") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.pirates, Cell(3, 5));
  Job job = make_job(scene.ctx, scene.job("Goto"), LocalTarget(Cell(0, 5)));
  job.exit_map_on_arrival = true;
  start_job(scene.world, scene.ctx, pawn, std::move(job));
  for (int i = 0; i < 300 && pawn.spawned; ++i) scene.tick();
  // JobDriver_Goto's last toil: on the map edge, Pawn.ExitMap.
  CHECK(!pawn.spawned);
  CHECK(!pawn.ai.cur_job.has_value());
}

TEST_CASE("Flee walks to its destination away from the danger") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(10, 5));
  Pawn& danger = scene.spawn_human(scene.pirates, Cell(8, 5));
  start_job(scene.world, scene.ctx, pawn,
            make_job(scene.ctx, scene.job("Flee"), LocalTarget(Cell(20, 5)), LocalTarget(&danger)));
  const int start_distance = pawn.position.distance_to_squared(danger.position);
  scene.tick(30);
  CHECK(pawn.position.distance_to_squared(danger.position) > start_distance);
  for (int i = 0; i < 400 && Scene::job_name(pawn) == "Flee"; ++i) scene.tick();
  CHECK_EQ(pawn.position, Cell(20, 5));
}

TEST_CASE("FleeAndCower cowers at its destination until a threat comes into view") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(10, 5));
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("FleeAndCower"), LocalTarget(Cell(10, 5))));
  scene.tick(40);
  // On its own cell the goto is done at once and the cower toil (1200 ticks)
  // runs; with no threat it goes on.
  CHECK_EQ(Scene::job_name(pawn), std::string("FleeAndCower"));
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(14, 5));
  static_cast<void>(pirate);
  // Every 35 hash ticks SelfDefenseUtility.ShouldStartFleeing looks for a
  // hostile attack target within 8 cells in sight: the job ends.
  scene.tick(36);
  CHECK(Scene::job_name(pawn) != std::string("FleeAndCower"));
}

TEST_CASE("a drafted pawn injects go-juice from its inventory and gains the high after the chew time") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  Thing& stack = scene.give(pawn, "GoJuice", 2);
  Job job = make_job(scene.ctx, scene.job("Ingest"), LocalTarget(&stack));
  job.count = 1;
  start_job(scene.world, scene.ctx, pawn, std::move(job), interrupt_forced());
  const int start = scene.world.tick();
  // Toils_Misc.TakeItemFromInventoryToCarrier splits one dose off into the
  // hands; ChewIngestible waits baseIngestTicks (80, useEatingSpeedStat false).
  REQUIRE(pawn.carried != nullptr);
  CHECK(pawn.carried != &stack);
  CHECK_EQ(stack.stack_count, 1);
  CHECK(ingesting_from_inventory(pawn));
  while (scene.world.tick() < start + 79) scene.tick();
  CHECK(!has_hediff(pawn, "GoJuiceHigh"));
  scene.tick();
  // FinalizeIngest: Thing.Ingested applies IngestionOutcomeDoer_GiveHediff.
  CHECK(has_hediff(pawn, "GoJuiceHigh"));
  CHECK(pawn.carried == nullptr);
  CHECK_EQ(stack.stack_count, 1);
  CHECK(Scene::job_name(pawn) != std::string("Ingest"));
}

TEST_CASE("undrafting returns a drug being taken to the inventory") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  Thing& stack = scene.give(pawn, "GoJuice", 2);
  Job job = make_job(scene.ctx, scene.job("Ingest"), LocalTarget(&stack));
  job.count = 1;
  start_job(scene.world, scene.ctx, pawn, std::move(job), interrupt_forced());
  scene.tick(10);
  REQUIRE(pawn.carried != nullptr);
  set_drafted(scene.world, scene.ctx, pawn, false);
  // Pawn_DraftController.Drafted: TryAddRangeOrTransfer merges the dose back.
  CHECK(pawn.carried == nullptr);
  CHECK_EQ(stack.stack_count, 2);
  CHECK(!has_hediff(pawn, "GoJuiceHigh"));
}

TEST_CASE("an undrafted pawn walks to a chew spot near it, then takes the drug") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.pirates, Cell(10, 10));
  Thing& stack = scene.give(pawn, "GoJuice", 1);
  Job job = make_job(scene.ctx, scene.job("Ingest"), LocalTarget(&stack));
  job.count = 1;
  start_job(scene.world, scene.ctx, pawn, std::move(job));
  // Toils_Ingest.CarryIngestibleToChewSpot: GoJuice's chairSearchRadius is 0,
  // so no chair is looked for; RCellFinder.SpotToChewStandingNear's first
  // try takes a random cell of the pawn's own region within 4 cells that is
  // a good destination with a place beside it for the drug (open soil has no
  // table, so any walkable neighbour serves) and walks there.
  REQUIRE(pawn.carried == &stack);
  const Cell spot = pawn.pather.destination.cell_of();
  CHECK(spot.distance_to_squared(Cell(10, 10)) <= 16);
  CHECK(pawn.map->pawn_destination_reservation_manager().reserver_of(spot) == &pawn);
  // The chew (80 ticks) follows the walk; the drug is taken once.
  scene.tick(300);
  CHECK(has_hediff(pawn, "GoJuiceHigh"));
  CHECK(pawn.position == spot);
  CHECK(pawn.ai.mind.last_take_combat_enhancing_drug_tick > 0);
}

TEST_CASE("an undrafted pawn takes its drug at a reachable seat beside a table") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.pirates, {10, 10});
  scene.spawn_building("Stool", {11, 10}, "WoodLog");
  scene.spawn_building("Stool", {13, 10}, "WoodLog");
  scene.spawn_building("Table1x2c", {14, 10}, "WoodLog");
  Thing& stack = scene.give(pawn, "Yayo");
  Job job = make_job(scene.ctx, scene.job("Ingest"), LocalTarget(&stack));
  job.count = 1;
  start_job(scene.world, scene.ctx, pawn, std::move(job));
  CHECK(pawn.pather.destination.cell_of() == Cell(13, 10));
  scene.tick(300);
  CHECK(pawn.position == Cell(13, 10));
  CHECK(has_hediff(pawn, "YayoHigh"));
}

TEST_CASE("JobDriver_Wait keeps its own cell reserved after stopping the path") {
  Scene scene;
  scene.world.allow_shared_destination_reservations = true;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Goto"), LocalTarget(Cell(9, 5))));
  scene.tick(2);
  start_job(scene.world, scene.ctx, pawn, make_job(scene.ctx, scene.job("Wait_Combat")), interrupt_forced());
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait_Combat"));
  CHECK(!pawn.pather.moving);
  CHECK_EQ(pawn.map->pawn_destination_reservation_manager().reserver_of(pawn.position), &pawn);
}
