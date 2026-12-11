// The Biotech gene abilities and the equipment abilities through the
// Simulation: the hemogen resource (Gene_Hemogen, Gene_HemogenDrain,
// HemogenCraving), PiercingSpine (CompAbilityEffect_LaunchProjectile with
// HemogenCost), AcidSpray and FoamSpray (CompAbilityEffect_SprayLiquid and
// Projectile_Liquid), FireBurst, Longjump (Verb_CastAbilityJump with the
// PawnFlyer), the legality query against the cast path, the vanilla AI's
// casts (JobGiver_AIFightEnemy.GetAbilityJob), and the hellcat rifle's burner
// (CompEquippableAbilityReloadable, CompAbilityEffect_FireSpew and
// CompAbilityEffect_Burner).
//
// The numbers come from the Biotech AbilityDefs and GeneDefs, the Anomaly
// weapon defs and the Core stats: a 30-year-old human's AimingDelayFactor is
// 1, so a warmup of w seconds is SecondsToTicks(w) ticks.

#include <string_view>
#include <vector>

#include "ability_fixture.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/hemogen.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/terrain_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using namespace rwsim::game_test;

namespace {

// Pawn_GeneTracker.AddGene of a xenogene: Gene_Resource.PostAdd fills a
// resource gene, and the gene's abilities join the pawn.
void give_gene(Fight& fight, Pawn& pawn, std::string_view name) {
  GeneRecord gene{&fight.pack->get<GeneDef>(name), true, false};
  health::gene_post_add(gene);
  pawn.genes.push_back(gene);
  for (const AbilityDef* ability : gene.def->abilities) combat::gain_ability(pawn, *ability);
}

int ability_id(Fight& fight, const Pawn& pawn, std::string_view name) {
  const AbilityState* ability = combat::get_ability(pawn, ability_def(fight, name));
  REQUIRE(ability != nullptr);
  return ability->id;
}

std::vector<Projectile*> projectiles_of(Fight& fight, std::string_view def_name) {
  std::vector<Projectile*> found;
  for (const auto& thing : fight.world.things()) {
    Projectile* projectile = as_projectile(*thing);
    if (projectile != nullptr && projectile->spawned && projectile->def->def_name == def_name) found.push_back(projectile);
  }
  return found;
}

bool has_hediff_of(const Fight& fight, const Pawn& pawn, std::string_view name) {
  return health::has_hediff(pawn, fight.pack->get<HediffDef>(name));
}

// A drafted colonist gene carrier at (5, 10) and a drafted colonist at the
// target cell (drafted colonists hold their cells; an ability's targets need
// not be hostile), the simulation started.
struct Carrier {
  Fight fight;
  Pawn& caster;
  Pawn& target;

  Carrier(std::initializer_list<std::string_view> genes, Cell target_cell)
      : caster(fight.make_human(fight.colony)), target(fight.spawn_human(fight.colony, target_cell)) {
    for (const std::string_view gene : genes) give_gene(fight, caster, gene);
    fight.sim.spawn(caster, Cell(5, 10));
    fight.sim.start();
    set_drafted(fight.world, fight.sim.ai(), caster, true);
    set_drafted(fight.world, fight.sim.ai(), target, true);
  }

  // Another drafted colonist standing at the cell.
  Pawn& bystander(Cell cell) {
    Pawn& pawn = fight.spawn_human(fight.colony, cell);
    set_drafted(fight.world, fight.sim.ai(), pawn, true);
    return pawn;
  }

  combat::CastRefusal cast(int ability, LocalTarget at) {
    return queue_casting_job(fight.world, fight.sim.ai(), caster, ability, at);
  }
  combat::CastRefusal legality(int ability, LocalTarget at) {
    return combat::cast_refusal(fight.world, caster, ability, at);
  }
  void check_refused(int ability, LocalTarget at, combat::CastRefusal expected) {
    CHECK(legality(ability, at) == expected);
    CHECK(cast(ability, at) == expected);
    CHECK(!caster.ai.cur_job || caster.ai.cur_job->ability != ability);
  }
  // Ticks until the ability's cooldown starts (its activation), at most n.
  int run_until_cast(int ability, int n) {
    for (int i = 0; i < n; ++i) {
      fight.sim.tick();
      if (ability_of(caster, ability).in_cooldown) return fight.world.tick();
    }
    return -1;
  }
};

}  // namespace

