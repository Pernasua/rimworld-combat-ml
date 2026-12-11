// Combat Extended's melee (Verb_MeleeAttackCE.TryCastShot and
// DamageInfosToApply) on the CE pack set: two melee 10 fighters with steel
// knives, the attacker stabbing with the point. The chances come from the
// stats (test_ce_stats.cpp derives them); the blow's draws are replayed on
// the attacker's melee stream in CE's order: hit, dodge, parry (then its
// deflect and riposte rolls) or crit, then the damage variation, the
// DamageInfo constructor's angle and the stab's forced-internal roll.

#include <string>
#include <vector>

#include "../../world/tests/ce_pack_fixture.hpp"
#include "combat_fixture.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/game_null_reference.hpp"

using namespace rwsim;
using combat_test::Scene;

namespace {

// The hooks of combat_fixture's listener and every Thing.TakeDamage that went
// through, with the DamageInfo as applied.
struct DamageLog : combat_test::CombatListener {
  struct Applied {
    ThingId victim = kNoThing;
    const Thing* instigator = nullptr;
    std::string def;
    float amount = 0.0f;
    float penetration = 0.0f;
    BodyPartHeight height = BodyPartHeight::Undefined;
    BodyPartDepth depth = BodyPartDepth::Undefined;
  };
  std::vector<Applied> applied;

  void damage_applied(World&, Thing& victim, const DamageInfo& dinfo, float) override {
    applied.push_back({victim.id, dinfo.instigator, dinfo.def->def_name, dinfo.amount, dinfo.armor_penetration,
                       dinfo.height, dinfo.depth});
  }
  std::vector<Applied> on(ThingId victim) const {
    std::vector<Applied> result;
    for (const Applied& entry : applied) {
      if (entry.victim == victim) result.push_back(entry);
    }
    return result;
  }
};

struct CeScene : Scene {
  DamageLog log;
  explicit CeScene(std::uint64_t seed) : Scene(world_test::combat_extended_pack(), IntVec2{20, 20}, seed) {
    world.listener = &log;
    world.set_tick(10);
  }
};

// The knife's point among the pawn's verbs.
VerbRef point_of(CeScene& scene, Pawn& pawn, Thing& target) {
  for (const VerbRef ref : combat::available_verbs(scene.world, pawn)) {
    const std::optional<combat::VerbInfo> info = combat::verb_info(scene.world, pawn, ref, LocalTarget(&target));
    if (info && info->tool != nullptr && info->tool->label == "point") return ref;
  }
  REQUIRE(false);
  return {};
}

}  // namespace

