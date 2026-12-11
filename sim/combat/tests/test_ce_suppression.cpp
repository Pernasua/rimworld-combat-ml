// Combat Extended's suppression (combat/ce_suppression.hpp) on the CE pack
// set: the suppression a burst passing beside a pawn adds, the threshold and
// its decay, ApplySuppression's faction, armor, shield belt and projectile
// shield rules, the DangerTracker's marks, the hunkered body behind cover,
// crouch walking's move speed, AverageSharpArmor and the long hunker's
// mental break. The numbers come from CE's C# (CombatExtended 1.6.7.4.0) and
// the CE pack, with the derivations beside them.

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>
#include <vector>

#include "ce_fixture.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/need_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::CeScene;

namespace {

// CeScene's listener with the suppression hooks game forwards: the reaction
// starts no job (the pawn crouch-walks), CanReactToSuppression is combat's,
// and the mental breaks are recorded.
struct SuppressionListener : combat_test::CombatListener {
  int reactions = 0;
  std::vector<const MentalStateDef*> breaks;

  bool suppression_reaction(World&, Pawn&) override {
    ++reactions;
    return false;
  }
  void suppression_mental_break(World&, Pawn&, const MentalStateDef& state) override { breaks.push_back(&state); }
  bool can_react_to_suppression(const World& world, const Pawn& pawn) const override {
    return combat::ce::can_react_to_suppression(world, pawn);
  }
};

struct SuppressionScene : CeScene {
  SuppressionListener suppression;
  Pawn* shooter = nullptr;

  SuppressionScene() {
    world.listener = &suppression;
    shooter = &spawn_human(colony, {5, 10});
  }

  // A 5.56mm FMJ bullet the colonist at (5, 10) fires level due east along
  // row 10 from its cell's centre at 0.85 (the CE ballistics tests' shot),
  // flown until it lands.
  void fire_along_row() {
    Thing& bullet = make_thing(world, &def("Bullet_556x45mmNATO_FMJ"));
    spawn(world, bullet, {5, 10});
    combat::ce::CeLaunchParams params;
    params.launcher = shooter;
    params.origin = Vector2(5.5f, 10.5f);
    params.shot_angle = 0.0f;
    params.shot_rotation = -90.0f;
    params.shot_height = 0.85f;
    Rand rand(1, RngStreamKey{});
    combat::ce::launch(world, bullet, params, rand);
    for (int i = 0; i < 80 && !bullet.destroyed; ++i) tick_world();
    REQUIRE(bullet.destroyed);
  }
};

// The threshold of a human without traits: MentalBreakThreshold's base 0.35
// times 4/7 is the major break threshold 0.2; the fixture's pawns have no
// mood need, which CompSuppressable.CurrentMoodCached reads as 0.5, so
// sqrt(0.5 - 0.2) * 1050 * 0.125 = 71.889.
const float kHumanThreshold = mathf::sqrt(0.5f - 0.35f * 0.5714286f) * 1050.0f * 0.125f;

// The threshold at a mood level.
float threshold_at(float mood) {
  return mathf::sqrt(mathf::max(0.0f, mood - 0.35f * 0.5714286f)) * 1050.0f * 0.125f;
}

}  // namespace