TEST_CASE("gene abilities: hemogen starts full, drains by each gene's daily loss and empties into a craving") {
  Fight fight;
  Pawn& pawn = fight.make_human(fight.colony);
  give_gene(fight, pawn, "Hemogenic");
  give_gene(fight, pawn, "HemogenDrain");
  fight.sim.spawn(pawn, Cell(5, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), pawn, true);
  // Gene_Hemogen.PostAdd: Reset, cur = max = InitialResourceMax 1.
  CHECK_EQ(health::hemogen_value(pawn), 1.0f);
  CHECK_EQ(health::hemogen_max(pawn), 1.0f);
  // Pawn_GeneTracker.GeneTrackerTickInterval with delta 1: the xenogenes
  // from the last, HemogenDrain (resourceLossPerDay 0.08) then Hemogenic
  // (0.02), each -loss * 1 / 60000 off the value.
  float expected = 1.0f;
  for (int i = 0; i < 600; ++i) {
    fight.sim.tick();
    expected = mathf::clamp(expected + (0.0f - 0.08f) * 1.0f / 60000.0f, 0.0f, 1.0f);
    expected = mathf::clamp(expected + (0.0f - 0.02f) * 1.0f / 60000.0f, 0.0f, 1.0f);
  }
  CHECK_EQ(health::hemogen_value(pawn), expected);
  CHECK_NEAR(expected, 1.0f - 600.0f * 0.1f / 60000.0f, 1e-5f);
  // GeneResourceDrainUtility.PostResourceOffset: a drain that empties the
  // resource brings HemogenCraving (initialSeverity 0.01).
  health::hemogen_gene(pawn)->resource_cur = 1e-6f;
  CHECK(!has_hediff_of(fight, pawn, "HemogenCraving"));
  fight.sim.tick();
  CHECK_EQ(health::hemogen_value(pawn), 0.0f);
  const HediffRecord* craving = health::first_hediff_of_def(pawn, fight.pack->get<HediffDef>("HemogenCraving"));
  REQUIRE(craving != nullptr);
  const float added = craving->severity;
  // HediffComp_SeverityFromHemogen: an empty resource raises it by
  // severityPerHourEmpty 0.05 over 2500 ticks each tick.
  fight.sim.run(100);
  craving = health::first_hediff_of_def(pawn, fight.pack->get<HediffDef>("HemogenCraving"));
  REQUIRE(craving != nullptr);
  CHECK_NEAR(craving->severity, added + 100.0f * 0.05f / 2500.0f, 1e-5f);
}

