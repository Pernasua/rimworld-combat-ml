// Combat Extended's suppression through the Simulation on the vanilla pack
// with the Combat Extended overlay: the reactions CompSuppressable starts
// (ai/suppression.hpp) for a pawn of the game's AI, running for cover beside
// sandbags and hunkering in the open, the hunkered pawn holding its fire
// until the hunker ends, a pawn an insert drives left to its controller's
// moves, CE's four suppression node classes built from specs, and the
// mental breaks a long hunker may bring (ShellShock lying down through
// JobGiver_KeepLyingDown), and the help request of a pawn in a jump's flyer. The bullets are 5.56mm FMJ rounds launched level
// along row 10 from (5, 10), as the combat tests' are: each suppresses a
// pawn two cells off the row once, by 28.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/mental_state.hpp"
#include "rwsim/ai/suppression.hpp"
#include "rwsim/ai/think_tree.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/traverse_parms.hpp"

using namespace rwsim;

namespace {

std::shared_ptr<const DataPack> ce_pack() {
  static const std::shared_ptr<const DataPack> pack = [] {
    const std::string vanilla = test::source_path("data/packs/vanilla.json");
    const std::string overlay = test::source_path("data/packs/mods/combat_extended.json");
    for (const std::string& path : {vanilla, overlay}) {
      if (!std::filesystem::exists(path)) {
        throw std::runtime_error(path + " is missing: run RWSIM_JOBS=2 scripts/check.sh, which builds the packs "
                                        "before the tests");
      }
    }
    const std::vector<std::string> mods{"mods/combat_extended.json"};
    return DataPack::load_set(vanilla, mods);
  }();
  return pack;
}

// A ThinkNode_Conditional satisfied for one pawn (named once it exists),
// with no sub node: the shape of the env's external control insert
// (ThinkTreeInsert::drives_pawns) for a pawn whose intent gives no job of its
// own, so the drafted pawn's JobGiver_Orders below it still runs.
class DrivesOne final : public ThinkNode_Conditional {
 public:
  explicit DrivesOne(std::shared_ptr<const ThingId> pawn) : pawn_(std::move(pawn)) { class_name = "DrivesOne"; }
  bool satisfied(World&, AiContext&, Pawn& pawn) const override { return pawn.id == *pawn_; }

 private:
  std::shared_ptr<const ThingId> pawn_;
};

game::SimulationSettings driving(std::shared_ptr<const ThingId> pawn) {
  game::SimulationSettings settings;
  ThinkTreeInsert insert;
  insert.insert_tag = "Humanlike_PostMentalState";
  insert.root = std::make_shared<DrivesOne>(std::move(pawn));
  insert.drives_pawns = true;
  settings.think_tree_inserts.push_back(std::move(insert));
  return settings;
}

struct CeSuppressionFight {
  std::shared_ptr<const DataPack> pack = ce_pack();
  game::Simulation sim;
  World& world;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;
  // The bullets' launcher: a pirate that never spawns, so only the bullets
  // act on the colonist.
  Pawn* launcher = nullptr;

  explicit CeSuppressionFight(game::SimulationSettings settings = {}, std::uint64_t seed = 5)
      : sim(pack, seed, std::move(settings)), world(sim.world()) {
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
    world.create_map({40, 21});
    launcher = &make_human(pirates);
  }

  Pawn& make_human(const Faction* faction) {
    const PawnKindDef& kind = pack->get<PawnKindDef>(faction == colony ? "Colonist" : "Pirate");
    Pawn& pawn = *as_pawn(make_thing(world, kind.race));
    pawn.kind_def = &kind;
    pawn.faction = faction->id;
    pawn.age_biological_ticks = static_cast<std::int64_t>(30.0 * ticks::kPerYear);
    pawn.skills.push_back(SkillRecord{&pack->get<SkillDef>("Shooting"), 8});
    pawn.skills.push_back(SkillRecord{&pack->get<SkillDef>("Melee"), 8});
    return pawn;
  }

  // A pawn of the faction with an assault rifle at the cell, its magazine
  // full of its selected round (as CompAmmoUser.ResetAmmoCount loads a
  // generated gun) and three more magazines carried.
  Pawn& spawn_armed(const Faction* faction, Cell cell) {
    Pawn& pawn = make_human(faction);
    Thing& rifle = make_thing(world, &pack->get<ThingDef>("Gun_AssaultRifle"));
    pawn.equipment.push_back(&rifle);
    rifle.holder = &pawn;
    combat::notify_equipped(pawn, rifle);
    combat::ce::reset_ammo_count(world, rifle);
    Thing& rounds = make_thing(world, combat::ce::selected_ammo(rifle));
    rounds.stack_count = 3 * combat::ce::mag_size(world, rifle);
    combat::ce::inventory_add(world, pawn, rounds);
    sim.spawn(pawn, cell);
    return pawn;
  }

