// The Royalty combat psycasts end to end through the Simulation: their costs
// and timing from the AbilityDefs, the teleports (CompAbilityEffect_Teleport
// with CompAbilityEffect_WithDest's destinations), Wallraise and its rocks
// (CompLifespan), Invisibility (HediffComp_Invisibility and every check of
// Pawn.IsPsychologicallyInvisible), Beckon (CompAbilityEffect_ForceJob,
// JobDriver_GotoMindControlled), the pulses (BerserkPulse, BlindingPulse,
// VertigoPulse with HediffComp_Disorientation and the Vomit job), Focus,
// Smokepop, the skipshield, psychic sensitivity, and the psycasts a psylink
// gives.
//
// A 30-year-old human's AimingDelayFactor and PsychicSensitivity are 1, so a
// warmup is the verb's warmupTime in ticks and a duration with a
// PsychicSensitivity multiplier is Ability_Duration seconds in ticks.

#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "ability_fixture.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/world/destroy_after_delay.hpp"
#include "rwsim/world/gas_grid.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/lifespan.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using combat::CastRefusal;
using game_test::ability_def;
using game_test::ability_of;
using game_test::casting_job;
using game_test::Fight;
using game_test::gain;
using game_test::give_psylink;
using game_test::Psycaster;
using game_test::stat;

namespace {

// Casts the ability and ticks to the tick before it goes off (the warmup's
// last tick activates it); the cast must be accepted.
void cast_until_last_tick(Psycaster& scene, int ability, LocalTarget at, LocalTarget destination = {}) {
  REQUIRE(scene.cast(ability, at, destination) == CastRefusal::None);
  const int warmup = combat::warmup_ticks(scene.fight.world, scene.caster, ability_of(scene.caster, ability));
  scene.fight.sim.run(warmup - 1);
}

// Casts the ability and ticks through its warmup.
void cast_now(Psycaster& scene, int ability, LocalTarget at, LocalTarget destination = {}) {
  cast_until_last_tick(scene, ability, at, destination);
  scene.fight.sim.tick();
}

// A hediff with HediffComp_Disappears added for the given ticks.
void add_for(Fight& fight, Pawn& pawn, std::string_view def, int ticks) {
  HediffRecord record = health::make_hediff(fight.world, pawn, fight.pack->get<HediffDef>(def), nullptr);
  record.ticks_to_disappear = ticks;
  health::add_hediff(fight.world, pawn, std::move(record));
}

void wall(Fight& fight, Cell cell) {
  Thing& thing = make_thing(fight.world, &fight.def("Wall"), &fight.def("Steel"));
  fight.sim.spawn(thing, cell);
}

const HediffDef& hediff(const Fight& fight, std::string_view name) { return fight.pack->get<HediffDef>(name); }

const PawnCapacityDef& capacity(const Fight& fight, std::string_view name) {
  return fight.pack->get<PawnCapacityDef>(name);
}

}  // namespace

TEST_CASE("psycasts: each combat psycast's level, heat, psyfocus, warmup, range, duration and radius come from its Def") {
  // Royalty Abilities.xml (with PsycastBase's range 24.9 and warmupTime 1,
  // Ability_Duration 0): warmup seconds * 60 = ticks for AimingDelayFactor 1.
  struct Row {
    std::string_view name;
    int level;
    float heat;
    float psyfocus;
    int warmup;
    float range;
    float duration;
    float radius;
  };
  const Row rows[] = {
      {"Painblock", 1, 8.0f, 0.02f, 15, 24.9f, 120.0f, 0.0f},
      {"Stun", 1, 12.0f, 0.01f, 15, 24.9f, 3.0f, 0.0f},
      {"Burden", 1, 8.0f, 0.01f, 15, 29.9f, 20.0f, 0.0f},
      {"BlindingPulse", 2, 20.0f, 0.01f, 60, 24.9f, 30.0f, 3.9f},
      {"Beckon", 3, 20.0f, 0.01f, 15, 19.9f, 8.0f, 0.0f},
      {"VertigoPulse", 3, 30.0f, 0.02f, 60, 24.9f, 20.0f, 3.9f},
      {"ChaosSkip", 3, 18.0f, 0.02f, 15, 24.9f, 0.0f, 0.0f},
      {"Skip", 4, 25.0f, 0.02f, 15, 27.9f, 0.0f, 0.0f},
      {"Wallraise", 4, 35.0f, 0.02f, 60, 24.9f, 0.0f, 0.0f},
      {"Smokepop", 4, 30.0f, 0.02f, 60, 24.9f, 0.0f, 0.0f},
      {"Focus", 4, 15.0f, 0.03f, 15, 27.9f, 60.0f, 0.0f},
      {"Berserk", 5, 40.0f, 0.04f, 15, 19.9f, 15.0f, 0.0f},
      {"Invisibility", 5, 45.0f, 0.03f, 60, 19.9f, 15.0f, 0.0f},
      {"Flashstorm", 5, 65.0f, 0.04f, 60, 19.9f, 164.0f, 13.9f},
      {"BerserkPulse", 6, 65.0f, 0.06f, 60, 14.9f, 10.0f, 2.9f},
      {"MassChaosSkip", 6, 40.0f, 0.03f, 60, 24.9f, 0.0f, 7.9f},
      {"BulletShield", 6, 65.0f, 0.04f, 60, 24.9f, 15.0f, 4.9f},
  };
  Psycaster scene(6);
  for (const Row& row : rows) {
    const AbilityDef& def = ability_def(scene.fight, row.name);
    const int id = gain(scene.fight, scene.caster, row.name);
    const AbilityState& ability = ability_of(scene.caster, id);
    CHECK(def.is_psycast());
    CHECK_EQ(def.level, row.level);
    CHECK_EQ(def.entropy_gain(), row.heat);
    CHECK_EQ(def.psyfocus_cost(), row.psyfocus);
    CHECK_EQ(combat::warmup_ticks(scene.fight.world, scene.caster, ability), row.warmup);
    CHECK_EQ(combat::effective_range(scene.fight.world, scene.caster, ability), row.range);
    CHECK_EQ(combat::effect_duration_seconds(scene.fight.world, scene.caster, def), row.duration);
    CHECK_EQ(def.effect_radius(), row.radius);
    // No psycast has a cooldown or charges.
    CHECK(!combat::has_cooldown(ability));
    CHECK(!combat::uses_charges(ability));
  }
}

