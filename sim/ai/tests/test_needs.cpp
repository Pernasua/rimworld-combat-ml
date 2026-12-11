// The mood need (ai/needs.hpp) on the vanilla pack and the Combat Extended
// pack set: which pawns have one and its level at generation
// (Pawn_NeedsTracker.ShouldHaveNeed, Need.SetInitialLevel), the seek toward
// the instant level at the need interval (Need_Seeker.NeedInterval) with
// expectations, pain, a yayo high and Combat Extended's Suppressed thought,
// and a witnessed ally's death with its duration.
//
// The numbers come from the decompile and the Defs: the Mood NeedDef's
// baseLevel 0.32, seekerRisePerHour 0.12 and seekerFallPerHour 0.08, a need
// interval of 150 ticks (0.06 of an hour), so a seek moves 0.0072 up or
// 0.0048 down; Need_Mood.CurInstantLevel is Clamp01(0.32 + (TotalMoodOffset
// + a colonist's difficulty offset) / 100); a pawn not of the player's
// faction expects ExtremelyLow (Expectations stage 5, +30).

#include <optional>
#include <vector>

#include "../../combat/tests/ce_fixture.hpp"
#include "ai_fixture.hpp"
#include "rwsim/ai/needs.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/need_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

constexpr float kBaseLevel = 0.32f;
constexpr float kRise = 0.12f * 0.06f;
constexpr float kFall = 0.08f * 0.06f;

// Need_Mood.CurInstantLevel's formula for a total offset in mood points.
float instant(float offset) { return mathf::clamp01(kBaseLevel + offset / 100.0f); }

void give_mood(World& world, Pawn& pawn) {
  add_or_remove_needs_as_appropriate(world, pawn);
  set_initial_need_levels(pawn);
}

// Runs the pawn's next need interval: the world's tick moves to the pawn's
// next 150-tick hash tick, then Pawn_NeedsTracker.NeedsTrackerTickInterval.
void next_need_interval(World& world, Pawn& pawn) {
  int tick = world.tick() + 1;
  while (!gen::is_hash_interval_tick(tick, pawn.id, 150, 1)) ++tick;
  world.set_tick(tick);
  needs_tracker_tick_interval(world, pawn, 1);
}

const MemoryThought* memory_of(const Pawn& pawn, const ThoughtDef& def) {
  for (const MemoryThought& memory : pawn.ai.needs.mood->memories) {
    if (memory.def == &def) return &memory;
  }
  return nullptr;
}

// A cut of the severity on the torso, made and added through
// Pawn_HealthTracker.AddHediff.
void add_cut(World& world, Pawn& pawn, float severity) {
  const BodyPartRecord& torso = *health::body(pawn).all_parts.front();
  REQUIRE(torso.def->def_name == "Torso");
  HediffRecord cut = health::make_hediff(world, pawn, world.pack().get<HediffDef>("Cut"), &torso);
  health::hediff_severity_set(world, pawn, cut, severity);
  REQUIRE(health::add_hediff(world, pawn, std::move(cut), &torso) != nullptr);
}

}  // namespace

TEST_CASE("needs: a humanlike has the mood need at 0.5, an animal none") {
  Scene scene;
  Pawn& colonist = scene.spawn_human(scene.colony, {5, 5});
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 5});
  give_mood(scene.world, colonist);
  give_mood(scene.world, pirate);
  // ShouldHaveNeed: the Mood NeedDef asks for Humanlike intelligence and any
  // developmental stage; no flag limits it to colonists.
  REQUIRE(colonist.ai.needs.mood.has_value());
  REQUIRE(pirate.ai.needs.mood.has_value());
  CHECK(colonist.ai.needs.mood->def == &scene.pack->get<NeedDef>("Mood"));
  // Need.SetInitialLevel: CurLevelPercentage 0.5 of MaxLevel 1.
  CHECK_EQ(mood_level(colonist), 0.5f);
  CHECK_EQ(mood_level(pirate), 0.5f);
  // An animal's Animal intelligence is below the need's minIntelligence;
  // MentalBreaker.CurMood reads 0.5 for it.
  Pawn& animal = *as_pawn(make_thing(scene.world, &scene.def("Muffalo")));
  animal.kind_def = &scene.pack->get<PawnKindDef>("Muffalo");
  animal.age_biological_ticks = 3 * 3600000;
  CHECK(!should_have_need(scene.world, animal, scene.pack->get<NeedDef>("Mood")));
  give_mood(scene.world, animal);
  CHECK(!animal.ai.needs.mood.has_value());
  CHECK_EQ(mood_level(animal), 0.5f);
}

