// The field tend through the Simulation (ai/tend.hpp): the drafted tend order
// (FloatMenuOptionProvider_DraftedTend, HealthAIUtility.FindBestMedicine)
// carried out by JobDriver_TendPatient, and under Combat Extended its
// Stabilize order (FloatMenuOptionProvider_Stabilize, Stabilization_Utility,
// JobDriver_Stabilize).
//
// The numbers come from the defs. MedicalTendSpeed: 1 x WorkSpeedGlobal (1)
// x SkillNeed_BaseBonus 0.4 + 0.06 per Medicine level x the Sight and
// Manipulation factors (1 for a healthy pawn): 1.0 at level 10, 0.52 at
// level 2. MedicalTendQuality: SkillNeed_BaseBonus 0.2 + 0.1 per level
// through the postProcessCurve (0,0) (1,1) (2,1.5) (4,2): 1.1 at level 10,
// 0.4 at level 2. A tend waits (int)(600 / MedicalTendSpeed) ticks, a
// stabilize (int)(60 / MedicalTendSpeed). Medicine: herbal MedicalPotency 0.6
// and MedicalQualityMax 0.7, industrial 1.0 and 1.0. Cut bleedRate 0.06, a
// tend holds until the wound heals (baseTendDurationHours -1); Torso and Leg
// bleed at 1 (1.5 under CE).

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/carry.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/tend.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

// A human of the faction with Medicine at the level, unspawned.
Pawn& medic(Fight& fight, const Faction* faction, int medicine) {
  Pawn& pawn = fight.make_human(faction);
  pawn.skills.push_back(SkillRecord{&fight.pack->get<SkillDef>("Medicine"), medicine});
  return pawn;
}

// A new stack in the pawn's inventory (ThingOwner.TryAdd; CE's patch updates
// the CompInventory).
Thing& carry(Fight& fight, Pawn& pawn, std::string_view def, int count) {
  Thing& stack = make_thing(fight.world, &fight.def(def));
  stack.stack_count = count;
  if (fight.world.ruleset() == Ruleset::CombatExtended) {
    combat::ce::inventory_add(fight.world, pawn, stack);
  } else {
    pawn.inventory.push_back(&stack);
    stack.holder = &pawn;
  }
  return stack;
}

const BodyPartRecord& part(const Pawn& pawn, std::string_view label) {
  for (const BodyPartRecord* record : health::body(pawn).all_parts) {
    if (record->custom_label == label || (record->custom_label.empty() && record->def->def_name == label)) {
      return *record;
    }
  }
  throw std::invalid_argument("no body part " + std::string(label));
}

// A Cut of the severity on the part; returns its load id.
int cut(Fight& fight, Pawn& pawn, std::string_view part_label, float severity) {
  const BodyPartRecord& target = part(pawn, part_label);
  HediffRecord injury = health::make_hediff(fight.world, pawn, fight.pack->get<HediffDef>("Cut"), &target);
  health::hediff_severity_set(fight.world, pawn, injury, severity);
  const int load_id = injury.load_id;
  health::add_hediff(fight.world, pawn, std::move(injury), &target);
  return load_id;
}

const HediffRecord& hediff_of(const Pawn& pawn, int load_id) { return *health::find_hediff(pawn, load_id); }

float stat(const Fight& fight, const Thing& thing, std::string_view name) {
  return fight.world.stats->stat_value(thing, fight.pack->get<StatDef>(name), true);
}

bool on_job(const Pawn& pawn, std::string_view def) {
  return pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def->def_name == def;
}

// Ticks until the condition holds, at most the limit; the tick it held on,
// or -1.
template <class Condition>
int run_until(Fight& fight, int limit, Condition condition) {
  for (int i = 0; i < limit; ++i) {
    fight.sim.tick();
    if (condition()) return fight.world.tick();
  }
  return -1;
}

}  // namespace