TEST_CASE("gene abilities: Piercing spine spends 0.2 hemogen, warms up 30 ticks, launches a 30 damage spine and cools down 60 ticks") {
  Carrier scene({"Hemogenic", "PiercingSpine"}, Cell(8, 10));
  Fight& fight = scene.fight;
  const int spine = ability_id(fight, scene.caster, "PiercingSpine");
  const AbilityState& state = ability_of(scene.caster, spine);
  // Verb range 3.9 (the pirate is 3 cells away), warmupTime 0.5 s.
  CHECK_EQ(combat::effective_range(fight.world, scene.caster, state), 3.9f);
  CHECK_EQ(combat::warmup_ticks(fight.world, scene.caster, state), 30);
  REQUIRE(scene.legality(spine, LocalTarget(&scene.target)) == combat::CastRefusal::None);
  REQUIRE(scene.cast(spine, LocalTarget(&scene.target)) == combat::CastRefusal::None);
  CHECK(casting_job(scene.caster, spine));
  CHECK_EQ(scene.caster.combat.stance.ticks_left, 30);
  const int ordered = fight.world.tick();
  float before = 0.0f;
  int cast = -1;
  for (int i = 0; i < 40 && cast < 0; ++i) {
    before = health::hemogen_value(scene.caster);
    fight.sim.tick();
    if (ability_of(scene.caster, spine).in_cooldown) cast = fight.world.tick();
  }
  CHECK_EQ(cast, ordered + 30);
  // CompAbilityEffect_HemogenCost.Apply: 0.2 off in Pawn.Tick's
  // AbilitiesTick, then the tick's Hemogenic drain of 0.02 a day in
  // Pawn.TickInterval. Ability.PreActivate: cooldownTicksRange 60.
  CHECK_EQ(health::hemogen_value(scene.caster), before - 0.2f + (0.0f - 0.02f) * 1.0f / 60000.0f);
  CHECK_EQ(ability_of(scene.caster, spine).cooldown_end_tick, cast + 60);
  // CompAbilityEffect_LaunchProjectile.Apply: the PiercingSpine bullet
  // (RangedStab 30, armor penetration 1) flies at the pirate.
  const std::vector<Projectile*> spines = projectiles_of(fight, "PiercingSpine");
  REQUIRE(spines.size() == 1u);
  CHECK_EQ(combat::projectile_damage_amount(fight.world, *spines[0]->def, nullptr), 30);
  CHECK_EQ(combat::projectile_armor_penetration(fight.world, *spines[0]->def, nullptr), 1.0f);
  CHECK(spines[0]->projectile.intended_target.thing == &scene.target);
  CHECK(spines[0]->projectile.launcher == &scene.caster);
  fight.sim.run(20);
  CHECK(projectiles_of(fight, "PiercingSpine").empty());
  // The spine hit the colonist (IntendedTarget at 3 cells): a stab wound
  // (RangedStab's hediff) or a part it destroyed.
  const bool stabbed = has_hediff_of(fight, scene.target, "Stab") || has_hediff_of(fight, scene.target, "MissingBodyPart");
  CHECK(stabbed);

  // Refusals, the query and the cast path alike: on cooldown; then, off
  // cooldown, out of range (5 cells against 3.9), less hemogen than 0.2, and
  // no hemogen gene at all (CompAbilityEffect_HemogenCost.GizmoDisabled).
  scene.check_refused(spine, LocalTarget(&scene.target), combat::CastRefusal::OnCooldown);
  fight.sim.run(60);
  CHECK(!ability_of(scene.caster, spine).in_cooldown);
  Pawn& far = scene.bystander(Cell(10, 10));
  scene.check_refused(spine, LocalTarget(&far), combat::CastRefusal::OutOfRange);
  health::hemogen_gene(scene.caster)->resource_cur = 0.19f;
  scene.check_refused(spine, LocalTarget(&scene.target), combat::CastRefusal::CompDisabled);
  health::hemogen_gene(scene.caster)->resource_cur = 0.2f;
  CHECK(scene.legality(spine, LocalTarget(&scene.target)) == combat::CastRefusal::None);
  scene.caster.genes.clear();
  scene.check_refused(spine, LocalTarget(&scene.target), combat::CastRefusal::CompDisabled);
}