  // A colonist with an assault rifle at the cell, drafted once the fight
  // starts (JobGiver_Orders: Wait_Combat on its cell).
  Pawn& spawn_rifleman(Cell cell) { return spawn_armed(colony, cell); }

  // One bullet along row 10 from (5, 10), ticked until it is gone, or until
  // `stop` holds when given.
  template <class Stop>
  void fire_along_row(Stop stop) {
    Thing& bullet = make_thing(world, &pack->get<ThingDef>("Bullet_556x45mmNATO_FMJ"));
    spawn(world, bullet, {5, 10});
    combat::ce::CeLaunchParams params;
    params.launcher = launcher;
    params.origin = Vector2(5.5f, 10.5f);
    params.shot_rotation = -90.0f;
    params.shot_height = 0.85f;
    Rand rand(1, RngStreamKey{});
    combat::ce::launch(world, bullet, params, rand);
    for (int i = 0; i < 80 && !bullet.destroyed && !stop(); ++i) sim.tick();
  }
  void fire_along_row() {
    Thing& bullet = make_thing(world, &pack->get<ThingDef>("Bullet_556x45mmNATO_FMJ"));
    spawn(world, bullet, {5, 10});
    combat::ce::CeLaunchParams params;
    params.launcher = launcher;
    params.origin = Vector2(5.5f, 10.5f);
    params.shot_rotation = -90.0f;
    params.shot_height = 0.85f;
    Rand rand(1, RngStreamKey{});
    combat::ce::launch(world, bullet, params, rand);
    for (int i = 0; i < 80 && !bullet.destroyed; ++i) sim.tick();
    REQUIRE(bullet.destroyed);
  }

  const JobDef* job_of(const Pawn& pawn) const { return pawn.ai.cur_job ? pawn.ai.cur_job->def : nullptr; }
  const JobDef& job(std::string_view name) const { return pack->get<JobDef>(name); }
};

}  // namespace

TEST_CASE("ce suppression: a drafted colonist of the game's AI runs for the sandbags' cover once suppressed") {
  CeSuppressionFight fight;
  Pawn& colonist = fight.spawn_rifleman({20, 12});
  Thing& sandbags = make_thing(fight.world, &fight.pack->get<ThingDef>("Sandbags"), &fight.pack->get<ThingDef>("Steel"));
  fight.sim.spawn(sandbags, {19, 13});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), colonist, true);
  fight.sim.tick();
  REQUIRE(fight.job_of(colonist) == &fight.job("Wait_Combat"));
  fight.fire_along_row();
  fight.fire_along_row();
  CHECK(!combat::ce::suppressable_state(colonist).is_suppressed);
  CHECK(fight.job_of(colonist) == &fight.job("Wait_Combat"));
  // The third bullet suppresses it (84 above 71.889); Settings.suppressionCausesRunning
  // sends even a drafted pawn to the best cover within 10 cells of the
  // suppressor at (5, 10). GetCellCoverRatingForPawn: its own cell rates 0
  // (no cover toward the fire, no danger off rows 9 to 11), so
  // GetCoverPositionFrom searches its region and the next two rings. Every
  // other cell pays 5 times the daylight's combat glow G, twice its walk and
  // gains half the distance it puts between itself and the fire. (20, 13)
  // has the sandbags (fillPercent 0.6) one step toward the fire: crouched to
  // 0.6 + 0.16 (the 0.15 a pawn shows over cover and 0.01), 10 * (1 - 0.16)
  // = 8.4; 8.4 - 2 * 1 + 0.5 * 0.16 - 5G = 6.48 - 5G. (21, 13) has them on the
  // first quarter of its line to the fire (GenSightCE.PartialLineOfSights to
  // (17, 12)): 10 * 0.6 / 0.61 (its lowest crouch, 0.45 + 0.16) = 9.84;
  // 9.84 - 2 * 1.414 + 0.5 * 1.146 - 5G = 7.58 - 5G, the best, and above 0
  // as G is at most 1.
  fight.fire_along_row([&] { return combat::ce::suppressable_state(colonist).is_suppressed; });
  const CompSuppressableState& comp = combat::ce::suppressable_state(colonist);
  CHECK(comp.is_suppressed);
  REQUIRE(colonist.ai.cur_job.has_value());
  const Job& run = *colonist.ai.cur_job;
  CHECK(run.def == &fight.job("RunForCover"));
  CHECK(run.locomotion_urgency == LocomotionUrgency::Sprint);
  CHECK(run.player_forced);
  const Cell cover = run.target_a.cell;
  CHECK_EQ(cover, Cell(21, 13));
  // It starts running at once (JobDriver_Goto), and arrives.
  for (int i = 0; i < 120 && colonist.position != cover; ++i) fight.sim.tick();
  CHECK_EQ(colonist.position, cover);
}

