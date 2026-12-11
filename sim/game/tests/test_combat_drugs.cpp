// The explicit combat drug use through the Simulation (ai/drugs.hpp): the
// combat drugs a pawn carries in a stable order, their description, the
// legality query against the use path (the gear tab's consume button,
// FoodUtility.IngestFromInventoryNow), the Ingest job's chew time and the
// high it gives (GoJuice's GoJuiceHigh), the time left on the high
// (health's drug_buff_ticks_left), an Ingest suspended with the dose in the
// hands and resumed from the ground (JobDriver_Ingest's pickup), and the
// vanilla Lord duty's drug step, which is unchanged.
//
// The numbers come from Core's Drugs defs: GoJuice (baseIngestTicks 80,
// useEatingSpeedStat false, GoJuiceHigh at severity 0.5 with severityPerDay
// -0.75, painFactor 0.1, Moving +0.5) and Yayo (baseIngestTicks 150); both are
// isCombatEnhancingDrug, and DrugBase sets defaultNumToIngestAtOnce 1.

#include <string_view>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/ai.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/drugs.hpp"
#include "rwsim/ai/job_drivers.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/drugs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

// Pawn_InventoryTracker.innerContainer.TryAdd of a new stack.
Thing& carry(Fight& fight, Pawn& pawn, std::string_view drug, int count) {
  Thing& stack = make_thing(fight.world, &fight.def(drug));
  stack.stack_count = count;
  pawn.inventory.push_back(&stack);
  stack.holder = &pawn;
  return stack;
}

const HediffRecord* high_of(const Fight& fight, const Pawn& pawn) {
  return health::first_hediff_of_def(pawn, fight.pack->get<HediffDef>("GoJuiceHigh"));
}

}  // namespace

