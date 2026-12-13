// Abilities through the Simulation: a psylinked colonist casting psycasts
// (Pawn_AbilityTracker, Psycast, Verb_CastPsycast, JobDriver_CastAbility,
// Pawn_PsychicEntropyTracker), the legality query against the cast path, the
// generic effects (CompAbilityEffect_Stun, GiveHediff, GiveMentalState), the
// dual-target destination of Skip, and the vanilla AI's ability step
// (JobGiver_AIFightEnemy.GetAbilityJob) with the gene ability FireSpew.
//
// The numbers come from the Royalty and Biotech AbilityDefs and the Core
// stats: a 30-year-old human's AimingDelayFactor is 1 (StatPart_Age is 1 from
// 13 years), its PsychicSensitivity 1, PsychicEntropyGain 1, and with a
// psylink of level L its PsychicEntropyMax is 30 times the psylink stage's
// factor and its PsychicEntropyRecoveryRate 0.54 times the stage's factor
// times 1 + pain * 3 (StatPart_Pain).

#include <stdexcept>
#include <string>
#include <string_view>

#include "ability_fixture.hpp"
#include "rwsim/ai/abilities.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using game_test::Fight;
using game_test::ability_def;
using game_test::ability_of;
using game_test::casting_job;
using game_test::gain;
using game_test::give_psylink;
using game_test::Psycaster;
using game_test::stat;

TEST_CASE("abilities: a psylink gives a psycast of its level and 75% psyfocus") {
  Fight fight;
  Pawn& pawn = fight.spawn_human(fight.colony, Cell(5, 10));
  fight.sim.start();
  CHECK_EQ(health::current_psyfocus(pawn), -1.0f);
  give_psylink(fight, pawn, 1);
  // Hediff_Psylink.TryGiveAbilityOfLevel picked one of the level 1 psycasts.
  REQUIRE(pawn.combat.abilities.abilities.size() == 1u);
  const AbilityDef& picked = *pawn.combat.abilities.abilities[0].def;
  CHECK(picked.is_psycast());
  CHECK_EQ(picked.level, 1);
  CHECK_EQ(health::psylink_level(pawn), 1);
  CHECK_EQ(health::current_psyfocus(pawn), 0.75f);
  // Level 1: PsychicEntropyMax 30 * 1 (the stage factor) * PsychicSensitivity 1.
  CHECK_EQ(health::max_entropy(fight.world, pawn), 30.0f);
}

TEST_CASE("abilities: a Stun psycast warms up, spends psyfocus and heat, and stuns its target for its duration") {
  Psycaster scene(1);
  Pawn& caster = scene.caster;
  Pawn& target = scene.target;
  const int stun = gain(scene.fight, caster, "Stun");
  CHECK(!combat::has_cooldown(ability_of(caster, stun)));
  CHECK(scene.legality(stun, LocalTarget(&target)) == combat::CastRefusal::None);
  REQUIRE(scene.cast(stun, LocalTarget(&target)) == combat::CastRefusal::None);
  REQUIRE(casting_job(caster, stun));
  // Verb.TryStartCastOn: warmupTime 0.25 s * AimingDelayFactor 1 = 15 ticks.
  CHECK(caster.combat.stance.kind == StanceKind::Warmup);
  CHECK_EQ(caster.combat.stance.ticks_left, 15);
  CHECK_EQ(combat::warmup_ticks(scene.fight.world, caster, ability_of(caster, stun)), 15);
  CHECK(combat::casting(caster, ability_of(caster, stun)));

  for (int i = 0; i < 14; ++i) scene.fight.sim.tick();
  CHECK_EQ(target.combat.stunner.stun_ticks_left, 0);
  CHECK_EQ(health::entropy_value(caster), 0.0f);
  const float psyfocus_at_cast = health::current_psyfocus(caster);
  scene.fight.sim.tick();
  // The warmup expired on its 15th stance tick: Psycast.Activate added
  // EntropyGain 12 * PsychicEntropyGain 1 and spent PsyfocusCost 0.01; the
  // entropy tracker's TickInterval of the same tick then took one tick of
  // recovery (0.54 / s).
  CHECK_EQ(health::entropy_value(caster), 12.0f - ticks::ticks_to_seconds(1) * 0.54f * 1.0f);
  float expected_psyfocus = psyfocus_at_cast - 0.01f;
  if (gen::is_hash_interval_tick(scene.fight.world.tick(), caster.id, 150)) {
    // The tracker's psyfocus fall on its 150-tick hash interval: band 2's
    // 0.075 per day over 400.
    expected_psyfocus -= 0.075f / 400.0f;
  }
  CHECK_EQ(health::current_psyfocus(caster), expected_psyfocus);
  // CompAbilityEffect_Stun: Ability_Duration 3 s * the target's
  // PsychicSensitivity 1 = 180 ticks of StunHandler.StunFor, of which the
  // target's own stance tick of the cast tick counts one down when the
  // caster ticks first (lower id).
  CHECK_EQ(stat(scene.fight, target, "PsychicSensitivity"), 1.0f);
  CHECK_EQ(target.combat.stunner.stun_ticks_left, caster.id < target.id ? 179 : 180);
  // A hostile psycast stamps the caster's lastCombatantTick.
  CHECK_EQ(caster.ai.mind.last_combatant_tick, scene.fight.world.tick());
  // Psycasts have no cooldown (no cooldownTicksRange or group).
  CHECK(!ability_of(caster, stun).in_cooldown);
  // The entropy brought the PsychicEntropy hediff.
  CHECK(health::has_hediff(caster, scene.fight.pack->get<HediffDef>("PsychicEntropy")));
}