TEST_CASE("psycasts: Skip carries an enemy past a wall to a cell next to an ally, stuns it and ends its job") {
  // A wall runs along x = 17 from z = 0 to 10. The pirate at (15, 10)
  // stands on one side, the drafted ally at (20, 13) on the other; the line
  // of sight Skip needs from its target to the destination passes over the
  // wall's end.
  Psycaster scene(4);
  Fight& fight = scene.fight;
  Pawn& pirate = scene.target;
  Pawn& ally = fight.spawn_human(fight.colony, Cell(20, 13));
  set_drafted(fight.world, fight.sim.ai(), ally, true);
  for (int z = 0; z <= 10; ++z) wall(fight, Cell(17, z));
  const int skip = gain(fight, scene.caster, "Skip");
  const Cell beside_ally(19, 13);
  REQUIRE(gen_sight::line_of_sight(pirate.position, beside_ally, *fight.map));

  // Refused destinations, by the query and the cast path alike: on the wall,
  // behind it from the target, on a closed colony door the pirate cannot
  // pass, and none at all.
  REQUIRE(!gen_sight::line_of_sight(pirate.position, Cell(19, 5), *fight.map));
  scene.check_refused(skip, LocalTarget(&pirate), CastRefusal::InvalidDestination, LocalTarget(Cell(17, 5)));
  scene.check_refused(skip, LocalTarget(&pirate), CastRefusal::InvalidDestination, LocalTarget(Cell(19, 5)));
  Thing& door = make_thing(fight.world, &fight.def("Door"), &fight.def("Steel"));
  door.faction = fight.colony->id;
  fight.sim.spawn(door, Cell(18, 15));
  REQUIRE(gen_sight::line_of_sight(pirate.position, Cell(18, 15), *fight.map));
  scene.check_refused(skip, LocalTarget(&pirate), CastRefusal::InvalidDestination, LocalTarget(Cell(18, 15)));
  scene.check_refused(skip, LocalTarget(&pirate), CastRefusal::InvalidDestination);

  const int pirate_job_before = pirate.ai.cur_job.has_value() ? pirate.ai.cur_job->load_id : -1;
  cast_now(scene, skip, LocalTarget(&pirate), LocalTarget(beside_ally));
  // CompAbilityEffect_Teleport.Apply: the pirate stands next to the ally,
  // stunned for stunTicks 18 to 60 (its own stance tick after the caster's,
  // which has the lower id, already counted one down), and its job ended
  // (Pawn.Notify_Teleported).
  CHECK(pirate.position == beside_ally);
  CHECK(pirate.position.adjacent_to(ally.position));
  CHECK(fight.map->thing_grid().things_list_at(beside_ally).front() == &pirate);
  CHECK(pirate.combat.stunner.stun_ticks_left >= 17);
  CHECK(pirate.combat.stunner.stun_ticks_left <= 60);
  CHECK(!pirate.ai.cur_job.has_value() || pirate.ai.cur_job->load_id != pirate_job_before);
  // Psycast.Activate: 25 heat (less this tick's recovery).
  CHECK(health::entropy_value(scene.caster) > 24.9f);
}

TEST_CASE("psycasts: Skip refuses a skip-resistant target through its Valid, as the cast path does") {
  Psycaster scene(4);
  Fight& fight = scene.fight;
  const int skip = gain(fight, scene.caster, "Skip");
  // The apocriton's kind is skipResistant (CompAbilityEffect_Teleport.CanSkipTarget).
  const PawnKindDef& apocriton = fight.pack->get<PawnKindDef>("Mech_Apocriton");
  CHECK(apocriton.skip_resistant);
  Pawn& mech = *as_pawn(make_thing(fight.world, apocriton.race));
  mech.kind_def = &apocriton;
  mech.faction = fight.pirates->id;
  fight.sim.spawn(mech, Cell(12, 14));
  scene.check_refused(skip, LocalTarget(&mech), CastRefusal::CompInvalidTarget, LocalTarget(Cell(12, 16)));
}

TEST_CASE("psycasts: ChaosSkip throws its target to a random standable cell 6.9 to 24.9 cells away") {
  Psycaster scene(3);
  Fight& fight = scene.fight;
  const int chaos = gain(fight, scene.caster, "ChaosSkip");
  // A random destination: the cast takes none.
  CHECK(!combat::needs_destination(ability_of(scene.caster, chaos)));
  cast_until_last_tick(scene, chaos, LocalTarget(&scene.target));
  const Cell from = scene.target.position;
  fight.sim.tick();
  const Cell to = scene.target.position;
  CHECK(to != from);
  CHECK(to.distance_to(from) >= 6.9f);
  CHECK(to.distance_to(from) <= 24.9f);
  CHECK(gen_grid::standable(to, *fight.map));
  // stunTicks 70 to 120.
  CHECK(scene.target.combat.stunner.stun_ticks_left >= 69);
  CHECK(scene.target.combat.stunner.stun_ticks_left <= 120);
}