TEST_CASE("gene abilities: Acid spray burns the nine cells around its target with acid and cools down 30000 ticks") {
  Carrier scene({"AcidSpray"}, Cell(10, 10));
  Fight& fight = scene.fight;
  Pawn& beside = scene.bystander(Cell(11, 11));
  Pawn& clear = scene.bystander(Cell(12, 12));
  const int spray = ability_id(fight, scene.caster, "AcidSpray");
  // Range 8.9, warmupTime 0.5 s; the target is a cell.
  CHECK_EQ(combat::effective_range(fight.world, scene.caster, ability_of(scene.caster, spray)), 8.9f);
  REQUIRE(scene.cast(spray, LocalTarget(Cell(10, 10))) == combat::CastRefusal::None);
  const int ordered = fight.world.tick();
  const int cast = scene.run_until_cast(spray, 40);
  CHECK_EQ(cast, ordered + 30);
  CHECK_EQ(ability_of(scene.caster, spray).cooldown_end_tick, cast + 30000);
  // CompAbilityEffect_SprayLiquid.AffectedCells with numCellsToHit 9: the
  // target's cell and its 8 neighbours (all on the map, open, in sight), one
  // Proj_Acid at each.
  std::vector<Cell> cells;
  for (const Projectile* acid : projectiles_of(fight, "Proj_Acid")) {
    cells.push_back(acid->projectile.intended_target.cell);
    CHECK(acid->projectile.intended_target.thing == nullptr);
  }
  CHECK_EQ(cells.size(), 9u);
  for (int dx = -1; dx <= 1; ++dx) {
    for (int dz = -1; dz <= 1; ++dz) CHECK(std::ranges::find(cells, Cell(10 + dx, 10 + dz)) != cells.end());
  }
  // Speed 25 (0.25 cells a tick) over about 5 cells, and the height of the
  // caster's draw position (Projectile.StartingTicksToImpact measures from
  // it): about 40 ticks.
  fight.sim.run(60);
  CHECK(projectiles_of(fight, "Proj_Acid").empty());
  // Projectile_Liquid.DoImpact: each pawn of a hit cell takes AcidBurn 30
  // (armor penetration 0.8); the pawn two cells out is untouched. Acid burns
  // are burns: they hurt, they do not bleed, and nothing burns on afterward.
  CHECK(has_hediff_of(fight, scene.target, "AcidBurn"));
  CHECK(has_hediff_of(fight, beside, "AcidBurn"));
  CHECK(!has_hediff_of(fight, clear, "AcidBurn"));
  CHECK_EQ(health::bleed_rate_total(scene.target), 0.0f);
}

TEST_CASE("gene abilities: Foam spray puts out a burning pawn, covers it in firefoam and spends one of three charges") {
  Carrier scene({"FoamSpray"}, Cell(9, 10));
  Fight& fight = scene.fight;
  const int foam = ability_id(fight, scene.caster, "FoamSpray");
  CHECK_EQ(ability_of(scene.caster, foam).charges, 3);
  // Range 4.9 (4 cells), warmupTime 1 s.
  REQUIRE(scene.cast(foam, LocalTarget(Cell(9, 10))) == combat::CastRefusal::None);
  CHECK_EQ(scene.caster.combat.stance.ticks_left, 60);
  for (int i = 0; i < 60 && ability_of(scene.caster, foam).charges == 3; ++i) fight.sim.tick();
  // Ability.PreActivate: a charge goes; the cooldown waits for the last one.
  CHECK_EQ(ability_of(scene.caster, foam).charges, 2);
  CHECK(!ability_of(scene.caster, foam).in_cooldown);
  std::vector<Projectile*> foams = projectiles_of(fight, "Proj_Foam_Ability");
  CHECK_EQ(foams.size(), 9u);
  // The colonist on the target cell catches fire the tick before the first
  // foam lands (a burning pawn runs about once it can).
  Projectile* first = nullptr;
  for (Projectile* p : foams) {
    if (p->projectile.intended_target.cell == Cell(9, 10)) first = p;
  }
  REQUIRE(first != nullptr);
  while (first->projectile.ticks_to_impact > 2) fight.sim.tick();
  combat::try_attach_fire(fight.world, scene.target, 0.5f, nullptr);
  REQUIRE(combat::is_burning(scene.target));
  fight.sim.run(3);
  CHECK(first->destroyed);
  CHECK_EQ(scene.target.position, Cell(9, 10));
  // Projectile_Liquid.DoImpact with Extinguish 9999 on the cell's things:
  // the attached fire goes out and the pawn is covered in firefoam
  // (DamageWorker_Extinguish, the firefoam pack's foam).
  CHECK(!combat::is_burning(scene.target));
  CHECK(has_hediff_of(fight, scene.target, "CoveredInFirefoam"));
  // Two more charges, then the cooldownTicksRange 30000: the last charge
  // starts it (Ability.PreActivate), and Ability.StartCooldown refills the
  // charges of an ability without cooldownPerCharge, which CanCast refuses
  // while the cooldown runs.
  fight.sim.run(60);
  REQUIRE(scene.cast(foam, LocalTarget(Cell(9, 10))) == combat::CastRefusal::None);
  for (int i = 0; i < 70 && ability_of(scene.caster, foam).charges == 2; ++i) fight.sim.tick();
  CHECK_EQ(ability_of(scene.caster, foam).charges, 1);
  fight.sim.run(10);
  REQUIRE(scene.cast(foam, LocalTarget(Cell(9, 10))) == combat::CastRefusal::None);
  const int last = scene.run_until_cast(foam, 70);
  CHECK_EQ(ability_of(scene.caster, foam).charges, 3);
  CHECK_EQ(ability_of(scene.caster, foam).cooldown_end_tick, last + 30000);
  scene.check_refused(foam, LocalTarget(Cell(9, 10)), combat::CastRefusal::OnCooldown);
}