TEST_CASE("abilities: neural heat recovers by the recovery rate every tick") {
  Psycaster scene(1);
  Pawn& caster = scene.caster;
  caster.health.psychic_entropy.current_entropy = 12.0f;
  // PsychicEntropyRecoveryRate: 0.54 * stage factor 1 * (1 + pain 0 * 3).
  CHECK_EQ(health::recovery_rate(scene.fight.world, caster), 0.54f);
  float expected = 12.0f;
  for (int i = 0; i < 120; ++i) {
    scene.fight.sim.tick();
    // PsychicEntropyTrackerTickInterval with delta 1: 1 tick in seconds *
    // RecoveryRate * delta.
    expected = mathf::max(expected - ticks::ticks_to_seconds(1) * 0.54f * 1.0f, 0.0f);
  }
  CHECK_EQ(health::entropy_value(caster), expected);
  CHECK_NEAR(expected, 12.0f - 120.0f * 0.009f, 1e-4f);
  // The PsychicEntropy hediff's severity is the heat relative to the limit
  // (entropy / 30), set on the hediff's PostTick before the tick's recovery.
  const HediffRecord* heat = health::first_hediff_of_def(caster, scene.fight.pack->get<HediffDef>("PsychicEntropy"));
  REQUIRE(heat != nullptr);
  CHECK_NEAR(heat->severity, health::entropy_value(caster) / 30.0f, 1e-3f);
}

TEST_CASE("abilities: neural heat over the limit gives psychic shock, which downs the pawn") {
  Psycaster scene(1);
  Pawn& caster = scene.caster;
  // 70 against a limit of 30: EntropyToRelativeValue 1 + (70 - 30) / 30 = 2.33,
  // the overwhelming stage, whose HediffGiver_Refresh gives PsychicShock on
  // the hediff's 60-tick interval (Consciousness capped at 0.1).
  caster.health.psychic_entropy.current_entropy = 70.0f;
  CHECK_NEAR(health::entropy_relative_value(scene.fight.world, caster), 1.0f + 40.0f / 30.0f, 1e-5f);
  CHECK(health::entropy_severity(scene.fight.world, caster) == PsychicEntropySeverity::Overwhelming);
  const HediffDef& shock = scene.fight.pack->get<HediffDef>("PsychicShock");
  for (int i = 0; i < 200 && !health::has_hediff(caster, shock); ++i) scene.fight.sim.tick();
  REQUIRE(health::has_hediff(caster, shock));
  const HediffRecord* heat = health::first_hediff_of_def(caster, scene.fight.pack->get<HediffDef>("PsychicEntropy"));
  REQUIRE(heat != nullptr);
  CHECK(heat->severity > 2.0f);
  CHECK(caster.downed());
  // A cast while over the limit is refused.
  const int stun = gain(scene.fight, caster, "Stun");
  CHECK(combat::cast_refusal(scene.fight.world, caster, stun, LocalTarget(&scene.target)) ==
        combat::CastRefusal::CasterUnable);
}