TEST_CASE("psycasts: MassChaosSkip throws every pawn within 7.9 cells, each within sight of where it stood") {
  Psycaster scene(6);
  Fight& fight = scene.fight;
  Pawn& second = fight.spawn_human(fight.pirates, Cell(18, 12));
  Pawn& third = fight.spawn_human(fight.pirates, Cell(17, 6));
  Pawn& outside = fight.spawn_human(fight.pirates, Cell(30, 10));
  const int mass = gain(fight, scene.caster, "MassChaosSkip");
  const std::vector<Pawn*> thrown{&scene.target, &second, &third};
  cast_until_last_tick(scene, mass, LocalTarget(Cell(16, 10)));
  std::vector<Cell> before;
  for (const Pawn* pawn : thrown) {
    // Still within 7.9 cells of the centre when the cast goes off.
    REQUIRE(pawn->position.distance_to(Cell(16, 10)) <= 7.9f);
    before.push_back(pawn->position);
  }
  REQUIRE(outside.position.distance_to(Cell(16, 10)) > 7.9f);
  fight.sim.tick();
  for (std::size_t i = 0; i < thrown.size(); ++i) {
    const Cell to = thrown[i]->position;
    CHECK(to != before[i]);
    CHECK(to.distance_to(before[i]) >= 6.9f);
    CHECK(to.distance_to(before[i]) <= 24.9f);
    CHECK(gen_sight::line_of_sight(before[i], to, *fight.map));
  }
  // The pawn outside the 7.9 radius is left alone.
  CHECK_EQ(outside.combat.stunner.stun_ticks_left, 0);
}

TEST_CASE("psycasts: Wallraise raises rocks in its pattern that push pawns and items aside, block sight and shots, and fall") {
  Psycaster scene(4);
  Fight& fight = scene.fight;
  const int wallraise = gain(fight, scene.caster, "Wallraise");
  // A pattern cell on a wall is refused (CompAbilityEffect_Wallraise.Valid:
  // a filled cell), by the query and the cast path alike.
  wall(fight, Cell(12, 16));
  scene.check_refused(wallraise, LocalTarget(Cell(12, 15)), CastRefusal::CompInvalidTarget);
  // A pawn is no target (canTargetPawns false).
  scene.check_refused(wallraise, LocalTarget(&scene.target), CastRefusal::InvalidTarget);

  Pawn& ally = fight.spawn_human(fight.colony, Cell(11, 10));
  set_drafted(fight.world, fight.sim.ai(), ally, true);
  Thing& steel = make_thing(fight.world, &fight.def("Steel"));
  fight.sim.spawn(steel, Cell(10, 11));
  Pawn& rifleman = fight.spawn_human(fight.colony, Cell(2, 2), "Gun_AssaultRifle");
  const std::optional<VerbRef> rifle = combat::try_get_attack_verb(fight.world, rifleman, nullptr);
  REQUIRE(rifle.has_value());
  // Before: a shot from (6, 10) at (15, 10) has its line.
  CHECK(combat::can_hit_target_from(fight.world, rifleman, *rifle, Cell(6, 10), LocalTarget(Cell(15, 10))));
  const std::uint64_t sight_before = fight.map->sight_version();

  cast_now(scene, wallraise, LocalTarget(Cell(10, 10)));
  const int raised_tick = fight.world.tick();
  // The pattern (0, 0), (1, 0), (-1, 0), (0, 1), (0, -1) around (10, 10).
  const std::vector<Cell> cells{{10, 10}, {11, 10}, {9, 10}, {10, 11}, {10, 9}};
  std::vector<Thing*> rocks;
  for (const Cell c : cells) {
    Building* edifice = gen_grid::get_edifice(c, *fight.map);
    REQUIRE(edifice != nullptr);
    CHECK_EQ(edifice->def->def_name, "RaisedRocks");
    CHECK(edifice->faction == kNoFaction);
    rocks.push_back(edifice);
  }
  // The edifice grid changed: the observation cache's sight key moves.
  CHECK(fight.map->sight_version() != sight_before);
  CHECK(!gen_sight::line_of_sight(Cell(6, 10), Cell(15, 10), *fight.map));
  CHECK(!combat::can_hit_target_from(fight.world, rifleman, *rifle, Cell(6, 10), LocalTarget(Cell(15, 10))));
  // The ally on (11, 10) moved to the first radial cell around it it could
  // stand on (Pawn_PathFollower.TryRecoverFromUnwalkablePosition).
  Cell expected_ally = Cell::invalid();
  for (const Cell offset : gen_radial::radial_pattern()) {
    if (gen_grid::walkable_by(Cell(11, 10) + offset, *fight.map, &ally)) {
      expected_ally = Cell(11, 10) + offset;
      break;
    }
  }
  CHECK(ally.position == expected_ally);
  CHECK(std::ranges::find(cells, ally.position) == cells.end());
  // The steel left (10, 11) and came back on the first of the nine radial
  // cells around it that is walkable and empty.
  REQUIRE(steel.spawned);
  CHECK(std::ranges::find(cells, steel.position) == cells.end());
  CHECK(steel.position.adjacent_to(Cell(10, 11)));
  CHECK_EQ(fight.map->thing_grid().things_list_at(steel.position).size(), 1u);

  // CompLifespan on the Rare list: the rock registers on the tick it spawned
  // and ages 250 on each of its rare ticks (thingIDNumber % 250); at age
  // -1 + 41 * 250 >= 10000 it is killed.
  Thing& rock = *rocks.front();
  CHECK_EQ(lifespan_ticks_left(rock), 10001);
  int first_rare = raised_tick;
  while (first_rare % 250 != rock.id % 250) ++first_rare;
  const int expiry = first_rare + 40 * 250;
  // Keep the long wait free of the fight.
  for (Pawn* pawn : {&scene.target, &ally, &rifleman}) despawn(fight.world, *pawn);
  fight.sim.run(expiry - 1 - fight.world.tick());
  CHECK(rock.spawned);
  CHECK_EQ(lifespan_ticks_left(rock), 1);
  fight.sim.tick();
  CHECK(rock.destroyed);
  CHECK(gen_grid::get_edifice(Cell(10, 10), *fight.map) == nullptr);
  // Every rock falls within the 250 ticks of its own bucket.
  fight.sim.run(250);
  for (const Thing* other : rocks) CHECK(other->destroyed);
  CHECK(gen_sight::line_of_sight(Cell(6, 10), Cell(15, 10), *fight.map));
}