TEST_CASE("ce melee: a knife stab is dodged, parried, or lands, a crit at full variation and double penetration") {
  int dodges = 0;
  int parries = 0;
  int crits = 0;
  int hits = 0;
  for (std::uint64_t seed = 1; seed <= 150; ++seed) {
    CeScene scene(seed);
    Pawn& attacker = scene.spawn_human(scene.colony, {5, 5}, 8, 10);
    Pawn& defender = scene.spawn_human(scene.pirates, {6, 5}, 8, 10);
    scene.equip(attacker, "MeleeWeapon_Knife", "Steel");
    Thing& parry_knife = scene.equip(defender, "MeleeWeapon_Knife", "Steel");

    // GetHitChance: MeleeHitChance 0.9; finalHeight is Middle (the knife's
    // 0.42 mm RHA beat the defender's bare torso), so no height factor.
    const float hit_chance = scene.stat(attacker, "MeleeHitChance");
    const float dodge_chance = scene.stat(defender, "MeleeDodgeChance");
    // GetComparativeChanceAgainst(defender, attacker, MeleeParryChance, 0.2,
    // 1 + the knife's MeleeCounterParryBonus 0.15), and the crit's (0.1 base)
    // both ways, which equal skill and gear leave at the base.
    const float parry_skill = scene.stat(defender, "MeleeParryChance");
    REQUIRE(parry_skill == scene.stat(attacker, "MeleeParryChance"));
    const float parry_chance = mathf::clamp01(0.2f + parry_skill - parry_skill * (1.0f + 0.15f));
    const float crit_skill = scene.stat(attacker, "MeleeCritChance");
    const float crit_chance = mathf::clamp01(0.1f + crit_skill - crit_skill);
    if (seed == 1) {
      CHECK_EQ(hit_chance, 0.9f);
      CHECK_NEAR(dodge_chance, 0.23625f, 1e-6f);
      CHECK_NEAR(parry_chance, 0.1611875f, 1e-6f);
      CHECK_NEAR(crit_chance, 0.1f, 1e-6f);
    }

    const VerbRef point = point_of(scene, attacker, defender);
    REQUIRE(combat::try_melee_attack(scene.world, attacker, defender, point));

    // An explicit verb skips ChooseMeleeVerb: the cast opens the attacker's
    // first stream of the tick.
    Rand rolls(scene.world.seed(), RngStreamKey{10u, static_cast<std::uint32_t>(attacker.id),
                                                combat::rng::kMeleeAttack, 0});
    REQUIRE(scene.log.melee_blows.size() == 1u);
    const MeleeBlowResult blow = scene.log.melee_blows.front().result;
    const std::vector<DamageLog::Applied> on_defender = scene.log.on(defender.id);
    const std::vector<DamageLog::Applied> on_attacker = scene.log.on(attacker.id);
    if (!rolls.chance(hit_chance)) {
      CHECK_EQ(blow, MeleeBlowResult::Miss);
      CHECK(on_defender.empty());
    } else if (rolls.chance(dodge_chance)) {
      ++dodges;
      CHECK_EQ(blow, MeleeBlowResult::Dodge);
      CHECK(on_defender.empty());
    } else if (rolls.chance(parry_chance)) {
      // A parry: no shield, so the knife takes the blow unless the first
      // deflect roll (0.1) succeeds; the second decides the riposte. The
      // battle log shows a miss.
      ++parries;
      const bool deflected = rolls.chance(crit_chance);
      const bool riposte = rolls.chance(crit_chance);
      CHECK_EQ(blow, MeleeBlowResult::Miss);
      CHECK(on_defender.empty());
      if (deflected) CHECK(scene.log.on(parry_knife.id).empty());
      // A riposte is the defender's own melee blow at the attacker.
      CHECK_EQ(!on_attacker.empty(), riposte);
      for (const DamageLog::Applied& entry : on_attacker) CHECK_EQ(entry.instigator, &defender);
    } else {
      const bool crit = rolls.chance(crit_chance);
      CHECK_EQ(blow, MeleeBlowResult::Hit);
      // The point's power 11 (steel's SharpDamageMultiplier 1), times the
      // melee 10 damage variation: Rand.Range(0.5 + 0.025 * 10, 1.5 - 0.025 *
      // 10), its maximum 1.25 on a crit. The sharp penetration is the tool's
      // 0.42 times 1 + 10 * (25 / 19) / 100 (the skill), times 2 on a crit.
      const float amount = crit ? 11.0f * 1.25f : 11.0f * rolls.range(0.75f, 1.25f);
      static_cast<void>(rolls.range_inclusive(0, 359));
      // The stab can reach inside (ModExtensionMeleeToolPenetration) on
      // Stab's stabChanceOfForcedInternal 0.6, the point's 0.42 being above
      // the defender's natural 0.
      const bool inside = rolls.chance(0.6f);
      REQUIRE(!on_defender.empty());
      const DamageLog::Applied& stab = on_defender.front();
      CHECK_EQ(stab.def, "Stab");
      CHECK_EQ(stab.instigator, &attacker);
      CHECK_NEAR(stab.amount, amount, 1e-5f);
      CHECK_NEAR(stab.penetration, crit ? 0.9505262f : 0.4752631f, 1e-6f);
      CHECK_EQ(stab.height, BodyPartHeight::Middle);
      CHECK_EQ(stab.depth, inside ? BodyPartDepth::Inside : BodyPartDepth::Outside);
      CHECK(on_attacker.empty());
      (crit ? crits : hits) += 1;
    }
    // Every attempt staggers the defender and makes the attacker its melee
    // threat.
    CHECK_EQ(defender.combat.stagger_ticks_left, 95);
    CHECK_EQ(scene.log.events.front(),
             "melee_threat " + std::to_string(defender.id) + " by " + std::to_string(attacker.id));
  }
  CHECK(dodges > 0);
  CHECK(parries > 0);
  CHECK(crits > 0);
  CHECK(hits > 0);
}

TEST_CASE("ce melee: a melee cast at a cell raises the game's NullReferenceException") {
  // Toils_CombatCE.AttackStatic attacks JobDriver_AttackOpportunistic's cell
  // target B with the verb Pawn.TryGetAttackVerb gives, a melee verb once the
  // job's weapon cannot fire. Verb.CanHitTarget's melee shoot line to a cell
  // the pawn touches holds (ReachabilityImmediate.CanReachImmediate); the
  // fist casts at once, and Verb_MeleeAttackCE.TryCastShot warns it cannot
  // hit the null target thing, then faces targetThing.DrawPos: the game's
  // NullReferenceException, which TickList.Tick catches (GameNullReference),
  // before any draw or damage.
  CeScene scene(1);
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 5}, 8, 10);
  std::optional<VerbRef> fist;
  for (const VerbRef ref : combat::available_verbs(scene.world, pawn)) {
    if (combat::verb_is_melee(pawn, ref)) fist = ref;
  }
  REQUIRE(fist.has_value());
  CHECK_THROWS_AS(combat::start_attack(scene.world, pawn, *fist, LocalTarget(pawn.position)), GameNullReference);
  CHECK(scene.log.melee_blows.empty());
  CHECK(scene.log.applied.empty());
}
