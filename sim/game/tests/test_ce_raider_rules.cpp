// Combat Extended rules of a raider of the game's AI through the Simulation
// on the vanilla pack with the Combat Extended overlay: the fight-start
// convention (a cooldown CE starts at -1 and reads without a -1 guard starts
// long ago, so CompOpportunisticSwitch acts in the fight's first ticks as in
// a game that has been running); an archer out of arrows whose
// CompAmmoUser.TryPickupAmmo queues TryMakeReloadJob's null job (a bow has no
// magazine): ThinkNode_QueuedJob raises the game's NullReferenceException on
// it, which ThinkNode_Priority catches, so the archer thinks on past it,
// picks its arrows up and shoots; and a helper whose smoke grenade is thrown
// switching back to its gun while the opportunistic attack still runs, whose
// finish action equips the gun again before TrySwitchToWeapon's take. The
// numbers come from CE's C# (CombatExtended 1.6.7.4.0) and the CE pack.

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/ce_tactics.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

namespace ce = combat::ce;

Pawn& armed(Fight& fight, const Faction* faction, Cell cell, std::string_view weapon) {
  Pawn& pawn = fight.make_human(faction);
  Thing& gun = fight.equip(pawn, weapon);
  if (ce::has_ammo_user(gun)) ce::reset_ammo_count(fight.world, gun);
  fight.sim.spawn(pawn, cell);
  return pawn;
}

VerbRef weapon_verb(Fight& fight, Pawn& pawn) {
  for (const VerbRef ref : combat::available_verbs(fight.world, pawn)) {
    if (ref.source == VerbSource::Equipment) return ref;
  }
  throw std::logic_error("the pawn has no weapon verb");
}

bool on_job(const Pawn& pawn, const JobDef& def) { return pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def == &def; }

// A defend point holding the pawns where they stand (a pirate without a lord
// would leave the map).
void hold(Fight& fight, const std::vector<Pawn*>& pawns, Cell point) {
  make_lord(fight.world, fight.sim.ai(), *fight.pirates, std::make_unique<LordJob_DefendPoint>(point), pawns);
}

}  // namespace

TEST_CASE("ce fight start: a raider's opportunistic switch acts in the fight's first ticks, its cooldown long past") {
  Fight fight(game_test::ce_pack(), {40, 21}, 57);
  Pawn& raider = armed(fight, fight.pirates, {10, 10}, "Gun_AssaultRifle");
  Thing& frag = make_thing(fight.world, &fight.def("Weapon_GrenadeFrag"));
  frag.stack_count = 2;
  ce::inventory_add(fight.world, raider, frag);
  fight.sim.start();
  hold(fight, {&raider}, Cell(10, 10));
  Pawn& target = fight.make_human(fight.colony);
  fight.sim.spawn(target, raider.position + Cell(6, 0));
  set_drafted(fight.world, fight.sim.ai(), target, true);
  // CompOpportunisticSwitch.lastOpportunisticSwitch starts long ago
  // (kCeLongAgoTick), so OpportunisticallySwitchedRecently is false at once
  // and TryUseAOE rolls its 0.1 at the first cast checks, long before the
  // 1400 ticks a clock that started at 0 would have held it back.
  REQUIRE(fight.world.tick() < 10);
  const VerbRef verb = weapon_verb(fight, raider);
  int checks = 0;
  while (checks < 200 && ai_on_ce_try_start_cast_checks(fight.world, fight.sim.ai(), raider, verb,
                                                         LocalTarget(&target), LocalTarget(&target))) {
    ++checks;
  }
  CHECK(on_job(raider, fight.job("OpportunisticAttack")));
  CHECK(fight.world.tick() < 1400);
}