TEST_CASE("field tend: a drafted colonist tends its own cuts with industrial medicine and without, by its speed") {
  Fight fight;
  Pawn& pawn = medic(fight, fight.colony, 10);
  Thing& medicine = carry(fight, pawn, "MedicineIndustrial", 2);
  fight.sim.spawn(pawn, Cell(5, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  fight.sim.run(2);
  CHECK_EQ(stat(fight, pawn, "MedicalTendSpeed"), 1.0f);
  CHECK_NEAR(stat(fight, pawn, "MedicalTendQuality"), 1.1f, 1e-6f);
  const int torso = cut(fight, pawn, "Torso", 10.0f);
  REQUIRE(health::bleed_rate_total(pawn) > 0.0f);
  // The cut hurts: pain 10 x 0.0125 = 0.125 takes Consciousness to
  // 1 - LerpDouble(0.1, 1, 0, 0.4, 0.125), 0.99 to the hundredth, and
  // Manipulation with it: MedicalTendSpeed 0.99, a wait of (int)(600 / 0.99),
  // and MedicalTendQuality the curve at 1.2 x 0.99, 1.094.
  const float speed = stat(fight, pawn, "MedicalTendSpeed");
  CHECK_NEAR(speed, 0.99f, 1e-6f);
  const int ticks = static_cast<int>(1.0f / speed * 600.0f);
  CHECK_EQ(ticks, 606);
  const float tend_quality = stat(fight, pawn, "MedicalTendQuality");
  CHECK_NEAR(tend_quality, 1.094f, 1e-6f);

  // Pawn_PlayerSettings.selfTend is off until the player turns it on.
  CHECK(field_tend_refusal(fight.world, pawn, pawn) == TendRefusal::SelfTendDisabled);
  pawn.ai.self_tend = true;
  const std::optional<FieldTendPlan> plan = field_tend_plan(fight.world, pawn, pawn);
  REQUIRE(plan.has_value());
  CHECK(plan->order == FieldTendOrder::Tend);
  CHECK(plan->medicine == &medicine);
  CHECK_EQ(plan->treatment_ticks, ticks);

  // The option's job: TendPatient on the pawn with the medicine, count 1,
  // draftedTend, taken as an order.
  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), pawn, pawn) == TendRefusal::None);
  const int ordered = fight.world.tick();
  REQUIRE(on_job(pawn, "TendPatient"));
  CHECK(pawn.ai.cur_job->target_b.thing != nullptr);
  CHECK(pawn.ai.cur_job->drafted_tend);
  CHECK(pawn.ai.cur_job->player_forced);
  // It walks nowhere (OnCell, its own cell), takes the one dose one treatment
  // needs into its hands (Toils_Tend.PickupMedicine) and waits.
  REQUIRE(pawn.carried != nullptr);
  CHECK_EQ(pawn.carried->def->def_name, "MedicineIndustrial");
  CHECK_EQ(pawn.carried->stack_count, 1);
  CHECK_EQ(medicine.stack_count, 1);
  const int tended = run_until(fight, 700, [&] { return health::is_tended(hediff_of(pawn, torso)); });
  CHECK_EQ(tended - ordered, ticks);

  // TendUtility.DoTend: 1.094 x 1.0 x 0.7 for oneself, capped at 1.0, plus
  // Rand.Range(-0.25, 0.25). The dose is used; the cut stops bleeding; the
  // job ends with nothing left to tend.
  const float base = tend_quality * 1.0f * 0.7f;
  const float quality = hediff_of(pawn, torso).tend_quality;
  CHECK(quality >= base - 0.25f && quality <= mathf::min(base + 0.25f, 1.0f));
  CHECK(pawn.carried == nullptr);
  CHECK_EQ(medicine.stack_count, 1);
  CHECK_EQ(health::bleed_rate_total(pawn), 0.0f);
  fight.sim.tick();
  CHECK(!on_job(pawn, "TendPatient"));

  // Without medicine, a second cut: pain 0.2 now (a tended cut still
  // hurts), Consciousness and Manipulation 0.96, a wait of (int)(600 / 0.96)
  // and the quality the curve at 1.2 x 0.96, 1.076, times 0.3 x 0.7, within
  // [0, 0.7].
  destroy(fight.world, medicine);
  CHECK(pawn.inventory.empty());
  const int leg = cut(fight, pawn, "left leg", 6.0f);
  const float bare_speed = stat(fight, pawn, "MedicalTendSpeed");
  CHECK_NEAR(bare_speed, 0.96f, 1e-6f);
  const int bare_ticks = static_cast<int>(1.0f / bare_speed * 600.0f);
  const float bare_tend_quality = stat(fight, pawn, "MedicalTendQuality");
  CHECK_NEAR(bare_tend_quality, 1.076f, 1e-6f);
  const std::optional<FieldTendPlan> bare = field_tend_plan(fight.world, pawn, pawn);
  REQUIRE(bare.has_value());
  CHECK(bare->medicine == nullptr);
  CHECK_EQ(bare->treatment_ticks, bare_ticks);
  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), pawn, pawn) == TendRefusal::None);
  const int bare_ordered = fight.world.tick();
  CHECK(pawn.ai.cur_job->target_b.thing == nullptr);
  const int bare_tended = run_until(fight, 700, [&] { return health::is_tended(hediff_of(pawn, leg)); });
  CHECK_EQ(bare_tended - bare_ordered, bare_ticks);
  const float bare_base = bare_tend_quality * 0.3f * 0.7f;
  const float bare_quality = hediff_of(pawn, leg).tend_quality;
  CHECK(bare_quality >= mathf::max(bare_base - 0.25f, 0.0f) && bare_quality <= bare_base + 0.25f);
}