TEST_CASE("ce suppression: each bullet of a burst flying two cells beside a pirate adds CE's amount") {
  SuppressionScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 12});
  REQUIRE(combat::ce::suppressable(pirate));
  CHECK_NEAR(combat::ce::suppression_threshold(scene.world, pirate), kHumanThreshold, 1e-3f);
  CHECK_NEAR(kHumanThreshold, 71.8886f, 1e-3f);
  // The bullet covers 156.461 / 55.879 = 2.8 cells a tick: its cells on row
  // 10 at ticks 1 to 7 are 8, 11, 13, 16, 19, 22 and 25. RayCastSuppression
  // takes the pawns near each tick's segment (range 3, in front but not
  // behind) less those within 3 of its first cell: the pirate at (20, 12)
  // is near the segment from 16 to 19 (2 cells off the line, cross product
  // 2 * 3 = 6, at most (3 + 3)) and 4.5 cells from 16, but within 3 of 19
  // for the next segment and behind 22 for the one after. So each bullet
  // suppresses it once: damageAmountBase 14 times suppressionFactor 1,
  // airborneSuppressionFactor 1 (in flight) and the armor factor 1 (no
  // armor, 1 - Clamp(0 * 0.5 / 6, 0, 1)), times Suppressability 1 and
  // SuppressionMultiplier 2: 28.
  scene.fire_along_row();
  const CompSuppressableState& comp = combat::ce::suppressable_state(pirate);
  CHECK_EQ(comp.current_suppression, 28.0f);
  CHECK(!comp.is_suppressed);
  // The first suppression takes the origin's cell for its source (from
  // default(IntVec3), the cell (0, 0)) with its whole amount.
  CHECK_EQ(comp.suppressor_loc, Cell(5, 10));
  CHECK_EQ(comp.loc_suppression_amount, 28.0f);
  CHECK_EQ(comp.ticks_until_decay, combat::ce::kTicksForDecayStart);
  scene.fire_along_row();
  CHECK_EQ(comp.current_suppression, 56.0f);
  CHECK(!comp.is_suppressed);
  CHECK_EQ(scene.suppression.reactions, 0);
  // The third bullet's 84 passes 71.889: the pirate is suppressed; the
  // reaction starts no job here, so it crouch-walks.
  scene.fire_along_row();
  CHECK_EQ(comp.current_suppression, 84.0f);
  CHECK_EQ(comp.loc_suppression_amount, 84.0f);
  CHECK(comp.is_suppressed);
  CHECK_EQ(scene.suppression.reactions, 1);
  CHECK(comp.is_crouch_walking);
  CHECK(combat::ce::is_crouch_walking(scene.world, pirate));
  CHECK(!combat::ce::is_hunkering(scene.world, pirate));
  // The colonist who fired is of the launcher's faction: never suppressed.
  CHECK_EQ(combat::ce::suppressable_state(*scene.shooter).current_suppression, 0.0f);
}

TEST_CASE("ce suppression: the threshold reads the pawn's mood, cached for 30 ticks") {
  SuppressionScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 12});
  // A mood need at 0.3 (ai's MoodNeed, which CompSuppressable reads as plain
  // data): sqrt(0.3 - 0.2) * 1050 * 0.125 = 41.505.
  pirate.ai.needs.mood.emplace();
  pirate.ai.needs.mood->def = &scene.pack->get<NeedDef>("Mood");
  pirate.ai.needs.mood->cur_level = 0.3f;
  scene.world.set_tick(100);
  CHECK_EQ(combat::ce::suppression_threshold(scene.world, pirate), threshold_at(0.3f));
  CHECK_NEAR(threshold_at(0.3f), 41.5049f, 1e-3f);
  // CurrentMoodCached keeps the level it read for 30 ticks: at 0.6 from tick
  // 131, sqrt(0.6 - 0.2) * 131.25 = 83.010.
  pirate.ai.needs.mood->cur_level = 0.6f;
  scene.world.set_tick(130);
  CHECK_EQ(combat::ce::suppression_threshold(scene.world, pirate), threshold_at(0.3f));
  scene.world.set_tick(131);
  CHECK_EQ(combat::ce::suppression_threshold(scene.world, pirate), threshold_at(0.6f));
  CHECK_NEAR(threshold_at(0.6f), 83.0098f, 1e-3f);
  // At or below the major break threshold nothing is needed to suppress the
  // pawn (Mathf.Max(0, mood - 0.2)).
  pirate.ai.needs.mood->cur_level = 0.15f;
  scene.world.set_tick(200);
  CHECK_EQ(combat::ce::suppression_threshold(scene.world, pirate), 0.0f);
}

