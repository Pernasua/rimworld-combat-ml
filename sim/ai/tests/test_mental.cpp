// Mental states (PanicFlee from the individual flee rule, Berserk), the mind
// state's interval tick and notifications, and drafting.

#include <array>
#include <string>

#include "ai_fixture.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/hostility.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

// The body parts of a def, in the body's order (left before right).
std::vector<int> part_indices(const Pawn& pawn, std::string_view def_name) {
  std::vector<int> found;
  const std::vector<const BodyPartRecord*>& parts = health::body(pawn).all_parts;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (parts[i]->def->def_name == def_name) found.push_back(static_cast<int>(i));
  }
  if (found.empty()) throw std::logic_error("no body part " + std::string(def_name));
  return found;
}

// MentalStateHandler.Notify_DamageTaken's threshold for the pawn:
// fleeHealthThresholdRange.LerpThroughRange((HashOffset % 100) / 100), with
// Mathf.Lerp's clamped fraction.
float flee_threshold(const Pawn& pawn) {
  const float lerp = static_cast<float>(gen::hash_offset(pawn.id) % 100) / 100.0f;
  return kind_def_of(pawn).flee_health_threshold_range.lerp_through_range(lerp);
}

// A cut, as Verb_MeleeAttack would deal it, through combat's Thing.TakeDamage
// (which calls the mind state hook through the listener).
void cut(Scene& scene, Pawn& pawn, int part, float amount) {
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>("Cut");
  dinfo.amount = amount;
  dinfo.hit_part = part;
  combat::take_damage(scene.world, pawn, dinfo);
}

// Cuts the arms until the pawn's summary health is below the bound.
void hurt_below(Scene& scene, Pawn& pawn, float bound) {
  const std::vector<int> arms = part_indices(pawn, "Arm");
  for (int i = 0; i < 12 && health::summary_health_percent(pawn) >= bound && !pawn.downed(); ++i) {
    cut(scene, pawn, arms[static_cast<std::size_t>(i) % arms.size()], 6.0f);
  }
}

}  // namespace

TEST_CASE("pawns with the game's small thing ids never flee individually under the default range") {
  Scene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(5, 5));
  // Gen.HashOffset is negative for every thing id below about 22 million
  // (HashCombineInt with 169495093), so the fraction (HashOffset % 100) / 100
  // is negative and Mathf.Lerp clamps it to 0: the threshold is the range's
  // min, -0.4 for the default fleeHealthThresholdRange, which no summary
  // health is below.
  CHECK(gen::hash_offset(pirate.id) < 0);
  CHECK_EQ(flee_threshold(pirate), -0.4f);
  hurt_below(scene, pirate, 0.8f);
  REQUIRE(health::summary_health_percent(pirate) < 0.8f);
  CHECK(!pirate.in_mental_state());
}

TEST_CASE("a pirate hurt below its kind's flee threshold panics and drops its job") {
  Scene scene;
  // A kind whose range puts the clamped threshold at 0.9.
  PawnKindDef fearful = scene.pack->get<PawnKindDef>("Pirate");
  fearful.flee_health_threshold_range = FloatRange(0.9f, 0.95f);
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(5, 5));
  pirate.kind_def = &fearful;
  REQUIRE(flee_threshold(pirate) == 0.9f);
  start_job(scene.world, scene.ctx, pirate, make_job(scene.ctx, scene.job("Wait"), 5000));
  const int wait = pirate.ai.cur_job->load_id;
  const std::vector<int> arms = part_indices(pirate, "Arm");
  while (health::summary_health_percent(pirate) >= 0.9f) {
    CHECK(!pirate.in_mental_state());
    cut(scene, pirate, arms.front(), 3.0f);
  }
  // The hit that crossed the threshold started PanicFlee (causedByDamage);
  // its stopsJobs ended the wait.
  REQUIRE(pirate.in_mental_state());
  CHECK_EQ(pirate.mental_state_def()->def_name, std::string("PanicFlee"));
  CHECK(pirate.ai.mind.mental_state->caused_by_damage);
  CHECK(!pirate.ai.cur_job.has_value() || pirate.ai.cur_job->load_id != wait);
}

