// The utility packs through the Simulation: the jump pack's order, warmup,
// flight (PawnFlyer) and landing with the jobs ai sets aside and gives back,
// and the explicit use (ai's use_pack) refusing exactly what combat's
// legality query refuses.

#include <string>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/packs.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/gas_grid.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/terrain_grid.hpp"

using namespace rwsim;
using combat::PackRefusal;
using game_test::Fight;

namespace {

VerbRef only_pack_verb(Fight& fight, const Pawn& pawn) {
  const std::vector<VerbRef> verbs = combat::pack_verbs(fight.world, pawn);
  REQUIRE(verbs.size() == 1u);
  return verbs.front();
}

// A wall line down the whole map at x = 10 with deep water (impassable, and
// seen over) at (10, 10): no walking path from the west half to the east.
void build_barrier(Fight& fight) {
  for (int z = 0; z < fight.map->size().z; ++z) {
    if (z == 10) {
      fight.map->terrain_grid().set_terrain({10, z}, &fight.pack->get<TerrainDef>("WaterDeep"));
    } else {
      fight.sim.spawn(make_thing(fight.world, &fight.def("Wall"), &fight.def("Steel")), {10, z});
    }
  }
}

bool in_map_pawns(const Fight& fight, const Pawn& pawn) {
  const std::vector<Pawn*>& pawns = fight.map->map_pawns().all_pawns_spawned();
  return std::ranges::find(pawns, &pawn) != pawns.end();
}

}  // namespace

TEST_CASE("a drafted colonist's jump crosses a wall line no path crosses, flies its flight time and lands drafted") {
  Fight fight;
  build_barrier(fight);
  Pawn& colonist = fight.make_human(fight.colony);
  Thing& pack = fight.wear(colonist, "Apparel_PackJump");
  fight.sim.spawn(colonist, {4, 10});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), colonist, true);
  fight.sim.run(5);
  REQUIRE(Fight::job_name(colonist) == "Wait_Combat");
  CHECK(!pawn_can_reach(colonist, LocalTarget(Cell{14, 10}), PathEndMode::OnCell, Danger::Deadly));

  const VerbRef verb = only_pack_verb(fight, colonist);
  const int ordered = fight.world.tick();
  // JumpUtility.OrderJump: (14, 10) is in sight across the water, 10 cells
  // away within JumpRange 23.9, and a valid jump target: it is its own best
  // ordered destination, and the CastJump job starts at once.
  REQUIRE(use_pack(fight.world, fight.sim.ai(), colonist, verb, LocalTarget(Cell{14, 10})) == PackRefusal::None);
  REQUIRE(Fight::job_name(colonist) == "CastJump");
  CHECK_EQ(colonist.ai.cur_job->target_a.cell, (Cell{14, 10}));
  // Verb_Jump's warmupTime 0.5 s times AimingDelayFactor 1: Stance_Warmup of 30 ticks.
  CHECK(colonist.combat.stance.kind == StanceKind::Warmup);
  CHECK_EQ(colonist.combat.stance.ticks_left, 30);

  int took_off = -1;
  for (int i = 0; i < 40 && took_off < 0; ++i) {
    fight.sim.tick();
    if (!colonist.spawned) took_off = fight.world.tick();
  }
  // The warmup expires on its 30th stance tick: JumpUtility.DoJump spends a
  // charge and the pawn takes off.
  CHECK_EQ(took_off, ordered + 30);
  CHECK_EQ(combat::remaining_charges(pack), 4);
  Thing* flyer = combat::flyer_of(colonist);
  REQUIRE(flyer != nullptr);
  CHECK(flyer->spawned);
  CHECK_EQ(flyer->position, (Cell{14, 10}));
  CHECK(combat::flying_pawn(*flyer) == &colonist);
  // PawnFlyer.SpawnSetup: distance 10 at flightSpeed 12 is 0.833 s, 50 ticks.
  CHECK_EQ(flyer->pawn_flyer->ticks_flight_time, 50);
  // Off the map in flight: no attack target, not listed, still its own drafted state saved.
  CHECK(!in_map_pawns(fight, colonist));
  CHECK(!fight.map->attack_targets_cache().targets_hostile_to_faction(fight.pirates->id).contains(&colonist));
  CHECK(flyer->pawn_flyer->pawn_was_drafted);
  CHECK(!colonist.drafted);
  fight.sim.run(5);
  // Held by a spawned flyer, the pawn's jobs run: the Despawned subtree's Carried.
  CHECK(Fight::job_name(colonist) == "Carried");
  const combat::PawnFlyerPose pose = combat::pawn_flyer_pose(fight.world, *flyer);
  CHECK(pose.ground.x > 4.5f);
  CHECK(pose.ground.x < 14.5f);
  CHECK(pose.height > 0.0f);

  int landed = -1;
  for (int i = 0; i < 60 && landed < 0; ++i) {
    fight.sim.tick();
    if (colonist.spawned) landed = fight.world.tick();
  }
  // The flyer ticks from the tick after it spawned; on its 51st TickInterval
  // ticksFlying reaches the 50 of the flight and the pawn lands.
  CHECK_EQ(landed, took_off + 51);
  CHECK_EQ(colonist.position, (Cell{14, 10}));
  CHECK(flyer->destroyed);
  CHECK(colonist.holder == nullptr);
  CHECK(colonist.drafted);
  CHECK(in_map_pawns(fight, colonist));
  CHECK(!colonist.ai.flight_jobs.has_value());
  fight.sim.run(2);
  CHECK(Fight::job_name(colonist) == "Wait_Combat");
  CHECK_EQ(combat::remaining_charges(pack), 4);
}