TEST_CASE("ce suppression: suppression waits 30 ticks, then decays by 4 a tick until the pawn is free") {
  SuppressionScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 12});
  for (int i = 0; i < 3; ++i) scene.fire_along_row();
  CompSuppressableState& comp = combat::ce::suppressable_state(pirate);
  REQUIRE(comp.is_suppressed);
  // CompTickInterval with delta 1: ticksUntilDecay counts 30 down first.
  for (int i = 0; i < combat::ce::kTicksForDecayStart; ++i) combat::ce::suppressable_tick_interval(scene.world, pirate, 1);
  CHECK_EQ(comp.ticks_until_decay, 0);
  CHECK_EQ(comp.current_suppression, 84.0f);
  // Then SuppressionDecayRate 4 a tick: 84 / 4 = 21 ticks, the location's
  // amount alongside.
  combat::ce::suppressable_tick_interval(scene.world, pirate, 1);
  CHECK_EQ(comp.current_suppression, 80.0f);
  CHECK_EQ(comp.loc_suppression_amount, 80.0f);
  CHECK(comp.is_suppressed);
  for (int i = 0; i < 19; ++i) combat::ce::suppressable_tick_interval(scene.world, pirate, 1);
  CHECK_EQ(comp.current_suppression, 4.0f);
  CHECK(comp.is_suppressed);
  CHECK(comp.is_crouch_walking);
  combat::ce::suppressable_tick_interval(scene.world, pirate, 1);
  CHECK_EQ(comp.current_suppression, 0.0f);
  CHECK(!comp.is_suppressed);
  CHECK(!comp.is_crouch_walking);
  // A delta of 15 takes 60 at once.
  for (int i = 0; i < 3; ++i) scene.fire_along_row();
  comp.ticks_until_decay = 0;
  combat::ce::suppressable_tick_interval(scene.world, pirate, 15);
  CHECK_EQ(comp.current_suppression, 24.0f);
}

TEST_CASE("ce suppression: suppressive fire drives a pawn from crouch walking to hunkering") {
  SuppressionScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 12});
  const CompSuppressableState& comp = combat::ce::suppressable_state(pirate);
  // IsHunkering above ten times the threshold, 718.89: the 26th bullet's 728.
  for (int i = 0; i < 25; ++i) scene.fire_along_row();
  CHECK_EQ(comp.current_suppression, 700.0f);
  CHECK(comp.is_crouch_walking);
  CHECK(!combat::ce::is_hunkering(scene.world, pirate));
  scene.fire_along_row();
  CHECK_EQ(comp.current_suppression, 728.0f);
  CHECK(combat::ce::is_hunkering(scene.world, pirate));
  // maxSuppression caps it at 1050.
  for (int i = 0; i < 20; ++i) scene.fire_along_row();
  CHECK_EQ(comp.current_suppression, combat::ce::kMaxSuppression);
  // A hunker lasts hunkeringMinDuration 240 ticks however fast the
  // suppression goes: CompTickInterval counts ticksHunkered while it hunkers.
  CompSuppressableState& state = combat::ce::suppressable_state(pirate);
  state.current_suppression = 1.0f;
  state.ticks_until_decay = 30;
  state.ticks_hunkered = 1;
  CHECK(combat::ce::is_hunkering(scene.world, pirate));
  state.ticks_hunkered = 240;
  CHECK(!combat::ce::is_hunkering(scene.world, pirate));
}

TEST_CASE("ce suppression: no suppression for the launcher's faction, behind a shield belt, or inside a shield") {
  SuppressionScene scene;
  // A colonist beside the colonist's own fire is not suppressed.
  Pawn& ally = scene.spawn_human(scene.colony, {20, 12});
  // A pirate wearing an active shield belt is not either.
  Pawn& belted = scene.spawn_human(scene.pirates, {20, 8});
  Thing& belt = make_thing(scene.world, &scene.def("Apparel_ShieldBelt"));
  belted.apparel.push_back(&belt);
  belt.holder = &belted;
  scene.fire_along_row();
  CHECK_EQ(combat::ce::suppressable_state(ally).current_suppression, 0.0f);
  CHECK_EQ(combat::ce::suppressable_state(belted).current_suppression, 0.0f);
  // While the belt resets (ticksToReset above 0) suppression passes it: the
  // pirate at (20, 8) is the mirror of (20, 12), suppressed once per bullet.
  combat::gear_tick(scene.world, belted);
  REQUIRE(belted.combat.shield.has_value());
  belted.combat.shield->ticks_to_reset = 100;
  scene.fire_along_row();
  CHECK_EQ(combat::ce::suppressable_state(belted).current_suppression, 28.0f);
}