TEST_CASE("abilities: ability stats resolve from the AbilityDef and pain speeds heat recovery") {
  Psycaster scene(1);
  Fight& fight = scene.fight;
  const StatSource& stats = *fight.world.stats;
  const StatDef& duration = fight.pack->get<StatDef>("Ability_Duration");
  const StatDef& entropy_gain = fight.pack->get<StatDef>("Ability_EntropyGain");
  const StatDef& casting_time = fight.pack->get<StatDef>("Ability_CastingTime");
  // StatRequest.For(AbilityDef): the statBases entry, else the stat's default.
  CHECK_EQ(stats.stat_value_ability(ability_def(fight, "Painblock"), duration, &scene.caster), 120.0f);
  CHECK_EQ(stats.stat_value_ability(ability_def(fight, "Stun"), entropy_gain, &scene.caster), 12.0f);
  // Ability_CastingTime is the info card's (AbilityDef.SpecialDisplayStats
  // shows warmupTime); the warmup reads the verb.
  CHECK_EQ(stats.stat_value_ability(ability_def(fight, "Stun"), casting_time, &scene.caster), 1.0f);
  // FireSpew lists no Ability_EntropyGain: the stat's default is 5, while
  // AbilityDef.EntropyGain reads the list with a default of 0.
  CHECK_EQ(stats.stat_value_ability(ability_def(fight, "FireSpew"), entropy_gain, &scene.caster), 5.0f);
  CHECK_EQ(ability_def(fight, "FireSpew").entropy_gain(), 0.0f);
  // StatPart_Pain on PsychicEntropyRecoveryRate: 0.54 * (1 + pain * 3).
  health::add_hediff(fight.world, scene.caster, fight.pack->get<HediffDef>("Cut"),
                     health::not_missing_parts(scene.caster, BodyPartHeight::Undefined, BodyPartDepth::Outside).front());
  const float pain = health::pain_total(scene.caster);
  REQUIRE(pain > 0.0f);
  CHECK_EQ(health::recovery_rate(fight.world, scene.caster), 0.54f * (1.0f + pain * 3.0f));
}

TEST_CASE("abilities: the legality query refuses what the cast path refuses, for the same reason") {
  Psycaster scene(1);
  Pawn& caster = scene.caster;
  Pawn& target = scene.target;
  const int stun = gain(scene.fight, caster, "Stun");
  const int berserk = gain(scene.fight, caster, "Berserk");

  // Without psyfocus: PsyfocusCost 0.01 > 0.005 + 0.0005.
  caster.health.psychic_entropy.current_psyfocus = 0.005f;
  scene.check_refused(stun, LocalTarget(&target), combat::CastRefusal::NotEnoughPsyfocus);
  caster.health.psychic_entropy.current_psyfocus = 0.75f;

  // Over the heat limit: 20 + 12 * 1 > 30.
  caster.health.psychic_entropy.current_entropy = 20.0f;
  scene.check_refused(stun, LocalTarget(&target), combat::CastRefusal::NeuralHeatLimit);
  caster.health.psychic_entropy.current_entropy = 0.0f;

  // Out of range: 26 cells against a range of 24.9.
  Pawn& far = scene.fight.spawn_human(scene.fight.pirates, Cell(31, 10));
  scene.check_refused(stun, LocalTarget(&far), combat::CastRefusal::OutOfRange);

  // In range behind walls (Stun needs line of sight): a walled pirate.
  Pawn& walled = scene.fight.spawn_human(scene.fight.pirates, Cell(12, 16));
  for (const Cell offset : {Cell(-1, -1), Cell(0, -1), Cell(1, -1), Cell(-1, 0), Cell(1, 0), Cell(-1, 1), Cell(0, 1),
                            Cell(1, 1)}) {
    Thing& wall = make_thing(scene.fight.world, &scene.fight.def("Wall"), &scene.fight.def("Steel"));
    scene.fight.sim.spawn(wall, walled.position + offset);
  }
  scene.check_refused(stun, LocalTarget(&walled), combat::CastRefusal::NoLineOfSight);

  // Illegal targets: the caster (no canTargetSelf), a cell (no
  // canTargetLocations), a building (canTargetBuildings off).
  scene.check_refused(stun, LocalTarget(&caster), combat::CastRefusal::InvalidTarget);
  scene.check_refused(stun, LocalTarget(Cell(10, 10)), combat::CastRefusal::InvalidTarget);
  Thing& sandbags = make_thing(scene.fight.world, &scene.fight.def("Sandbags"), &scene.fight.def("Cloth"));
  scene.fight.sim.spawn(sandbags, Cell(10, 12));
  scene.check_refused(stun, LocalTarget(&sandbags), combat::CastRefusal::InvalidTarget);

  // A psycast of a level the psylink lacks.
  scene.check_refused(berserk, LocalTarget(&target), combat::CastRefusal::PsylinkLevelTooLow);

  // Downed (the health state alone, for the query).
  caster.health.state = PawnHealthState::Down;
  CHECK(scene.legality(stun, LocalTarget(&target)) == combat::CastRefusal::CasterUnable);
  caster.health.state = PawnHealthState::Mobile;

  // Still legal at the end, and the cast takes.
  CHECK(scene.legality(stun, LocalTarget(&target)) == combat::CastRefusal::None);
  CHECK(scene.cast(stun, LocalTarget(&target)) == combat::CastRefusal::None);
  CHECK(casting_job(caster, stun));
  // Another cast of an ability whose verb a job already uses.
  CHECK(scene.legality(stun, LocalTarget(&target)) == combat::CastRefusal::AlreadyQueued);
}

