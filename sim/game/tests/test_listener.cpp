// The game's listener: the order its hooks reach the areas and the tap, each
// once per event, Pawn.Kill's despawn and destroy, and MakeUndowned's think
// for a pawn off the map.

#include <string>
#include <utility>

#include "game_fixture.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using game_test::Fight;
using game_test::RecordingTap;

namespace {

bool starts_with(const std::string& text, std::string_view prefix) { return text.rfind(prefix, 0) == 0; }

}  // namespace

TEST_CASE("a bullet's hit reaches the lord before health applies it, each hook once") {
  Fight fight({30, 21}, 11);
  fight.raider(Cell(3, 10), "Gun_AssaultRifle");
  fight.defender(Cell(18, 10), "Gun_AssaultRifle");
  RecordingTap tap;
  fight.sim.set_tap(&tap);
  fight.sim.start();
  fight.make_lords(Cell(18, 10));
  for (int i = 0; i < 3000 && tap.hediffs_at_lord_damage.empty(); ++i) fight.sim.tick();
  REQUIRE(!tap.hediffs_at_lord_damage.empty());
  // Let the hit finish its PostApplyDamage before reading the record.
  const std::size_t hit = [&] {
    for (std::size_t i = 0; i < tap.events.size(); ++i) {
      if (starts_with(tap.events[i], "lord_pawn_damaged ")) return i;
    }
    return tap.events.size();
  }();
  const std::string victim = tap.events[hit].substr(std::string("lord_pawn_damaged ").size());

  // Bullet.Impact runs Projectile.Impact first: the impact clamor (its
  // hearers, the victim among them, then the hook) and the projectile's
  // Destroy, before the damage.
  std::size_t impact = hit;
  while (impact > 0 && !starts_with(tap.events[impact - 1], "impact_clamor ")) --impact;
  REQUIRE(impact > 0);
  const std::string projectile = tap.events[impact - 1].substr(std::string("impact_clamor ").size());
  const std::vector<std::string> destroy(tap.events.begin() + static_cast<std::ptrdiff_t>(impact),
                                         tap.events.begin() + static_cast<std::ptrdiff_t>(hit));
  CHECK((destroy == std::vector<std::string>{"thing_despawned " + projectile, "thing_comps_post_despawn " + projectile,
                                              "thing_comps_post_destroy " + projectile}));
  CHECK(tap.find("clamor_heard " + victim + " " + projectile + " Impact") < impact - 1);

  // Thing.TakeDamage on the victim, in the C# order: PreApplyDamage
  // (Lord.Notify_PawnDamaged, the harm clamor and its hearers, the apparel's
  // absorb check, the stun handler), the damage worker, then
  // Pawn_HealthTracker.PostApplyDamage (the job tracker) and
  // Pawn.PostApplyDamage (the mind state). Each arrives once.
  const std::size_t end = tap.find("lord_pawn_damaged " + victim, hit + 1);
  std::vector<std::string> sequence;
  for (std::size_t i = hit; i < end && i < tap.events.size(); ++i) {
    const std::string& event = tap.events[i];
    if (starts_with(event, "clamor_heard ")) {
      CHECK(event.ends_with(" " + victim + " Harm"));
      continue;
    }
    if (event.ends_with(" " + victim)) sequence.push_back(event.substr(0, event.find(' ')));
  }
  const std::vector<std::string> expected{"lord_pawn_damaged",         "harm_clamor",       "apparel_pre_absorb_damage",
                                          "stun_damage_applied",       "jobs_damage_taken", "mind_damage_taken"};
  REQUIRE(sequence.size() >= expected.size());
  CHECK((std::vector<std::string>(sequence.begin(), sequence.begin() + 6) == expected));
  CHECK(tap.find("clamor_heard " + victim + " " + victim + " Harm", hit) < tap.find("harm_clamor " + victim, hit));
  // The lord heard of the hit while the victim was unhurt; the injury was
  // there when the mind state heard of it.
  REQUIRE(!tap.hediffs_at_mind_damage.empty());
  CHECK_EQ(tap.hediffs_at_lord_damage.front(), std::size_t{0});
  CHECK(tap.hediffs_at_mind_damage.front() > tap.hediffs_at_lord_damage.front());
}

TEST_CASE("a killed pawn is despawned and destroyed with the fire it carried") {
  Fight fight({12, 12});
  Pawn& raider = fight.raider(Cell(5, 5), "Gun_AssaultRifle");
  fight.spawn_human(fight.colony, Cell(9, 9));
  fight.sim.start();
  fight.make_lords(Cell(9, 9));
  fight.sim.tick();
  combat::try_attach_fire(fight.world, raider, 0.5f, nullptr);
  Fire* fire = combat::attached_fire(raider);
  REQUIRE(fire != nullptr);
  RecordingTap tap;
  fight.sim.set_tap(&tap);
  health::kill(fight.world, raider, nullptr);

  // Pawn.Kill: Pawn_MeleeVerbs.Notify_PawnKilled, SetDead,
  // Lord.Notify_PawnLost(Killed), DeSpawnOrDeselect (Pawn.DeSpawn and
  // Thing.DeSpawn with the comps' PostDeSpawn), then Thing.Kill's
  // Destroy(KillFinalize) with the comps' PostDestroy, where
  // CompAttachBase destroys the fire; the death's last notifications follow.
  const std::string id = std::to_string(raider.id);
  std::vector<std::string> sequence;
  for (const std::string& event : tap.events) {
    if (event.ends_with(" " + id) && !starts_with(event, "clamor_heard ")) {
      sequence.push_back(event.substr(0, event.find(' ')));
    }
  }
  const std::vector<std::string> expected{"pawn_pre_death",           "pawn_despawning",   "thing_despawned",
                                          "thing_comps_post_despawn", "pawn_despawned",    "thing_comps_post_destroy",
                                          "pawn_died",                "pawn_post_death"};
  CHECK((sequence == expected));
  CHECK(raider.dead());
  CHECK(raider.destroyed);
  CHECK(!raider.spawned);
  CHECK(fire->destroyed);
  CHECK(raider.combat.attachments.empty());
  // Lord.Notify_PawnLost(Killed) took the raider, the lord's only pawn, so
  // the manager removed the raiders' lord.
  CHECK_EQ(raider.ai.lord, kNoLord);
  for (const auto& lord : fight.sim.ai().lords) CHECK(lord->faction != fight.pirates->id);
  // The dead raider is skipped from here on.
  fight.sim.run(5);
  CHECK(fire->destroyed);
}