TEST_CASE("gene abilities: Fire burst sets the flammable floor around its caster alight after a 180 tick warmup") {
  Fight fight;
  // Straw matting (Flammability 1.5) over the 11 by 11 square around the caster.
  for (int x = 4; x <= 16; ++x) {
    for (int z = 4; z <= 16; ++z) fight.map->terrain_grid().set_terrain(Cell(x, z), &fight.pack->get<TerrainDef>("StrawMatting"));
  }
  Pawn& caster = fight.make_human(fight.colony);
  fight.sim.spawn(caster, Cell(10, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), caster, true);
  const int burst = gain(fight, caster, "FireBurst");
  // targetRequired false: the cast goes on the caster itself.
  REQUIRE(queue_casting_job(fight.world, fight.sim.ai(), caster, burst, LocalTarget::invalid()) ==
          combat::CastRefusal::None);
  REQUIRE(caster.ai.cur_job.has_value());
  CHECK_EQ(caster.ai.cur_job->def->def_name, "CastAbilityOnThingWithoutWeapon");
  CHECK_EQ(caster.combat.stance.ticks_left, 180);
  const int ordered = fight.world.tick();
  for (int i = 0; i < 200 && !ability_of(caster, burst).in_cooldown; ++i) fight.sim.tick();
  CHECK_EQ(fight.world.tick(), ordered + 180);
  CHECK_EQ(ability_of(caster, burst).cooldown_end_tick, fight.world.tick() + 2700);
  // The Flame explosion of radius 5.9 at the caster's cell spreads at 0.6
  // and starts a fire on each affected cell it reaches; none outside 5.9.
  fight.sim.run(30);
  int inside = 0;
  for (const auto& thing : fight.world.things()) {
    if (thing->kind != ThingKind::Fire || !thing->spawned || as_fire(*thing)->fire.parent != nullptr) continue;
    CHECK(thing->position.in_hor_dist_of(Cell(10, 10), 5.9f));
    ++inside;
  }
  CHECK(inside > 20);
}