TEST_CASE("needs: a raider and a colonist seek their instant levels at the need interval") {
  Scene scene;
  Pawn& colonist = scene.spawn_human(scene.colony, {5, 5});
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 5});
  give_mood(scene.world, colonist);
  give_mood(scene.world, pirate);
  // The pirate's Expectations: ExtremelyLow for a pawn not of the player's
  // faction, +30. The colonist's expectations read the colony's wealth,
  // life outside the fight, so it has no thought; the fixture's Medium
  // difficulty adds its colonistMoodOffset of 5.
  CHECK_EQ(total_mood_offset(scene.world, pirate), 30.0f);
  CHECK_EQ(total_mood_offset(scene.world, colonist), 0.0f);
  CHECK_EQ(mood_instant_level(scene.world, pirate), instant(30.0f));
  CHECK_EQ(mood_instant_level(scene.world, colonist), instant(5.0f));
  CHECK_NEAR(instant(30.0f), 0.62f, 1e-6f);
  CHECK_NEAR(instant(5.0f), 0.37f, 1e-6f);
  // The first interval: the pirate rises 0.12 * 0.06, the colonist falls
  // 0.08 * 0.06 (Need_Seeker.NeedInterval).
  next_need_interval(scene.world, pirate);
  CHECK_EQ(mood_level(pirate), 0.5f + kRise);
  next_need_interval(scene.world, colonist);
  CHECK_EQ(mood_level(colonist), 0.5f - kFall);
  CHECK_NEAR(mood_level(pirate), 0.5072f, 1e-6f);
  CHECK_NEAR(mood_level(colonist), 0.4952f, 1e-6f);
}

TEST_CASE("needs: the mood seeks an instant level with pain, then with a yayo high") {
  Scene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {10, 5});
  give_mood(scene.world, pirate);
  // A cut of 16 on the torso: Cut's painPerSeverity 0.0125 gives pain 0.2,
  // ThoughtWorker_Pain's stage 1 (0.15 to 0.4): -10. With Expectations' +30
  // the instant level is Clamp01(0.32 + 20 / 100) = 0.52.
  add_cut(scene.world, pirate, 16.0f);
  CHECK_NEAR(health::pain_total(pirate), 0.2f, 1e-6f);
  CHECK_EQ(total_mood_offset(scene.world, pirate), 20.0f);
  const float with_pain = instant(20.0f);
  // From 0.6 the mood falls 0.0048 an interval and stops at the instant
  // level (Mathf.Max): 17 intervals take it to 0.5184, below 0.52.
  pirate.ai.needs.mood->cur_level = 0.6f;
  float expected = 0.6f;
  for (int i = 0; i < 20; ++i) {
    next_need_interval(scene.world, pirate);
    expected = mathf::max(expected - kFall, with_pain);
    CHECK_EQ(mood_level(pirate), expected);
  }
  CHECK_EQ(mood_level(pirate), with_pain);
  // A yayo high: YayoHigh's +35, and its stage's painFactor 0.5 halves the
  // pain to 0.1, the Pain thought's stage 0 (-5). HediffSet.AddDirect
  // dirtied the situational thoughts, so the next interval reads the high:
  // Clamp01(0.32 + (30 + 35 - 5) / 100) = 0.92, and the mood rises 0.0072.
  health::add_hediff(scene.world, pirate, scene.pack->get<HediffDef>("YayoHigh"));
  CHECK_NEAR(health::pain_total(pirate), 0.1f, 1e-6f);
  next_need_interval(scene.world, pirate);
  CHECK_EQ(mood_instant_level(scene.world, pirate), instant(60.0f));
  CHECK_EQ(mood_level(pirate), with_pain + kRise);
}

TEST_CASE("needs: a witnessed ally's death is remembered for two days") {
  Scene scene({40, 20});
  Pawn& witness = scene.spawn_human(scene.pirates, {10, 10});
  Pawn& victim = scene.spawn_human(scene.pirates, {12, 10});
  Pawn& far = scene.spawn_human(scene.pirates, {35, 10});
  Pawn& killer = scene.spawn_human(scene.colony, {5, 5});
  for (Pawn* pawn : {&witness, &victim, &far, &killer}) give_mood(scene.world, *pawn);
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>("Bullet");
  dinfo.amount = 10.0f;
  dinfo.instigator = &killer;
  health::kill(scene.world, victim, &dinfo);
  REQUIRE(victim.dead());
  // PawnDiedOrDownedThoughtsUtility.TryGiveThoughts(Died): the witness, two
  // cells away in sight and of the victim's faction, gains WitnessedDeathAlly
  // (WitnessedDeathBloodlust needs the Bloodlust trait, CanGetThought refuses
  // it); the pirate 23 cells away saw nothing and, not a colonist, gains no
  // KnowColonistDied; the killer's KilledHumanlikeBloodlust needs Bloodlust.
  const ThoughtDef& ally = scene.pack->get<ThoughtDef>("WitnessedDeathAlly");
  const MemoryThought* memory = memory_of(witness, ally);
  REQUIRE(memory != nullptr);
  CHECK_EQ(memory->age, 0);
  CHECK(memory->other_pawn == nullptr);
  CHECK_EQ(witness.ai.needs.mood->memories.size(), 1u);
  CHECK(far.ai.needs.mood->memories.empty());
  CHECK(killer.ai.needs.mood->memories.empty());
  // Its -5 joins Expectations' +30.
  CHECK_EQ(total_mood_offset(scene.world, witness), 25.0f);
  // durationDays 2: 120000 ticks. Each need interval ages it 150 ticks
  // (Thought_Memory.ThoughtInterval); it stays while its age is not past the
  // duration (ShouldDiscard: age > DurationTicks), 800 intervals, and is
  // gone at the 801st.
  CHECK_EQ(ally.duration_ticks(), 120000);
  for (int i = 0; i < 800; ++i) next_need_interval(scene.world, witness);
  memory = memory_of(witness, ally);
  REQUIRE(memory != nullptr);
  CHECK_EQ(memory->age, 120000);
  next_need_interval(scene.world, witness);
  CHECK(memory_of(witness, ally) == nullptr);
  CHECK_EQ(total_mood_offset(scene.world, witness), 30.0f);
}