TEST_CASE("field tend: a drafted colonist walks to a downed ally, which waits with it, and stops its bleeding") {
  Fight fight;
  Pawn& doctor = medic(fight, fight.colony, 10);
  Thing& medicine = carry(fight, doctor, "MedicineIndustrial", 3);
  Pawn& ally = fight.make_human(fight.colony);
  fight.sim.spawn(doctor, Cell(5, 10));
  fight.sim.spawn(ally, Cell(9, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), doctor, true);
  // Two cuts (12 and 6: one treatment with medicine, at most 20), then the
  // anesthetic downs it (it cannot be awake).
  const int torso = cut(fight, ally, "Torso", 12.0f);
  const int leg = cut(fight, ally, "left leg", 6.0f);
  REQUIRE(health::try_anesthetize(fight.world, ally));
  REQUIRE(ally.downed());
  fight.sim.run(2);
  REQUIRE(health::bleed_rate_total(ally) > 0.0f);
  CHECK_EQ(health::medicine_count_to_fully_heal(ally), 1);

  REQUIRE(field_tend_refusal(fight.world, doctor, ally) == TendRefusal::None);
  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), doctor, ally) == TendRefusal::None);
  // The walk (ClosestTouch), then Toils_General.WaitWith: PawnUtility.ForceWait
  // gives the patient Wait_Downed (it cannot be awake) expiring with the
  // doctor's 600 ticks.
  const int ticks = static_cast<int>(1.0f / stat(fight, doctor, "MedicalTendSpeed") * 600.0f);
  CHECK_EQ(ticks, 600);
  const int waiting =
      run_until(fight, 200, [&] { return on_job(ally, "Wait_Downed") && ally.ai.cur_job->expiry_interval == ticks; });
  REQUIRE(waiting >= 0);
  CHECK(on_job(doctor, "TendPatient"));
  REQUIRE(doctor.carried != nullptr);
  CHECK_EQ(doctor.carried->stack_count, 1);
  // ClosestTouch resolves to OnCell on a cell the doctor may enter
  // (GenPath.ResolveClosestTouchPathMode): it stands on the patient's cell.
  CHECK(doctor.position == ally.position);
  // The wait began in the doctor's pather tick (its arrival), before
  // Pawn.Tick's job tracker ticked the driver, so the treatment comes one
  // tick before the wait's length has passed.
  const int tended = run_until(fight, 700, [&] { return health::is_tended(hediff_of(ally, torso)); });
  CHECK_EQ(tended - waiting, ticks - 1);
  // One treatment with industrial medicine tended both cuts at 1.1 x 1.0,
  // capped at 1.0, less up to 0.25.
  CHECK(health::is_tended(hediff_of(ally, leg)));
  CHECK(hediff_of(ally, torso).tend_quality >= 0.75f);
  CHECK(hediff_of(ally, leg).tend_quality >= 0.75f);
  CHECK_EQ(health::bleed_rate_total(ally), 0.0f);
  CHECK_EQ(medicine.stack_count, 2);
  CHECK(doctor.carried == nullptr);
  fight.sim.tick();
  CHECK(!on_job(doctor, "TendPatient"));
}

TEST_CASE("field tend: the best medicine carried, herbal for a slave, and the float menu's refusals") {
  Fight fight;
  Pawn& doctor = medic(fight, fight.colony, 6);
  carry(fight, doctor, "MedicineHerbal", 3);
  Thing& industrial = carry(fight, doctor, "MedicineIndustrial", 2);
  Thing& herbal = *doctor.inventory.front();
  Pawn& ally = fight.make_human(fight.colony);
  Pawn& slave = fight.make_human(fight.colony);
  slave.guest_status = GuestStatus::Slave;
  slave.host_faction = fight.colony->id;
  Pawn& raider = fight.make_human(fight.pirates);
  Pawn& convict = medic(fight, fight.colony, 6);
  // EscapedConvict90 disables Caring, a work tag of the Doctor work type.
  convict.adulthood = &fight.pack->get<BackstoryDef>("EscapedConvict90");
  fight.sim.spawn(doctor, Cell(5, 10));
  fight.sim.spawn(ally, Cell(7, 10));
  fight.sim.spawn(slave, Cell(7, 12));
  fight.sim.spawn(raider, Cell(12, 10));
  fight.sim.spawn(convict, Cell(5, 12));
  fight.sim.start();
  for (Pawn* pawn : {&doctor, &ally, &convict}) set_drafted(fight.world, fight.sim.ai(), *pawn, true);
  fight.sim.run(2);

  // Nothing to tend yet.
  CHECK(field_tend_refusal(fight.world, doctor, ally) == TendRefusal::NothingToTend);
  cut(fight, ally, "Torso", 8.0f);
  cut(fight, slave, "Torso", 8.0f);
  cut(fight, raider, "Torso", 8.0f);
  // HealthAIUtility.FindBestMedicine over the inventory: the highest potency
  // (industrial, after the herbal stack) for a colonist (medical care Best);
  // a slave's care is HerbalOrWorse.
  CHECK(field_tend_plan(fight.world, doctor, ally)->medicine == &industrial);
  CHECK(field_tend_plan(fight.world, doctor, slave)->medicine == &herbal);
  // IsValidTendTarget: a standing raider is hostile; downed, any pawn is a
  // patient, and the drafted tend gives it the best medicine (a pawn without
  // player settings takes any carried medicine).
  CHECK(field_tend_refusal(fight.world, doctor, raider) == TendRefusal::InvalidPatient);
  REQUIRE(health::try_anesthetize(fight.world, raider));
  CHECK(field_tend_refusal(fight.world, doctor, raider) == TendRefusal::None);
  CHECK(field_tend_plan(fight.world, doctor, raider)->medicine == &industrial);
  // Pawn.WorkTypeIsDisabled(Doctor).
  CHECK(field_tend_refusal(fight.world, convict, ally) == TendRefusal::DoctorDisabled);
  cut(fight, convict, "Torso", 3.0f);
  convict.ai.self_tend = true;
  CHECK(field_tend_refusal(fight.world, convict, convict) == TendRefusal::DoctorDisabled);
  CHECK(order_field_tend(fight.world, fight.sim.ai(), convict, ally) == TendRefusal::DoctorDisabled);
  CHECK(!on_job(convict, "TendPatient"));
  // A downed doctor takes no order.
  REQUIRE(health::try_anesthetize(fight.world, ally));
  CHECK(field_tend_refusal(fight.world, ally, ally) == TendRefusal::DoctorUnable);
  // The query changes nothing.
  CHECK_EQ(industrial.stack_count, 2);
  CHECK(doctor.carried == nullptr);
}