TEST_CASE("a player-faction pawn never flees individually") {
  Scene scene;
  PawnKindDef fearful = scene.pack->get<PawnKindDef>("Colonist");
  fearful.flee_health_threshold_range = FloatRange(0.9f, 0.95f);
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(5, 5));
  colonist.kind_def = &fearful;
  hurt_below(scene, colonist, 0.8f);
  REQUIRE(health::summary_health_percent(colonist) < 0.8f);
  CHECK(!colonist.in_mental_state());
}

TEST_CASE("PanicFlee recovers by its MTB only after minTicksBeforeRecovery") {
  Scene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(5, 5));
  const MentalStateDef& panic = scene.pack->get<MentalStateDef>("PanicFlee");
  REQUIRE(try_start_mental_state(scene.world, scene.ctx, pirate, panic));
  // MentalState.MentalStateTickInterval: age += 30 on each 30 hash tick;
  // recovery needs age >= minTicksBeforeRecovery (10000) before the MTB
  // draw (recoveryMtbDays 0.3) can end it.
  int recovered_age = -1;
  for (int tick = 1; tick < 400000 && recovered_age < 0; ++tick) {
    scene.world.set_tick(tick);
    const int age = pirate.ai.mind.mental_state->age;
    mental_state_handler_tick_interval(scene.world, scene.ctx, pirate, 1);
    if (!pirate.in_mental_state()) recovered_age = age + 30;
  }
  REQUIRE(recovered_age > 0);
  CHECK(recovered_age >= panic.min_ticks_before_recovery);
  CHECK_EQ(recovered_age % 30, 0);
}

TEST_CASE("forceRecoverAfterTicks ends a mental state and RecoverFromState stops its jobs") {
  Scene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(5, 5));
  REQUIRE(try_start_mental_state(scene.world, scene.ctx, pirate, scene.pack->get<MentalStateDef>("PanicFlee")));
  pirate.ai.mind.mental_state->force_recover_after_ticks = 60;
  start_job(scene.world, scene.ctx, pirate, make_job(scene.ctx, scene.job("Wait"), 5000));
  int ticks = 0;
  while (pirate.in_mental_state() && ticks < 100) {
    scene.world.set_tick(scene.world.tick() + 1);
    mental_state_handler_tick_interval(scene.world, scene.ctx, pirate, 1);
    ++ticks;
  }
  CHECK(!pirate.in_mental_state());
  // Two 30-tick steps reach age 60; the state's stopsJobs stops the wait.
  CHECK(ticks <= 60);
  CHECK(!pirate.ai.cur_job.has_value());
}

TEST_CASE("Berserk makes a colonist hostile to its own faction, undrafts it and stops its job") {
  Scene scene;
  Pawn& berserker = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& friend_pawn = scene.spawn_human(scene.colony, Cell(8, 5));
  set_drafted(scene.world, scene.ctx, berserker, true);
  scene.tick();
  REQUIRE(Scene::job_name(berserker) == std::string("Wait_Combat"));
  CHECK(!hostile_to(scene.world, berserker, friend_pawn));
  REQUIRE(try_start_mental_state(scene.world, scene.ctx, berserker, scene.pack->get<MentalStateDef>("Berserk")));
  // MentalState_Berserk.ForceHostileTo: hostile to every thing and faction.
  CHECK(hostile_to(scene.world, berserker, friend_pawn));
  CHECK(hostile_to(scene.world, friend_pawn, berserker));
  CHECK(!berserker.drafted);
  CHECK(!berserker.ai.cur_job.has_value());
  // A state already active does not start again.
  CHECK(!try_start_mental_state(scene.world, scene.ctx, berserker, scene.pack->get<MentalStateDef>("Berserk")));
  // RecoverFromState of an aggro state forgets the enemy target.
  berserker.ai.mind.enemy_target = &friend_pawn;
  recover_from_mental_state(scene.world, scene.ctx, berserker);
  CHECK(!hostile_to(scene.world, berserker, friend_pawn));
  CHECK(berserker.ai.mind.enemy_target == nullptr);
}