TEST_CASE("the explicit pack use refuses exactly what the legality query refuses, and changes nothing then") {
  Fight fight;
  fight.sim.spawn(make_thing(fight.world, &fight.def("Wall"), &fight.def("Steel")), {12, 10});
  Pawn& colonist = fight.make_human(fight.colony);
  Thing& jump = fight.wear(colonist, "Apparel_PackJump");
  fight.sim.spawn(colonist, {5, 10});
  Pawn& smoker = fight.make_human(fight.colony);
  Thing& smokepop = fight.wear(smoker, "Apparel_SmokepopBelt");
  fight.sim.spawn(smoker, {5, 14});
  Pawn& pacifist = fight.make_human(fight.colony);
  pacifist.adulthood = &fight.pack->get<BackstoryDef>("AsceticPriest84");
  Thing& turret_pack = fight.wear(pacifist, "Apparel_PackTurret");
  fight.sim.spawn(pacifist, {5, 6});
  Pawn& gunner = fight.make_human(fight.colony);
  fight.wear(gunner, "Apparel_PackTurret");
  fight.sim.spawn(gunner, {5, 2});
  fight.sim.start();
  for (Pawn* pawn : {&colonist, &smoker, &pacifist, &gunner}) set_drafted(fight.world, fight.sim.ai(), *pawn, true);
  fight.sim.run(3);

  struct Case {
    Pawn* pawn;
    LocalTarget target;
    PackRefusal expected;
  };
  const std::vector<Case> cases{
      {&colonist, LocalTarget(Cell{20, 10}), PackRefusal::NoLineOfSight},
      {&colonist, LocalTarget(Cell{29, 11}), PackRefusal::OutOfRange},
      {&colonist, LocalTarget(Cell{12, 10}), PackRefusal::InvalidJumpTarget},
      {&colonist, LocalTarget(&smoker), PackRefusal::InvalidTarget},
      {&colonist, LocalTarget(Cell{50, 10}), PackRefusal::InvalidTarget},
      {&smoker, LocalTarget(Cell{6, 14}), PackRefusal::InvalidTarget},
      {&pacifist, LocalTarget(Cell{9, 6}), PackRefusal::IncapableOfViolence},
      {&gunner, LocalTarget(Cell{12, 10}), PackRefusal::CellBlocked},
      {&gunner, LocalTarget(Cell{30, 2}), PackRefusal::OutOfRange},
  };
  for (const Case& c : cases) {
    const VerbRef verb = only_pack_verb(fight, *c.pawn);
    const int job_id = c.pawn->ai.cur_job->load_id;
    const int stance_serial = c.pawn->combat.stance_serial;
    CHECK(combat::pack_use_refusal(fight.world, *c.pawn, verb, c.target) == c.expected);
    CHECK(use_pack(fight.world, fight.sim.ai(), *c.pawn, verb, c.target) == c.expected);
    CHECK_EQ(c.pawn->ai.cur_job->load_id, job_id);
    CHECK_EQ(c.pawn->combat.stance_serial, stance_serial);
  }
  CHECK_EQ(combat::remaining_charges(jump), 5);
  CHECK_EQ(combat::remaining_charges(smokepop), 3);
  CHECK_EQ(combat::remaining_charges(turret_pack), 1);
  // A pack out of charges.
  smokepop.apparel_charges->remaining_charges = 0;
  CHECK(use_pack(fight.world, fight.sim.ai(), smoker, only_pack_verb(fight, smoker), LocalTarget(&smoker)) ==
        PackRefusal::NoCharges);
  smokepop.apparel_charges->remaining_charges = 3;
  // And accepted: the smokepop goes off at once, the jump's order is taken.
  CHECK(use_pack(fight.world, fight.sim.ai(), smoker, only_pack_verb(fight, smoker), LocalTarget(&smoker)) ==
        PackRefusal::None);
  CHECK_EQ(combat::remaining_charges(smokepop), 2);
  CHECK(use_pack(fight.world, fight.sim.ai(), colonist, only_pack_verb(fight, colonist), LocalTarget(Cell{11, 10})) ==
        PackRefusal::None);
  CHECK(Fight::job_name(colonist) == "CastJump");
  CHECK(use_pack(fight.world, fight.sim.ai(), gunner, only_pack_verb(fight, gunner), LocalTarget(Cell{12, 2})) ==
        PackRefusal::None);
  CHECK(Fight::job_name(gunner) == "UseVerbOnThingStaticReserve");
  // The training command's UseAbility takes a pack verb through use_pack.
  Command pop;
  pop.kind = CommandKind::UseAbility;
  pop.verb = only_pack_verb(fight, smoker);
  pop.target = LocalTarget(Cell{6, 14});
  CHECK(!apply_command(fight.world, fight.sim.ai(), smoker, pop));
  pop.target = LocalTarget(&smoker);
  CHECK(apply_command(fight.world, fight.sim.ai(), smoker, pop));
  CHECK_EQ(combat::remaining_charges(smokepop), 1);
}