TEST_CASE("ce suppression: in the open a suppressed pawn crouch-walks, then hunkers and holds its fire until the "
          "hunker ends") {
  CeSuppressionFight fight;
  Pawn& colonist = fight.spawn_rifleman({20, 12});
  Thing& wall = make_thing(fight.world, &fight.pack->get<ThingDef>("Wall"), &fight.pack->get<ThingDef>("BlocksGranite"));
  fight.sim.spawn(wall, {30, 16});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), colonist, true);
  fight.sim.tick();
  // No cell within 10 rates above the colonist's own (no cover anywhere):
  // GetRunForCoverJob gives nothing, so the suppressed pawn crouch-walks
  // until it hunkers, at the 26th bullet's 728 (ten times 71.889 is 718.89).
  for (int i = 0; i < 25; ++i) fight.fire_along_row();
  const CompSuppressableState& comp = combat::ce::suppressable_state(colonist);
  CHECK(comp.is_suppressed);
  CHECK(comp.is_crouch_walking);
  CHECK(fight.job_of(colonist) == &fight.job("Wait_Combat"));
  // The bullets keep it suppressed: the decay waits 30 ticks after each.
  CHECK(comp.current_suppression > 600.0f);
  fight.fire_along_row();
  REQUIRE(fight.job_of(colonist) == &fight.job("HunkerDown"));
  const int hunker_start = colonist.ai.cur_job->start_tick;
  // JobDriver_HunkerDown stands the pawn for 10 + RoundToInt(60 / Max(0.6,
  // MoveSpeed - 1.25)) ticks: crouch walking, MoveSpeed is 4.6 * 0.67 =
  // 3.082, so 10 + RoundToInt(32.75) = 43; then it lies down.
  CHECK_NEAR(fight.world.stats->stat_value(colonist, stats::StatDefOf::of(*fight.pack).move_speed, true), 3.082f,
             1e-4f);
  CHECK(colonist.ai.posture == PawnPosture::Standing);
  // An order to shoot the wall waits behind the hunker (HunkerDown is not
  // player interruptible, so TryTakeOrderedJob queues the order).
  Job shoot = make_job(fight.sim.ai(), fight.job("AttackStatic"), LocalTarget(&wall));
  shoot.verb_to_use = *combat::try_get_attack_verb(fight.world, colonist, &wall);
  REQUIRE(try_take_ordered_job(fight.world, fight.sim.ai(), colonist, std::move(shoot)));
  CHECK(fight.job_of(colonist) == &fight.job("HunkerDown"));
  CHECK_EQ(colonist.ai.job_queue.size(), std::size_t{1});
  int laid_down_at = -1;
  int hunker_end = -1;
  bool fired_while_hunkered = false;
  for (int i = 0; i < 600 && hunker_end < 0; ++i) {
    fight.sim.tick();
    if (laid_down_at < 0 && colonist.ai.posture == PawnPosture::LayingOnGroundNormal) laid_down_at = fight.world.tick();
    if (fight.job_of(colonist) == &fight.job("HunkerDown")) {
      fired_while_hunkered = fired_while_hunkered || colonist.combat.stance.kind == StanceKind::Warmup;
    } else {
      hunker_end = fight.world.tick();
    }
  }
  CHECK_EQ(laid_down_at - hunker_start, 43);
  CHECK(!fired_while_hunkered);
  // The hunker lasts its hunkeringMinDuration 240 ticks and ends at the
  // first 60-tick check after: the suppression decayed to 0 by then (728 / 4
  // = 182 ticks after the 30-tick wait), so IsHunkering fails once
  // ticksHunkered reaches 240.
  REQUIRE(hunker_end > 0);
  CHECK(hunker_end - hunker_start >= combat::ce::kHunkeringMinDuration);
  CHECK(hunker_end - hunker_start <= combat::ce::kHunkeringMinDuration + 43 + 60 + 2);
  CHECK(!comp.is_suppressed);
  // A job ending Succeeded gives a pawn not moving a 1-tick
  // Wait_MaintainPosture (Pawn_JobTracker.EndCurrentJob), then the queued
  // order starts and the colonist shoots.
  CHECK(fight.job_of(colonist) == &fight.job("Wait_MaintainPosture"));
  fight.sim.tick();
  CHECK(fight.job_of(colonist) == &fight.job("AttackStatic"));
  bool fired = false;
  for (int i = 0; i < 300 && !fired; ++i) {
    fight.sim.tick();
    for (const auto& thing : fight.world.things()) {
      if (thing->projectile_ce.has_value() && thing->projectile_ce->launcher == &colonist) fired = true;
    }
  }
  CHECK(fired);
}