TEST_CASE("psycasts: Invisibility hides the target from enemy guns, melee and turrets until its hediff disappears") {
  Fight fight({40, 21}, 7, {.think_tree_inserts = {}, .simulate_power_nets = false});
  Pawn& caster = fight.spawn_human(fight.colony, Cell(5, 10));
  Pawn& ally = fight.spawn_human(fight.colony, Cell(2, 2));
  fight.sim.start();
  give_psylink(fight, caster, 5);
  set_drafted(fight.world, fight.sim.ai(), caster, true);
  set_drafted(fight.world, fight.sim.ai(), ally, true);
  const int invisibility = gain(fight, caster, "Invisibility");
  REQUIRE(queue_casting_job(fight.world, fight.sim.ai(), caster, invisibility, LocalTarget(&caster)) ==
          CastRefusal::None);
  // warmupTime 1 s.
  fight.sim.run(60);
  const HediffRecord* hidden = health::first_hediff_of_def(caster, fight.pack->get<HediffDef>("PsychicInvisibility"));
  REQUIRE(hidden != nullptr);
  // Ability_Duration 15 s with no duration multiplier: 900 ticks, one
  // counted down by the caster's own hediff tick of the cast tick.
  CHECK_EQ(hidden->ticks_to_disappear, 899);
  CHECK(is_psychologically_invisible(fight.world, caster));
  const int cast_tick = fight.world.tick();

  Pawn& rifleman = fight.spawn_human(fight.pirates, Cell(20, 10), "Gun_AssaultRifle");
  Pawn& brawler = fight.spawn_human(fight.pirates, Cell(6, 11), "MeleeWeapon_Knife", "Steel");
  Thing& turret_thing = make_thing(fight.world, &fight.def("Turret_MiniTurret"), &fight.def("Steel"));
  turret_thing.faction = fight.pirates->id;
  fight.sim.spawn(turret_thing, Cell(20, 14));
  Building& turret = *as_building(turret_thing);

  // Verb.CanHitTargetFrom: no verb of a hostile caster hits it, ranged or melee.
  const std::optional<VerbRef> rifle = combat::try_get_attack_verb(fight.world, rifleman, &caster);
  const std::optional<VerbRef> knife = combat::try_get_melee_verb(fight.world, brawler, &caster);
  REQUIRE(rifle.has_value());
  REQUIRE(knife.has_value());
  CHECK(!combat::can_hit_target(fight.world, rifleman, *rifle, LocalTarget(&caster)));
  CHECK(!combat::can_hit_target(fight.world, brawler, *knife, LocalTarget(&caster)));
  // Pawn.ThreatDisabled, and GenHostility.HostileTo between a turret and an
  // invisible pawn.
  CHECK(threat_disabled(fight.world, caster, nullptr));
  CHECK(!hostile_to(fight.world, turret, caster));
  CHECK(hostile_to(fight.world, rifleman, caster));
  const std::vector<Thing*> turret_targets = fight.map->attack_targets_cache().get_potential_targets_for(turret);
  CHECK(std::ranges::find(turret_targets, &caster) == turret_targets.end());
  // The observation rule: hidden from the hostile pawns, known to the ally.
  CHECK(hidden_by_invisibility(fight.world, rifleman, caster));
  CHECK(!hidden_by_invisibility(fight.world, ally, caster));
  // The targeter: a caster of another faction is not offered the pawn; its
  // own faction is (Painblock from the ally).
  CHECK(invisible_untargetable_by(fight.world, rifleman, caster));
  CHECK(!invisible_untargetable_by(fight.world, ally, caster));
  // A hit does not reveal it: recoverFromDisruptedTicks is 0.
  DamageInfo cut;
  cut.def = &fight.pack->get<DamageDef>("Cut");
  cut.amount = 1.0f;
  combat::take_damage(fight.world, caster, cut);
  CHECK(is_psychologically_invisible(fight.world, caster));

  // The pirates have no lord and would wander off: stunned, they stay where
  // the legality is checked again once the invisibility ends. The ally
  // leaves, so the caster is the turret's one possible target.
  combat::stun_for(rifleman, 2000);
  combat::stun_for(brawler, 2000);
  despawn(fight.world, ally);
  // The turret never takes it while it lasts.
  int ended = -1;
  for (int i = 0; i < 1000 && ended < 0; ++i) {
    fight.sim.tick();
    if (!is_psychologically_invisible(fight.world, caster)) {
      ended = fight.world.tick();
      break;
    }
    CHECK(turret.turret->target.thing != &caster);
  }
  // HediffComp_Disappears: gone on the tick its count reaches 0.
  CHECK_EQ(ended, cast_tick + 899);
  CHECK(!health::has_hediff(caster, fight.pack->get<HediffDef>("PsychicInvisibility")));
  CHECK(combat::can_hit_target(fight.world, rifleman, *rifle, LocalTarget(&caster)));
  CHECK(combat::can_hit_target(fight.world, brawler, *knife, LocalTarget(&caster)));
  CHECK(hostile_to(fight.world, turret, caster));
  // Visible, the caster is the turret's target within its next searches.
  for (int i = 0; i < 60 && turret.turret->target.thing != &caster; ++i) fight.sim.tick();
  CHECK(turret.turret->target.thing == &caster);
}