TEST_CASE("a raider of an assault lord jumps mid-fight: its lord keeps it in flight and it fights on after landing") {
  Fight fight({40, 21}, 11);
  Pawn& jumper = fight.make_human(fight.pirates);
  fight.equip(jumper, "MeleeWeapon_Knife", "Steel");
  Thing& pack = fight.wear(jumper, "Apparel_PackJump");
  fight.sim.spawn(jumper, {3, 10});
  fight.raiders.push_back(&jumper);
  fight.raider({3, 12}, "Gun_Autopistol");
  fight.defender({34, 10}, "Gun_Autopistol");
  fight.sim.start();
  fight.make_lords({34, 10});
  fight.sim.run(20);
  const Lord* lord = lord_of(fight.sim.ai(), jumper);
  REQUIRE(lord != nullptr);
  // A controller orders the jump 20 cells east, toward the defender.
  const VerbRef verb = only_pack_verb(fight, jumper);
  const Cell landing{jumper.position.x + 20, jumper.position.z};
  REQUIRE(use_pack(fight.world, fight.sim.ai(), jumper, verb, LocalTarget(landing)) == PackRefusal::None);
  bool flew = false;
  for (int i = 0; i < 200; ++i) {
    fight.sim.tick();
    if (combat::flyer_of(jumper) != nullptr) {
      flew = true;
      CHECK(lord_of(fight.sim.ai(), jumper) == lord);
    }
  }
  CHECK(flew);
  CHECK(jumper.spawned || jumper.dead());
  CHECK_EQ(combat::remaining_charges(pack), 4);
  CHECK(lord_of(fight.sim.ai(), jumper) == lord || jumper.dead() || jumper.downed());
}

