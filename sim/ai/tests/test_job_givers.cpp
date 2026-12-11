// The vanilla combat job givers on the game's Humanlike and HumanlikeConstant
// trees: flight from a landed grenade, combat drugs, putting out a fire on
// oneself, an undrafted colonist's hostility response, player orders over
// the trees, berserk melee targets, raiders bashing through a door and
// raiders setting the colony's buildings alight.

#include <array>
#include <memory>
#include <optional>
#include <string>

#include "ai_fixture.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

bool has_hediff(const Pawn& pawn, std::string_view def) {
  return std::ranges::any_of(pawn.health.hediffs, [def](const HediffRecord& h) { return h.def->def_name == def; });
}

std::unique_ptr<LordJob_AssaultColony> assault(const Faction& faction) {
  return std::make_unique<LordJob_AssaultColony>(&faction, false, true, false, false, false);
}

VerbRef equipment_verb(Scene& scene, Pawn& pawn) {
  for (const VerbRef ref : combat::available_verbs(scene.world, pawn)) {
    if (ref.source == VerbSource::Equipment) return ref;
  }
  throw std::logic_error("no equipment verb");
}

Thing* landed_projectile(Scene& scene) {
  for (const auto& thing : scene.world.things()) {
    if (thing->kind == ThingKind::Projectile && thing->spawned && !thing->destroyed) return thing.get();
  }
  return nullptr;
}

}  // namespace

TEST_CASE("a raider near a frag grenade its ally threw sprints out of the blast before it goes off") {
  Scene scene(IntVec2{30, 20});
  scene.use_vanilla_trees();
  Pawn& thrower = scene.spawn_human(scene.pirates, Cell(3, 10));
  scene.equip(thrower, "Weapon_GrenadeFrag");
  Pawn& ally = scene.spawn_human(scene.pirates, Cell(12, 10));
  const std::array<Pawn*, 2> raid{&thrower, &ally};
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), raid);
  scene.tick();
  // The throw lands within the forced miss radius (1.9) of (12, 11);
  // Projectile_Explosive.Impact lands the grenade with a 100 tick fuse and
  // GenExplosion.NotifyNearbyPawnsOfDangerousExplosive warns the thrower's
  // faction within reach: Pawn_MindState.knownExploder, then
  // CheckForJobOverride, whose constant tree runs
  // JobGiver_FleePotentialExplosion first.
  REQUIRE(combat::start_attack(scene.world, thrower, equipment_verb(scene, thrower), LocalTarget(Cell(12, 11))));
  Thing* grenade = nullptr;
  for (int i = 0; i < 200 && ally.ai.mind.known_exploder == nullptr; ++i) {
    scene.tick();
    if (grenade == nullptr) grenade = landed_projectile(scene);
  }
  REQUIRE(grenade != nullptr);
  REQUIRE(ally.ai.mind.known_exploder == grenade);
  const Cell blast = grenade->position;
  // RCellFinder.TryFindDirectFleeDestination: a walkable cell 9 cells from the
  // grenade, farther from it than the ally, reached at a sprint.
  REQUIRE(ally.ai.cur_job.has_value());
  CHECK_EQ(Scene::job_name(ally), std::string("Goto"));
  CHECK(ally.ai.cur_job->locomotion_urgency == LocomotionUrgency::Sprint);
  CHECK(ally.ai.cur_job->target_a.cell_of().distance_to(blast) > 7.5f);
  const int hediffs_before = static_cast<int>(ally.health.hediffs.size());
  while (!grenade->destroyed) scene.tick();
  // Proj_GrenadeFrag's radius is 1.9: the ally is well outside it and unhurt.
  CHECK(ally.position.distance_to(blast) > 1.9f);
  CHECK_EQ(static_cast<int>(ally.health.hediffs.size()), hediffs_before);
}