TEST_CASE("abilities: cooldowns and charges refuse the cast once spent") {
  Fight fight;
  Pawn& caster = fight.spawn_human(fight.pirates, Cell(5, 10));
  Pawn& target = fight.spawn_human(fight.colony, Cell(10, 10));
  fight.sim.start();
  // A drafted colonist holds its cell instead of fleeing (its hostility
  // response).
  set_drafted(fight.world, fight.sim.ai(), target, true);
  const int spew = gain(fight, caster, "FireSpew");
  const int foam = gain(fight, caster, "FoamSpray");
  CHECK(combat::has_cooldown(ability_of(caster, spew)));
  REQUIRE(queue_casting_job(fight.world, fight.sim.ai(), caster, spew, LocalTarget(&target)) ==
          combat::CastRefusal::None);
  // FireSpew: warmupTime 1 s, so 60 ticks.
  CHECK_EQ(caster.combat.stance.ticks_left, 60);
  for (int i = 0; i < 60 && !ability_of(caster, spew).in_cooldown; ++i) fight.sim.tick();
  const AbilityState& spent = ability_of(caster, spew);
  // Ability.PreActivate: cooldownTicksRange 300000 (min = max, no draw).
  REQUIRE(spent.in_cooldown);
  CHECK_EQ(spent.cooldown_duration, 300000);
  CHECK_EQ(spent.cooldown_end_tick, fight.world.tick() + 300000);
  CHECK_EQ(combat::cooldown_ticks_remaining(fight.world, spent), 300000);
  CHECK(!combat::can_cast(fight.world, caster, spent));
  CHECK(combat::cast_refusal(fight.world, caster, spew, LocalTarget(&target)) == combat::CastRefusal::OnCooldown);
  CHECK(queue_casting_job(fight.world, fight.sim.ai(), caster, spew, LocalTarget(&target)) ==
        combat::CastRefusal::OnCooldown);
  fight.sim.run(10);
  CHECK_EQ(combat::cooldown_ticks_remaining(fight.world, ability_of(caster, spew)), 300000 - 10);
  // The spew's flame reached the colonist 5 cells along the cone.
  CHECK(target.health.hediffs.size() > 0u || target.combat.attachments.size() > 0u);

  // FoamSpray: 3 charges and a cooldown when they run out.
  AbilityState& foam_state = ability_of(caster, foam);
  CHECK(combat::uses_charges(foam_state));
  CHECK_EQ(foam_state.charges, 3);
  foam_state.charges = 0;
  CHECK(combat::cast_refusal(fight.world, caster, foam, LocalTarget(Cell(7, 10))) == combat::CastRefusal::NoCharges);
}