TEST_CASE("a pawn off the map that stands up again idles while despawned and never thinks with the main tree") {
  // Combat Extended's ProjectileCE.CheckForCollisionBetween hits its
  // intended target without a Spawned check, so a bullet in flight reaches a
  // pawn that has just left the map: a brain injury downs it, and
  // HediffGiver_BrainInjury's TraumaSavant (partIgnoreMissingHP) gives the
  // brain back. Pawn_HealthTracker.MakeUndowned runs CheckForJobOverride
  // while the pawn is still downed; the HumanlikeConstant tree's Despawned
  // subtree answers first with JobGiver_IdleWhileDespawned, so the main
  // tree's Downed subtree, whose JobGiver_FleeDanger reads the pawn's Map,
  // never runs for it.
  Fight fight({30, 21});
  Pawn& raider = fight.spawn_human(fight.pirates, Cell(0, 10));
  fight.sim.start();
  pawn_exit_map(fight.world, fight.sim.ai(), raider);
  REQUIRE(!raider.spawned);
  REQUIRE(!raider.ai.cur_job.has_value());

  // The brain (10 hit points) at 2 leaves Consciousness at 0.2, under the
  // 0.3 a pawn needs to be awake. HediffGiver_BrainInjury rolls TraumaSavant
  // at 8 / 10 * 0.12; this seed does not give it.
  const BodyPartRecord& brain = *health::brain(raider);
  HediffRecord gunshot = health::make_hediff(fight.world, raider, fight.pack->get<HediffDef>("Gunshot"), &brain);
  health::hediff_severity_set(fight.world, raider, gunshot, 8.0f);
  health::add_hediff(fight.world, raider, std::move(gunshot), &brain);
  const HediffDef& savant = fight.pack->get<HediffDef>("TraumaSavant");
  REQUIRE(!health::has_hediff(raider, savant));
  REQUIRE(raider.downed());
  CHECK(!raider.ai.cur_job.has_value());

  health::add_hediff(fight.world, raider, savant, &brain);
  CHECK(!raider.downed());
  CHECK(!raider.spawned);
  CHECK(Fight::job_name(raider) == "IdleWhileDespawned");
}

TEST_CASE("destroying covered limbs removes worn shield apparel via Notify_LostBodyPart and clears shield state") {
  Fight fight(game_test::ce_pack(), {20, 20}, 7);
  Pawn& defender = fight.spawn_human(fight.colony, Cell(8, 10));
  Pawn& attacker = fight.spawn_human(fight.pirates, Cell(4, 10));
  Thing& ballistic = fight.wear(defender, "CE_Apparel_BallisticShield", "Steel");
  Pawn& belted = fight.spawn_human(fight.colony, Cell(12, 10));
  Thing& belt = fight.wear(belted, "Apparel_ShieldBelt");
  belted.combat.shield = ShieldState{belt.id, 1.0f, -1, -9999};
  fight.sim.start();

  REQUIRE(combat::has_parts_to_wear(defender, *ballistic.def));
  const DamageDef& cut = fight.pack->get<DamageDef>("Cut");
  for (const BodyPartRecord* part : health::body(defender).all_parts) {
    if (part->def->def_name != "Shoulder") continue;
    if (health::part_is_missing(defender, *part)) continue;
    DamageInfo sever;
    sever.def = &cut;
    sever.amount = 120.0f;
    sever.armor_penetration = 999.0f;
    sever.instigator = &attacker;
    sever.hit_part = part->index;
    static_cast<void>(combat::take_damage(fight.world, defender, sever));
  }
  CHECK(!combat::has_parts_to_wear(defender, *ballistic.def));
  CHECK(std::ranges::find(defender.apparel, &ballistic) == defender.apparel.end());
  CHECK(ballistic.holder == nullptr);

  combat::remove_apparel(fight.world, belted, belt);
  CHECK(!belted.combat.shield.has_value());
}

TEST_CASE("skirmish resurrection assigns an assault lord even when the faction is not hostile to PlayerColony") {
  Fight fight({20, 20}, 9);
  // Outlanders are neutral to PlayerColony and hostile to Pirates.
  Pawn& guard = fight.spawn_human(fight.outlanders, Cell(6, 10));
  fight.spawn_human(fight.pirates, Cell(14, 10));
  health::add_hediff(fight.world, guard, fight.pack->get<HediffDef>("DeathRefusal"));
  fight.sim.start();

  health::kill(fight.world, guard, nullptr);
  REQUIRE(guard.dead());
  for (int i = 0; i < 650 && guard.dead(); ++i) fight.sim.tick();
  REQUIRE(guard.spawned);
  REQUIRE(!guard.dead());
  CHECK(guard.ai.lord != kNoLord);
}