TEST_CASE("an assaulting raider takes the go-juice it carries at once") {
  Scene scene(IntVec2{30, 20});
  scene.use_vanilla_trees();
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(5, 10));
  scene.give(raider, "GoJuice", 1);
  const std::array<Pawn*, 1> raid{&raider};
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), raid);
  scene.tick();
  // The AssaultColony duty's first node is JobGiver_TakeCombatEnhancingDrug
  // without onlyIfInDanger: a humanlike, not a teetotaler, with a combat drug
  // and none taken in 20000 ticks ingests one.
  CHECK_EQ(Scene::job_name(raider), std::string("Ingest"));
  CHECK_EQ(raider.ai.cur_job->count, 1);
  scene.tick(300);
  CHECK(has_hediff(raider, "GoJuiceHigh"));
  // CompDrug.PostIngested stamps the take; the giver waits 20000 ticks.
  CHECK(raider.ai.mind.last_take_combat_enhancing_drug_tick > 0);
}

TEST_CASE("a defender takes its combat drug only once half its lord was harmed recently") {
  Scene scene(IntVec2{30, 20});
  scene.use_vanilla_trees();
  Pawn& first = scene.spawn_human(scene.pirates, Cell(10, 10));
  Pawn& second = scene.spawn_human(scene.pirates, Cell(12, 10));
  scene.give(first, "GoJuice", 1);
  const std::array<Pawn*, 2> guards{&first, &second};
  make_lord(scene.world, scene.ctx, *scene.pirates, std::make_unique<LordJob_DefendPoint>(Cell(11, 10)), guards);
  // The Defend duty's drug giver has onlyIfInDanger: of the lord's 2 pawns,
  // clamp(2 / 2, 1, 4) = 1 must have been harmed within 2500 ticks.
  scene.tick(5);
  CHECK(Scene::job_name(first) != std::string("Ingest"));
  // Pawn_MindState.Notify_DamageTaken stamps lastHarmTick for the other one.
  second.ai.mind.last_harm_tick = scene.world.tick();
  end_current_job(scene.world, scene.ctx, first, JobCondition::InterruptForced);
  CHECK_EQ(Scene::job_name(first), std::string("Ingest"));
}

TEST_CASE("a burning raider pats out the fire on it") {
  Scene scene(IntVec2{30, 20});
  scene.use_vanilla_trees();
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(10, 10));
  const std::array<Pawn*, 1> raid{&raider};
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), raid);
  scene.tick();
  combat::try_attach_fire(scene.world, raider, 0.5f, nullptr);
  Fire* fire = combat::attached_fire(raider);
  REQUIRE(fire != nullptr);
  // The BurningResponse subtree: JobGiver_JumpInWater finds no water,
  // JobGiver_ExtinguishSelf answers one think in ten, JobGiver_RunRandom
  // runs about otherwise. Its Goto and Wait_Wander jobs end soon, so the
  // tree is asked again until ExtinguishSelf comes up.
  int start = -1;
  for (int i = 0; i < 3000 && start < 0 && !raider.dead(); ++i) {
    scene.tick();
    if (Scene::job_name(raider) == "ExtinguishSelf") start = scene.world.tick();
  }
  REQUIRE(start >= 0);
  CHECK_EQ(raider.ai.cur_job->target_a.thing, static_cast<Thing*>(fire));
  // JobDriver_ExtinguishSelf: 150 ticks, then the fire is destroyed.
  while (scene.world.tick() < start + 151 && !raider.dead()) scene.tick();
  CHECK(fire->destroyed);
  CHECK(combat::attached_fire(raider) == nullptr);
}

TEST_CASE("an undrafted colonist set to Attack shoots twice from where it stands") {
  Scene scene(IntVec2{30, 20});
  scene.use_vanilla_trees();
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(5, 10));
  scene.equip(colonist, "Gun_AssaultRifle");
  colonist.ai.hostility_response = HostilityResponseMode::Attack;
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(17, 10));
  scene.tick();
  // JobGiver_ConfigurableHostilityResponse (the constant tree, first think):
  // a ranged verb searches clamp(30.9 * 0.66, 2, 20) = 20 cells; the pirate
  // 12 cells off is in sight and not adjacent: AttackStatic with two shots,
  // expiring after 2000 ticks, ending when it cannot shoot from its cell.
  REQUIRE(colonist.ai.cur_job.has_value());
  CHECK_EQ(Scene::job_name(colonist), std::string("AttackStatic"));
  CHECK_EQ(colonist.ai.cur_job->target_a.thing, static_cast<Thing*>(&pirate));
  CHECK_EQ(colonist.ai.cur_job->max_num_static_attacks, 2);
  CHECK_EQ(colonist.ai.cur_job->expiry_interval, 2000);
  CHECK(colonist.ai.cur_job->end_if_cant_shoot_target_from_cur_pos);
}