TEST_CASE("Apparel_PackHunter deploys Drone_Hunter which hunts hostiles, lights its wick and detonates") {
  Fight fight({36, 20}, 29);
  Pawn& deployer = fight.spawn_human(fight.colony, {6, 10});
  fight.equip(deployer, "Gun_Revolver");
  Thing& pack = fight.wear(deployer, "Apparel_PackHunter");
  Pawn& target = fight.spawn_human(fight.pirates, {22, 10});
  fight.sim.start();

  const VerbRef verb = only_pack_verb(fight, deployer);
  const std::optional<combat::PackInfo> info = combat::pack_info(fight.world, deployer, verb);
  REQUIRE(info.has_value());
  CHECK_EQ(info->effect, combat::PackEffect::SpawnDrone);
  CHECK_NEAR(info->effect_radius, 2.9f, 1e-4f);

  const Cell drop_cell{16, 10};
  REQUIRE(use_pack(fight.world, fight.sim.ai(), deployer, verb, LocalTarget(drop_cell)) == PackRefusal::None);

  Pawn* drone = nullptr;
  for (int i = 0; i < 200 && drone == nullptr; ++i) {
    fight.sim.tick();
    for (Pawn* p : fight.map->map_pawns().all_pawns_spawned()) {
      if (p->def->def_name == "Drone_Hunter") drone = p;
    }
  }
  REQUIRE(drone != nullptr);
  CHECK(pack.destroyed);
  CHECK_EQ(drone->faction, deployer.faction);
  CHECK(drone->hunter_drone.has_value());

  bool wick_started = false;
  bool detonated = false;
  for (int i = 0; i < 900 && !detonated; ++i) {
    fight.sim.tick();
    if (drone->hunter_drone->wick_started) wick_started = true;
    if (drone->hunter_drone->detonated) detonated = true;
  }
  CHECK(wick_started);
  CHECK(detonated);
  CHECK(drone->destroyed);
  CHECK(!target.health.hediffs.empty() || target.dead());
}

TEST_CASE("Apparel_DisruptorFlarePack launches DisruptorFlare that flashes and stuns sensitive hostiles") {
  Fight fight({36, 20}, 31);
  Pawn& caster = fight.spawn_human(fight.colony, {6, 10});
  Thing& pack = fight.wear(caster, "Apparel_DisruptorFlarePack");
  Pawn& target = fight.spawn_human(fight.pirates, {18, 10});
  fight.sim.start();

  const VerbRef verb = only_pack_verb(fight, caster);
  const std::optional<combat::PackInfo> info = combat::pack_info(fight.world, caster, verb);
  REQUIRE(info.has_value());
  CHECK_EQ(info->effect, combat::PackEffect::DisruptorFlare);
  CHECK_NEAR(info->effect_radius, 7.9f, 1e-4f);
  CHECK_EQ(info->charges_left, 6);

  REQUIRE(use_pack(fight.world, fight.sim.ai(), caster, verb, LocalTarget(Cell{17, 10})) == PackRefusal::None);
  bool flared = false;
  for (int i = 0; i < 120 && !flared; ++i) {
    fight.sim.tick();
    for (const Thing* thing : fight.map->lister_things().all_things()) {
      if (thing->spawned && thing->def->def_name == "DisruptorFlare") flared = true;
    }
  }
  CHECK(flared);
  CHECK_EQ(combat::remaining_charges(pack), 5);
  CHECK(health::has_hediff(target, fight.pack->get<HediffDef>("DisruptorFlash")));
  CHECK(target.combat.stunner.stun_ticks_left > 0);
}