TEST_CASE("WanderConfused from a hediff's giver undrafts the pawn and wanders it through MentalStateNonCritical") {
  Scene scene;
  scene.use_vanilla_trees();
  Pawn& colonist = scene.spawn_human(scene.colony, Cell(15, 10));
  set_drafted(scene.world, scene.ctx, colonist, true);
  scene.tick();
  REQUIRE(Scene::job_name(colonist) == std::string("Wait_Combat"));
  // Alzheimers' first stage gives WanderConfused with an MTB of 12 days;
  // Hediff.TickInterval calls TryStartMentalState with the giver's state,
  // which the game listener's hediff_mental_state forwards here.
  const HediffStage& stage = scene.pack->get<HediffDef>("Alzheimers").stages.front();
  REQUIRE(stage.mental_state_givers.size() == 1u);
  const MentalStateDef& confused = *stage.mental_state_givers.front().mental_state;
  CHECK_EQ(confused.def_name, std::string("WanderConfused"));
  CHECK_EQ(stage.mental_state_givers.front().mtb_days, 12.0f);
  REQUIRE(try_start_mental_state(scene.world, scene.ctx, colonist, confused));
  CHECK(colonist.mental_state_def() == &confused);
  // TryStartMentalState undrafts before the state is set: the Drafted setter
  // ends the wait and the colonist thinks at once, sane and idle, down to the
  // tree's last JobGiver_WanderAnywhere (JobGiver_WanderColony is out of
  // scope), which flips nextMoveOrderIsWait to true and starts a GotoWander;
  // then the state's stopsJobs ends that job.
  CHECK(!colonist.drafted);
  CHECK(!colonist.ai.cur_job.has_value());
  CHECK(colonist.ai.mind.next_move_order_is_wait);
  // The next think: MentalStateNonCritical's ThinkNode_ConditionalMentalStates
  // lists WanderConfused; GetFood and GetRest are needs (out of scope), so its
  // JobGiver_WanderAnywhere gives the job under the InMentalState tag: the
  // flag was set, so a Wait_Wander of 125 to 200 ticks, then walks to
  // RandomWanderDestFor within 7 cells of the pawn, at Walk, in turn.
  scene.tick();
  REQUIRE(Scene::job_name(colonist) == std::string("Wait_Wander"));
  CHECK(colonist.ai.mind.last_job_tag == JobTag::InMentalState);
  CHECK(!colonist.ai.mind.next_move_order_is_wait);
  int walks = 0;
  int waits = 1;
  int last_job = colonist.ai.cur_job->load_id;
  // minTicksBeforeRecovery is 3500: the state holds through the run.
  for (int i = 0; i < 1200; ++i) {
    const Cell from = colonist.position;
    scene.tick();
    REQUIRE(colonist.mental_state_def() == &confused);
    REQUIRE(colonist.ai.cur_job.has_value());
    if (colonist.ai.cur_job->load_id == last_job) continue;
    last_job = colonist.ai.cur_job->load_id;
    const std::string job = Scene::job_name(colonist);
    // Pawn_JobTracker.EndCurrentJob pauses a pawn one tick after a job that
    // succeeded (an arrival) before it thinks again.
    if (job == "Wait_MaintainPosture") continue;
    CHECK(colonist.ai.mind.last_job_tag == JobTag::InMentalState);
    if (job == "GotoWander") {
      ++walks;
      CHECK(colonist.ai.cur_job->locomotion_urgency == LocomotionUrgency::Walk);
      CHECK(colonist.ai.cur_job->target_a.cell.in_hor_dist_of(from, 7.0f));
    } else {
      CHECK_EQ(job, std::string("Wait_Wander"));
      ++waits;
      CHECK(colonist.ai.cur_job->expiry_interval >= 125);
      CHECK(colonist.ai.cur_job->expiry_interval <= 200);
    }
  }
  CHECK(walks >= 2);
  CHECK(waits >= 2);
  CHECK(colonist.position != Cell(15, 10));
  CHECK(!colonist.drafted);
}

TEST_CASE("a mental state class the sim does not model throws") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  CHECK_THROWS_AS(try_start_mental_state(scene.world, scene.ctx, pawn, scene.pack->get<MentalStateDef>("Wander_Sad")),
                  std::invalid_argument);
  CHECK(!pawn.in_mental_state());
}