TEST_CASE("an undrafted colonist set to Flee runs from a hostile within 8 cells and cowers") {
  Scene scene(IntVec2{40, 20});
  scene.use_vanilla_trees();
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(20, 10));
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(26, 10));
  scene.tick();
  // The default hostility response: SelfDefenseUtility.ShouldStartFleeing
  // finds the pirate 6 cells away in sight, CellFinderLoose.GetFleeDest
  // picks the best standable cell of the 20 regions near, scored by the
  // distance to the threat (up to 23) and closeness to the colonist.
  REQUIRE(colonist.ai.cur_job.has_value());
  CHECK_EQ(Scene::job_name(colonist), std::string("FleeAndCower"));
  const Cell dest = colonist.ai.cur_job->target_a.cell_of();
  CHECK(dest.distance_to(pirate.position) > colonist.position.distance_to(pirate.position));
}

TEST_CASE("a drafted colonist's order holds against the trees' reactions") {
  Scene scene(IntVec2{30, 20});
  scene.use_vanilla_trees();
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(5, 10));
  colonist.ai.hostility_response = HostilityResponseMode::Attack;
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(6, 10));
  const std::array<Pawn*, 1> raid{&raider};
  make_lord(scene.world, scene.ctx, *scene.pirates, std::make_unique<LordJob_DefendPoint>(Cell(6, 10)), raid);
  set_drafted(scene.world, scene.ctx, colonist, true);
  scene.tick();
  REQUIRE(order_goto(scene.world, scene.ctx, colonist, Cell(25, 10)));
  REQUIRE(colonist.ai.cur_job->player_forced);
  const int ordered = colonist.ai.cur_job->load_id;
  // A melee blow: the raider becomes the colonist's melee threat and the
  // damage reaches Pawn_JobTracker.Notify_DamageTaken, which asks for no job
  // override over a player-forced job.
  DamageInfo blow;
  blow.def = &scene.pack->get<DamageDef>("Cut");
  blow.amount = 3.0f;
  blow.instigator = &raider;
  ai_on_melee_threat(scene.world, scene.ctx, colonist, raider);
  ai_on_jobs_damage_taken(scene.world, scene.ctx, colonist, blow);
  CHECK_EQ(colonist.ai.cur_job->load_id, ordered);
  // The raider, struck the same way with no order, answers through
  // JobGiver_ReactToCloseMeleeThreat: one blow back, expiring after 200 ticks.
  blow.instigator = &colonist;
  ai_on_melee_threat(scene.world, scene.ctx, raider, colonist);
  ai_on_jobs_damage_taken(scene.world, scene.ctx, raider, blow);
  REQUIRE(raider.ai.cur_job.has_value());
  CHECK_EQ(Scene::job_name(raider), std::string("AttackMelee"));
  CHECK(raider.ai.cur_job->reacting_to_melee_threat);
  CHECK_EQ(raider.ai.cur_job->max_num_melee_attacks, 1);
  CHECK_EQ(raider.ai.cur_job->expiry_interval, 200);
}

TEST_CASE("a berserker goes for the nearest pawn it can reach") {
  Scene scene(IntVec2{30, 20});
  scene.use_vanilla_trees();
  Pawn& berserker = scene.spawn_human(scene.colony, Cell(10, 10));
  Pawn& near = scene.spawn_human(scene.colony, Cell(13, 10));
  scene.spawn_human(scene.colony, Cell(18, 10));
  REQUIRE(try_start_mental_state(scene.world, scene.ctx, berserker, scene.pack->get<MentalStateDef>("Berserk")));
  // JobGiver_Berserk: half the thinks a 90 tick Wait_Combat without the
  // gun; the other half BestAttackTarget's melee branch (the berserker is in
  // an aggro mental state) takes the closest reachable standing pawn.
  std::optional<Job> attack;
  for (int i = 0; i < 2000 && !attack; ++i) {
    scene.tick();
    if (Scene::job_name(berserker) == "AttackMelee") attack = berserker.ai.cur_job;
  }
  REQUIRE(attack.has_value());
  CHECK_EQ(attack->target_a.thing, static_cast<Thing*>(&near));
  CHECK_EQ(attack->max_num_melee_attacks, 1);
  CHECK(attack->can_bash_doors);
  CHECK(attack->expiry_interval >= 420 && attack->expiry_interval < 900);
}