TEST_CASE("ce suppression: a pawn an insert drives is not sent running for cover, and still hunkers") {
  const auto driven = std::make_shared<ThingId>(kNoThing);
  CeSuppressionFight fight(driving(driven));
  Pawn& colonist = fight.spawn_rifleman({20, 12});
  *driven = colonist.id;
  Thing& sandbags = make_thing(fight.world, &fight.pack->get<ThingDef>("Sandbags"), &fight.pack->get<ThingDef>("Steel"));
  fight.sim.spawn(sandbags, {19, 13});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), colonist, true);
  fight.sim.tick();
  REQUIRE(fight.sim.think_trees().externally_driven(fight.world, fight.sim.ai(), colonist));
  // The same three bullets as beside the sandbags above: suppressed, but the
  // run for cover is the controller's to choose, so it crouch-walks.
  for (int i = 0; i < 3; ++i) fight.fire_along_row();
  CHECK(combat::ce::suppressable_state(colonist).is_suppressed);
  CHECK(fight.job_of(colonist) == &fight.job("Wait_Combat"));
  CHECK(combat::ce::suppressable_state(colonist).is_crouch_walking);
  // GetRunForCoverJob itself still finds the cover.
  const std::optional<Job> run = get_run_for_cover_job(fight.world, fight.sim.ai(), colonist);
  REQUIRE(run.has_value());
  CHECK(run->def == &fight.job("RunForCover"));
  // Hunkering is the state's own penalty: at the 26th bullet it hunkers.
  for (int i = 0; i < 23; ++i) fight.fire_along_row();
  CHECK(fight.job_of(colonist) == &fight.job("HunkerDown"));
}

TEST_CASE("ce suppression: CE's suppression think nodes built from specs react as their C# does") {
  CeSuppressionFight fight;
  Pawn& colonist = fight.spawn_rifleman({20, 12});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), colonist, true);
  fight.sim.tick();
  const auto node = [&](std::string_view json) {
    return make_think_node(*fight.pack, think_node_spec_from_json(json));
  };
  const auto suppressed_react = node(
      R"({"@Class": "ThinkNode_ConditionalSuppressed",
          "subNodes": [{"@Class": "JobGiver_ReactToSuppression"}]})");
  const auto hunkering_hunker = node(
      R"({"@Class": "ThinkNode_ConditionalHunkering",
          "subNodes": [{"@Class": "JobGiver_HunkerDown"}]})");
  // Not suppressed: neither condition holds.
  CHECK(!suppressed_react->try_issue_job_package(fight.world, fight.sim.ai(), colonist, {}).is_valid());
  CHECK(!hunkering_hunker->try_issue_job_package(fight.world, fight.sim.ai(), colonist, {}).is_valid());
  for (int i = 0; i < 26; ++i) fight.fire_along_row();
  REQUIRE(combat::ce::is_hunkering(fight.world, colonist));
  // Hunkering in the open: ReactToSuppression finds no cover and gives
  // HunkerDown with checkOverrideOnExpire; JobGiver_HunkerDown HunkerDown on
  // the pawn's standable cell.
  const ThinkResult react = suppressed_react->try_issue_job_package(fight.world, fight.sim.ai(), colonist, {});
  REQUIRE(react.is_valid());
  CHECK(react.job->def == &fight.job("HunkerDown"));
  CHECK(react.job->check_override_on_expire);
  CHECK_EQ(react.job->target_a.thing, static_cast<Thing*>(&colonist));
  const ThinkResult hunker = hunkering_hunker->try_issue_job_package(fight.world, fight.sim.ai(), colonist, {});
  REQUIRE(hunker.is_valid());
  CHECK(hunker.job->def == &fight.job("HunkerDown"));
  CHECK(!hunker.job->check_override_on_expire);
}