TEST_CASE("gene abilities: Longjump flies over a wall, lands on its cell after the flight time and spends 0.05 hemogen") {
  Fight fight;
  // A wall line at x = 10 with deep water at (10, 10): no walking path east.
  for (int z = 0; z < fight.map->size().z; ++z) {
    if (z == 10) {
      fight.map->terrain_grid().set_terrain({10, z}, &fight.pack->get<TerrainDef>("WaterDeep"));
    } else {
      fight.sim.spawn(make_thing(fight.world, &fight.def("Wall"), &fight.def("Steel")), {10, z});
    }
  }
  Pawn& jumper = fight.make_human(fight.colony);
  give_gene(fight, jumper, "Hemogenic");
  give_gene(fight, jumper, "LongjumpLegs");
  fight.sim.spawn(jumper, {4, 10});
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), jumper, true);
  fight.sim.run(5);
  const int jump = ability_id(fight, jumper, "Longjump");
  CHECK(combat::jump_ability(ability_of(jumper, jump)));
  CHECK_EQ(combat::effective_range(fight.world, jumper, ability_of(jumper, jump)), 19.9f);
  // Refusals of Verb_CastAbilityJump.ValidateTarget: 21 cells away against
  // 19.9; the wall itself (impassable, though in sight); a cell the wall
  // hides from the pawn's cell.
  CHECK(combat::cast_refusal(fight.world, jumper, jump, LocalTarget(Cell(25, 10))) == combat::CastRefusal::OutOfRange);
  CHECK(combat::cast_refusal(fight.world, jumper, jump, LocalTarget(Cell(10, 12))) ==
        combat::CastRefusal::InvalidJumpTarget);
  CHECK(combat::cast_refusal(fight.world, jumper, jump, LocalTarget(Cell(14, 16))) == combat::CastRefusal::NoLineOfSight);
  CHECK(queue_casting_job(fight.world, fight.sim.ai(), jumper, jump, LocalTarget(Cell(14, 16))) ==
        combat::CastRefusal::NoLineOfSight);

  // Verb_CastAbilityJump.OrderForceTarget: JumpUtility.OrderJump's CastJump
  // job to (14, 10), which is its own best ordered destination.
  const int ordered = fight.world.tick();
  REQUIRE(queue_casting_job(fight.world, fight.sim.ai(), jumper, jump, LocalTarget(Cell(14, 10))) ==
          combat::CastRefusal::None);
  REQUIRE(Fight::job_name(jumper) == "CastJump");
  CHECK_EQ(jumper.ai.cur_job->target_a.cell, (Cell{14, 10}));
  CHECK(jumper.ai.cur_job->verb_to_use == combat::ability_verb_ref(jumper, ability_of(jumper, jump)));
  // warmupTime 0.5 s.
  CHECK_EQ(jumper.combat.stance.ticks_left, 30);
  int took_off = -1;
  float before = 0.0f;
  for (int i = 0; i < 40 && took_off < 0; ++i) {
    before = health::hemogen_value(jumper);
    fight.sim.tick();
    if (!jumper.spawned) took_off = fight.world.tick();
  }
  CHECK_EQ(took_off, ordered + 30);
  // Ability.Activate before the jump: the hemogen cost (then the tick's
  // Hemogenic drain, which runs for a pawn in flight too) and
  // cooldownTicksRange 60.
  CHECK_EQ(health::hemogen_value(jumper), before - 0.05f + (0.0f - 0.02f) * 1.0f / 60000.0f);
  CHECK_EQ(ability_of(jumper, jump).cooldown_end_tick, took_off + 60);
  Thing* flyer = combat::flyer_of(jumper);
  REQUIRE(flyer != nullptr);
  CHECK_EQ(flyer->def->def_name, "PawnFlyer");
  // PawnFlyer.SpawnSetup: 10 cells at 12 cells a second, 0.833 s, 50 ticks.
  CHECK_EQ(flyer->pawn_flyer->ticks_flight_time, 50);
  int landed = -1;
  for (int i = 0; i < 60 && landed < 0; ++i) {
    fight.sim.tick();
    if (jumper.spawned) landed = fight.world.tick();
  }
  CHECK_EQ(landed, took_off + 51);
  CHECK_EQ(jumper.position, (Cell{14, 10}));
  CHECK(jumper.drafted);
}

// A raider of the assault lord with a knife, carrying the genes, and an
// outlander defender with an autopistol, the lords made: the raider's first
// JobGiver_AIFightEnemy evaluation sees the defender at its distance.
struct RaidOne {
  Fight fight{{40, 21}, 11};
  Pawn& raider;

  RaidOne(std::initializer_list<std::string_view> genes, Cell raider_cell, Cell defender_cell)
      : raider(fight.make_human(fight.pirates)) {
    for (const std::string_view gene : genes) give_gene(fight, raider, gene);
    fight.equip(raider, "MeleeWeapon_Knife", "Steel");
    fight.sim.spawn(raider, raider_cell);
    fight.raiders.push_back(&raider);
    fight.defender(defender_cell, "Gun_Autopistol");
    fight.sim.start();
    fight.make_lords(defender_cell);
  }

  // Ticks until the ability's activation (its cooldown starts), at most n;
  // -1 when it never comes.
  int run_until_cast(int ability, int n) {
    for (int i = 0; i < n; ++i) {
      fight.sim.tick();
      if (ability_of(raider, ability).in_cooldown) return fight.world.tick();
    }
    return -1;
  }
};