TEST_CASE("a raider bashes a colony door it cannot open and then goes for the colonist behind it") {
  Scene scene(IntVec2{30, 20});
  scene.use_vanilla_trees();
  // A 3 x 3 room of unowned granite walls around (20, 10), its door at
  // (18, 10) the colony's.
  for (int x = 18; x <= 22; ++x) {
    for (int z = 8; z <= 12; ++z) {
      if (x > 18 && x < 22 && z > 8 && z < 12) continue;
      if (x == 18 && z == 10) continue;
      scene.spawn_building("Wall", Cell(x, z), "BlocksGranite");
    }
  }
  Thing& door_thing = make_thing(scene.world, &scene.def("Door"), &scene.def("WoodLog"));
  door_thing.faction = scene.colony->id;
  spawn(scene.world, door_thing, Cell(18, 10));
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(20, 10));
  colonist.ai.hostility_response = HostilityResponseMode::Ignore;
  // Drafted, the colonist holds its cell: undrafted, it wanders, and
  // RCellFinder.RandomWanderDestFor's regions take in the ones beyond its own
  // door, so it can walk out to the raider.
  set_drafted(scene.world, scene.ctx, colonist, true);
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(15, 10));
  scene.equip(raider, "MeleeWeapon_Knife", "Steel");
  const std::array<Pawn*, 1> raid{&raider};
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), raid);
  scene.tick();
  // The colonist is out of reach behind the closed door, so
  // JobGiver_AIFightEnemies finds no target; JobGiver_AITrashColonyClose
  // picks the door among the cells within 5 (the only colony building) and
  // TrashUtility.TrashJob gives a melee attack on it (the knife destroys no
  // buildings, and a door is never set alight).
  bool bashing = false;
  for (int i = 0; i < 300 && !bashing; ++i) {
    bashing = Scene::job_name(raider) == "AttackMelee" && raider.ai.cur_job->target_a.thing == &door_thing;
    if (!bashing) scene.tick();
  }
  REQUIRE(bashing);
  CHECK(raider.ai.cur_job->expire_requires_enemies_nearby);
  CHECK(raider.ai.cur_job->ensure_reachable);
  for (int i = 0; i < 6000 && !door_thing.destroyed; ++i) scene.tick();
  REQUIRE(door_thing.destroyed);
  // With the door gone the colonist can be reached, and the raider attacks it.
  bool struck = false;
  for (int i = 0; i < 1500 && !struck; ++i) {
    scene.tick();
    struck = colonist.ai.mind.melee_threat == &raider;
  }
  CHECK(struck);
}

TEST_CASE("a raider trashing a flammable colony building sets it alight on the 0.35 chance, never a stone one") {
  // TrashUtility.TrashJob for a pawn with no building-destroying verb: the
  // 0.7 draw finds none, then Rand.Value < 0.35 with the ignite verb usable
  // and the building flammable now gives Ignite, else (a building that is not
  // inert) AttackMelee. A granite table has Flammability 0 (StuffPower's
  // factor), so it is always attacked in melee.
  int wood_ignite = 0;
  int wood_melee = 0;
  int stone_ignite = 0;
  int stone_melee = 0;
  for (std::uint64_t seed = 1; seed <= 30; ++seed) {
    for (const bool wood : {true, false}) {
      Scene scene(IntVec2{30, 20}, seed);
      scene.use_vanilla_trees();
      Thing& table = make_thing(scene.world, &scene.def("Table1x2c"), &scene.def(wood ? "WoodLog" : "BlocksGranite"));
      table.faction = scene.colony->id;
      spawn(scene.world, table, Cell(12, 10));
      Pawn& raider = scene.spawn_human(scene.pirates, Cell(9, 10));
      const std::array<Pawn*, 1> raid{&raider};
      make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), raid);
      std::string job;
      for (int i = 0; i < 200 && job.empty(); ++i) {
        scene.tick();
        const std::string name = Scene::job_name(raider);
        if ((name == "Ignite" || name == "AttackMelee") && raider.ai.cur_job->target_a.thing == &table) job = name;
      }
      REQUIRE(!job.empty());
      (wood ? (job == "Ignite" ? wood_ignite : wood_melee) : (job == "Ignite" ? stone_ignite : stone_melee)) += 1;
    }
  }
  CHECK(wood_ignite > 0);
  CHECK(wood_melee > 0);
  CHECK_EQ(stone_ignite, 0);
  CHECK_EQ(stone_melee, 30);
}