TEST_CASE("abilities: Painblock and Burden change the target's pain and moving for their duration") {
  Psycaster scene(1);
  Fight& fight = scene.fight;
  Pawn& caster = scene.caster;
  Pawn& ally = fight.spawn_human(fight.colony, Cell(8, 10));
  set_drafted(fight.world, fight.sim.ai(), ally, true);
  const int painblock = gain(fight, caster, "Painblock");
  const int burden = gain(fight, caster, "Burden");
  // A cut for pain to block.
  health::add_hediff(fight.world, ally, fight.pack->get<HediffDef>("Cut"),
                     health::not_missing_parts(ally, BodyPartHeight::Undefined, BodyPartDepth::Outside).front());
  const float pain = health::pain_total(ally);
  REQUIRE(pain > 0.0f);

  REQUIRE(scene.cast(painblock, LocalTarget(&ally)) == combat::CastRefusal::None);
  for (int i = 0; i < 15; ++i) fight.sim.tick();
  const HediffDef& anesthesia_def = fight.pack->get<HediffDef>("PsychicAnesthesia");
  const HediffRecord* anesthesia = health::first_hediff_of_def(ally, anesthesia_def);
  REQUIRE(anesthesia != nullptr);
  // Ability_Duration 120 s * PsychicSensitivity 1 = 7200 ticks; the
  // ally's own tick of the cast tick runs after the caster's (higher id).
  CHECK_EQ(anesthesia->ticks_to_disappear, 7199);
  // HediffSet.PainTotal: the stage's painFactor 0.1.
  CHECK_EQ(health::pain_total(ally), pain * 0.1f);

  // Burden on the drafted ally, which holds its cell.
  const PawnCapacityDef& moving = fight.pack->get<PawnCapacityDef>("Moving");
  CHECK_EQ(health::capacity_level(fight.world, ally, moving), 1.0f);
  REQUIRE(scene.cast(burden, LocalTarget(&ally)) == combat::CastRefusal::None);
  const HediffDef& burden_def = fight.pack->get<HediffDef>("PsychicBurden");
  for (int i = 0; i < 20 && !health::has_hediff(ally, burden_def); ++i) fight.sim.tick();
  const HediffRecord* burdened = health::first_hediff_of_def(ally, burden_def);
  REQUIRE(burdened != nullptr);
  // Burden has no duration multiplier: 20 s = 1200 ticks; its stage caps
  // Moving at 0.4 (setMax).
  CHECK_EQ(burdened->ticks_to_disappear, 1199);
  CHECK_EQ(health::capacity_level(fight.world, ally, moving), 0.4f);
  fight.sim.run(1198);
  CHECK(health::has_hediff(ally, burden_def));
  fight.sim.tick();
  // HediffComp_Disappears: gone on the tick its count reaches 0.
  CHECK(!health::has_hediff(ally, burden_def));
  CHECK_EQ(health::capacity_level(fight.world, ally, moving), 1.0f);
  CHECK(health::has_hediff(ally, anesthesia_def));
}

TEST_CASE("abilities: psychic sensitivity scales a psycast hediff's duration") {
  Psycaster scene(1);
  Fight& fight = scene.fight;
  Pawn& ally = fight.spawn_human(fight.colony, Cell(8, 10));
  set_drafted(fight.world, fight.sim.ai(), ally, true);
  // Psychically sensitive (degree 1): PsychicSensitivity +0.4.
  ally.traits.push_back(TraitRecord{&fight.pack->get<TraitDef>("PsychicSensitivity"), 1});
  const float sensitivity = stat(fight, ally, "PsychicSensitivity");
  CHECK_EQ(sensitivity, 1.0f + 0.4f);
  const int painblock = gain(fight, scene.caster, "Painblock");
  REQUIRE(scene.cast(painblock, LocalTarget(&ally)) == combat::CastRefusal::None);
  for (int i = 0; i < 15; ++i) fight.sim.tick();
  const HediffRecord* anesthesia = health::first_hediff_of_def(ally, fight.pack->get<HediffDef>("PsychicAnesthesia"));
  REQUIRE(anesthesia != nullptr);
  // CompAbilityEffect_WithDuration.GetDurationSeconds: 120 s * 1.4 = 168 s,
  // SecondsToTicks 10080, one already counted down this tick.
  CHECK_EQ(ticks::seconds_to_ticks(120.0f * sensitivity), 10080);
  CHECK_EQ(anesthesia->ticks_to_disappear, 10079);
}