TEST_CASE("field tend: a move order or a patient walking away ends the tend, a hit does not; the dose in hand drops") {
  Fight fight;
  Pawn& pawn = medic(fight, fight.colony, 10);
  Thing& medicine = carry(fight, pawn, "MedicineIndustrial", 2);
  Pawn& ally = fight.make_human(fight.colony);
  fight.sim.spawn(pawn, Cell(5, 10));
  fight.sim.spawn(ally, Cell(6, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  set_drafted(fight.world, fight.sim.ai(), ally, true);
  fight.sim.run(2);
  pawn.ai.self_tend = true;
  const int torso = cut(fight, pawn, "Torso", 10.0f);

  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), pawn, pawn) == TendRefusal::None);
  fight.sim.run(100);
  REQUIRE(on_job(pawn, "TendPatient"));
  // A hit of external violence: a player's order is not overridden by damage
  // (Pawn_JobTracker.Notify_DamageTaken skips playerForced jobs; the driver's
  // own check is the game's AI tending itself).
  DamageInfo blow;
  blow.def = &fight.pack->get<DamageDef>("Blunt");
  blow.amount = 1.0f;
  combat::take_damage(fight.world, pawn, blow);
  CHECK(on_job(pawn, "TendPatient"));
  // A move order replaces it (FloatMenuOptionProvider_DraftedMove): the cut
  // stays untended, and the dose in its hands drops where it stands
  // (TendPatient does not carryThingAfterJob).
  REQUIRE(order_goto(fight.world, fight.sim.ai(), pawn, Cell(10, 14)));
  CHECK(!on_job(pawn, "TendPatient"));
  CHECK(!health::is_tended(hediff_of(pawn, torso)));
  CHECK(pawn.carried == nullptr);
  const std::vector<Thing*>& dropped = fight.map->lister_things().things_in_group(ThingRequestGroup::Medicine);
  REQUIRE(dropped.size() == 1u);
  CHECK_EQ(dropped.front()->stack_count, 1);
  CHECK_EQ(medicine.stack_count, 1);

  // The patient walks away mid-tend: Toils_General.WaitWith fails once the
  // doctor cannot touch it.
  const int leg = cut(fight, ally, "left leg", 6.0f);
  fight.sim.run(30);
  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), pawn, ally) == TendRefusal::None);
  const int waiting = run_until(fight, 300, [&] { return on_job(ally, "Wait_MaintainPosture"); });
  REQUIRE(waiting >= 0);
  REQUIRE(order_goto(fight.world, fight.sim.ai(), ally, Cell(20, 4)));
  const int failed = run_until(fight, 300, [&] { return !on_job(pawn, "TendPatient"); });
  CHECK(failed >= 0);
  CHECK(!health::is_tended(hediff_of(ally, leg)));
}