TEST_CASE("a melee threat lapses once the attacker is more than 3 cells away") {
  Scene scene;
  Pawn& victim = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& attacker = scene.spawn_human(scene.pirates, Cell(6, 5));
  scene.world.set_tick(10);
  ai_on_melee_threat(scene.world, scene.ctx, victim, attacker);
  mind_state_tick_interval(scene.world, scene.ctx, victim, 1);
  // Pawn_MindState.MeleeThreatStillThreat: within 400 ticks, 9 squared cells
  // and in sight.
  CHECK_EQ(victim.ai.mind.melee_threat, &attacker);
  set_position(attacker, Cell(9, 5));
  mind_state_tick_interval(scene.world, scene.ctx, victim, 1);
  CHECK(victim.ai.mind.melee_threat == nullptr);
}

TEST_CASE("a melee threat lapses 400 ticks after its last blow") {
  Scene scene;
  Pawn& victim = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& attacker = scene.spawn_human(scene.pirates, Cell(6, 5));
  scene.world.set_tick(10);
  ai_on_melee_threat(scene.world, scene.ctx, victim, attacker);
  scene.world.set_tick(410);
  mind_state_tick_interval(scene.world, scene.ctx, victim, 1);
  CHECK_EQ(victim.ai.mind.melee_threat, &attacker);
  scene.world.set_tick(411);
  mind_state_tick_interval(scene.world, scene.ctx, victim, 1);
  CHECK(victim.ai.mind.melee_threat == nullptr);
}

TEST_CASE("anyCloseHostilesRecently follows hostiles in the nearby regions every 100 hash ticks") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(20, 12));
  int tick = 1;
  while (!gen::is_hash_interval_tick(tick, pawn.id, 100)) ++tick;
  scene.world.set_tick(tick);
  mind_state_tick_interval(scene.world, scene.ctx, pawn, 1);
  CHECK(pawn.ai.mind.any_close_hostiles_recently);
  despawn(scene.world, pirate);
  scene.world.set_tick(tick + 1);
  mind_state_tick_interval(scene.world, scene.ctx, pawn, 1);
  CHECK(pawn.ai.mind.any_close_hostiles_recently);
  scene.world.set_tick(tick + 100);
  mind_state_tick_interval(scene.world, scene.ctx, pawn, 1);
  CHECK(!pawn.ai.mind.any_close_hostiles_recently);
}

TEST_CASE("an armed pawn is stamped a combatant and its enemy target too") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& enemy = scene.spawn_human(scene.pirates, Cell(12, 5));
  scene.world.set_tick(50);
  mind_state_tick_interval(scene.world, scene.ctx, pawn, 1);
  CHECK_EQ(pawn.ai.mind.last_combatant_tick, -99999);
  scene.equip(pawn, "Gun_Revolver");
  pawn.ai.mind.enemy_target = &enemy;
  mind_state_tick_interval(scene.world, scene.ctx, pawn, 1);
  CHECK_EQ(pawn.ai.mind.last_combatant_tick, 50);
  CHECK_EQ(enemy.ai.mind.last_combatant_tick, 50);
}

TEST_CASE("violent damage stamps the harm ticks and ranged harm separately") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.world.set_tick(123);
  DamageInfo bullet;
  bullet.def = &scene.pack->get<DamageDef>("Bullet");
  mind_notify_damage_taken(scene.world, scene.ctx, pawn, bullet);
  CHECK_EQ(pawn.ai.mind.last_harm_tick, 123);
  CHECK_EQ(pawn.ai.mind.last_ranged_harm_tick, 123);
  scene.world.set_tick(456);
  DamageInfo cut;
  cut.def = &scene.pack->get<DamageDef>("Cut");
  mind_notify_damage_taken(scene.world, scene.ctx, pawn, cut);
  CHECK_EQ(pawn.ai.mind.last_harm_tick, 456);
  CHECK_EQ(pawn.ai.mind.last_ranged_harm_tick, 123);
}