TEST_CASE("combat drugs: a controller's go-juice is the player's ordered Ingest job, 80 ticks to a 0.5 high") {
  Fight fight;
  Pawn& pawn = fight.make_human(fight.colony);
  Thing& juice = carry(fight, pawn, "GoJuice", 2);
  carry(fight, pawn, "Yayo", 1);
  carry(fight, pawn, "WakeUp", 1);
  fight.sim.spawn(pawn, Cell(5, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  fight.sim.run(2);
  const ThingDef& go_juice = fight.def("GoJuice");
  const ThingDef& yayo = fight.def("Yayo");
  const ThingDef& wake_up = fight.def("WakeUp");

  // The combat drugs in inventory order; wake-up is no combat drug
  // (isCombatEnhancingDrug unset).
  CHECK(usable_drugs(pawn) == (std::vector<const ThingDef*>{&go_juice, &yayo}));
  const std::optional<DrugInfo> info = drug_info(fight.world, pawn, go_juice);
  REQUIRE(info.has_value());
  CHECK_EQ(info->carried_count, 2);
  CHECK_EQ(info->ingest_ticks, 80);
  REQUIRE(info->high != nullptr);
  CHECK_EQ(info->high->def_name, "GoJuiceHigh");
  CHECK_EQ(drug_info(fight.world, pawn, yayo)->ingest_ticks, 150);
  CHECK(!drug_info(fight.world, pawn, wake_up).has_value());
  CHECK(drug_use_refusal(fight.world, pawn, wake_up) == DrugRefusal::NoneCarried);
  CHECK(drug_use_refusal(fight.world, pawn, fight.def("Flake")) == DrugRefusal::NoneCarried);
  CHECK_EQ(health::drug_buff_ticks_left(fight.world, pawn), 0);

  // FoodUtility.IngestFromInventoryNow: an Ingest job of the stack, count
  // min(2, defaultNumToIngestAtOnce 1), taken as an order.
  REQUIRE(drug_use_refusal(fight.world, pawn, go_juice) == DrugRefusal::None);
  const int ordered = fight.world.tick();
  REQUIRE(use_drug(fight.world, fight.sim.ai(), pawn, go_juice) == DrugRefusal::None);
  REQUIRE(Fight::job_name(pawn) == "Ingest");
  CHECK_EQ(pawn.ai.cur_job->count, 1);
  // Toils_Misc.TakeItemFromInventoryToCarrier ran as the job started: one
  // dose split off the stack into the hands is the job's target now.
  REQUIRE(pawn.carried != nullptr);
  CHECK(pawn.ai.cur_job->target_a.thing == pawn.carried);
  CHECK(pawn.carried != &juice);
  CHECK_EQ(juice.stack_count, 1);
  CHECK(pawn.ai.cur_job->player_forced);
  // A drafted pawn takes the dose into its hands and chews where it stands:
  // Toils_Ingest.ChewIngestible's 80 ticks, then FinalizeIngest.
  int taken = -1;
  for (int i = 0; i < 100 && taken < 0; ++i) {
    fight.sim.tick();
    if (high_of(fight, pawn) != nullptr) taken = fight.world.tick();
  }
  CHECK_EQ(taken, ordered + 80);
  CHECK_EQ(pawn.position, Cell(5, 10));
  const HediffRecord* high = high_of(fight, pawn);
  REQUIRE(high != nullptr);
  // IngestionOutcomeDoer_GiveHediff: severity 0.5, no tolerance (GoJuice has
  // no tolerance hediff) and no body size division.
  CHECK_EQ(high->severity, 0.5f);
  // The stage: painFactor 0.1 and Moving +0.5.
  CHECK_EQ(health::capacity_level(fight.world, pawn, fight.pack->get<PawnCapacityDef>("Moving")), 1.5f);
  CHECK_EQ(juice.stack_count, 1);
  CHECK_EQ(drug_info(fight.world, pawn, go_juice)->carried_count, 1);
  CHECK(pawn.ai.mind.last_take_combat_enhancing_drug_tick == taken);

  // The time left on the high: 0.75 a day off in 200-tick hash interval
  // updates of 0.75 * 0.0033333334, about 200 of them (some 40000 ticks).
  const int left = health::drug_buff_ticks_left(fight.world, pawn);
  CHECK(left > 199 * 200);
  CHECK(left <= 201 * 200);
  fight.sim.run(left - 1);
  CHECK(high_of(fight, pawn) != nullptr);
  CHECK_EQ(health::drug_buff_ticks_left(fight.world, pawn), 1);
  fight.sim.tick();
  CHECK(high_of(fight, pawn) == nullptr);
  CHECK_EQ(health::drug_buff_ticks_left(fight.world, pawn), 0);
}

TEST_CASE("combat drugs: an Ingest suspended with the dose in hand drops it, and resumed picks it up and chews it") {
  Fight fight;
  Pawn& pawn = fight.make_human(fight.colony);
  Thing& juice = carry(fight, pawn, "GoJuice", 2);
  fight.sim.spawn(pawn, Cell(5, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  fight.sim.run(2);
  REQUIRE(use_drug(fight.world, fight.sim.ai(), pawn, fight.def("GoJuice")) == DrugRefusal::None);
  REQUIRE(Fight::job_name(pawn) == "Ingest");
  Thing* dose = pawn.carried;
  REQUIRE(dose != nullptr);
  fight.sim.run(20);
  REQUIRE(high_of(fight, pawn) == nullptr);

  // A StartJob that resumes the current job afterwards (the vomit's; Combat
  // Extended's reload is another): Ingest is suspendable, so it goes to the
  // front of the queue, and CleanupCurrentJob drops the dose, Ingest's
  // carryThingAfterJob being false.
  ai_on_vomit(fight.world, fight.sim.ai(), pawn);
  REQUIRE(Fight::job_name(pawn) == "Vomit");
  CHECK(pawn.carried == nullptr);
  CHECK(dose->spawned);
  REQUIRE(pawn.ai.job_queue.size() == 1u);
  CHECK(pawn.ai.job_queue.front().job.target_a.thing == dose);

  // Resumed after the vomit, the Ingest's dose is on the ground: not eaten
  // from the inventory, it is walked to (ClosestTouch) and picked up
  // (Toils_Ingest.PickupIngestible), then chewed its 80 ticks.
  int resumed = -1;
  for (int i = 0; i < 1000 && resumed < 0; ++i) {
    fight.sim.tick();
    if (Fight::job_name(pawn) == "Ingest") resumed = fight.world.tick();
  }
  REQUIRE(resumed >= 0);
  CHECK(!ingesting_from_inventory(pawn));
  int taken = -1;
  for (int i = 0; i < 200 && taken < 0; ++i) {
    fight.sim.tick();
    if (pawn.carried == dose) CHECK(!dose->spawned);
    if (high_of(fight, pawn) != nullptr) taken = fight.world.tick();
  }
  REQUIRE(taken >= 0);
  CHECK(taken - resumed >= 80);
  CHECK(dose->destroyed);
  CHECK(pawn.carried == nullptr);
  CHECK_EQ(juice.stack_count, 1);
  CHECK_EQ(high_of(fight, pawn)->severity, 0.5f);
  CHECK(pawn.ai.mind.last_take_combat_enhancing_drug_tick == taken);
}

TEST_CASE("combat drugs: a queued Ingest whose dropped dose was destroyed ends as its reservation fails") {
  Fight fight;
  Pawn& pawn = fight.make_human(fight.colony);
  carry(fight, pawn, "GoJuice", 1);
  fight.sim.spawn(pawn, Cell(5, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  fight.sim.run(2);
  REQUIRE(use_drug(fight.world, fight.sim.ai(), pawn, fight.def("GoJuice")) == DrugRefusal::None);
  Thing* dose = pawn.carried;
  REQUIRE(dose != nullptr);
  ai_on_vomit(fight.world, fight.sim.ai(), pawn);
  REQUIRE(dose->spawned);
  REQUIRE(pawn.ai.job_queue.size() == 1u);
  // The dropped dose is destroyed (a fire on the ground burns it) before the
  // vomit ends: the queued Ingest starts from the queue,
  // ReservationManager.CanReserve refuses a destroyed thing, and StartJob
  // ends it QueuedNoLongerValid.
  destroy(fight.world, *dose);
  for (int i = 0; i < 1000 && !pawn.ai.job_queue.empty(); ++i) fight.sim.tick();
  CHECK(pawn.ai.job_queue.empty());
  fight.sim.run(2);
  CHECK(Fight::job_name(pawn) != "Ingest");
  CHECK(Fight::job_name(pawn) != "Vomit");
  CHECK(high_of(fight, pawn) == nullptr);
}

TEST_CASE("combat drugs: the legality query refuses what the use path refuses, and nothing is ingested then") {
  Fight fight;
  Pawn& pawn = fight.make_human(fight.colony);
  carry(fight, pawn, "GoJuice", 1);
  fight.sim.spawn(pawn, Cell(5, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  const ThingDef& go_juice = fight.def("GoJuice");
  const auto check_refused = [&](DrugRefusal expected) {
    CHECK(drug_use_refusal(fight.world, pawn, go_juice) == expected);
    CHECK(use_drug(fight.world, fight.sim.ai(), pawn, go_juice) == expected);
    CHECK(Fight::job_name(pawn) != "Ingest");
  };
  // Downed (ITab_Pawn_Gear.CanControl).
  pawn.health.state = PawnHealthState::Down;
  check_refused(DrugRefusal::CasterUnable);
  pawn.health.state = PawnHealthState::Mobile;
  // A teetotaler (DrugDesire -1) and go-juice, which teetotalerCanConsume
  // does not allow (PawnUtility.CanTakeDrug).
  pawn.traits.push_back(TraitRecord{&fight.pack->get<TraitDef>("DrugDesire"), -1});
  check_refused(DrugRefusal::CannotTakeDrug);
  pawn.traits.clear();
  // Accepted, then none left.
  REQUIRE(use_drug(fight.world, fight.sim.ai(), pawn, go_juice) == DrugRefusal::None);
  fight.sim.run(100);
  CHECK(high_of(fight, pawn) != nullptr);
  CHECK(usable_drugs(pawn).empty());
  check_refused(DrugRefusal::NoneCarried);
}

TEST_CASE("combat drugs: the training command's UseAbility takes a carried drug") {
  Fight fight;
  Pawn& pawn = fight.make_human(fight.pirates);
  carry(fight, pawn, "Yayo", 1);
  fight.sim.spawn(pawn, Cell(5, 10));
  fight.sim.start();
  Command command;
  command.kind = CommandKind::UseAbility;
  command.drug = &fight.def("Yayo");
  CHECK(apply_command(fight.world, fight.sim.ai(), pawn, command));
  CHECK(Fight::job_name(pawn) == "Ingest");
  // Wake-up is no combat drug: refused.
  command.drug = &fight.def("WakeUp");
  CHECK(!apply_command(fight.world, fight.sim.ai(), pawn, command));
}

TEST_CASE("combat drugs: a vanilla raider still takes its go-juice through the assault duty") {
  Fight fight({30, 20}, 7);
  Pawn& raider = fight.raider(Cell(5, 10), "Gun_Autopistol");
  carry(fight, raider, "GoJuice", 1);
  fight.defender(Cell(25, 10), "Gun_Autopistol");
  fight.sim.start();
  fight.make_lords(Cell(25, 10));
  fight.sim.tick();
  // LordToil_AssaultColony's duty runs JobGiver_TakeCombatEnhancingDrug
  // first: the raider ingests at once.
  CHECK(Fight::job_name(raider) == "Ingest");
  CHECK_EQ(raider.ai.cur_job->count, 1);
  CHECK(!raider.ai.cur_job->player_forced);
  fight.sim.run(200);
  CHECK(high_of(fight, raider) != nullptr);
}