TEST_CASE("field tend: a pack use the patient's wait suspended after its shot resumes on the spent pack, which fires nothing") {
  // The squad_4v4_full_suite policy soak's seed 12. The gunner's turret pack
  // fired its one capsule and is gone (Verb_LaunchProjectileStaticOneUse used
  // it up) while its UseVerbOnThingStaticReserve is still in its CastVerb
  // toil. A doctor's tend makes it wait (Toils_General.WaitWith calls
  // PawnUtility.ForceWait: StartJob with resumeCurJobAfterwards queues the
  // suspendable job), and the tend's end ends that wait (JobDriver_TendPatient's
  // finish action), so ThinkNode_QueuedJob resumes the job at once. Its
  // CastVerb starts the pack's verb again: Verb.TryStartCastOn checks no
  // availability, and the verb keeps the gunner as its caster
  // (Pawn_ApparelTracker.Notify_ApparelAdded). The warmup runs, then
  // Verb.TryCastNextBurstShot finds it unavailable (CompApparelVerbOwner.CanBeUsed:
  // the destroyed pack's MapHeld is null), so no second turret comes, and the
  // job ends with its stance.
  Fight fight;
  Pawn& gunner = fight.make_human(fight.colony);
  Thing& pack = fight.wear(gunner, "Apparel_PackTurret");
  fight.sim.spawn(gunner, Cell(6, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), gunner, true);
  fight.sim.run(2);
  const std::vector<VerbRef> packs = combat::apparel_verbs(fight.world, gunner);
  REQUIRE(packs.size() == 1u);
  REQUIRE(order_force_target(fight.world, fight.sim.ai(), gunner, packs.front(), LocalTarget(Cell(12, 10))));
  REQUIRE(run_until(fight, 200, [&] { return pack.destroyed; }) >= 0);
  const auto turrets = [&] {
    int count = 0;
    for (const auto& thing : fight.world.things()) {
      if (thing->spawned && thing->def->def_name == "Turret_TacticalTurret") ++count;
    }
    return count;
  };
  REQUIRE(on_job(gunner, "UseVerbOnThingStaticReserve"));

  // PawnUtility.ForceWait, as the tend's WaitWith calls it.
  StartJobParams wait;
  wait.last_job_end_condition = JobCondition::InterruptForced;
  wait.resume_cur_job_afterwards = true;
  start_job(fight.world, fight.sim.ai(), gunner,
            make_job(fight.sim.ai(), job_def(fight.world, "Wait_MaintainPosture"), LocalTarget::invalid(), 600), wait);
  CHECK(on_job(gunner, "Wait_MaintainPosture"));
  REQUIRE(gunner.ai.job_queue.size() == 1u);
  CHECK(gunner.ai.job_queue.front().job.def->def_name == "UseVerbOnThingStaticReserve");

  end_current_job(fight.world, fight.sim.ai(), gunner, JobCondition::InterruptForced);
  REQUIRE(on_job(gunner, "UseVerbOnThingStaticReserve"));
  CHECK(gunner.combat.stance.kind == StanceKind::Warmup);
  CHECK_EQ(gunner.combat.stance.ticks_left, 60);
  CHECK(run_until(fight, 200, [&] { return !on_job(gunner, "UseVerbOnThingStaticReserve"); }) >= 0);
  // The first capsule's turret stands once it lands; none follows it.
  fight.sim.run(120);
  CHECK_EQ(turrets(), 1);
}

TEST_CASE("ce field tend: a drafted colonist stabilizes a downed ally's wounds, 115 ticks each, one dose used") {
  Fight fight(game_test::ce_pack(), {40, 21}, 7);
  Pawn& doctor = medic(fight, fight.colony, 2);
  Thing& medicine = carry(fight, doctor, "MedicineIndustrial", 2);
  Pawn& ally = fight.make_human(fight.colony);
  fight.sim.spawn(doctor, Cell(5, 10));
  fight.sim.spawn(ally, Cell(9, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), doctor, true);
  const int torso = cut(fight, ally, "Torso", 10.0f);
  const int leg = cut(fight, ally, "left leg", 4.0f);
  REQUIRE(health::try_anesthetize(fight.world, ally));
  fight.sim.run(2);
  const float speed = stat(fight, doctor, "MedicalTendSpeed");
  const float tend_quality = stat(fight, doctor, "MedicalTendQuality");
  CHECK_NEAR(speed, 0.52f, 1e-6f);
  CHECK_NEAR(tend_quality, 0.4f, 1e-6f);
  const int duration = static_cast<int>(1.0f / speed * 60.0f);
  CHECK_EQ(duration, 115);

  // Combat Extended offers Stabilize for another pawn with a bleeding wound to
  // stabilize: the field tend stabilizes, with the doctor's medicine
  // (Stabilization_Utility.FindBestMedicine). Oneself it tends.
  const std::optional<FieldTendPlan> plan = field_tend_plan(fight.world, doctor, ally);
  REQUIRE(plan.has_value());
  CHECK(plan->order == FieldTendOrder::Stabilize);
  CHECK(plan->medicine == &medicine);
  CHECK_EQ(plan->treatment_ticks, duration);
  // A torso cut leaves the doctor's Manipulation and Sight, so its stats, as
  // they were.
  cut(fight, doctor, "Torso", 2.0f);
  doctor.ai.self_tend = true;
  CHECK(field_tend_plan(fight.world, doctor, doctor)->order == FieldTendOrder::Tend);

  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), doctor, ally) == TendRefusal::None);
  REQUIRE(on_job(doctor, "Stabilize"));
  // To the patient's interaction cell, one dose in hand (CE's
  // PickupMedicine), then WaitWith.
  const int waiting = run_until(
      fight, 200, [&] { return on_job(ally, "Wait_Downed") && ally.ai.cur_job->expiry_interval == duration; });
  REQUIRE(waiting >= 0);
  REQUIRE(doctor.carried != nullptr);
  CHECK_EQ(doctor.carried->stack_count, 1);
  CHECK_EQ(medicine.stack_count, 1);
  // The patient's interaction cell (ThingUtility.InteractionCellWhenAt): a
  // free cell beside it.
  CHECK(doctor.position != ally.position);
  CHECK(doctor.position.adjacent_to_8way_or_inside(ally.position));
  // The most bleeding wound first, the torso cut: bleedModifier 1 - 2 x 0.4 x
  // 1.0 (the dose's MedicalPotency), so it bleeds at 10 x 0.06 x 1.5 x that.
  const float modifier = 1.0f - 2.0f * tend_quality * 1.0f;
  // The first wait began in the doctor's pather tick (one tick short, as for
  // the tend); the next begins after the stabilizing, in the driver's tick.
  const int first = run_until(fight, 200, [&] { return hediff_of(ally, torso).stabilized; });
  CHECK_EQ(first - waiting, duration - 1);
  CHECK_EQ(hediff_of(ally, torso).bleed_modifier, modifier);
  CHECK(!hediff_of(ally, leg).stabilized);
  CHECK_EQ(health::bleed_rate(ally, hediff_of(ally, torso)), 10.0f * 0.06f * 1.0f * 1.5f * mathf::clamp01(modifier));
  // Then the leg cut after another wait, and the job ends Incompletable with
  // nothing left to stabilize: the finish action uses the dose.
  const int second = run_until(fight, 200, [&] { return hediff_of(ally, leg).stabilized; });
  CHECK_EQ(second - first, duration);
  const int ended = run_until(fight, 5, [&] { return !on_job(doctor, "Stabilize"); });
  CHECK(ended >= 0);
  CHECK(doctor.carried == nullptr);
  CHECK_EQ(medicine.stack_count, 1);
  CHECK(!health::is_tended(hediff_of(ally, torso)));
  // A stabilized wound's bleeding comes back by 0.01 a second.
  fight.sim.run(120);
  CHECK(hediff_of(ally, torso).bleed_modifier > modifier);
}