TEST_CASE("psycasts: invisibility gives way to a stun on a pawn that is not the player's, to downing and to fire") {
  Fight fight({40, 21});
  Pawn& pirate = fight.spawn_human(fight.pirates, Cell(10, 10));
  Pawn& colonist = fight.spawn_human(fight.colony, Cell(20, 10));
  fight.sim.start();
  add_for(fight, pirate, "PsychicInvisibility", 2000);
  add_for(fight, colonist, "PsychicInvisibility", 2000);
  // HediffComp_Invisibility.CompPostPostAdd: BecomeInvisible(instant).
  CHECK(is_psychologically_invisible(fight.world, pirate));
  CHECK(is_psychologically_invisible(fight.world, colonist));
  CHECK_EQ(pirate.health.invisibility.last_became_invisible_tick, fight.world.tick());
  // ForcedVisible: a stunned pawn not of the player's faction.
  combat::stun_for(pirate, 30);
  combat::stun_for(colonist, 30);
  CHECK(!is_psychologically_invisible(fight.world, pirate));
  CHECK(is_psychologically_invisible(fight.world, colonist));
  // The comp's tick records the forced visibility and, once the stun ends,
  // the pawn turns invisible again.
  fight.sim.tick();
  CHECK_EQ(pirate.health.invisibility.last_forced_visible_tick, fight.world.tick());
  fight.sim.run(30);
  CHECK(is_psychologically_invisible(fight.world, pirate));
  // Downed pawns and burning pawns are always visible.
  colonist.health.state = PawnHealthState::Down;
  CHECK(!is_psychologically_invisible(fight.world, colonist));
  colonist.health.state = PawnHealthState::Mobile;
  combat::try_attach_fire(fight.world, colonist, 0.5f, nullptr);
  CHECK(!is_psychologically_invisible(fight.world, colonist));
}

TEST_CASE("psycasts: Beckon walks its target to the cell next to the caster until its job expires") {
  Psycaster scene(3);
  Fight& fight = scene.fight;
  Pawn& pirate = scene.target;
  // An explicit Idle intent keeps the drafted caster from punching the pirate
  // once it stands next to it (JobDriver_Wait.CheckForAutoAttack), which
  // would draw the pirate's close melee reaction over the walk.
  set_intent(scene.caster, PawnIntent{IntentKind::Idle, {}, {}});
  const int beckon = gain(fight, scene.caster, "Beckon");
  cast_now(scene, beckon, LocalTarget(&pirate));
  // CompAbilityEffect_ForceJob: GotoMindControlled to the caster's
  // InteractionCell, the first of GenAdj.AdjacentCells (north first) that is
  // standable, doorless and touches the caster: (5, 11). Ability_Duration
  // 8 s * PsychicSensitivity 1 = 480 ticks.
  REQUIRE(pirate.ai.cur_job.has_value());
  const Job& job = *pirate.ai.cur_job;
  CHECK_EQ(job.def->def_name, "GotoMindControlled");
  CHECK(job.target_a.cell_of() == Cell(5, 11));
  CHECK_EQ(job.expiry_interval, 480);
  CHECK(!job.def->casual_interruptible);
  CHECK(!job.def->player_interruptible);
  const int start = job.start_tick;
  // The expiry ends the job on the first hash tick of 480 from start + 480.
  int expected_end = start + 480;
  while (!gen::is_hash_interval_tick(expected_end, pirate.id, 480)) ++expected_end;
  bool arrived = false;
  while (fight.world.tick() < expected_end - 1) {
    fight.sim.tick();
    arrived = arrived || pirate.position == Cell(5, 11);
    REQUIRE(pirate.ai.cur_job.has_value());
    CHECK_EQ(pirate.ai.cur_job->def->def_name, "GotoMindControlled");
  }
  CHECK(arrived);
  CHECK(pirate.position == Cell(5, 11));
  fight.sim.tick();
  CHECK(!pirate.ai.cur_job.has_value() || pirate.ai.cur_job->def->def_name != "GotoMindControlled");
}

TEST_CASE("psycasts: BerserkPulse drives every pawn within 2.9 cells berserk, and two colonists fight each other") {
  Psycaster scene(6);
  Fight& fight = scene.fight;
  despawn(fight.world, scene.target);
  Pawn& first = fight.spawn_human(fight.colony, Cell(18, 10));
  Pawn& second = fight.spawn_human(fight.colony, Cell(19, 10));
  Pawn& outside = fight.spawn_human(fight.colony, Cell(18, 16));
  const int pulse = gain(fight, scene.caster, "BerserkPulse");
  // Range 14.9 from the caster at (5, 10): (18, 10) is 13 away.
  cast_now(scene, pulse, LocalTarget(Cell(18, 10)));
  for (Pawn* pawn : {&first, &second}) {
    REQUIRE(pawn->in_mental_state());
    CHECK_EQ(pawn->ai.mind.mental_state->def->def_name, "Berserk");
    // Ability_Duration 10 s * PsychicSensitivity 1.
    CHECK_EQ(pawn->ai.mind.mental_state->force_recover_after_ticks, 600);
  }
  CHECK(!outside.in_mental_state());
  CHECK(!scene.caster.in_mental_state());
  // MentalState_Berserk: each attacks the nearest standing pawn, the other.
  CHECK(hostile_to(fight.world, first, second));
  bool fought = false;
  for (int i = 0; i < 400 && !fought; ++i) {
    fight.sim.tick();
    const auto hurt = [](const Pawn& pawn) {
      return std::ranges::any_of(pawn.health.hediffs, [](const HediffRecord& h) { return h.hediff_class == HediffClass::Injury; });
    };
    fought = hurt(first) || hurt(second);
  }
  CHECK(fought);
}