TEST_CASE("ce suppression: a shell-shocked pawn lies down and a frenzied one fights") {
  CeSuppressionFight fight;
  Pawn& colonist = fight.spawn_rifleman({20, 12});
  fight.sim.start();
  fight.sim.tick();
  // MentalStateCritical's ShellShock branch: JobGiver_KeepLyingDown gives
  // LayDown on the pawn's cell; Toils_LayDown lays it on the ground and draws
  // applyBedThoughtsTick in [2500, 10000) ticks ahead.
  REQUIRE(try_start_mental_state(fight.world, fight.sim.ai(), colonist, fight.pack->get<MentalStateDef>("ShellShock")));
  fight.sim.run(2);
  REQUIRE(fight.job_of(colonist) == &fight.job("LayDown"));
  CHECK_EQ(colonist.ai.cur_job->target_a.cell, Cell(20, 12));
  CHECK(colonist.ai.posture == PawnPosture::LayingOnGroundNormal);
  const int apply_tick = colonist.ai.mind.apply_bed_thoughts_tick;
  CHECK(apply_tick >= fight.world.tick() - 2 + 2500);
  CHECK(apply_tick < fight.world.tick() + 10000);
  // The 211-tick override checks keep the job: the laying pawn's
  // KeepLyingDown returns its current job.
  const int load_id = colonist.ai.cur_job->load_id;
  fight.sim.run(500);
  REQUIRE(colonist.ai.cur_job.has_value());
  CHECK_EQ(colonist.ai.cur_job->load_id, load_id);
  // A Wander_OwnRoom break never starts in a fight: no pawn owns a bed.
  CHECK(!try_start_mental_state(fight.world, fight.sim.ai(), colonist,
                                fight.pack->get<MentalStateDef>("Wander_OwnRoom")));
}

TEST_CASE("ce suppression: in a rifle fight of the game's AI pawns are suppressed and run for cover or hunker") {
  // Three raiders on LordJob_AssaultColony against two defenders on
  // LordJob_DefendPoint, every pawn with an assault rifle firing 5.56mm FMJ
  // in the modes CE's fire selection picks for each cast: the bullets that
  // fly past pawns suppress them, and the suppressed ones take CE's
  // reactions. A fight's course follows its seed (some end before anyone
  // reacts); in this one a pawn is pinned past the hunker threshold. The
  // riflemen carry their rounds and CE's load (CompInventory's bulk against
  // CarryBulk) weighs on their aim.
  CeSuppressionFight fight({}, 7);
  Faction& outlanders = fight.world.make_faction(&fight.pack->get<FactionDef>("OutlanderCivil"), "Outlanders");
  set_relation(outlanders, *fight.pirates, -100, FactionRelationKind::Hostile);
  set_relation(outlanders, *fight.colony, 0, FactionRelationKind::Neutral);
  const auto rifleman = [&](const Faction* faction, Cell cell) -> Pawn& { return fight.spawn_armed(faction, cell); };
  std::vector<Pawn*> raiders;
  std::vector<Pawn*> defenders;
  for (const Cell cell : {Cell(3, 6), Cell(3, 10), Cell(3, 14)}) raiders.push_back(&rifleman(fight.pirates, cell));
  for (const Cell cell : {Cell(36, 8), Cell(36, 12)}) defenders.push_back(&rifleman(&outlanders, cell));
  fight.sim.start();
  make_lord(fight.world, fight.sim.ai(), *fight.pirates,
            std::make_unique<LordJob_AssaultColony>(fight.pirates, false, true, false, false, false), raiders);
  make_lord(fight.world, fight.sim.ai(), outlanders, std::make_unique<LordJob_DefendPoint>(Cell(35, 10)), defenders);
  int suppressed_ticks = 0;
  int reaction_ticks = 0;
  for (int i = 0; i < 4000; ++i) {
    fight.sim.tick();
    for (const auto& thing : fight.world.things()) {
      const Pawn* pawn = as_pawn(*thing);
      if (pawn == nullptr || !pawn->spawned || !combat::ce::suppressable(*pawn)) continue;
      if (combat::ce::suppressable_state(*pawn).is_suppressed) ++suppressed_ticks;
      const JobDef* job = fight.job_of(*pawn);
      if (job == &fight.job("RunForCover") || job == &fight.job("HunkerDown")) ++reaction_ticks;
    }
  }
  CHECK(suppressed_ticks > 0);
  CHECK(reaction_ticks > 0);
}