TEST_CASE("ce suppression: a projectile shield keeps the suppression from outside it off a pawn inside") {
  SuppressionScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 12});
  // A broadshield (radius 4.9, interceptNonHostileProjectiles) at (21, 13)
  // holds the pirate's cell and not the fire's origin (5, 10):
  // IgnoreSuppresion.
  Thing& projector = make_thing(scene.world, &scene.def("BroadshieldProjector"));
  spawn(scene.world, projector, {21, 13});
  REQUIRE(combat::interceptor_active(scene.world, projector));
  CHECK(combat::ce::ignore_suppression(scene.world, pirate, Cell(5, 10)));
  CHECK(!combat::ce::ignore_suppression(scene.world, pirate, Cell(19, 12)));
  const std::vector<std::vector<Cell>> zones = combat::ce::interceptor_zones_for(scene.world, pirate);
  REQUIRE(zones.size() == 1);
  // GenRadial.NumCellsInRadius(4.9): the 69 cells with x^2 + z^2 <= 24
  // (9 + 2 * 9 + 2 * 9 + 2 * 7 + 2 * 5 by column), all on the map.
  CHECK_EQ(zones[0].size(), std::size_t{69});
  CHECK_EQ(zones[0].front(), Cell(21, 13));
}

TEST_CASE("ce suppression: armor beats a bullet's suppression by half its AverageSharpArmor over the penetration") {
  SuppressionScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 12});
  Thing& vest = make_thing(scene.world, &scene.def("Apparel_FlakVest"), &scene.def("Steel"));
  pirate.apparel.push_back(&vest);
  vest.holder = &pirate;
  // StatWorker_ArmorCoverage: the vest's ArmorRating_Sharp times its
  // HumanBodyCoverage, the coverageAbs of the Human body's parts in its
  // groups (Torso and Neck).
  const BodyDef& human = scene.pack->get<BodyDef>("Human");
  float coverage = 0.0f;
  for (const BodyPartRecord* part : human.all_parts) {
    for (const BodyPartGroupDef* group : vest.def->apparel->body_part_groups) {
      if (part->is_in_group(group)) {
        coverage += part->coverage_abs;
        break;
      }
    }
  }
  const float rating = scene.stats.stat_value(vest, stats::StatDefOf::of(*scene.pack).armor_rating_sharp, true);
  const StatDef& average = scene.pack->get<StatDef>("AverageSharpArmor");
  const float average_sharp_armor = scene.stats.stat_value(pirate, average, true);
  CHECK(rating > 0.0f);
  CHECK_NEAR(average_sharp_armor, rating * coverage, 1e-5f);
  // ApplySuppression: 28 times 1 - Clamp(armor * 0.5 / 6, 0, 1) (the 5.56mm
  // FMJ's armorPenetrationSharp 6).
  scene.fire_along_row();
  const float armor_mod = 1.0f - mathf::clamp(average_sharp_armor * 0.5f / 6.0f, 0.0f, 1.0f);
  CHECK(armor_mod < 1.0f);
  CHECK_NEAR(combat::ce::suppressable_state(pirate).current_suppression, 28.0f * armor_mod, 1e-4f);
}