TEST_CASE("psycasts: BlindingPulse halves the sight of every sensitive pawn within 3.9 cells for 30 seconds") {
  Psycaster scene(2);
  Fight& fight = scene.fight;
  // A drafted colonist stays put for the duration; the pirates wander.
  Pawn& near = fight.spawn_human(fight.colony, Cell(17, 12));
  set_drafted(fight.world, fight.sim.ai(), near, true);
  Pawn& deaf = fight.spawn_human(fight.pirates, Cell(16, 8));
  deaf.traits.push_back(TraitRecord{&fight.pack->get<TraitDef>("PsychicSensitivity"), -2});
  Pawn& far = fight.spawn_human(fight.pirates, Cell(25, 10));
  CHECK_EQ(stat(fight, deaf, "PsychicSensitivity"), 0.0f);
  const int pulse = gain(fight, scene.caster, "BlindingPulse");
  cast_now(scene, pulse, LocalTarget(Cell(16, 10)));
  const HediffDef& blindness = hediff(fight, "PsychicBlindness");
  const PawnCapacityDef& sight = capacity(fight, "Sight");
  for (Pawn* pawn : {&scene.target, &near}) {
    const HediffRecord* record = health::first_hediff_of_def(*pawn, blindness);
    REQUIRE(record != nullptr);
    // onlyBrain; 30 s with no duration multiplier, less the target's own
    // tick of the cast tick.
    CHECK(health::part_of(*pawn, *record) == health::brain(*pawn));
    CHECK_EQ(record->ticks_to_disappear, 1799);
    // Sight postFactor 0.5 through capacityFactorEffectMultiplier
    // PsychicSensitivity 1: 1 - (1 - 0.5) * 1.
    CHECK_EQ(health::capacity_level(fight.world, *pawn, sight), 0.5f);
  }
  // Psycast.CanApplyPsycastTo skips the psychically deaf pawn; the far one is
  // outside the radius.
  CHECK(!health::has_hediff(deaf, blindness));
  CHECK(!health::has_hediff(far, blindness));
  fight.sim.run(1799);
  CHECK(!health::has_hediff(near, blindness));
  CHECK_EQ(health::capacity_level(fight.world, near, sight), 1.0f);
}

TEST_CASE("psycasts: VertigoPulse makes its targets vomit and wander for 20 seconds") {
  Psycaster scene(3);
  Fight& fight = scene.fight;
  Pawn& near = fight.spawn_human(fight.pirates, Cell(17, 12));
  const int pulse = gain(fight, scene.caster, "VertigoPulse");
  cast_now(scene, pulse, LocalTarget(Cell(16, 10)));
  const HediffDef& vertigo = hediff(fight, "PsychicVertigo");
  for (Pawn* pawn : {&scene.target, &near}) {
    const HediffRecord* record = health::first_hediff_of_def(*pawn, vertigo);
    REQUIRE(record != nullptr);
    // Ability_Duration 20 s * PsychicSensitivity 1.
    CHECK_EQ(record->ticks_to_disappear, 1199);
  }
  // The stage's vomitMtbDays 0.00005787 (about 3.5 ticks) fires on the first
  // 600-tick hash check: JobDriver_Vomit for 300 to 900 ticks.
  // HediffComp_Disorientation (wanderMtbHours 0.05) sends a pawn whose job is
  // suspendable on a 180-tick GotoMindControlled wander within 3 cells.
  std::set<ThingId> vomited;
  std::set<ThingId> wandered;
  for (int i = 0; i < 1199; ++i) {
    fight.sim.tick();
    for (Pawn* pawn : {&scene.target, &near}) {
      if (!pawn->ai.cur_job.has_value()) continue;
      const Job& job = *pawn->ai.cur_job;
      if (job.def->def_name == "Vomit") vomited.insert(pawn->id);
      if (job.def->def_name == "GotoMindControlled") {
        CHECK_EQ(job.expiry_interval, 180);
        wandered.insert(pawn->id);
      }
    }
  }
  CHECK_EQ(vomited.size(), 2u);
  CHECK(!wandered.empty());
  for (Pawn* pawn : {&scene.target, &near}) CHECK(!health::has_hediff(*pawn, vertigo));
}

TEST_CASE("psycasts: Focus raises sight, hearing and moving by 30% for 60 seconds") {
  Psycaster scene(4);
  Fight& fight = scene.fight;
  Pawn& ally = fight.spawn_human(fight.colony, Cell(8, 10));
  set_drafted(fight.world, fight.sim.ai(), ally, true);
  const int focus = gain(fight, scene.caster, "Focus");
  cast_now(scene, focus, LocalTarget(&ally));
  const HediffRecord* record = health::first_hediff_of_def(ally, hediff(fight, "PsychicFocus"));
  REQUIRE(record != nullptr);
  // 60 s * PsychicSensitivity 1, less the ally's own tick of the cast tick.
  CHECK_EQ(record->ticks_to_disappear, 3599);
  for (const std::string_view name : {"Sight", "Hearing", "Moving"}) {
    CHECK_EQ(health::capacity_level(fight.world, ally, capacity(fight, name)), 1.3f);
  }
}