TEST_CASE("gene abilities: a vanilla raider with the piercing spine gene casts it through the fight job") {
  RaidOne raid({"Hemogenic", "PiercingSpine"}, Cell(17, 10), Cell(20, 10));
  const int spine = ability_id(raid.fight, raid.raider, "PiercingSpine");
  // JobGiver_AIFightEnemy.GetAbilityJob: PiercingSpine is aiCanUse and
  // offensive; HemogenCost.AICanTargetNow has 1 hemogen against 0.2 and
  // LaunchProjectile.AICanTargetNow a pawn target, which the verb can hit 3
  // cells away (range 3.9): the cast job at once, the cast 30 ticks later.
  REQUIRE(raid.raider.ai.cur_job.has_value());
  CHECK(raid.raider.ai.cur_job->ability == spine);
  CHECK(raid.run_until_cast(spine, 40) > 0);
  CHECK(health::hemogen_value(raid.raider) < 0.81f);
}

TEST_CASE("gene abilities: a vanilla raider sprays acid at a defender, but not with itself in the spray") {
  RaidOne raid({"AcidSpray"}, Cell(14, 10), Cell(20, 10));
  const int acid = ability_id(raid.fight, raid.raider, "AcidSpray");
  // Six cells (range 8.9), and no raider in the nine cells around the
  // defender (CompAbilityEffect_SprayLiquid.AICanTargetNow).
  REQUIRE(raid.raider.ai.cur_job.has_value());
  CHECK(raid.raider.ai.cur_job->ability == acid);
  CHECK(raid.run_until_cast(acid, 40) > 0);

  // Beside its target, the raider's own cell is among the affected cells
  // (a shot line from a cell to itself exists), so the AI refuses the spray.
  RaidOne close({"AcidSpray"}, Cell(19, 10), Cell(20, 10));
  const AbilityState& spray = ability_of(close.raider, ability_id(close.fight, close.raider, "AcidSpray"));
  Pawn& defender = *close.fight.defenders.front();
  CHECK(!combat::ai_can_target_now(close.fight.world, close.raider, spray, LocalTarget(&defender)));
  CHECK(close.raider.ai.cur_job.has_value());
  CHECK(close.raider.ai.cur_job->ability < 0);
}