TEST_CASE("ce suppression: a suppressed raider asks a teammate with a smoke grenade for cover, never a driven one") {
  // SuppressionUtility.TryRequestHelp, every 120 hash ticks while the pawn is
  // suppressed and at most every 2400: the first teammate within 8 cells not
  // on a tactical job, carrying a smoke grenade, suppressed no more and in
  // sight throws it at the pawn's cell (OpportunisticAttack). CE asks only
  // for pawns that are not the player's; a pawn a controller drives counts
  // as the player's (WorldListener::externally_driven), neither asking nor
  // asked.
  const auto helped = [](int driven_pawn) {
    auto driven = std::make_shared<ThingId>(kNoThing);
    CeSuppressionFight fight(driving(driven));
    Pawn& requester = fight.spawn_armed(fight.pirates, {20, 12});
    Pawn& helper = fight.spawn_armed(fight.pirates, {21, 14});
    Thing& smoke = make_thing(fight.world, &fight.pack->get<ThingDef>("CE_Weapon_GrenadeSmoke"));
    smoke.stack_count = 2;
    combat::ce::inventory_add(fight.world, helper, smoke);
    if (driven_pawn == 1) *driven = requester.id;
    if (driven_pawn == 2) *driven = helper.id;
    fight.sim.start();
    // Past the cooldown, as long after the start of a game.
    combat::ce::suppressable_state(requester).last_help_request_at = -combat::ce::kHelpRequestCooldown - 1;
    const JobDef& opportunistic = fight.job("OpportunisticAttack");
    for (int tick = 0; tick < 240 && fight.job_of(helper) != &opportunistic; ++tick) {
      // Bullets flying past from the colony's side keep it suppressed.
      if (!combat::ce::suppressable_state(requester).is_suppressed) {
        combat::ce::add_suppression(fight.world, requester, 60.0f, requester.position + Cell{-10, 0});
      }
      REQUIRE(combat::ce::suppressable_state(requester).is_suppressed);
      fight.sim.tick();
    }
    return fight.job_of(helper) == &opportunistic;
  };
  CHECK(helped(0));
  CHECK(!helped(1));
  CHECK(!helped(2));
}

TEST_CASE("ce suppression: a suppressed raider in a jump's flyer asks for help off the map, and the flyer ticks it "
          "twice on the next tick") {
  // CompSuppressable.CompTickInterval runs for the pawn a PawnFlyer holds. On
  // the request's 120 hash ticks TryRequestHelp reads the pawn's null Map,
  // and the NullReferenceException ends the flyer's DoTick in TickList.Tick's
  // catch: the request's cooldown has started and nobody is asked, the
  // pawn's TickInterval stops there (Thing.DoTick keeps its tickDelta), and
  // the flyer's Thing.tmpHolders keep their entries, so its next pass ticks
  // the pawn twice. The flight goes on and the pawn lands.
  CeSuppressionFight fight;
  Pawn& jumper = fight.spawn_armed(fight.pirates, {4, 10});
  fight.sim.start();
  int request_tick = fight.world.tick() + 10;
  while (!gen::is_hash_interval_tick(request_tick, jumper.id, 120)) ++request_tick;
  fight.sim.run(request_tick - 5 - fight.world.tick());
  // Suppressed with its decay a long way off, it jumps across the map (an
  // ability's jump, with no pack) in a flight spanning the request's tick.
  CompSuppressableState& comp = combat::ce::suppressable_state(jumper);
  comp.is_suppressed = true;
  comp.current_suppression = 5.0f;
  comp.ticks_until_decay = 1000;
  REQUIRE(combat::do_jump(fight.world, jumper, LocalTarget(Cell{34, 10}), nullptr));
  const Thing* flyer = combat::flyer_of(jumper);
  REQUIRE(flyer != nullptr);
  REQUIRE(flyer->pawn_flyer->ticks_flight_time > 20);
  fight.sim.run(request_tick - 1 - fight.world.tick());
  const int until_decay = comp.ticks_until_decay;
  CHECK_EQ(jumper.tick_delta, 0);

  fight.sim.tick();
  CHECK_EQ(comp.last_help_request_at, request_tick);
  CHECK_EQ(comp.ticks_until_decay, until_decay - 1);
  CHECK_EQ(jumper.tick_delta, 1);
  fight.sim.tick();
  // TickInterval(2) with the kept delta, then TickInterval(1).
  CHECK_EQ(comp.ticks_until_decay, until_decay - 4);
  CHECK_EQ(jumper.tick_delta, 0);
  fight.sim.tick();
  CHECK_EQ(comp.ticks_until_decay, until_decay - 5);
  for (int i = 0; i < 400 && !jumper.spawned; ++i) fight.sim.tick();
  CHECK(jumper.spawned);
  CHECK_EQ(jumper.position, (Cell{34, 10}));
}

namespace {

// IsHunkering's way in (CompSuppressable.IsHunkering's repair, ai's
// clear_current_job): the driven rifleman hunkers in a HunkerDown job after
// 26 bullets, a blow's melee cooldown (a Wait_Combat pawn's auto-attack set
// off as its HunkerDown started, through StartJob's CancelBusyStanceHard)
// leaves it unable to react, and the next bullet's AddSuppression zeroes its
// suppression while its hunker counter still runs: IsHunkering then repairs
// it.
struct HunkerRepair {
  std::shared_ptr<ThingId> driven = std::make_shared<ThingId>(kNoThing);
  CeSuppressionFight fight{driving(driven)};
  Pawn& colonist;
  CompSuppressableState* comp = nullptr;