TEST_CASE("psycasts: the Smokepop psycast fills 3.5 cells with blind smoke a turret cannot target through") {
  // The turret's target, the colonist at (32, 10), lies 18 cells from it;
  // the smoke at (40, 10) covers every line between them.
  Fight fight({60, 21}, 7, {.think_tree_inserts = {}, .simulate_power_nets = false});
  Pawn& caster = fight.spawn_human(fight.colony, Cell(20, 3));
  Pawn& colonist = fight.spawn_human(fight.colony, Cell(32, 10));
  fight.sim.start();
  give_psylink(fight, caster, 4);
  set_drafted(fight.world, fight.sim.ai(), caster, true);
  set_drafted(fight.world, fight.sim.ai(), colonist, true);
  const int smokepop = gain(fight, caster, "Smokepop");
  REQUIRE(queue_casting_job(fight.world, fight.sim.ai(), caster, smokepop, LocalTarget(Cell(40, 10))) ==
          CastRefusal::None);
  fight.sim.run(60);
  // The Smoke explosion's cells (radius 3.5) take postExplosionGasAmount 255;
  // the explosion affects them over the next ticks.
  fight.sim.run(5);
  const GasGrid& gas = fight.map->gas_grid();
  CHECK_EQ(gas.density_at(Cell(40, 10), GasType::BlindSmoke), 255);
  CHECK_EQ(gas.density_at(Cell(43, 10), GasType::BlindSmoke), 255);
  CHECK_EQ(gas.density_at(Cell(44, 10), GasType::BlindSmoke), 0);
  Thing& turret_thing = make_thing(fight.world, &fight.def("Turret_MiniTurret"), &fight.def("Steel"));
  turret_thing.faction = fight.pirates->id;
  fight.sim.spawn(turret_thing, Cell(50, 10));
  Building& turret = *as_building(turret_thing);
  fight.sim.run(60);
  // TargetScanFlags.LOSBlockableByGas: no target through the smoke.
  CHECK(!turret.turret->target.is_valid());
  // The same turret with no smoke in the way takes the colonist.
  Fight open({60, 21}, 7, {.think_tree_inserts = {}, .simulate_power_nets = false});
  Pawn& open_colonist = open.spawn_human(open.colony, Cell(32, 10));
  open.sim.start();
  set_drafted(open.world, open.sim.ai(), open_colonist, true);
  Thing& open_turret = make_thing(open.world, &open.def("Turret_MiniTurret"), &open.def("Steel"));
  open_turret.faction = open.pirates->id;
  open.sim.spawn(open_turret, Cell(50, 10));
  open.sim.run(60);
  CHECK(as_building(open_turret)->turret->target.thing == &open_colonist);
  static_cast<void>(colonist);
}

TEST_CASE("psycasts: the skipshield spawns where cast and stops shots both ways") {
  Psycaster scene(6);
  Fight& fight = scene.fight;
  const int bullet_shield = gain(fight, scene.caster, "BulletShield");
  // A wall cell is refused (CompAbilityEffect_Spawn.Valid: a filled cell).
  wall(fight, Cell(12, 16));
  scene.check_refused(bullet_shield, LocalTarget(Cell(12, 16)), CastRefusal::CompInvalidTarget);
  despawn(fight.world, scene.target);
  cast_now(scene, bullet_shield, LocalTarget(Cell(20, 10)));
  Thing* shield = nullptr;
  for (Thing* thing : fight.map->thing_grid().things_list_at(Cell(20, 10))) {
    if (thing->def->def_name == "BulletShieldPsychic") shield = thing;
  }
  REQUIRE(shield != nullptr);
  CHECK(shield->faction == kNoFaction);
  CHECK(combat::interceptor_active(fight.world, *shield));
  // CompDestroyAfterDelay: 900 ticks from its spawn.
  CHECK_EQ(destroy_after_delay_ticks_left(fight.world, *shield), 900);

  Pawn& inside = fight.spawn_human(fight.colony, Cell(21, 10), "Gun_AssaultRifle");
  Pawn& outside = fight.spawn_human(fight.pirates, Cell(32, 10), "Gun_AssaultRifle");
  const auto fire_at = [&](Pawn& shooter, Cell cell, std::uint16_t sub) -> Projectile& {
    Projectile& bullet = *as_projectile(make_thing(fight.world, &fight.def("Bullet_AssaultRifle")));
    spawn(fight.world, bullet, shooter.position);
    combat::LaunchParams params;
    params.launcher = &shooter;
    params.origin = combat::draw_pos(fight.world, shooter);
    params.used_target = LocalTarget(cell);
    params.intended_target = LocalTarget(cell);
    params.hit_flags = ProjectileHitFlags::NonTargetWorld;
    Rand rand = fight.world.rand(combat::rng::kProjectileShot, shooter.id, sub);
    combat::launch(fight.world, bullet, params, rand);
    return bullet;
  };
  Projectile& out = fire_at(inside, Cell(35, 10), 50);
  Projectile& in = fire_at(outside, Cell(15, 10), 50);
  for (int i = 0; i < 60 && !(out.destroyed && in.destroyed); ++i) fight.sim.tick();
  CHECK(out.destroyed);
  CHECK(in.destroyed);
  // Each stopped at the bubble's outline, 4.9 cells around (20, 10).
  CHECK(out.position.x <= 25);
  CHECK(in.position.x >= 25);
  CHECK(shield->interceptor->last_intercept_ticks > 0);
}

TEST_CASE("psycasts: SolarPinhole spawns a light where cast") {
  Psycaster scene(1);
  Fight& fight = scene.fight;
  fight.map->conditions.sky_glow = 0.0f;
  const int pinhole = gain(fight, scene.caster, "SolarPinhole");
  cast_now(scene, pinhole, LocalTarget(Cell(12, 12)));
  Thing* light = nullptr;
  for (Thing* thing : fight.map->thing_grid().things_list_at(Cell(12, 12))) {
    if (thing->def->def_name == "SolarPinhole") light = thing;
  }
  REQUIRE(light != nullptr);
  CHECK(fight.map->glow_grid().is_lit_glower(*light));
  fight.sim.tick();
  CHECK(fight.map->glow_grid().ground_glow_at(Cell(12, 12)) > 0.0f);
}