TEST_CASE("gene abilities: a hurt vanilla raider pressed by two enemies longjumps to the fallback cell farthest from them") {
  // Abilities_Escape (non-colonists): total injuries above 0.25 of the
  // LethalDamageThreshold (150 for a human: a 39 bruise is 0.26), harmed in
  // the last 120 ticks, and two enemies within 2 cells
  // (ThinkNode_ConditionalUnderCombatPressure); then
  // JobGiver_AIJumpEscapeEnemies with CellFinderLoose.GetFallbackDest.
  RaidOne raid({"Hemogenic", "LongjumpLegs"}, Cell(20, 10), Cell(21, 10));
  Pawn& raider = raid.raider;
  raid.fight.defender(Cell(20, 11), "Gun_Autopistol");
  const BodyPartRecord* torso = nullptr;
  for (const BodyPartRecord* part : race_props(raider).body->all_parts) {
    if (part->def->def_name == "Torso") torso = part;
  }
  REQUIRE(torso != nullptr);
  HediffRecord bruise = health::make_hediff(raid.fight.world, raider, raid.fight.pack->get<HediffDef>("Bruise"), torso);
  health::hediff_severity_set(raid.fight.world, raider, bruise, 39.0f);
  health::add_hediff(raid.fight.world, raider, std::move(bruise), torso);
  CHECK_EQ(health::lethal_damage_threshold(raider), 150.0f);
  raid.fight.sim.run(3);
  // Pawn_MindState.lastHarmTick, as a blow would set it; the melee job the
  // lord's duty gave checks for an override only on expiry, so it ends here
  // and the think tree picks again (Pawn_JobTracker.EndCurrentJob).
  raider.ai.mind.last_harm_tick = raid.fight.world.tick();
  const int jump = ability_id(raid.fight, raider, "Longjump");
  end_current_job(raid.fight.world, raid.fight.sim.ai(), raider, JobCondition::InterruptForced);
  REQUIRE(raider.ai.cur_job.has_value());
  REQUIRE(raider.ai.cur_job->ability == jump);
  // GetFallbackDest on the open 40 by 21 map (every region within the 20
  // traversed, no cover, no reservation): the score is the distance to the
  // nearer threat, (21, 10) or (20, 11), over the cells 5 to 19.9 (Longjump's
  // range) from (20, 10) that the jump can hit. A cell (20 + dx, 10 + dz)
  // with dx, dz <= 0 is nearest a threat at dx^2 + dz^2 + 1 + 2 min(|dx|, |dz|)
  // squared; within dx^2 + dz^2 <= 396 and z >= 0 that peaks at dx = -17,
  // dz = -10: 410 at (3, 0), past every other quadrant's best ((37, 0) is 356
  // from (21, 10), (3, 20) 370 from (20, 11)).
  CHECK_EQ(raider.ai.cur_job->target_a.cell, (Cell{3, 0}));
  CHECK_EQ(raider.ai.cur_job->target_b.cell, (Cell{3, 0}));
  // The job waits out the melee blow's cooldown stance, then the 0.5 s warmup.
  const int cooldown = raider.combat.stance.kind == StanceKind::Cooldown ? raider.combat.stance.ticks_left : 0;
  const int ordered = raid.fight.world.tick();
  int took_off = -1;
  for (int i = 0; i < 200 && took_off < 0; ++i) {
    raid.fight.sim.tick();
    if (!raider.spawned) took_off = raid.fight.world.tick();
  }
  CHECK(took_off > 0);
  CHECK(took_off <= ordered + cooldown + 31);
  REQUIRE(combat::flyer_of(raider) != nullptr);
  CHECK_EQ(combat::flyer_of(raider)->position, (Cell{3, 0}));
}

TEST_CASE("equipment abilities: a vanilla raider with a hellcat rifle uses its burner, two charges and no cooldown") {
  Fight fight({40, 21}, 11);
  Pawn& raider = fight.raider(Cell(14, 10), "Gun_HellcatRifle");
  fight.defender(Cell(21, 10), "Gun_Autopistol");
  // CompEquippableAbilityReloadable.PostPostMake: maxCharges 2, full.
  Thing& rifle = *raider.equipment.front();
  REQUIRE(rifle.equippable_ability.has_value());
  CHECK_EQ(rifle.equippable_ability->charges, 2);
  // Pawn_AbilityTracker.AllAbilitiesForReading lists the primary's ability.
  const std::vector<AbilityState*> abilities = combat::all_abilities_for_reading(raider);
  REQUIRE(abilities.size() == 1u);
  CHECK_EQ(abilities[0]->def->def_name, "HellcatBurner");
  const int burner = abilities[0]->id;
  CHECK(combat::find_ability(raider, burner) == &*rifle.equippable_ability);
  CHECK(ability_cast_ported(ability_def(fight, "HellcatBurner")));
  fight.sim.start();
  fight.make_lords(Cell(21, 10));
  bool sprayed = false;
  int cast_tick = -1;
  for (int i = 0; i < 600 && cast_tick < 0; ++i) {
    fight.sim.tick();
    for (const auto& thing : fight.world.things()) {
      if (thing->incinerator_spray.has_value()) sprayed = true;
    }
    if (rifle.equippable_ability->charges < 2) cast_tick = fight.world.tick();
  }
  // JobGiver_AIFightEnemy.GetAbilityJob: the burner (aiCanUse, range 9.9,
  // line of sight) at the defender 7 cells away; CompAbilityEffect_Burner's
  // pre-cast action spawned its IncineratorSpray five ticks before the cast.
  REQUIRE(cast_tick > 0);
  CHECK(sprayed);
  CHECK_EQ(rifle.equippable_ability->charges, 1);
  // No cooldownTicksRange: charges alone limit it.
  CHECK(!rifle.equippable_ability->in_cooldown);
}