TEST_CASE("Apparel_PackTox deploys tox gas over time and harms nearby unmasked hostiles") {
  Fight fight({30, 20}, 37);
  Pawn& wearer = fight.spawn_human(fight.colony, {12, 10});
  Thing& pack = fight.wear(wearer, "Apparel_PackTox");
  Pawn& victim = fight.spawn_human(fight.pirates, {13, 10});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), wearer, true);

  const VerbRef verb = only_pack_verb(fight, wearer);
  const std::optional<combat::PackInfo> info = combat::pack_info(fight.world, wearer, verb);
  REQUIRE(info.has_value());
  CHECK_EQ(info->effect, combat::PackEffect::ToxGas);
  CHECK_EQ(info->target_mode, combat::PackTargetMode::Self);
  CHECK(info->effect_radius > 3.5f);

  REQUIRE(use_pack(fight.world, fight.sim.ai(), wearer, verb, LocalTarget(&wearer)) == PackRefusal::None);
  CHECK_EQ(combat::remaining_charges(pack), 0);
  REQUIRE(pack.release_gas.has_value());
  CHECK(pack.release_gas->started);

  bool saw_exposure = false;
  for (int i = 0; i < 120; ++i) {
    fight.sim.tick();
    if (health::has_hediff(victim, fight.pack->get<HediffDef>("ToxGasExposure"))) saw_exposure = true;
  }
  CHECK(fight.map->gas_grid().any_gas(wearer.position, GasType::ToxGas));
  CHECK(saw_exposure);
  CHECK(health::has_hediff(victim, fight.pack->get<HediffDef>("ToxicBuildup")));
}

TEST_CASE("Combat Extended hunter drone and disruptor flare packs deploy and act end to end") {
  Fight fight(game_test::ce_pack(), {36, 20}, 41);
  Pawn& deployer = fight.spawn_human(fight.colony, {6, 10});
  Thing& hunter_pack = fight.wear(deployer, "Apparel_PackHunter");
  Pawn& flare_user = fight.spawn_human(fight.colony, {6, 12});
  Thing& flare_pack = fight.wear(flare_user, "Apparel_DisruptorFlarePack");
  Pawn& target = fight.spawn_human(fight.pirates, {18, 10});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), deployer, true);
  set_drafted(fight.world, fight.sim.ai(), flare_user, true);

  const VerbRef flare_verb = only_pack_verb(fight, flare_user);
  const std::optional<combat::PackInfo> flare_info = combat::pack_info(fight.world, flare_user, flare_verb);
  REQUIRE(flare_info.has_value());
  CHECK_EQ(flare_info->effect, combat::PackEffect::DisruptorFlare);
  CHECK_NEAR(flare_info->effect_radius, 7.9f, 1e-4f);
  REQUIRE(use_pack(fight.world, fight.sim.ai(), flare_user, flare_verb, LocalTarget(Cell{17, 10})) ==
          PackRefusal::None);

  const VerbRef hunter_verb = only_pack_verb(fight, deployer);
  const std::optional<combat::PackInfo> hunter_info = combat::pack_info(fight.world, deployer, hunter_verb);
  REQUIRE(hunter_info.has_value());
  CHECK_EQ(hunter_info->effect, combat::PackEffect::SpawnDrone);
  REQUIRE(use_pack(fight.world, fight.sim.ai(), deployer, hunter_verb, LocalTarget(Cell{15, 10})) ==
          PackRefusal::None);

  bool flared = false;
  Pawn* drone = nullptr;
  bool detonated = false;
  for (int i = 0; i < 900 && !(flared && detonated); ++i) {
    fight.sim.tick();
    if (!flared) {
      for (const Thing* thing : fight.map->lister_things().all_things()) {
        if (thing->spawned && thing->def->def_name == "DisruptorFlare") flared = true;
      }
    }
    if (drone == nullptr) {
      for (Pawn* p : fight.map->map_pawns().all_pawns_spawned()) {
        if (p->def->def_name == "Drone_Hunter") drone = p;
      }
    }
    if (drone != nullptr && drone->hunter_drone.has_value() && drone->hunter_drone->detonated) detonated = true;
  }
  CHECK(flared);
  CHECK_EQ(combat::remaining_charges(flare_pack), 5);
  CHECK(hunter_pack.destroyed);
  CHECK(drone != nullptr);
  CHECK(detonated);
  CHECK(!target.health.hediffs.empty() || target.dead());
}