  HunkerRepair() : colonist(fight.spawn_rifleman({20, 12})) {
    *driven = colonist.id;
    fight.sim.start();
    set_drafted(fight.world, fight.sim.ai(), colonist, true);
    fight.sim.tick();
    for (int i = 0; i < 26; ++i) fight.fire_along_row();
    REQUIRE(fight.job_of(colonist) == &fight.job("HunkerDown"));
    comp = &combat::ce::suppressable_state(colonist);
    REQUIRE(comp->ticks_hunkered > 0);
  }

  // Runs to the next of the pawn's 120 hash ticks, where its
  // CompTacticalManager's interval tick reads its job.
  void run_to_tactical_tick() {
    int tick = fight.world.tick() + 1;
    while (!gen::is_hash_interval_tick(tick, colonist.id, 120)) ++tick;
    fight.sim.run(tick - fight.world.tick());
    REQUIRE(fight.job_of(colonist) == &fight.job("HunkerDown"));
    REQUIRE(comp->is_suppressed);
  }

  // The blow's cooldown, then the bullet that finds the pawn unable to react.
  void lose_suppression(int cooldown_ticks) {
    const std::optional<VerbRef> melee = combat::try_get_melee_verb(fight.world, colonist, nullptr);
    REQUIRE(melee.has_value());
    Stance blow;
    blow.kind = StanceKind::Cooldown;
    blow.ticks_left = cooldown_ticks;
    blow.started_tick = fight.world.tick();
    blow.verb = *melee;
    colonist.combat.stance = blow;
    REQUIRE(!combat::ce::can_react_to_suppression(fight.world, colonist));
    fight.fire_along_row([&] { return !comp->is_suppressed; });
    REQUIRE(!comp->is_suppressed);
    REQUIRE(comp->current_suppression == 0.0f);
    REQUIRE(comp->ticks_hunkered > 0);
  }

  // The cleared job: still the current job, every field at Job.Clear's value.
  void check_cleared() const {
    REQUIRE(colonist.ai.cur_job.has_value());
    CHECK(cur_job_cleared(colonist));
    const Job& cleared = *colonist.ai.cur_job;
    CHECK_EQ(cleared.load_id, -1);
    CHECK(!cleared.target_a.is_valid());
    CHECK_EQ(cleared.start_tick, -1);
    CHECK_EQ(cleared.expiry_interval, -1);
    CHECK(cleared.job_giver == nullptr);
    CHECK(!cleared.cached_driver);
  }
};

DamageInfo bullet_damage(const DataPack& pack) {
  DamageInfo dinfo;
  dinfo.def = &pack.get<DamageDef>("Bullet");
  dinfo.amount = 1.0f;
  return dinfo;
}

}  // namespace