TEST_CASE("drafting ends a player interruptible job and AutoUndrafter undrafts after 10000 quiet ticks") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.tick();
  REQUIRE(Scene::job_name(pawn) == std::string("Wait"));
  set_drafted(scene.world, scene.ctx, pawn, true);
  // The Drafted setter ends the job (InterruptForced) and the tree gives
  // JobGiver_Orders' Wait_Combat.
  CHECK(pawn.drafted);
  CHECK_EQ(Scene::job_name(pawn), std::string("Wait_Combat"));
  CHECK_EQ(pawn.ai.last_non_waiting_tick, scene.world.tick());
  const int drafted_at = scene.world.tick();
  // AutoUndrafter.AutoUndraftTickInterval runs on ticks that are not a
  // multiple of 100 and undrafts once 10000 ticks pass with the pawn in
  // Wait_Combat and no active threat to the player.
  while (pawn.drafted && scene.world.tick() < drafted_at + 10200) scene.tick();
  CHECK(!pawn.drafted);
  CHECK(scene.world.tick() >= drafted_at + 10000);
  CHECK(scene.world.tick() <= drafted_at + 10001);
  CHECK(Scene::job_name(pawn) != std::string("Wait_Combat"));
}

TEST_CASE("a hostile in view keeps a drafted pawn drafted") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& pirate = scene.spawn_human(scene.pirates, Cell(25, 15));
  pirate.ai.mind.last_engage_target_tick = 0;
  set_drafted(scene.world, scene.ctx, pawn, true);
  for (int i = 0; i < 10200; ++i) {
    scene.world.set_tick(scene.world.tick() + 1);
    draft_controller_tick_interval(scene.world, scene.ctx, pawn, 1);
  }
  CHECK(pawn.drafted);
}

TEST_CASE("a drafted pawn that goes down is undrafted on the same tick") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  set_drafted(scene.world, scene.ctx, pawn, true);
  scene.tick();
  REQUIRE(pawn.drafted);
  const std::vector<int> legs = part_indices(pawn, "Leg");
  for (int i = 0; i < 40 && !pawn.downed(); ++i) cut(scene, pawn, legs[static_cast<std::size_t>(i) % legs.size()], 6.0f);
  REQUIRE(pawn.downed());
  CHECK(!pawn.drafted);
  CHECK(pawn.ai.mind.next_move_order_is_crawl_break);
}

TEST_CASE("a pawn warned of an exploder remembers it unless drafted") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  Pawn& drafted = scene.spawn_human(scene.colony, Cell(8, 5));
  Thing& exploder = scene.spawn_building("Wall", Cell(12, 5), "Steel");
  set_drafted(scene.world, scene.ctx, drafted, true);
  scene.tick();
  ai_on_dangerous_exploder_about_to_explode(scene.world, scene.ctx, pawn, exploder);
  ai_on_dangerous_exploder_about_to_explode(scene.world, scene.ctx, drafted, exploder);
  // Pawn_MindState.Notify_DangerousExploderAboutToExplode: humanlike and not
  // drafted.
  CHECK_EQ(pawn.ai.mind.known_exploder, &exploder);
  CHECK(drafted.ai.mind.known_exploder == nullptr);
}

TEST_CASE("a fire attached to a pawn stops its jobs and keeps orders from interrupting") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, Cell(5, 5));
  scene.tick();
  REQUIRE(pawn.ai.cur_job.has_value());
  CHECK(is_current_job_player_interruptible(scene.world, pawn));
  combat::try_attach_fire(scene.world, pawn, 0.5f, nullptr);
  REQUIRE(combat::attached_fire(pawn) != nullptr);
  // FireUtility.TryAttachFire ends with Pawn_JobTracker.StopAll (jobs_stop_all).
  CHECK(!pawn.ai.cur_job.has_value());
  // Pawn_JobTracker.IsCurrentJobPlayerInterruptible: not with a fire attached.
  CHECK(!is_current_job_player_interruptible(scene.world, pawn));
  const auto burning = ai_test::node(*scene.pack, R"({"@Class": "ThinkNode_ConditionalBurning",
    "subNodes": [{"@Class": "JobGiver_Idle", "ticks": "3"}]})");
  const ThinkResult result = burning->try_issue_job_package(scene.world, scene.ctx, pawn, JobIssueParams{});
  REQUIRE(result.is_valid());
  CHECK_EQ(result.job->expiry_interval, 3);
}