TEST_CASE("psycasts: psychic sensitivity scales Beckon's walk and a deaf target is out of reach") {
  Psycaster scene(3);
  Fight& fight = scene.fight;
  Pawn& sensitive = scene.target;
  sensitive.traits.push_back(TraitRecord{&fight.pack->get<TraitDef>("PsychicSensitivity"), 1});
  Pawn& deaf = fight.spawn_human(fight.pirates, Cell(12, 14));
  deaf.traits.push_back(TraitRecord{&fight.pack->get<TraitDef>("PsychicSensitivity"), -2});
  const int beckon = gain(fight, scene.caster, "Beckon");
  const int stun = gain(fight, scene.caster, "Stun");
  // Verb_CastPsycast.IsApplicableTo: CanApplyPsycastTo needs sensitivity.
  scene.check_refused(stun, LocalTarget(&deaf), CastRefusal::NotApplicable);
  scene.check_refused(beckon, LocalTarget(&deaf), CastRefusal::NotApplicable);
  cast_now(scene, beckon, LocalTarget(&sensitive));
  REQUIRE(sensitive.ai.cur_job.has_value());
  // 8 s * PsychicSensitivity 1.4 = 11.2 s, SecondsToTicks 672.
  CHECK_EQ(sensitive.ai.cur_job->expiry_interval, 672);
}

TEST_CASE("psycasts: a psylink raised to level 6 holds one random psycast of each level, masked when unported") {
  Fight fight;
  Pawn& pawn = fight.spawn_human(fight.pirates, Cell(5, 10));
  fight.sim.start();
  // PawnUtility.ChangePsylinkLevel on a pawn without a psylink: a level 1
  // PsychicAmplifier, whose PostAdd gives a level 1 psycast.
  health::change_psylink_level(fight.world, pawn, 1);
  CHECK_EQ(health::psylink_level(pawn), 1);
  REQUIRE(pawn.combat.abilities.abilities.size() == 1u);
  CHECK_EQ(pawn.combat.abilities.abilities[0].def->level, 1);
  // PawnGenerator's titled psycaster: SetLevelTo(maxPsylinkLevel), which
  // gives a psycast of each level gained.
  health::set_psylink_level(fight.world, pawn, 6);
  CHECK_EQ(health::psylink_level(pawn), 6);
  std::vector<int> levels;
  for (const AbilityState& ability : pawn.combat.abilities.abilities) levels.push_back(ability.def->level);
  std::ranges::sort(levels);
  CHECK(levels == (std::vector<int>{1, 2, 3, 4, 5, 6}));
  // The psycasts the sim does not run, which a controller masks off: the
  // social Word psycasts, the utility casts and the two whose effects are
  // deferred (Flashstorm's condition, ManhunterPulse's mental state).
  const std::set<std::string> unported{"EntropyDump",  "ManhunterPulse", "Waterskip",      "Flashstorm",
                                       "WordOfTrust",  "WordOfJoy",      "WordOfLove",     "WordOfSerenity",
                                       "WordOfInspiration", "Farskip",   "Neuroquake",     "Chunkskip"};
  int psycasts = 0;
  for (const AbilityDef& def : fight.pack->defs<AbilityDef>()) {
    if (!def.is_psycast()) continue;
    ++psycasts;
    CHECK_EQ(ability_cast_ported(def), !unported.contains(def.def_name));
  }
  CHECK_EQ(psycasts, 29);
}

TEST_CASE("psycasts: a caster that chaos skips itself lands, is stunned and loses its cast job") {
  Psycaster scene(3);
  Fight& fight = scene.fight;
  const int chaos = gain(fight, scene.caster, "ChaosSkip");
  cast_until_last_tick(scene, chaos, LocalTarget(&scene.caster));
  const Cell from = scene.caster.position;
  fight.sim.tick();
  CHECK(scene.caster.position.distance_to(from) >= 6.9f);
  CHECK(scene.caster.combat.stunner.stun_ticks_left >= 69);
  // Pawn.Notify_Teleported ended the cast job (CastAbilityOnThing) the cast
  // ran from.
  CHECK(!casting_job(scene.caster, chaos));
  fight.sim.run(200);
  CHECK(scene.caster.spawned);
}

TEST_CASE("psycasts: a pawn skipped while it aims loses the aim with its job") {
  Psycaster scene(4);
  Fight& fight = scene.fight;
  Pawn& ally = fight.spawn_human(fight.colony, Cell(8, 12), "Gun_AssaultRifle");
  set_drafted(fight.world, fight.sim.ai(), ally, true);
  const int skip = gain(fight, scene.caster, "Skip");
  cast_until_last_tick(scene, skip, LocalTarget(&ally), LocalTarget(Cell(8, 16)));
  // The ally aims at the pirate (Gun_AssaultRifle: a 1 s warmup).
  const std::optional<VerbRef> rifle = combat::try_get_attack_verb(fight.world, ally, &scene.target);
  REQUIRE(rifle.has_value());
  REQUIRE(combat::start_attack(fight.world, ally, *rifle, &scene.target));
  REQUIRE(ally.combat.stance.kind == StanceKind::Warmup);
  fight.sim.tick();
  CHECK(ally.position == Cell(8, 16));
  // Pawn.Notify_Teleported ended its job, and the job's cleanup cancelled the
  // aim (CancelBusyStanceSoft); the skip's stun holds it.
  CHECK(ally.combat.stance.kind != StanceKind::Warmup);
  CHECK(ally.combat.stunner.stun_ticks_left >= 17);
}
