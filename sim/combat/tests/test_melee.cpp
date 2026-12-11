// Verb_MeleeAttack.TryCastShot and Verb_MeleeAttackDamage: the hit and dodge
// rolls, who cannot dodge, the damage, and the stagger every attempt causes.

#include "combat_fixture.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

// The attacker's melee stream on the attack's tick: Pawn_MeleeVerbs.ChooseMeleeVerb
// opens the pawn's first combat stream of the tick (sub 0) and
// Verb_MeleeAttack.TryCastShot the second (sub 1).
Rand melee_stream(const Scene& scene, const Pawn& attacker, std::uint16_t sub = 1) {
  return Rand(scene.world.seed(), RngStreamKey{static_cast<std::uint32_t>(scene.world.tick()),
                                               static_cast<std::uint32_t>(attacker.id), combat::rng::kMeleeAttack,
                                               sub});
}

}  // namespace

TEST_CASE("a melee attempt rolls to hit with MeleeHitChance, then to dodge with MeleeDodgeChance") {
  int hits = 0;
  int misses = 0;
  int dodges = 0;
  for (std::uint64_t seed = 1; seed <= 60; ++seed) {
    Scene scene(IntVec2{20, 20}, seed);
    scene.world.set_tick(10);
    Pawn& attacker = scene.spawn_human(scene.colony, {5, 5});
    Pawn& target = scene.spawn_human(scene.pirates, {6, 5});
    // Melee 8 on both sides: the attacker's MeleeHitChance and the target's
    // MeleeDodgeChance come from the stats' skill curves.
    const float hit_chance = scene.stat(attacker, "MeleeHitChance");
    const float dodge_chance = scene.stat(target, "MeleeDodgeChance");
    REQUIRE(hit_chance > 0.0f);
    REQUIRE(hit_chance < 1.0f);
    REQUIRE(dodge_chance > 0.0f);
    REQUIRE(combat::try_melee_attack(scene.world, attacker, target));
    Rand rolls = melee_stream(scene, attacker);
    const bool hit_roll = rolls.value() < hit_chance;
    const bool dodged = hit_roll && rolls.value() < dodge_chance;
    const bool wounded = !target.health.hediffs.empty();
    CHECK_EQ(wounded, hit_roll && !dodged);
    // The blow's outcome reaches the listener once, as the rolls decided it.
    const MeleeBlowResult outcome = !hit_roll ? MeleeBlowResult::Miss
                                    : dodged  ? MeleeBlowResult::Dodge
                                              : MeleeBlowResult::Hit;
    const combat_test::CombatListener::MeleeBlow blow{attacker.id, target.id, outcome};
    REQUIRE(scene.listener.melee_blows.size() == 1u);
    CHECK(scene.listener.melee_blows.front() == blow);
    if (!hit_roll) ++misses;
    if (dodged) ++dodges;
    if (wounded) ++hits;
    // Every attempt makes the attacker the target's melee threat and
    // staggers a live target for 95 ticks (StaggerDurationFactor 1).
    CHECK_EQ(target.combat.stagger_ticks_left, 95);
    CHECK_EQ(scene.listener.events.front(),
             "melee_threat " + std::to_string(target.id) + " by " + std::to_string(attacker.id));
    // A blow has no warmup and a cooldown of the tool's 2 s * MeleeCooldownFactor 1.
    CHECK_EQ(attacker.combat.stance.kind, StanceKind::Cooldown);
    CHECK_EQ(attacker.combat.stance.ticks_left, 120);
  }
  CHECK(hits > 0);
  CHECK(misses > 0);
  CHECK(dodges > 0);
}