TEST_CASE("needs: a second ally's death stacks at 0.75, and a colonist that did not see one knows of it") {
  Scene scene({40, 20});
  Pawn& witness = scene.spawn_human(scene.colony, {10, 10});
  Pawn& first = scene.spawn_human(scene.colony, {12, 10});
  Pawn& second = scene.spawn_human(scene.colony, {10, 12});
  Pawn& far = scene.spawn_human(scene.colony, {35, 10});
  Pawn& killer = scene.spawn_human(scene.pirates, {5, 5});
  for (Pawn* pawn : {&witness, &first, &second, &far, &killer}) give_mood(scene.world, *pawn);
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>("Bullet");
  dinfo.amount = 10.0f;
  dinfo.instigator = &killer;
  health::kill(scene.world, first, &dinfo);
  health::kill(scene.world, second, &dinfo);
  // Two WitnessedDeathAlly memories group (same def and stage, no other
  // pawn): ThoughtHandler.MoodOffsetOfGroup gives the mean -5 times 1 + 0.75.
  const ThoughtDef& ally = scene.pack->get<ThoughtDef>("WitnessedDeathAlly");
  CHECK_EQ(witness.ai.needs.mood->memories.size(), 2u);
  CHECK_EQ(total_mood_offset(scene.world, witness), -5.0f * 1.75f);
  CHECK(memory_of(witness, ally) != nullptr);
  // The colonist 25 cells away saw neither: KnowColonistDied about each
  // victim (-3 each). Its label names no pawn, so the two group and stack:
  // -3 * (1 + 0.75).
  const ThoughtDef& know = scene.pack->get<ThoughtDef>("KnowColonistDied");
  REQUIRE(far.ai.needs.mood->memories.size() == 2u);
  CHECK(far.ai.needs.mood->memories[0].def == &know);
  CHECK(far.ai.needs.mood->memories[0].other_pawn == &first);
  CHECK(far.ai.needs.mood->memories[1].other_pawn == &second);
  CHECK_EQ(total_mood_offset(scene.world, far), -3.0f * 1.75f);
}

TEST_CASE("needs: Combat Extended's Suppressed thought follows the pawn's suppression") {
  combat_test::CeScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 10});
  REQUIRE(combat::ce::suppressable(pirate));
  give_mood(scene.world, pirate);
  CompSuppressableState& comp = combat::ce::suppressable_state(pirate);
  // Under fire (any suppression): stage 0, -5. The first interval reads the
  // fresh cache: Clamp01(0.32 + (30 - 5) / 100) = 0.57, and the mood rises.
  comp.current_suppression = 50.0f;
  next_need_interval(scene.world, pirate);
  CHECK_EQ(mood_instant_level(scene.world, pirate), instant(25.0f));
  float expected = 0.5f + kRise;
  CHECK_EQ(mood_level(pirate), expected);
  // Suppressed: stage 1, -10. The next seek still reads the thought's state
  // of the last interval (0.57); its ThoughtInterval then recalculates it.
  comp.is_suppressed = true;
  next_need_interval(scene.world, pirate);
  expected = mathf::min(expected + kRise, instant(25.0f));
  CHECK_EQ(mood_level(pirate), expected);
  CHECK_EQ(total_mood_offset(scene.world, pirate), 20.0f);
  // Hunkering: CompSuppressable.IsHunkering, suppressed above ten times the
  // threshold (742.5 at the mood of 0.52 CurrentMoodCached reads): stage 2,
  // -15. The seek reads stage 1's 0.52 and stops there.
  comp.current_suppression = 800.0f;
  next_need_interval(scene.world, pirate);
  expected = mathf::min(expected + kRise, instant(20.0f));
  CHECK_EQ(mood_level(pirate), expected);
  CHECK_EQ(expected, instant(20.0f));
  CHECK_EQ(total_mood_offset(scene.world, pirate), 15.0f);
  // Then it falls toward Clamp01(0.32 + 15 / 100) = 0.47.
  next_need_interval(scene.world, pirate);
  CHECK_EQ(mood_instant_level(scene.world, pirate), instant(15.0f));
  expected = mathf::max(expected - kFall, instant(15.0f));
  CHECK_EQ(mood_level(pirate), expected);
}