TEST_CASE("a path that must bash a door makes the pather attack the door") {
  Scene scene(IntVec2{30, 20});
  for (int z = 0; z < 20; ++z) {
    if (z != 10) scene.spawn_building("Wall", Cell(15, z), "BlocksGranite");
  }
  Thing& door_thing = make_thing(scene.world, &scene.def("Door"), &scene.def("WoodLog"));
  door_thing.faction = scene.colony->id;
  spawn(scene.world, door_thing, Cell(15, 10));
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(10, 10));
  // A Goto that may bash doors (as JobGiver_ExitMapPanic's) paths through
  // the colony door at 300 extra; reaching it, Pawn_PathFollower finds the
  // door blocking (Building_Door.BlocksPawn) and MakeBashBlockerJob starts
  // an AttackMelee on it expiring after 300 ticks.
  Job go = make_job(scene.ctx, scene.job("Goto"), LocalTarget(Cell(20, 10)));
  go.can_bash_doors = true;
  start_job(scene.world, scene.ctx, raider, std::move(go));
  bool bashing = false;
  for (int i = 0; i < 300 && !bashing; ++i) {
    scene.tick();
    bashing = Scene::job_name(raider) == "AttackMelee" && raider.ai.cur_job->target_a.thing == &door_thing;
  }
  REQUIRE(bashing);
  CHECK_EQ(raider.ai.cur_job->expiry_interval, 300);
}

TEST_CASE("a panicking raider runs off the nearest map edge") {
  Scene scene(IntVec2{30, 20});
  scene.use_vanilla_trees();
  Pawn& raider = scene.spawn_human(scene.pirates, Cell(26, 10));
  Pawn& other = scene.spawn_human(scene.pirates, Cell(5, 10));
  const std::array<Pawn*, 2> raid{&raider, &other};
  make_lord(scene.world, scene.ctx, *scene.pirates, assault(*scene.pirates), raid);
  scene.tick();
  REQUIRE(try_start_mental_state(scene.world, scene.ctx, raider, scene.pack->get<MentalStateDef>("PanicFlee")));
  scene.tick();
  // MentalStateNonCritical's PanicFlee branch: JobGiver_ExitMapPanic, a Goto
  // that bashes doors and leaves on arrival. RCellFinder.TryFindBestExitSpot's
  // first try (radius 0) is the raider's own cell, whose nearest edge is the
  // east one 4 cells away: (29, 10).
  REQUIRE(raider.ai.cur_job.has_value());
  CHECK_EQ(Scene::job_name(raider), std::string("Goto"));
  CHECK(raider.ai.cur_job->exit_map_on_arrival);
  CHECK(raider.ai.cur_job->can_bash_doors);
  CHECK(raider.ai.cur_job->locomotion_urgency == LocomotionUrgency::Jog);
  CHECK_EQ(raider.ai.cur_job->target_a.cell_of(), Cell(29, 10));
  for (int i = 0; i < 300 && raider.spawned; ++i) scene.tick();
  // Pawn.ExitMap: the lord loses it (ExitedMap, not a violent loss).
  CHECK(!raider.spawned);
  CHECK_EQ(raider.ai.lord, kNoLord);
  REQUIRE(scene.ctx.lords.size() == 1U);
  CHECK_EQ(scene.ctx.lords.front()->num_pawns_lost_violently, 0);
}