TEST_CASE("a pawn aiming a ranged weapon cannot dodge, and a downed pawn is always hit") {
  int hits = 0;
  int misses = 0;
  for (std::uint64_t seed = 1; seed <= 40; ++seed) {
    Scene scene(IntVec2{30, 20}, seed);
    scene.world.set_tick(10);
    Pawn& attacker = scene.spawn_human(scene.colony, {5, 5});
    Pawn& target = scene.spawn_human(scene.pirates, {6, 5});
    Pawn& far_colonist = scene.spawn_human(scene.colony, {20, 5});
    scene.equip(target, "Gun_AssaultRifle");
    const std::optional<VerbRef> rifle = combat::try_get_attack_verb(scene.world, target, &far_colonist);
    REQUIRE(rifle.has_value());
    REQUIRE(combat::start_attack(scene.world, target, *rifle, &far_colonist));
    REQUIRE(target.combat.stance.kind == StanceKind::Warmup);
    // Verb_MeleeAttack.GetDodgeChance is 0 while the target's Stance_Busy
    // holds a verb that is not a melee attack, so only the hit roll draws.
    const float hit_chance = scene.stat(attacker, "MeleeHitChance");
    REQUIRE(combat::try_melee_attack(scene.world, attacker, target));
    const bool wounded = !target.health.hediffs.empty();
    CHECK_EQ(wounded, melee_stream(scene, attacker).value() < hit_chance);
    (wounded ? hits : misses) += 1;
  }
  CHECK(hits > 0);
  CHECK(misses > 0);

  for (std::uint64_t seed = 1; seed <= 10; ++seed) {
    Scene scene(IntVec2{20, 20}, seed);
    Pawn& attacker = scene.spawn_human(scene.colony, {5, 5});
    Pawn& target = scene.spawn_human(scene.pirates, {6, 5});
    target.health.state = PawnHealthState::Down;
    // Verb_MeleeAttack.IsTargetImmobile: GetNonMissChance 1, GetDodgeChance 0.
    REQUIRE(combat::try_melee_attack(scene.world, attacker, target));
    CHECK(!target.health.hediffs.empty());
  }
}

TEST_CASE("melee damage is the tool's adjusted amount times a random 0.8 to 1.2, and walls take it scaled") {
  Scene scene(IntVec2{20, 20}, 11);
  scene.world.set_tick(10);
  Pawn& attacker = scene.spawn_human(scene.colony, {5, 5});
  Building& wall = scene.spawn_building("Wall", {6, 5}, "Steel");
  const int start = wall.hit_points;
  REQUIRE(combat::try_melee_attack(scene.world, attacker, wall));
  const VerbRef verb = attacker.combat.cur_melee_verb;
  REQUIRE(verb.is_valid());
  const std::optional<combat::VerbInfo> info = combat::verb_info(scene.world, attacker, verb, &wall);
  REQUIRE(info.has_value());
  // A human's fist: power 8.2, MeleeDamageFactor 1, so AdjustedMeleeDamageAmount 8.2.
  CHECK_NEAR(info->damage_amount, 8.2f, 1e-5f);
  // A wall is immobile, so neither roll draws; the first draw is
  // Rand.Range(8.2 * 0.8, 8.2 * 1.2). Blunt's buildingDamageFactor is 1.5 and
  // its impassable factor 1, so the wall loses RoundRandom(amount * 1.5),
  // drawn on the wall's damage stream (DamageWorker.Apply).
  Rand rolls = melee_stream(scene, attacker);
  const float amount = rolls.range(info->damage_amount * 0.8f, info->damage_amount * 1.2f);
  Rand wall_stream(scene.world.seed(), RngStreamKey{10u, static_cast<std::uint32_t>(wall.id),
                                                    combat::rng::kDamageApplication, 0});
  const int loss = wall_stream.round_random(amount * 1.5f);
  CHECK_EQ(wall.hit_points, start - loss);
}

TEST_CASE("the first stagger moves at factor 0 and later ones at 0.17 once a stagger ran out") {
  Scene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 5});
  // StaggerHandler.staggerMoveSpeedFactor starts at 0 and StaggerFor keeps the
  // lower factor; StaggerHandlerTick sets 0.17 when the countdown ends.
  REQUIRE(combat::stagger_for(scene.world, pawn, 95));
  CHECK_EQ(pawn.combat.stagger_move_speed_factor, 0.0f);
  for (int i = 0; i < 95; ++i) scene.tick({&pawn});
  CHECK_EQ(pawn.combat.stagger_ticks_left, 0);
  CHECK_EQ(pawn.combat.stagger_move_speed_factor, 0.17f);
  REQUIRE(combat::stagger_for(scene.world, pawn, 95));
  CHECK_EQ(pawn.combat.stagger_move_speed_factor, 0.17f);
  CHECK_EQ(pawn.combat.stagger_ticks_left, 95);
}