TEST_CASE("field tend: a used-up carried dose sends the doctor to the medicine on the ground (FindMoreMedicineToil)") {
  Fight fight;
  Pawn& doctor = medic(fight, fight.colony, 10);
  Thing& carried = carry(fight, doctor, "MedicineIndustrial", 1);
  Pawn& ally = fight.make_human(fight.colony);
  Thing& floor = make_thing(fight.world, &fight.def("MedicineIndustrial"));
  floor.stack_count = 3;
  fight.sim.spawn(doctor, Cell(5, 10));
  fight.sim.spawn(ally, Cell(7, 10));
  fight.sim.spawn(floor, Cell(5, 14));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), doctor, true);
  // Cuts of 15 and 10 need two treatments with medicine (25 is over 20); the
  // doctor carries one dose.
  const int torso = cut(fight, ally, "Torso", 15.0f);
  const int leg = cut(fight, ally, "left leg", 10.0f);
  REQUIRE(health::try_anesthetize(fight.world, ally));
  fight.sim.run(2);
  REQUIRE(health::medicine_count_to_fully_heal(ally) == 2);
  // The drafted tend searches the inventory only.
  CHECK(field_tend_plan(fight.world, doctor, ally)->medicine == &carried);
  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), doctor, ally) == TendRefusal::None);

  // The first treatment uses the carried dose (the job's count keeps the one
  // still missing); FindMoreMedicineToil then finds the stack on the ground
  // (HealthAIUtility.FindBestMedicine over the map's Medicine group), the
  // doctor fetches one dose of it and the second treatment uses it.
  const int first = run_until(fight, 1000, [&] { return health::is_tended(hediff_of(ally, torso)); });
  REQUIRE(first >= 0);
  CHECK(!health::is_tended(hediff_of(ally, leg)));
  CHECK(carried.destroyed);
  CHECK(on_job(doctor, "TendPatient"));
  CHECK(doctor.ai.cur_job->target_b.thing == &floor);
  const int second = run_until(fight, 2000, [&] { return health::is_tended(hediff_of(ally, leg)); });
  REQUIRE(second >= 0);
  CHECK(hediff_of(ally, leg).tend_quality >= 0.75f);
  CHECK_EQ(floor.stack_count, 2);
  CHECK(floor.spawned);
  CHECK(doctor.carried == nullptr);
  CHECK_EQ(health::bleed_rate_total(ally), 0.0f);
}