TEST_CASE("abilities: the Berserk psycast puts its target in a berserk state for its duration") {
  Psycaster scene(5);
  Fight& fight = scene.fight;
  const int berserk = gain(fight, scene.caster, "Berserk");
  // Level 5: PsychicEntropyMax 30 * 2.3334, enough for EntropyGain 40.
  CHECK_EQ(health::max_entropy(fight.world, scene.caster), 30.0f * 2.3334f);
  REQUIRE(scene.cast(berserk, LocalTarget(&scene.target)) == combat::CastRefusal::None);
  for (int i = 0; i < 15; ++i) fight.sim.tick();
  REQUIRE(scene.target.in_mental_state());
  const MentalStateRecord& state = *scene.target.ai.mind.mental_state;
  CHECK_EQ(state.def->def_name, "Berserk");
  CHECK(state.caused_by_psycast);
  // CompAbilityEffect_GiveMentalState.TryGiveMentalState: Ability_Duration 15 s
  // * PsychicSensitivity 1 = 900 ticks to the forced recovery.
  CHECK_EQ(state.force_recover_after_ticks, 900);
  CHECK_EQ(state.source_faction, scene.caster.faction);
  // EntropyGain 40, less one tick of recovery at 0.54 * 1.5 (the level 5
  // stage factor) per second.
  CHECK_EQ(health::recovery_rate(fight.world, scene.caster), 0.54f * 1.5f);
  CHECK_EQ(health::entropy_value(scene.caster),
           40.0f - ticks::ticks_to_seconds(1) * health::recovery_rate(fight.world, scene.caster) * 1.0f);
  // A second Berserk would overflow the heat (40 + 40 > 70.002); without the
  // heat, a target in a mental state is refused
  // (CompAbilityEffect_GiveMentalState.Valid).
  CHECK(scene.legality(berserk, LocalTarget(&scene.target)) == combat::CastRefusal::NeuralHeatLimit);
  scene.caster.health.psychic_entropy.current_entropy = 0.0f;
  CHECK(scene.legality(berserk, LocalTarget(&scene.target)) == combat::CastRefusal::CompInvalidTarget);
}

TEST_CASE("abilities: Skip takes a destination the target can be placed at and an unported effect throws") {
  // Skip is a level 4 psycast.
  Psycaster scene(4);
  Fight& fight = scene.fight;
  const int skip = gain(fight, scene.caster, "Skip");
  const int stun = gain(fight, scene.caster, "Stun");
  CHECK(combat::needs_destination(ability_of(scene.caster, skip)));
  CHECK(!combat::needs_destination(ability_of(scene.caster, stun)));
  // Selected destination within 27.9 of the target with line of sight.
  CHECK(scene.legality(skip, LocalTarget(&scene.target), LocalTarget(Cell(20, 10))) == combat::CastRefusal::None);
  CHECK(scene.legality(skip, LocalTarget(&scene.target)) == combat::CastRefusal::InvalidDestination);
  // Behind a wall from the target, and on the wall itself (not walkable).
  for (int z = 5; z < 16; ++z) {
    Thing& wall = make_thing(fight.world, &fight.def("Wall"), &fight.def("Steel"));
    fight.sim.spawn(wall, Cell(22, z));
  }
  CHECK(scene.legality(skip, LocalTarget(&scene.target), LocalTarget(Cell(24, 10))) ==
        combat::CastRefusal::InvalidDestination);
  CHECK(scene.legality(skip, LocalTarget(&scene.target), LocalTarget(Cell(22, 10))) ==
        combat::CastRefusal::InvalidDestination);
  // ability_cast_ported tells a controller which abilities run whole.
  for (const std::string_view whole : {"Stun", "Burden", "BlindingPulse", "Painblock", "Focus", "Berserk",
                                       "BerserkPulse", "Skip", "VertigoPulse", "Invisibility", "FireSpew",
                                       "Longjump"}) {
    CHECK(ability_cast_ported(ability_def(fight, whole)));
  }
  // Word of Love's comp, Flashstorm's game condition and AnimalWarcall's
  // MentalState_BerserkWarcall are outside the model.
  for (const std::string_view part : {"WordOfLove", "Flashstorm", "AnimalWarcall"}) {
    CHECK(!ability_cast_ported(ability_def(fight, part)));
  }
  // Flashstorm's heat (65) is over this caster's limit; without the limit
  // the activation reaches the comp, which throws.
  const int flashstorm = gain(fight, scene.caster, "Flashstorm");
  scene.caster.health.psychic_entropy.limit_entropy_amount = false;
  CHECK_THROWS_AS(combat::activate(fight.world, scene.caster, ability_of(scene.caster, flashstorm),
                                   LocalTarget(Cell(20, 10)), LocalTarget::invalid()),
                  std::logic_error);
}