TEST_CASE("ce suppression: IsHunkering's repair clears the HunkerDown job in place, its driver loses it, and the pawn "
          "keeps the cleared job until a new one starts") {
  HunkerRepair repair;
  Pawn& colonist = repair.colonist;
  game::Simulation& sim = repair.fight.sim;
  World& world = repair.fight.world;
  repair.run_to_tactical_tick();
  const int tactical_tick = world.tick();
  repair.lose_suppression(20);
  // The repair: no suppression, no hunker, the job cleared (Job.Clear).
  CHECK(!combat::ce::is_hunkering(world, colonist));
  CHECK_EQ(repair.comp->ticks_hunkered, 0);
  repair.check_cleared();
  // No Job.GetCachedDriver ran for the job since StartJob made its driver,
  // Job.lastJobDriverMade: that driver loses the job. The tracker still
  // holds it, without a toil.
  const std::shared_ptr<JobDriver> driver = colonist.ai.cur_driver;
  REQUIRE(driver != nullptr);
  CHECK(driver->held());
  CHECK(!driver->current());
  CHECK(driver->cur_toil() == nullptr);

  // The cleared job's reads raise the game's NullReferenceException:
  // EndCurrentJob (collideWithPawns reads the def), IsCurrentJobPlayerInterruptible
  // (every player order), Notify_DamageTaken past its own checks, and
  // TraverseParms.For of the pawn (Job.GetCachedDriver makes a driver of the
  // null def), which an observer's read leaves out. None ends the job.
  CHECK_THROWS_AS(end_current_job(world, sim.ai(), colonist, JobCondition::InterruptForced), GameNullReference);
  CHECK_THROWS_AS(is_current_job_player_interruptible(world, colonist), GameNullReference);
  CHECK_THROWS_AS(jobs_notify_damage_taken(world, sim.ai(), colonist, bullet_damage(*repair.fight.pack)),
                  GameNullReference);
  CHECK_THROWS_AS(TraverseParms::for_pawn(world, colonist), GameNullReference);
  {
    const World::ObserverReads observer(world);
    static_cast<void>(TraverseParms::for_pawn(world, colonist));
  }
  repair.check_cleared();

  // While the blow's cooldown lasts the driver's tick leaves it waiting for
  // no next toil, so its interval tick reads the missing toil: its catch's
  // error recover job ends the job, EndCurrentJob raises again, and the tick
  // list's catch ends the pawn's tick before Thing.DoTick resets its tick
  // delta, which grows by one a tick.
  CHECK_EQ(colonist.tick_delta, 0);
  sim.tick();
  CHECK_EQ(colonist.tick_delta, 1);
  sim.tick();
  CHECK_EQ(colonist.tick_delta, 2);
  repair.check_cleared();
  for (int i = 0; i < 30 && colonist.combat.stance.busy(); ++i) sim.tick();
  REQUIRE(!colonist.combat.stance.busy());
  // Mobile again, the driver's tick readies the next toil it cannot start,
  // and the interval tick returns at once.
  CHECK(colonist.ai.driver.want_begin_next_toil);
  CHECK_EQ(colonist.tick_delta, 0);
  repair.check_cleared();
  // CompTacticalManager's interval tick reads the cleared job's def on its
  // next 120 hash tick. Thing.DoTick keeps the tick delta, so the next
  // interval tick (delta 2) takes that hash tick in again while the hashed
  // tick is not negative (IsHashIntervalTick's Math.Abs of the remainder).
  sim.run(tactical_tick + 119 - world.tick());
  CHECK_EQ(colonist.tick_delta, 0);
  sim.tick();
  CHECK_EQ(colonist.tick_delta, 1);
  const bool again = gen::is_hash_interval_tick(world.tick() + 1, colonist.id, 120, 2);
  sim.tick();
  CHECK_EQ(colonist.tick_delta, again ? 2 : 0);
  repair.check_cleared();

  // A job StartJob starts replaces it: the bullets suppress the pawn, which
  // can react again, until AddSuppression starts a new HunkerDown.
  for (int i = 0; i < 40 && cur_job_cleared(colonist); ++i) repair.fight.fire_along_row();
  REQUIRE(!cur_job_cleared(colonist));
  CHECK(repair.fight.job_of(colonist) == &repair.fight.job("HunkerDown"));
  CHECK(colonist.ai.cur_job->load_id >= 0);
  CHECK(colonist.ai.cur_driver->current());
  sim.tick();
  CHECK_EQ(colonist.tick_delta, 0);
}

TEST_CASE("ce suppression: a HunkerDown job given a cached driver since it started keeps its driver through "
          "Job.Clear, which tries to end it each tick and ends the pawn's tick there") {
  HunkerRepair repair;
  Pawn& colonist = repair.colonist;
  game::Simulation& sim = repair.fight.sim;
  World& world = repair.fight.world;
  // TraverseParms.For of the pawn (any reachability or path query of it)
  // makes the job's cached driver, from then on Job.lastJobDriverMade.
  static_cast<void>(TraverseParms::for_pawn(world, colonist));
  CHECK(colonist.ai.cur_job->cached_driver);
  CHECK(!colonist.ai.cur_job->current_driver_made_last);
  repair.lose_suppression(20);
  CHECK(!combat::ce::is_hunkering(world, colonist));
  repair.check_cleared();
  // Job.Clear nulls the cached driver's job: the current driver keeps the
  // cleared one and its toil.
  const std::shared_ptr<JobDriver> driver = colonist.ai.cur_driver;
  REQUIRE(driver != nullptr);
  CHECK(driver->current());
  CHECK(driver->cur_toil() != nullptr);
  // Each tick DriverTick's FailOnDespawnedOrNull of target A (now invalid)
  // ends the job: EndCurrentJob raises, CheckCurrentToilEndOrFail's catch and
  // then DriverTick's start the error recover job, whose EndCurrentJob raises
  // again, and the tick list's catch ends the pawn's Tick at its job tracker:
  // no TickInterval (the tick delta stays) while the stances still tick.
  const int cooldown = colonist.combat.stance.ticks_left;
  sim.tick();
  CHECK_EQ(colonist.tick_delta, 0);
  CHECK_EQ(colonist.combat.stance.ticks_left, cooldown - 1);
  sim.tick();
  CHECK_EQ(colonist.tick_delta, 0);
  repair.check_cleared();
  CHECK(colonist.ai.cur_driver == driver);
  // AddSuppression's new HunkerDown replaces it once the pawn can react.
  for (int i = 0; i < 40 && cur_job_cleared(colonist); ++i) repair.fight.fire_along_row();
  REQUIRE(!cur_job_cleared(colonist));
  CHECK(repair.fight.job_of(colonist) == &repair.fight.job("HunkerDown"));
}