TEST_CASE("ce field tend: Stabilize takes the patient's own medicine first, and a dose merged on the take fails it") {
  Fight fight(game_test::ce_pack(), {40, 21}, 7);
  Pawn& doctor = medic(fight, fight.colony, 2);
  Pawn& ally = fight.make_human(fight.colony);
  fight.sim.spawn(doctor, Cell(5, 10));
  fight.sim.spawn(ally, Cell(9, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), doctor, true);
  const int torso = cut(fight, ally, "Torso", 10.0f);
  REQUIRE(health::try_anesthetize(fight.world, ally));
  // Going down drops the inventory (Pawn.DropAndForbidEverything), so the
  // downed patient's medicine is a stack handed to it after the fall, as a
  // patient downed in a bed keeps its own.
  Thing& patients = carry(fight, ally, "MedicineIndustrial", 2);
  fight.sim.run(2);

  // Stabilization_Utility.FindBestMedicine: the patient's inventory first.
  const std::optional<FieldTendPlan> plan = field_tend_plan(fight.world, doctor, ally);
  REQUIRE(plan.has_value());
  CHECK(plan->order == FieldTendOrder::Stabilize);
  CHECK(plan->medicine == &patients);
  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), doctor, ally) == TendRefusal::None);
  // CollectMedicineToils: to the patient, 25 ticks, and TakeFromOtherInventory
  // of the one treatment it needs into the doctor's inventory; then the
  // interaction cell, one dose in hand, and the stabilizing.
  const int stabilized = run_until(fight, 600, [&] { return hediff_of(ally, torso).stabilized; });
  REQUIRE(stabilized >= 0);
  CHECK_EQ(patients.stack_count, 1);
  const int ended = run_until(fight, 5, [&] { return !on_job(doctor, "Stabilize"); });
  CHECK(ended >= 0);
  CHECK(doctor.carried == nullptr);
  CHECK(doctor.inventory.empty());

  // A doctor already holding a stack of the same medicine: the patient's dose
  // merges into it (ThingOwner.TryAdd), the job's target is the destroyed
  // split, and FailOnDestroyedNullOrForbidden ends the job before the walk,
  // as in CE: nothing is stabilized.
  const int leg = cut(fight, ally, "left leg", 6.0f);
  Pawn& medic2 = medic(fight, fight.colony, 2);
  Thing& medics_own = carry(fight, medic2, "MedicineIndustrial", 1);
  fight.sim.spawn(medic2, Cell(5, 12));
  set_drafted(fight.world, fight.sim.ai(), medic2, true);
  fight.sim.run(2);
  REQUIRE(field_tend_plan(fight.world, medic2, ally)->medicine == &patients);
  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), medic2, ally) == TendRefusal::None);
  const int failed = run_until(fight, 600, [&] { return !on_job(medic2, "Stabilize"); });
  REQUIRE(failed >= 0);
  CHECK(!hediff_of(ally, leg).stabilized);
  CHECK(patients.destroyed);
  CHECK_EQ(medics_own.stack_count, 2);
}

TEST_CASE("ce field tend: with no medicine carried, Stabilize fetches a stack lying within 5 cells") {
  Fight fight(game_test::ce_pack(), {40, 21}, 7);
  Pawn& doctor = medic(fight, fight.colony, 2);
  Pawn& ally = fight.make_human(fight.colony);
  Thing& far = make_thing(fight.world, &fight.def("MedicineHerbal"));
  Thing& near = make_thing(fight.world, &fight.def("MedicineHerbal"));
  far.stack_count = 2;
  near.stack_count = 2;
  fight.sim.spawn(doctor, Cell(5, 10));
  fight.sim.spawn(ally, Cell(12, 10));
  fight.sim.spawn(far, Cell(20, 10));
  fight.sim.spawn(near, Cell(12, 13));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), doctor, true);
  const int torso = cut(fight, ally, "Torso", 10.0f);
  REQUIRE(health::try_anesthetize(fight.world, ally));
  fight.sim.run(2);

  // Stabilization_Utility.TryFindNearbyMedicine: the closest within 5 cells of
  // the patient (3 away; the other is 8 away).
  const std::optional<FieldTendPlan> plan = field_tend_plan(fight.world, doctor, ally);
  REQUIRE(plan.has_value());
  CHECK(plan->order == FieldTendOrder::Stabilize);
  CHECK(plan->medicine == &near);
  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), doctor, ally) == TendRefusal::None);
  const int stabilized = run_until(fight, 1000, [&] { return hediff_of(ally, torso).stabilized; });
  REQUIRE(stabilized >= 0);
  // Herbal medicine's MedicalPotency 0.6: 1 - 2 x 0.4 x 0.6.
  CHECK_EQ(hediff_of(ally, torso).bleed_modifier, 1.0f - 2.0f * stat(fight, doctor, "MedicalTendQuality") * 0.6f);
  CHECK_EQ(near.stack_count, 1);
  CHECK_EQ(far.stack_count, 2);
  const int ended = run_until(fight, 5, [&] { return !on_job(doctor, "Stabilize"); });
  CHECK(ended >= 0);
  CHECK(doctor.carried == nullptr);
}