TEST_CASE("abilities: the vanilla AI casts an AI ability at its enemy and never a psycast") {
  Fight fight({40, 21}, 11);
  Pawn& spewer = fight.raider(Cell(14, 10), "MeleeWeapon_Knife", "Steel");
  Pawn& psycaster = fight.raider(Cell(14, 14), "MeleeWeapon_Knife", "Steel");
  fight.defender(Cell(20, 10), "Gun_Autopistol");
  const int spew = gain(fight, spewer, "FireSpew");
  fight.sim.start();
  give_psylink(fight, psycaster, 1);
  const int stun = gain(fight, psycaster, "Stun");
  fight.make_lords(Cell(20, 10));
  bool spewer_cast_job = false;
  bool psycaster_cast_job = false;
  for (int i = 0; i < 300 && !ability_of(spewer, spew).in_cooldown; ++i) {
    fight.sim.tick();
    spewer_cast_job = spewer_cast_job || casting_job(spewer, spew);
    psycaster_cast_job = psycaster_cast_job || (psycaster.ai.cur_job && psycaster.ai.cur_job->ability >= 0);
  }
  // JobGiver_AIFightEnemy.GetAbilityJob: FireSpew is aiCanUse and offensive,
  // its cone holds no pirate, and it can hit the defender 6 cells away.
  CHECK(spewer_cast_job);
  CHECK(ability_of(spewer, spew).in_cooldown);
  // Stun is a psycast without aiCanUse: AICastableAbilities never lists it.
  CHECK(combat::ai_castable_abilities(fight.world, psycaster, LocalTarget(fight.defenders[0]), true).empty());
  CHECK(!psycaster_cast_job);
  CHECK(!ability_of(psycaster, stun).in_cooldown);
  CHECK_EQ(health::entropy_value(psycaster), 0.0f);
}

TEST_CASE("abilities: the controller's UseAbility command casts through the legality query") {
  Psycaster scene(1);
  const int stun = gain(scene.fight, scene.caster, "Stun");
  Command command;
  command.kind = CommandKind::UseAbility;
  command.ability = stun;
  // Refused: a cell target for Stun.
  command.target = LocalTarget(Cell(9, 10));
  CHECK(!apply_command(scene.fight.world, scene.fight.sim.ai(), scene.caster, command));
  CHECK(!casting_job(scene.caster, stun));
  // Accepted: the pirate.
  command.target = LocalTarget(&scene.target);
  CHECK(apply_command(scene.fight.world, scene.fight.sim.ai(), scene.caster, command));
  CHECK(casting_job(scene.caster, stun));
  CHECK(scene.caster.ai.cur_job->player_forced);
}

TEST_CASE("abilities: dropping an equippable-ability weapon mid-cast fails cleanly without throwing") {
  Fight fight({30, 21}, 23);
  Pawn& caster = fight.defender(Cell(10, 10), "Gun_HellcatRifle");
  Pawn& enemy = fight.raider(Cell(16, 10), "Gun_Autopistol");
  fight.sim.start();
  Thing* rifle = primary(caster);
  REQUIRE(rifle != nullptr);
  REQUIRE(rifle->equippable_ability.has_value());
  const int burst_id = rifle->equippable_ability->id;

  // Start casting the Hellcat Rifle's FireBurst ability, enter warmup, then drop
  // the weapon before the shot fires.
  Command command;
  command.kind = CommandKind::UseAbility;
  command.ability = burst_id;
  command.target = LocalTarget(&enemy);
  REQUIRE(apply_command(fight.world, fight.sim.ai(), caster, command));
  REQUIRE(casting_job(caster, burst_id));
  fight.sim.tick();
  Thing* dropped = nullptr;
  REQUIRE(combat::try_drop_equipment(fight.world, caster, *rifle, caster.position, &dropped));
  CHECK(combat::find_ability(caster, burst_id) == nullptr);
  CHECK(caster.combat.stance.kind != StanceKind::Warmup);
  for (int i = 0; i < 30; ++i) fight.sim.tick();
  CHECK(!casting_job(caster, burst_id));
}