TEST_CASE("ce suppression: a bullet marks the DangerTracker along its flight") {
  SuppressionScene scene;
  // Notify_BulletAt(cell, damageAmountBase 14 * dangerFactor 1) raises the
  // cell by Ceil(1 * 14 * 0.5) = 7, a cardinal neighbour by Ceil(0.8 * 7) =
  // 6 and a diagonal one by Ceil(0.5 * 7) = 4, each to the tick plus the
  // raise when it held less.
  Thing& bullet = make_thing(scene.world, &scene.def("Bullet_556x45mmNATO_FMJ"));
  spawn(scene.world, bullet, {5, 10});
  combat::ce::CeLaunchParams params;
  params.launcher = scene.shooter;
  params.origin = Vector2(5.5f, 10.5f);
  params.shot_rotation = -90.0f;
  params.shot_height = 0.85f;
  Rand rand(1, RngStreamKey{});
  combat::ce::launch(scene.world, bullet, params, rand);
  // Tick 1 ends in cell 8, 3 from the origin: no mark (more than 3 wanted).
  scene.tick_world();
  CHECK_EQ(combat::ce::danger_at(scene.world, {8, 10}), 0.0f);
  // Tick 2 ends in cell 11, 6 from it: marked this tick.
  scene.tick_world();
  CHECK_NEAR(combat::ce::danger_at(scene.world, {11, 10}), 7.0f / 300.0f, 1e-7f);
  CHECK_NEAR(combat::ce::danger_at(scene.world, {12, 10}), 6.0f / 300.0f, 1e-7f);
  CHECK_NEAR(combat::ce::danger_at(scene.world, {12, 11}), 4.0f / 300.0f, 1e-7f);
  // DangerAt counts down with the ticks. Tick 3's mark at cell 13 raises
  // (12, 11), its diagonal, by 4 more: from the tick 2 + 4 it held to tick 2 +
  // 8 (Mathf.Clamp(value + 4, tick 3 + 4, tick 3 + 300)); (11, 10) is no
  // neighbour of 13.
  scene.tick_world(3);
  CHECK_NEAR(combat::ce::danger_at(scene.world, {11, 10}), 4.0f / 300.0f, 1e-7f);
  CHECK_NEAR(combat::ce::danger_at(scene.world, {12, 11}), 5.0f / 300.0f, 1e-7f);
  // Notify_DangerRadiusAt over radius 1.5 from 20, the reduction over
  // distance multiplying the running amount in GenRadial's order: the centre
  // first, by Clamp01(1 - 0) = 1, takes Ceil(20) = 20; the four cardinal
  // neighbours next, each by 1 - 1 / 2.25 * 0.1 = 0.95556: 19.111, 18.262,
  // 17.450 and 16.675, raised by 20, 19, 18 and 17 in some order.
  combat::ce::notify_danger_radius_at(scene.world, {30, 5}, 1.5f, 20.0f);
  CHECK_NEAR(combat::ce::danger_at(scene.world, {30, 5}), 20.0f / 300.0f, 1e-7f);
  std::vector<int> cardinal;
  for (const Cell offset : {Cell(0, 1), Cell(1, 0), Cell(0, -1), Cell(-1, 0)}) {
    cardinal.push_back(mathf::round_to_int(combat::ce::danger_at(scene.world, Cell(30, 5) + offset) * 300.0f));
  }
  std::ranges::sort(cardinal);
  CHECK((cardinal == std::vector<int>{17, 18, 19, 20}));
}

TEST_CASE("ce suppression: a hunkered pawn lies below the sandbags a crouching one shows over") {
  CeScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {25, 5});
  scene.spawn_building("Sandbags", {24, 5}, "Steel");
  // Standing 0 to 1; crouching on Wait_Combat 0 to 0.76 (the CE ballistics
  // tests' numbers: just over the sandbags' 0.6).
  CHECK_EQ(combat::ce::collision_vertical(scene.world, &pirate).max(), 1.0f);
  scene.set_job(pirate, "Wait_Combat");
  CHECK_NEAR(combat::ce::collision_vertical(scene.world, &pirate).max(), 0.76f, 1e-6f);
  // JobDriver_HunkerDown lays the pawn on the ground (LayingOnGroundNormal);
  // HunkerDown is no crouch job, and GetCollisionBodyFactors takes the
  // Humanoid body shape's heightLaying / height = 0.3: 0 to 0.3, under the
  // sandbags.
  scene.set_job(pirate, "HunkerDown");
  pirate.ai.posture = PawnPosture::LayingOnGroundNormal;
  CHECK_NEAR(combat::ce::collision_vertical(scene.world, &pirate).max(), 0.3f, 1e-6f);
  CHECK(combat::ce::collision_vertical(scene.world, &pirate).max() < 0.6f);
}