TEST_CASE("ce archer: picking arrows up queues a null reload job that the think tree passes over until StopAll") {
  Fight fight(game_test::ce_pack(), {40, 21}, 11);
  Pawn& archer = armed(fight, fight.pirates, {10, 10}, "Bow_Short");
  Thing& bow = *primary(archer);
  const ThingDef& arrow = fight.def("Ammo_Arrow_Stone");
  Thing& arrows = make_thing(fight.world, &arrow);
  arrows.stack_count = 10;
  fight.sim.spawn(arrows, Cell(13, 10));
  Pawn& target = fight.make_human(fight.colony);
  fight.sim.spawn(target, Cell(24, 10));
  fight.sim.start();
  hold(fight, {&archer}, Cell(10, 10));
  set_drafted(fight.world, fight.sim.ai(), target, true);
  REQUIRE(!ce::has_magazine(fight.world, bow));
  REQUIRE(ce::ammo_count_of_def(archer, arrow) == 0);
  // CompAmmoUser.TryStartReload of a bow that cannot fire: DoOutOfAmmoAction
  // finds no other weapon and picks rounds up: the stack three cells off is
  // not adjacent, so a TakeInventory job goes to it, and TryMakeReloadJob's
  // null for a gun without a magazine is queued first.
  ce::try_start_reload(fight.world, bow);
  REQUIRE(on_job(archer, fight.job("TakeInventory")));
  REQUIRE(!archer.ai.job_queue.empty());
  CHECK(archer.ai.job_queue.front().null_job());
  // Once the arrows are taken the job tracker thinks again; the queued job
  // node raises on the null job and the tree goes on, so the archer fights
  // with the arrows it took, the null job still queued.
  bool shot = false;
  for (int i = 0; i < 1500 && !shot; ++i) {
    fight.sim.tick();
    shot = std::ranges::any_of(fight.world.things(), [&](const auto& thing) {
      return thing->projectile_ce.has_value() && thing->projectile_ce->launcher == &archer;
    });
  }
  CHECK(shot);
  CHECK(ce::ammo_count_of_def(archer, arrow) > 0);
  REQUIRE(!archer.ai.job_queue.empty());
  CHECK(archer.ai.job_queue.front().null_job());
  // Pawn_JobTracker.StopAll clears the queue, the null job with it.
  stop_all(fight.world, fight.sim.ai(), archer);
  CHECK(archer.ai.job_queue.empty());
}

TEST_CASE("ce helper: switching back to the gun mid-attack drops it when the finish action's equip does not fit back") {
  Fight fight(game_test::ce_pack(), {40, 21}, 21);
  Pawn& raider = armed(fight, fight.pirates, {10, 10}, "Gun_AssaultRifle");
  Thing& rifle = *primary(raider);
  // Two smoke grenades: the job splits one off to throw, so its target A, the
  // stack left carried, outlives the throw (with one, FailOnDestroyedOrNull
  // ends the job as the throw uses it up).
  Thing& grenade = make_thing(fight.world, &fight.def("CE_Weapon_GrenadeSmoke"));
  grenade.stack_count = 2;
  ce::inventory_add(fight.world, raider, grenade);
  // A load far past what the raider can carry, so its rifle fits in no more.
  for (int i = 0; i < 4; ++i) {
    Thing& steel = make_thing(fight.world, &fight.def("Steel"));
    steel.stack_count = 75;
    ce::inventory_add(fight.world, raider, steel);
  }
  fight.sim.start();
  hold(fight, {&raider}, Cell(10, 10));
  // SuppressionUtility.TryRequestHelp's job: the smoke grenade at a cell,
  // one throw. Its first toil forces the rifle into the inventory.
  Job job = make_job(fight.sim.ai(), fight.job("OpportunisticAttack"), LocalTarget(&grenade), LocalTarget(Cell(16, 10)));
  job.max_num_static_attacks = 1;
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  start_job(fight.world, fight.sim.ai(), raider, std::move(job), params);
  REQUIRE(on_job(raider, fight.job("OpportunisticAttack")));
  REQUIRE(primary(raider) != &rifle);
  // The throw uses the split grenade up (Verb_ShootCEOneUse.SelfConsume, no
  // switch on an OpportunisticAttack job) while the job waits out the
  // cooldown.
  for (int i = 0; i < 300 && primary(raider) != nullptr; ++i) fight.sim.tick();
  REQUIRE(primary(raider) == nullptr);
  REQUIRE(on_job(raider, fight.job("OpportunisticAttack")));
  REQUIRE(ce::can_fit_in_inventory(fight.world, raider, rifle, true) <= 0);
  // JobGiver_TakeAndEquip's switch to the carried rifle: StopAll ends the job,
  // its finish action equips the rifle from the inventory, the rifle does not
  // fit back, MakeRoomFor drops it, and the take finds it gone:
  // AddEquipment(null)'s NullReferenceException, which the constant tree's
  // ThinkNode_Priority catches.
  CHECK_THROWS_AS(ce::try_switch_to_weapon(fight.world, raider, rifle), GameNullReference);
  CHECK(primary(raider) == nullptr);
  CHECK(rifle.spawned);
  CHECK(!on_job(raider, fight.job("OpportunisticAttack")));
}