TEST_CASE("field tend: short of medicine in hand, the doctor gathers a second stack within 8 cells into it") {
  Fight fight;
  Pawn& doctor = medic(fight, fight.colony, 10);
  Thing& carried = carry(fight, doctor, "MedicineIndustrial", 1);
  Pawn& ally = fight.make_human(fight.colony);
  Thing& near = make_thing(fight.world, &fight.def("MedicineIndustrial"));
  Thing& next = make_thing(fight.world, &fight.def("MedicineIndustrial"));
  next.stack_count = 2;
  fight.sim.spawn(doctor, Cell(5, 10));
  fight.sim.spawn(ally, Cell(7, 10));
  fight.sim.spawn(near, Cell(7, 13));
  fight.sim.spawn(next, Cell(9, 15));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), doctor, true);
  // Cuts of 15, 12 and 10: three treatments with medicine (no two within 20).
  const int torso = cut(fight, ally, "Torso", 15.0f);
  const int left = cut(fight, ally, "left leg", 12.0f);
  const int right = cut(fight, ally, "right leg", 10.0f);
  REQUIRE(health::try_anesthetize(fight.world, ally));
  fight.sim.run(2);
  REQUIRE(health::medicine_count_to_fully_heal(ally) == 3);
  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), doctor, ally) == TendRefusal::None);

  // The carried dose tends the 15. FindMoreMedicineToil takes the stack of
  // one closest to the patient (3 cells; the other is 5.4); PickupMedicine
  // leaves one dose still missing (the job's count), so
  // CheckForGetOpportunityDuplicate sends the doctor to the other stack,
  // within 8 cells of it, and the carry tracker merges one dose of it into
  // the one in hand. The two doses tend the 12 and the 10.
  const int done = run_until(fight, 4000, [&] { return health::is_tended(hediff_of(ally, right)); });
  REQUIRE(done >= 0);
  CHECK(health::is_tended(hediff_of(ally, torso)));
  CHECK(health::is_tended(hediff_of(ally, left)));
  CHECK(carried.destroyed);
  CHECK(near.destroyed);
  CHECK_EQ(next.stack_count, 1);
  CHECK(next.spawned);
  CHECK(doctor.carried == nullptr);
  CHECK_EQ(health::bleed_rate_total(ally), 0.0f);
}

TEST_CASE("field tend: a carrier puts the ally in its hands down as the tend starts; a carry order drops the dose") {
  Fight fight;
  Pawn& doctor = medic(fight, fight.colony, 10);
  Thing& medicine = carry(fight, doctor, "MedicineIndustrial", 3);
  Pawn& held = fight.make_human(fight.colony);
  Pawn& patient = fight.make_human(fight.colony);
  fight.sim.spawn(doctor, Cell(5, 10));
  fight.sim.spawn(held, Cell(6, 10));
  fight.sim.spawn(patient, Cell(9, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), doctor, true);
  const int torso = cut(fight, patient, "Torso", 12.0f);
  REQUIRE(health::try_anesthetize(fight.world, held));
  REQUIRE(health::try_anesthetize(fight.world, patient));
  fight.sim.run(2);
  REQUIRE(order_carry(fight.world, fight.sim.ai(), doctor, held) == CarryRefusal::None);
  REQUIRE(run_until(fight, 100, [&] { return doctor.carried == &held; }) >= 0);

  // TendPatient's def drops a carried thing as the job starts
  // (JobDef.dropThingBeforeJob): the ally lands beside the doctor, and the
  // dose goes into empty hands, split off the stack in the inventory.
  REQUIRE(field_tend_refusal(fight.world, doctor, patient) == TendRefusal::None);
  REQUIRE(order_field_tend(fight.world, fight.sim.ai(), doctor, patient) == TendRefusal::None);
  CHECK(doctor.carried == nullptr);
  CHECK(held.spawned);
  CHECK(held.position.adjacent_to_8way(doctor.position));
  const int ticks = static_cast<int>(1.0f / stat(fight, doctor, "MedicalTendSpeed") * 600.0f);
  REQUIRE(run_until(fight, 200, [&] {
            return on_job(patient, "Wait_Downed") && patient.ai.cur_job->expiry_interval == ticks;
          }) >= 0);
  REQUIRE(doctor.carried != nullptr);
  Thing& dose = *doctor.carried;
  CHECK(dose.def == medicine.def);
  CHECK_EQ(dose.stack_count, 1);
  CHECK_EQ(medicine.stack_count, 2);

  // A Carry order mid-wait ends the tend InterruptForced: the dose in hand
  // drops at the doctor's cell (TendPatient does not carryThingAfterJob), and
  // the carry takes the ally into empty hands. The wait toil's finish action
  // ends only a patient's Wait or Wait_MaintainPosture, so the downed
  // patient's Wait_Downed runs out its ticks.
  REQUIRE(order_carry(fight.world, fight.sim.ai(), doctor, held) == CarryRefusal::None);
  CHECK(dose.spawned);
  CHECK(on_job(patient, "Wait_Downed"));
  REQUIRE(run_until(fight, 100, [&] { return doctor.carried == &held; }) >= 0);
  CHECK(dose.spawned);
  CHECK_EQ(dose.stack_count, 1);
  CHECK_EQ(medicine.stack_count, 2);
  CHECK(!health::is_tended(hediff_of(patient, torso)));
}