TEST_CASE("ce suppression: crouch walking slows a pawn to 0.67 of its move speed") {
  SuppressionScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 12});
  const StatDef& move_speed = stats::StatDefOf::of(*scene.pack).move_speed;
  const float standing = scene.stats.stat_value(pirate, move_speed, true);
  // A human's MoveSpeed 4.6 (no load: CompInventory's factor 1).
  CHECK_NEAR(standing, 4.6f, 1e-5f);
  for (int i = 0; i < 3; ++i) scene.fire_along_row();
  REQUIRE(combat::ce::is_crouch_walking(scene.world, pirate));
  // StatWorker_MoveSpeed.GetStatFactor: the load's factor 1 times
  // CrouchWalkFactor 0.67.
  CHECK_NEAR(scene.stats.stat_value(pirate, move_speed, true), 4.6f * 0.67f, 1e-5f);
  // A downed pawn cannot react to suppression, so it does not crouch-walk.
  combat::ce::suppressable_state(pirate).is_crouch_walking = true;
  pirate.health.state = PawnHealthState::Down;
  CHECK(!combat::ce::can_react_to_suppression(scene.world, pirate));
  CHECK(!combat::ce::is_crouch_walking(scene.world, pirate));
}

TEST_CASE("ce suppression: a pawn that cannot react loses its suppression at the next bullet") {
  SuppressionScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 12});
  for (int i = 0; i < 3; ++i) scene.fire_along_row();
  REQUIRE(combat::ce::suppressable_state(pirate).is_suppressed);
  pirate.health.state = PawnHealthState::Down;
  scene.fire_along_row();
  CHECK_EQ(combat::ce::suppressable_state(pirate).current_suppression, 0.0f);
  CHECK(!combat::ce::suppressable_state(pirate).is_suppressed);
}

TEST_CASE("ce suppression: a long hunker draws CE's mental break among the ones the pawn's traits allow") {
  // After MinTicksUntilMentalBreak 600 hunkered ticks, each CompTickInterval
  // draws Rand.Chance(0.001) and, for a pawn in no mental state, a break of
  // SuppressionUtility.GetPossibleBreaks: PanicFlee (not a colonist) and
  // ShellShock unless bloodlusted or fearless, CombatFrenzy unless
  // cowardly or incapable of violence.
  const auto breaks_of = [](int bravery_degree) {
    SuppressionScene scene;
    Pawn& pirate = scene.spawn_human(scene.pirates, {20, 12});
    if (bravery_degree != 0) pirate.traits.push_back(TraitRecord{&scene.pack->get<TraitDef>("Bravery"), bravery_degree});
    CompSuppressableState& comp = combat::ce::suppressable_state(pirate);
    std::vector<const MentalStateDef*> seen;
    for (int i = 0; i < 40000 && seen.size() < 30; ++i) {
      comp.current_suppression = combat::ce::kMaxSuppression;
      comp.is_suppressed = true;
      comp.ticks_until_decay = 30;
      comp.ticks_hunkered = 601;
      scene.world.set_tick(scene.world.tick() + 1);
      combat::ce::suppressable_tick_interval(scene.world, pirate, 1);
      for (const MentalStateDef* state : scene.suppression.breaks) seen.push_back(state);
      scene.suppression.breaks.clear();
    }
    return std::pair{seen, &*scene.pack};
  };
  const auto [plain, pack] = breaks_of(0);
  REQUIRE(plain.size() >= 10);
  const MentalStateDef& panic = pack->get<MentalStateDef>("PanicFlee");
  const MentalStateDef& shell_shock = pack->get<MentalStateDef>("ShellShock");
  const MentalStateDef& frenzy = pack->get<MentalStateDef>("CombatFrenzy");
  bool any_panic = false;
  bool any_shock = false;
  bool any_frenzy = false;
  for (const MentalStateDef* state : plain) {
    any_panic = any_panic || state == &panic;
    any_shock = any_shock || state == &shell_shock;
    any_frenzy = any_frenzy || state == &frenzy;
  }
  CHECK(any_panic);
  CHECK(any_shock);
  CHECK(any_frenzy);
  // Fearless (Bravery 2): only CombatFrenzy. Cowardly (Bravery -1): no
  // CombatFrenzy.
  const auto [fearless, fearless_pack] = breaks_of(2);
  REQUIRE(!fearless.empty());
  for (const MentalStateDef* state : fearless) CHECK(state == &fearless_pack->get<MentalStateDef>("CombatFrenzy"));
  const auto [cowardly, cowardly_pack] = breaks_of(-1);
  REQUIRE(!cowardly.empty());
  for (const MentalStateDef* state : cowardly) CHECK(state != &cowardly_pack->get<MentalStateDef>("CombatFrenzy"));
}
