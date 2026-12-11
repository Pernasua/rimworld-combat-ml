// Coagulate, beating out fire and carrying a downed ally through the
// Simulation: the orders a player gives a drafted pawn, their legality
// queries (which change nothing and refuse what the order path refuses) and
// the game's timing.
//
// The numbers come from the Biotech and Core defs and the decompile: a
// 30-year-old human's AimingDelayFactor is 1 and its Flammability 0.7
// (BasePawn); Coagulate's warmupTime is 1 s, its hemogenCost 0.2 and its
// tendQualityRange 0.4~0.8; the BeatFire verb's cooldown is 1.1 s
// (VerbDefsHardcodedNative) and Verb_BeatFire deals Extinguish 32 (48 under
// Combat Extended's Harmony_Verb_BeatFire), each point taking 0.01 off a fire
// (DamageWorker_Extinguish), which goes out below 0.1.

#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "ability_fixture.hpp"
#include "rwsim/ai/beat_fire.hpp"
#include "rwsim/ai/carry.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/health/hemogen.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/path_follower.hpp"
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

const BodyPartRecord& body_part(const Pawn& pawn, std::string_view label) {
  for (const BodyPartRecord* record : health::body(pawn).all_parts) {
    if (record->custom_label == label || record->def->def_name == label) return *record;
  }
  throw std::invalid_argument("no body part " + std::string(label));
}

// An injury of the def on the part at the severity; returns its load id.
int injure(Fight& fight, Pawn& pawn, std::string_view def, std::string_view part, float severity) {
  const BodyPartRecord& target = body_part(pawn, part);
  HediffRecord injury = health::make_hediff(fight.world, pawn, fight.pack->get<HediffDef>(def), &target);
  health::hediff_severity_set(fight.world, pawn, injury, severity);
  const int load_id = injury.load_id;
  health::add_hediff(fight.world, pawn, std::move(injury), &target);
  return load_id;
}

void wall(Fight& fight, Cell cell) {
  fight.sim.spawn(make_thing(fight.world, &fight.def("Wall"), &fight.def("Steel")), cell);
}

// Walls on the eight cells around the cell.
void wall_in(Fight& fight, Cell center) {
  for (int dx = -1; dx <= 1; ++dx) {
    for (int dz = -1; dz <= 1; ++dz) {
      if (dx != 0 || dz != 0) wall(fight, center + Cell(dx, dz));
    }
  }
}

std::string job_of(const Pawn& pawn) { return Fight::job_name(pawn); }

// HealthUtility.TryAnesthetize: an anesthetized pawn is downed and asleep, so
// it neither crawls nor runs about.
void anesthetize(Fight& fight, Pawn& pawn) {
  REQUIRE(health::try_anesthetize(fight.world, pawn));
  REQUIRE(pawn.downed());
  REQUIRE(!health::can_crawl(fight.world, pawn));
}

// A drafted colonist sanguophage (Hemogenic and Coagulate genes) made at
// (5, 10); the test spawns the others, then starts the fight.
struct Sanguophage {
  Fight fight;
  World& world;
  Pawn& caster;
  int coagulate = -1;

  Sanguophage() : world(fight.world), caster(fight.make_human(fight.colony)) {
    give_gene(fight, caster, "Hemogenic");
    give_gene(fight, caster, "Coagulate");
    coagulate = combat::get_ability(caster, fight.pack->get<AbilityDef>("Coagulate"))->id;
    fight.sim.spawn(caster, Cell(5, 10));
  }
  AiContext& ai() { return fight.sim.ai(); }
  void start() {
    fight.sim.start();
    set_drafted(world, ai(), caster, true);
  }
  combat::CastRefusal legality(Pawn& target) {
    return combat::cast_refusal(world, caster, coagulate, LocalTarget(&target));
  }
  combat::CastRefusal cast(Pawn& target) {
    return queue_casting_job(world, ai(), caster, coagulate, LocalTarget(&target));
  }
  // The query and the cast path refuse alike, and a refused cast starts no
  // job.
  void check_refused(Pawn& target, combat::CastRefusal expected) {
    CHECK(legality(target) == expected);
    CHECK(cast(target) == expected);
    CHECK(!caster.ai.cur_job || caster.ai.cur_job->ability != coagulate);
  }
};

}  // namespace

TEST_CASE("coagulate: the caster walks to touch a bleeding ally, stuns it through the warmup and tends every wound") {
  Sanguophage scene;
  Fight& fight = scene.fight;
  World& world = scene.world;
  Pawn& caster = scene.caster;
  Pawn& ally = fight.spawn_human(fight.colony, Cell(9, 10));
  scene.start();
  set_drafted(world, scene.ai(), ally, true);
  // Two cuts and a gunshot on parts that bleed (Hediff_Injury.BleedRate).
  const int torso = injure(fight, ally, "Cut", "Torso", 4.0f);
  const int leg = injure(fight, ally, "Cut", "left leg", 3.0f);
  const int arm = injure(fight, ally, "Gunshot", "right arm", 2.0f);
  REQUIRE(health::bleed_rate_total(ally) > 0.0f);

  // The ally stands four cells off: Verb_CastAbilityTouch.ValidateTarget has
  // no range or reach test, and the job walks to touch it.
  CHECK(scene.legality(ally) == combat::CastRefusal::None);
  REQUIRE(scene.cast(ally) == combat::CastRefusal::None);
  REQUIRE(caster.ai.cur_job.has_value());
  CHECK_EQ(caster.ai.cur_job->def->def_name, std::string("CastAbilityOnThingMelee"));
  CHECK(caster.ai.cur_job->player_forced);
  CHECK(caster.ai.cur_job->target_a.thing == &ally);
  CHECK_EQ(caster.ai.cur_job->ability, scene.coagulate);

  // The walk (JobDriver_CastAbilityMelee's GotoThing, Touch) ends beside the
  // ally, where Toils_Combat.CastVerb starts the warmup.
  const VerbRef verb = combat::ability_verb_ref(caster, *combat::find_ability(caster, scene.coagulate));
  int warmup = -1;
  for (int i = 0; i < 200 && warmup < 0; ++i) {
    fight.sim.tick();
    if (caster.combat.stance.kind == StanceKind::Warmup && caster.combat.stance.verb == verb) warmup = world.tick();
  }
  REQUIRE(warmup >= 0);
  CHECK(caster.position.adjacent_to_8way(ally.position));
  CHECK_EQ(caster.combat.stance.started_tick, warmup);
  // Verb.TryStartCastOn: SecondsToTicks(warmupTime 1 x AimingDelayFactor 1) =
  // 60, set when the walk arrives in Pawn.Tick's PatherTick, and the stance
  // tracker's tick later in the same Pawn.Tick counts one down.
  CHECK_EQ(caster.combat.stance.ticks_left, 59);
  // Verb_CastAbility.TryStartCastOn: stunTargetWhileCasting stuns the ally for
  // SecondsToTicks(warmupTime) = 60; its own tick, after the caster's, counts
  // one down.
  CHECK_EQ(ally.combat.stunner.stun_ticks_left, 59);

  // The warmup ends 59 ticks on: Ability.Activate runs
  // CompAbilityEffect_HemogenCost, then CompAbilityEffect_Coagulate
  // (CompAbility_RequiresCapacity is no effect comp).
  const int cast = warmup + 59;
  while (world.tick() < cast - 1) fight.sim.tick();
  CHECK(health::bleed_rate_total(ally) > 0.0f);
  const float before = health::hemogen_value(caster);
  fight.sim.tick();
  REQUIRE(world.tick() == cast);
  // GeneUtility.OffsetHemogen(-0.2) in Pawn.Tick, then the tick's Hemogenic
  // drain of 0.02 a day in Pawn.TickInterval.
  CHECK_EQ(health::hemogen_value(caster), before - 0.2f + (0.0f - 0.02f) * 1.0f / 60000.0f);
  // A tended injury does not bleed: the ally's bleeding stops.
  CHECK_EQ(health::bleed_rate_total(ally), 0.0f);
  // No cooldownTicksRange: Coagulate casts again whenever hemogen allows.
  CHECK(!combat::find_ability(caster, scene.coagulate)->in_cooldown);

  // The comp tends from the last hediff to the first: the gunshot, the leg's
  // cut, the torso's. Each quality is tendQualityRange.RandomInRange (0.4 to
  // 0.8, on the caster's ability stream, the first combat stream it opens in
  // the tick) and the cap its TrueMax 0.8; HediffComp_TendDuration.CompTended
  // adds Rand.Range(-0.25, 0.25) on the ally's tend stream (one per tend, its
  // first health draws of the tick) and clamps to [0, 0.8].
  Rand ability_stream = world.rand(combat::rng::kAbility, caster.id, 0);
  std::uint16_t sub = 0;
  for (const int load_id : {arm, leg, torso}) {
    const float drawn = ability_stream.range(0.4f, 0.8f);
    Rand tend_stream = world.rand(health::rng::kTended, ally.id, sub++);
    const float expected = mathf::clamp(drawn + tend_stream.range(-0.25f, 0.25f), 0.0f, 0.8f);
    const HediffRecord* wound = health::find_hediff(static_cast<const Pawn&>(ally), load_id);
    REQUIRE(wound != nullptr);
    CHECK(health::is_tended(*wound));
    CHECK_EQ(wound->tend_quality, expected);
    CHECK(wound->tend_quality >= 0.15f);
    CHECK(wound->tend_quality <= 0.8f);
  }
  // Nothing is left to tend: a second cast is refused by the comp's Valid.
  fight.sim.run(5);
  scene.check_refused(ally, combat::CastRefusal::CompInvalidTarget);
}

TEST_CASE("coagulate: the query refuses the caster's own body, a healthy ally, too little hemogen and no Manipulation") {
  Sanguophage scene;
  Fight& fight = scene.fight;
  World& world = scene.world;
  Pawn& caster = scene.caster;
  Pawn& healthy = fight.spawn_human(fight.colony, Cell(6, 10));
  Pawn& far = fight.spawn_human(fight.colony, Cell(30, 10));
  // A wounded ally walled in: no path to it.
  wall_in(fight, Cell(20, 15));
  Pawn& walled = fight.spawn_human(fight.colony, Cell(20, 15));
  scene.start();
  for (Pawn* pawn : {&healthy, &far, &walled}) set_drafted(world, scene.ai(), *pawn, true);
  injure(fight, far, "Cut", "Torso", 4.0f);
  injure(fight, walled, "Cut", "Torso", 4.0f);
  injure(fight, caster, "Cut", "left leg", 3.0f);

  // The caster's own wounds: canTargetSelf is false (the targeter).
  scene.check_refused(caster, combat::CastRefusal::InvalidTarget);
  // A healthy ally: CompAbilityEffect_Coagulate.Valid wants a wound tendable
  // now (AbilityUtility.ValidateHasTendableWound).
  scene.check_refused(healthy, combat::CastRefusal::CompInvalidTarget);
  // Distance is no refusal (the job walks), nor is reach: the targeter's
  // Verb_CastAbilityTouch.ValidateTarget asks only the comps, so the order
  // is taken and its walk fails (Pawn_PathFollower.PatherFailed, then the
  // tracker's 250-tick Wait), spending no hemogen.
  CHECK(scene.legality(far) == combat::CastRefusal::None);
  CHECK(scene.legality(walled) == combat::CastRefusal::None);
  const float hemogen = health::hemogen_value(caster);
  REQUIRE(scene.cast(walled) == combat::CastRefusal::None);
  fight.sim.tick();
  CHECK_EQ(job_of(caster), std::string("Wait"));
  CHECK_EQ(caster.ai.cur_job->expiry_interval, 250);
  CHECK(health::hemogen_value(caster) > hemogen - 0.2f);
  CHECK(health::bleed_rate_total(walled) > 0.0f);
  // CompAbilityEffect_HemogenCost.GizmoDisabled: less hemogen than 0.2.
  health::hemogen_gene(caster)->resource_cur = 0.19f;
  scene.check_refused(far, combat::CastRefusal::CompDisabled);
  health::hemogen_gene(caster)->resource_cur = 0.2f;
  CHECK(scene.legality(far) == combat::CastRefusal::None);
  // CompAbility_RequiresCapacity.GizmoDisabled: without both shoulders the
  // caster is not capable of Manipulation.
  const HediffDef& missing = fight.pack->get<HediffDef>("MissingBodyPart");
  for (const char* shoulder : {"left shoulder", "right shoulder"}) {
    health::add_hediff(world, caster, missing, &body_part(caster, shoulder));
  }
  REQUIRE(!health::capable_of(world, caster, fight.pack->get<PawnCapacityDef>("Manipulation")));
  scene.check_refused(far, combat::CastRefusal::CompDisabled);
}

TEST_CASE("beat fire: a drafted pawn ordered to a burning downed ally walks over and beats the fire out, a beat each 66 ticks") {
  Fight fight;
  World& world = fight.world;
  // Five cells off: JobDriver_Wait's own beating reaches only the cells
  // around the waiting pawn.
  Pawn& beater = fight.spawn_human(fight.colony, Cell(11, 10));
  Pawn& ally = fight.spawn_human(fight.colony, Cell(6, 10));
  fight.sim.start();
  AiContext& ai = fight.sim.ai();
  set_drafted(world, ai, beater, true);
  anesthetize(fight, ally);
  combat::try_attach_fire(world, ally, 0.5f, nullptr);
  Fire* fire = combat::attached_fire(ally);
  REQUIRE(fire != nullptr);
  // The fire's first DoComplexCalcs grows it by 0.00055 x the pawn's
  // Flammability 0.7 x 150; the next is 150 ticks on, after both beats.
  for (int i = 0; i < 200 && fire->fire.fire_size == 0.5f; ++i) fight.sim.tick();
  CHECK_EQ(fire->fire.fire_size, 0.5f + 0.00055f * 0.7f * 150.0f);

  // FloatMenuOptionProvider_PutOutFireOnPawn: the ally burns, is of the
  // beater's faction and is reachable; the beater cannot target itself.
  CHECK(beat_fire_refusal(world, beater, beater) == BeatFireRefusal::SelfTarget);
  CHECK(beat_fire_refusal(world, beater, ally) == BeatFireRefusal::None);
  REQUIRE(order_beat_fire(world, ai, beater, ally) == BeatFireRefusal::None);
  REQUIRE(beater.ai.cur_job.has_value());
  CHECK_EQ(job_of(beater), std::string("BeatFire"));
  CHECK(beater.ai.cur_job->target_a.thing == fire);
  CHECK(beater.ai.cur_job->player_forced);

  // JobDriver_BeatFire: the walk to touch the fire; on arrival the beat
  // toil's tick action casts BeatFire in the same tick (Pawn.Tick's
  // PatherTick, then the job's tick), with no warmup: Extinguish 32 takes
  // 0.32 off.
  int first = -1;
  for (int i = 0; i < 120 && first < 0; ++i) {
    const float before = fire->fire.fire_size;
    fight.sim.tick();
    if (fire->fire.fire_size < before) {
      first = world.tick();
      CHECK_EQ(fire->fire.fire_size, before - 32.0f * 0.01f);
    }
  }
  REQUIRE(first >= 0);
  CHECK(beater.position.adjacent_to_8way(ally.position));
  REQUIRE(!fire->destroyed);
  // The verb's cooldown, SecondsToTicks(1.1) = 66, set in the job's tick after
  // the stance's: Pawn_NativeVerbs.TryBeatFire refuses a busy pawn until it
  // ends.
  CHECK(beater.combat.stance.kind == StanceKind::Cooldown);
  CHECK_EQ(beater.combat.stance.ticks_left, 66);
  int out = -1;
  for (int i = 0; i < 100 && out < 0; ++i) {
    fight.sim.tick();
    if (fire->destroyed) out = world.tick();
  }
  // The second beat, 66 ticks after the first, takes it below 0.1.
  CHECK_EQ(out, first + 66);
  CHECK(!combat::is_burning(ally));
  // The job ends Succeeded once the fire is destroyed.
  CHECK(job_of(beater) != std::string("BeatFire"));
}

TEST_CASE("beat fire: the order wants a burning, reachable pawn of the beater's faction other than itself") {
  Fight fight;
  World& world = fight.world;
  Pawn& beater = fight.spawn_human(fight.colony, Cell(5, 10));
  Pawn& ally = fight.spawn_human(fight.colony, Cell(8, 10));
  Pawn& outlander = fight.spawn_human(fight.outlanders, Cell(5, 14));
  wall_in(fight, Cell(20, 15));
  Pawn& walled = fight.spawn_human(fight.colony, Cell(20, 15));
  fight.sim.start();
  set_drafted(world, fight.sim.ai(), beater, true);
  for (Pawn* pawn : {&ally, &outlander, &walled}) anesthetize(fight, *pawn);
  // A pawn with no fire on it.
  CHECK(beat_fire_refusal(world, beater, ally) == BeatFireRefusal::NotBurning);
  for (Pawn* pawn : {&beater, &ally, &outlander, &walled}) combat::try_attach_fire(world, *pawn, 0.5f, nullptr);
  // Its own fire: the option cannot target the selected pawn.
  CHECK(beat_fire_refusal(world, beater, beater) == BeatFireRefusal::SelfTarget);
  // An ally a few cells off is offered: the job walks to it.
  CHECK(beat_fire_refusal(world, beater, ally) == BeatFireRefusal::None);
  // A pawn of another faction, hosted by no one.
  CHECK(beat_fire_refusal(world, beater, outlander) == BeatFireRefusal::NotAlly);
  // No path to the ally (CanReach, Touch).
  CHECK(beat_fire_refusal(world, beater, walled) == BeatFireRefusal::NoPath);
  // A downed beater gets no float menu.
  CHECK(order_beat_fire(world, fight.sim.ai(), outlander, ally) == BeatFireRefusal::CasterUnable);
}

TEST_CASE("beat fire: a burning drafted pawn has no order for its own fire; its burning response puts it out and its orders wait") {
  Fight fight;
  World& world = fight.world;
  Pawn& colonist = fight.spawn_human(fight.colony, Cell(15, 10));
  fight.sim.start();
  AiContext& ai = fight.sim.ai();
  set_drafted(world, ai, colonist, true);
  fight.sim.tick();
  combat::try_attach_fire(world, colonist, 0.5f, nullptr);
  Fire* fire = combat::attached_fire(colonist);
  REQUIRE(fire != nullptr);
  CHECK(beat_fire_refusal(world, colonist, colonist) == BeatFireRefusal::SelfTarget);
  // A move order taken while burning waits in the queue: the BurningResponse
  // subtree sits above the queued job and the drafted orders.
  REQUIRE(order_goto(world, ai, colonist, Cell(30, 10)));
  REQUIRE(!colonist.ai.job_queue.empty());
  CHECK_EQ(colonist.ai.job_queue.front().job.def->def_name, std::string("Goto"));
  CHECK(job_of(colonist) != std::string("Goto") || colonist.ai.cur_job->target_a.cell_of() != Cell(30, 10));
  // JobGiver_ExtinguishSelf answers one think in ten, JobGiver_RunRandom runs
  // about otherwise, a pat taking 150 ticks; the one that puts the fire out
  // started 150 ticks before.
  int pat = -1;
  int out = -1;
  for (int i = 0; i < 6000 && out < 0 && !colonist.dead(); ++i) {
    fight.sim.tick();
    if (fire->destroyed) {
      out = world.tick();
    } else if (job_of(colonist) == "ExtinguishSelf") {
      pat = colonist.ai.cur_job->start_tick;
    }
  }
  REQUIRE(out >= 0);
  CHECK_EQ(out, pat + 150);
  // Then the queued order runs.
  for (int i = 0; i < 5 && job_of(colonist) != "Goto"; ++i) fight.sim.tick();
  REQUIRE(job_of(colonist) == std::string("Goto"));
  CHECK(colonist.ai.cur_job->target_a.cell_of() == Cell(30, 10));
}

namespace {

// The first cell around the center, in GenRadial.RadialPattern's order, that
// GenPlace.PlaceSpotQualityAt rates Perfect for the placed downed pawn on
// open soil: standable and holding nothing (a pawn on a cell makes it Bad).
// The placed pawn itself counts as away, so a test can ask after the drop.
Cell first_free_cell_around(const Map& map, Cell center, const Thing& placed) {
  for (int i = 0; i < 9; ++i) {
    const Cell c = center + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (!c.in_bounds(map.size()) || !gen_grid::standable(c, map)) continue;
    bool free = true;
    for (const Thing* thing : map.thing_grid().things_list_at(c)) free = free && thing == &placed;
    if (free) return c;
  }
  throw std::logic_error("no free cell");
}

// Pawn.TicksPerMove (cardinal) for a MoveSpeed: 1 over the cells a tick, on
// an unroofed cell divided by the map's move speed multiplier (1 here).
float ticks_per_cardinal_move(float move_speed) { return 1.0f / (move_speed / 60.0f); }

// Pawn_PathFollower.CostToMoveIntoCell of a cardinal step at a jog onto soil:
// TicksPerMove and the terrain's pathCost, 2 for Soil.
float cardinal_step_cost(float move_speed) { return ticks_per_cardinal_move(move_speed) + 2.0f; }

// The pawn is moving and its next step is cardinal.
bool next_step_cardinal(const Pawn& pawn) {
  const Cell step = pawn.pather.next_cell - pawn.position;
  return pawn.pather.moving && std::abs(step.x) + std::abs(step.z) == 1;
}

// A drafted colonist at (5, 10) and an anesthetized colonist, downed, at
// (8, 10); walls at x 10 from z 8 to 12 stand between it and (11, 10).
struct Rescue {
  Fight fight;
  World& world;
  Pawn& carrier;
  Pawn& takee;
  const Cell destination{11, 10};

  explicit Rescue(std::shared_ptr<const DataPack> pack = world_test::vanilla_pack(), std::string_view weapon = {},
                  std::string_view stuff = {})
      : fight(std::move(pack), IntVec2{40, 21}, 7), world(fight.world),
        carrier(fight.spawn_human(fight.colony, Cell(5, 10), weapon, stuff)),
        takee(fight.spawn_human(fight.colony, Cell(8, 10))) {
    for (int z = 8; z <= 12; ++z) wall(fight, Cell(10, z));
    fight.sim.start();
    set_drafted(world, fight.sim.ai(), carrier, true);
    anesthetize(fight, takee);
    injure(fight, takee, "Cut", "Torso", 4.0f);
  }
  AiContext& ai() { return fight.sim.ai(); }
  float move_speed() { return stat(fight, carrier, "MoveSpeed"); }
};

}  // namespace

TEST_CASE("carry: a drafted pawn picks a downed ally up, carries it at 0.6 speed around a wall and drops it on arrival") {
  Rescue scene;
  Fight& fight = scene.fight;
  World& world = scene.world;
  Pawn& carrier = scene.carrier;
  Pawn& takee = scene.takee;
  CHECK(carry_to_cell_refusal(world, carrier, takee, scene.destination) == CarryRefusal::None);
  REQUIRE(carry_to_cell(world, scene.ai(), carrier, takee, scene.destination) == CarryRefusal::None);
  // The Carry order runs; the move waits behind it, shift-queued
  // (FloatMenuOptionProvider_DraftedMove: BestOrderedGotoDestNear of the
  // clicked cell is the cell itself).
  CHECK_EQ(job_of(carrier), std::string("CarryDownedPawnDrafted"));
  CHECK(carrier.ai.cur_job->player_forced);
  CHECK_EQ(carrier.ai.cur_job->count, 1);
  REQUIRE(carrier.ai.job_queue.size() == 1u);
  const Job& move = carrier.ai.job_queue.front().job;
  CHECK_EQ(move.def->def_name, std::string("Goto"));
  CHECK(move.target_a.cell_of() == scene.destination);
  CHECK(move.player_forced);
  // Pawn.TicksPerMove before the pickup.
  CHECK_EQ(ticks_per_move(world, carrier, false), ticks_per_cardinal_move(scene.move_speed()));

  // JobDriver_CarryDownedPawn walks to the ally (ClosestTouch, which
  // GenPath.ResolveClosestTouchPathMode makes OnCell for a walkable cell of
  // low cost: the carrier steps onto the ally's cell), each step costing
  // TicksPerMove and the soil's 2, and picks it up the tick it arrives
  // (Toils_Haul.StartCarryThing, the next toil's init): the ally leaves the
  // map for the carrier's hands.
  const float speed = scene.move_speed();
  int pickup = -1;
  int arrived_at_ally = -1;
  int walk_steps = 0;
  for (int i = 0; i < 100 && pickup < 0; ++i) {
    const Cell was = carrier.position;
    fight.sim.tick();
    if (carrier.position != was && next_step_cardinal(carrier)) {
      CHECK_EQ(carrier.pather.next_cell_cost_total, cardinal_step_cost(speed));
      ++walk_steps;
    }
    if (carrier.position == Cell(8, 10) && arrived_at_ally < 0) arrived_at_ally = world.tick();
    if (carrier.carried == &takee) pickup = world.tick();
  }
  REQUIRE(pickup >= 0);
  CHECK(walk_steps > 0);
  CHECK_EQ(pickup, arrived_at_ally);
  CHECK(carrier.position == Cell(8, 10));
  CHECK(!takee.spawned);
  CHECK(takee.holder == &carrier);
  // A job ending Succeeded where the pawn stands is followed by a one-tick
  // Wait_MaintainPosture, which keeps the carried pawn (carryThingAfterJob).
  CHECK_EQ(job_of(carrier), std::string("Wait_MaintainPosture"));
  fight.sim.tick();
  CHECK_EQ(job_of(carrier), std::string("Goto"));
  CHECK(carrier.carried == &takee);
  // The carried ally thinks as a held pawn: the HumanlikeConstant tree's
  // Despawned subtree gives it the Carried job (JobGiver_Carried).
  CHECK_EQ(job_of(takee), std::string("Carried"));
  // Carrying a pawn: 0.6 of the MoveSpeed (Pawn.TicksPerMove), and the walk
  // pays it at each step.
  CHECK_EQ(ticks_per_move(world, carrier, false), ticks_per_cardinal_move(speed * 0.6f));

  // The walk around the wall ends on the cell; the Drop lands in the frame
  // after the arrival tick (the end of Simulation::tick): GenPlace puts the
  // downed ally on the first free cell around the carrier.
  int arrival = -1;
  int carried_steps = 0;
  for (int i = 0; i < 400 && arrival < 0; ++i) {
    const bool carried_before = carrier.carried == &takee;
    const Cell was = carrier.position;
    fight.sim.tick();
    if (carrier.position != was && next_step_cardinal(carrier)) {
      CHECK_EQ(carrier.pather.next_cell_cost_total, cardinal_step_cost(speed * 0.6f));
      ++carried_steps;
    }
    if (carrier.position == scene.destination) {
      arrival = world.tick();
      CHECK(carried_before);
    }
  }
  REQUIRE(arrival >= 0);
  CHECK(carried_steps > 0);
  CHECK(carrier.carried == nullptr);
  REQUIRE(takee.spawned);
  CHECK(takee.position == first_free_cell_around(fight.world.map(), scene.destination, takee));
  CHECK(takee.position.x >= 11);
  CHECK(!carrier.ai.carry_order.has_value());
  CHECK(fight.sim.ai().carry_orders.empty());
  CHECK(takee.downed());
  // The ally's Carried job ends once it is spawned again, and it waits downed.
  fight.sim.run(3);
  CHECK(job_of(takee) != std::string("Carried"));
}

TEST_CASE("carry: the queries refuse an ally standing, unreachable or the carrier itself, a guest-to-be and a bad cell") {
  Rescue scene;
  Fight& fight = scene.fight;
  World& world = scene.world;
  Pawn& carrier = scene.carrier;
  Pawn& standing = fight.spawn_human(fight.colony, Cell(5, 15));
  wall_in(fight, Cell(20, 15));
  Pawn& walled = fight.spawn_human(fight.colony, Cell(20, 15));
  anesthetize(fight, walled);
  Pawn& outlander = fight.spawn_human(fight.outlanders, Cell(5, 3));
  anesthetize(fight, outlander);
  Pawn& pirate = fight.spawn_human(fight.pirates, Cell(8, 3));
  anesthetize(fight, pirate);

  CHECK(carry_refusal(world, carrier, scene.takee) == CarryRefusal::None);
  CHECK(carry_refusal(world, carrier, carrier) == CarryRefusal::SelfTarget);
  CHECK(carry_refusal(world, carrier, standing) == CarryRefusal::NotDowned);
  CHECK(carry_refusal(world, carrier, walled) == CarryRefusal::NoPath);
  // CheckMakeTakeeGuest would make the downed outlander (neutral to the
  // colony) the player's guest; a downed pirate is the player's to carry.
  CHECK(carry_refusal(world, carrier, outlander) == CarryRefusal::TakeeWouldBecomeGuest);
  CHECK(carry_refusal(world, carrier, pirate) == CarryRefusal::None);
  // The move: a cell off the map, the carrier's own cell, a walled-in cell.
  CHECK(carry_to_cell_refusal(world, carrier, scene.takee, Cell(-3, 10)) == CarryRefusal::DestinationNotStandable);
  CHECK(carry_to_cell_refusal(world, carrier, scene.takee, carrier.position) == CarryRefusal::DestinationIsHere);
  CHECK(carry_to_cell_refusal(world, carrier, scene.takee, Cell(20, 15)) == CarryRefusal::DestinationUnreachable);
  // A refused order changes nothing.
  const std::string job = job_of(carrier);
  CHECK(carry_to_cell(world, scene.ai(), carrier, scene.takee, Cell(20, 15)) == CarryRefusal::DestinationUnreachable);
  CHECK_EQ(job_of(carrier), job);
  CHECK(carrier.ai.job_queue.empty());
  CHECK(!carrier.ai.carry_order.has_value());
  // The Drop command wants a carried pawn.
  CHECK(drop_refusal(world, carrier) == DropRefusal::NotCarryingPawn);
  // RequiresManipulation: without both shoulders.
  const HediffDef& missing = fight.pack->get<HediffDef>("MissingBodyPart");
  for (const char* shoulder : {"left shoulder", "right shoulder"}) {
    health::add_hediff(world, carrier, missing, &body_part(carrier, shoulder));
  }
  CHECK(carry_refusal(world, carrier, scene.takee) == CarryRefusal::IncapableOfManipulation);
  // A downed carrier gets no float menu.
  CHECK(carry_refusal(world, scene.takee, carrier) == CarryRefusal::CasterUnable);
}

TEST_CASE("carry: the Drop command, a carried pawn that dies and a carrier that dies all put the pawn on the map") {
  Rescue scene;
  Fight& fight = scene.fight;
  World& world = scene.world;
  Pawn& carrier = scene.carrier;
  Pawn& takee = scene.takee;
  REQUIRE(order_carry(world, scene.ai(), carrier, takee) == CarryRefusal::None);
  for (int i = 0; i < 100 && carrier.carried != &takee; ++i) fight.sim.tick();
  REQUIRE(carrier.carried == &takee);
  // The drafted pawn keeps the ally in its hands through its waits.
  fight.sim.run(5);
  CHECK(carrier.carried == &takee);
  CHECK_EQ(job_of(carrier), std::string("Wait_Combat"));
  // Pawn_CarryTracker's Drop: TryDropCarriedThing(the carrier's cell, Near).
  CHECK(drop_refusal(world, carrier) == DropRefusal::None);
  REQUIRE(drop_carried_pawn(world, scene.ai(), carrier) == DropRefusal::None);
  CHECK(carrier.carried == nullptr);
  REQUIRE(takee.spawned);
  CHECK(takee.position == first_free_cell_around(world.map(), carrier.position, takee));

  // Pawn.DropBeforeDying: a carried pawn that dies drops at its carrier's
  // cell, Near, and dies on the map.
  REQUIRE(order_carry(world, scene.ai(), carrier, takee) == CarryRefusal::None);
  for (int i = 0; i < 100 && carrier.carried != &takee; ++i) fight.sim.tick();
  REQUIRE(carrier.carried == &takee);
  health::kill(world, takee, nullptr);
  CHECK(takee.dead());
  CHECK(carrier.carried == nullptr);
  CHECK(takee.position == first_free_cell_around(world.map(), carrier.position, takee));
}

TEST_CASE("carry: a carrier that dies or leaves the map takes its carried pawn's fate with it") {
  Rescue scene;
  Fight& fight = scene.fight;
  World& world = scene.world;
  Pawn& carrier = scene.carrier;
  Pawn& takee = scene.takee;
  REQUIRE(order_carry(world, scene.ai(), carrier, takee) == CarryRefusal::None);
  for (int i = 0; i < 100 && carrier.carried != &takee; ++i) fight.sim.tick();
  REQUIRE(carrier.carried == &takee);
  fight.sim.run(2);
  // Pawn.Kill: its StopAll keeps what the Wait_Combat job carries
  // (carryThingAfterJob); DropAndForbidEverything, through the corpse on the
  // carrier's cell, drops it there.
  const Cell cell = carrier.position;
  health::kill(world, carrier, nullptr);
  CHECK(carrier.dead());
  REQUIRE(takee.spawned);
  CHECK(takee.position == cell);
  CHECK(takee.holder == nullptr);

  // Pawn.ExitMap: a carried pawn of the carrier's faction leaves with it.
  Pawn& other = fight.spawn_human(fight.colony, Cell(12, 15));
  set_drafted(world, scene.ai(), other, true);
  REQUIRE(order_carry(world, scene.ai(), other, takee) == CarryRefusal::None);
  for (int i = 0; i < 200 && other.carried != &takee; ++i) fight.sim.tick();
  REQUIRE(other.carried == &takee);
  pawn_exit_map(world, scene.ai(), other);
  CHECK(!other.spawned);
  CHECK(other.carried == nullptr);
  CHECK(!takee.spawned);
  CHECK(takee.holder == nullptr);
}

TEST_CASE("combat extended: Coagulate's tends vary by 0.15, a beat takes 0.48 off a fire, and carrying leaves the load alone") {
  // Coagulate: HediffComp_TendDuration_CompTended narrows the variance.
  {
    Fight fight(ce_pack(), IntVec2{40, 21}, 7);
    World& world = fight.world;
    Pawn& caster = fight.make_human(fight.colony);
    give_gene(fight, caster, "Hemogenic");
    give_gene(fight, caster, "Coagulate");
    fight.sim.spawn(caster, Cell(5, 10));
    Pawn& ally = fight.spawn_human(fight.colony, Cell(6, 10));
    fight.sim.start();
    set_drafted(world, fight.sim.ai(), caster, true);
    set_drafted(world, fight.sim.ai(), ally, true);
    const int cut = injure(fight, ally, "Cut", "Torso", 4.0f);
    const int coagulate = combat::get_ability(caster, fight.pack->get<AbilityDef>("Coagulate"))->id;
    REQUIRE(queue_casting_job(world, fight.sim.ai(), caster, coagulate, LocalTarget(&ally)) ==
            combat::CastRefusal::None);
    // Touching already: the warmup starts with the order.
    const int ordered = world.tick();
    const int warmup = combat::warmup_ticks(world, caster, *combat::find_ability(caster, coagulate));
    CHECK_EQ(caster.combat.stance.ticks_left, warmup);
    while (world.tick() < ordered + warmup) fight.sim.tick();
    const HediffRecord* wound = health::find_hediff(static_cast<const Pawn&>(ally), cut);
    REQUIRE(wound != nullptr);
    REQUIRE(health::is_tended(*wound));
    Rand ability_stream = world.rand(combat::rng::kAbility, caster.id, 0);
    Rand tend_stream = world.rand(health::rng::kTended, ally.id, 0);
    const float drawn = ability_stream.range(0.4f, 0.8f);
    CHECK_EQ(wound->tend_quality, mathf::clamp(drawn + tend_stream.range(-0.15f, 0.15f), 0.0f, 0.8f));
    CHECK_EQ(health::bleed_rate_total(ally), 0.0f);
  }
  // Beating fire: Harmony_Verb_BeatFire's 48. The beater reaches a 0.5 fire
  // before its first growth: vanilla's 0.32 would leave 0.18 and take a second
  // beat, CE's 0.48 leaves less than 0.1 and puts it out at once.
  {
    Fight fight(ce_pack(), IntVec2{40, 21}, 7);
    World& world = fight.world;
    Pawn& beater = fight.spawn_human(fight.colony, Cell(11, 10));
    Pawn& ally = fight.spawn_human(fight.colony, Cell(6, 10));
    fight.sim.start();
    set_drafted(world, fight.sim.ai(), beater, true);
    anesthetize(fight, ally);
    combat::try_attach_fire(world, ally, 0.5f, nullptr);
    Fire* fire = combat::attached_fire(ally);
    REQUIRE(fire != nullptr);
    REQUIRE(0.5f - 32.0f * 0.01f >= combat::kMinFireSize);
    REQUIRE(0.5f - 48.0f * 0.01f < combat::kMinFireSize);
    REQUIRE(order_beat_fire(world, fight.sim.ai(), beater, ally) == BeatFireRefusal::None);
    int beats = 0;
    float beaten = 0.0f;
    for (int i = 0; i < 200 && !fire->destroyed; ++i) {
      const float before = fire->fire.fire_size;
      fight.sim.tick();
      if (fire->destroyed || fire->fire.fire_size < before) {
        ++beats;
        beaten = before;
      }
    }
    CHECK(fire->destroyed);
    CHECK_EQ(beats, 1);
    CHECK_EQ(beaten, 0.5f);
    CHECK(!combat::is_burning(ally));
  }
  // Carrying: CompInventory sums the primary, the worn apparel and the
  // inventory, never the carried pawn, so CE's update after the pickup and
  // the drop (Harmony_ThingOwner) leaves the load as it was; the carrier
  // walks at 0.6 of its MoveSpeed.
  {
    Rescue scene(ce_pack(), "MeleeWeapon_Knife", "Steel");
    World& world = scene.world;
    Pawn& carrier = scene.carrier;
    combat::ce::update_inventory(world, carrier);
    const float weight = carrier.combat.ce.inventory_weight;
    const float bulk = carrier.combat.ce.inventory_bulk;
    REQUIRE(weight > 0.0f);
    const float speed = scene.move_speed();
    REQUIRE(carry_to_cell(world, scene.ai(), carrier, scene.takee, scene.destination) == CarryRefusal::None);
    for (int i = 0; i < 100 && carrier.carried != &scene.takee; ++i) scene.fight.sim.tick();
    REQUIRE(carrier.carried == &scene.takee);
    CHECK_EQ(carrier.combat.ce.inventory_weight, weight);
    CHECK_EQ(carrier.combat.ce.inventory_bulk, bulk);
    CHECK_EQ(scene.move_speed(), speed);
    CHECK_EQ(ticks_per_move(world, carrier, false), ticks_per_cardinal_move(speed * 0.6f));
    for (int i = 0; i < 400 && carrier.carried != nullptr; ++i) scene.fight.sim.tick();
    CHECK(carrier.position == scene.destination);
    REQUIRE(scene.takee.spawned);
    CHECK_EQ(carrier.combat.ce.inventory_weight, weight);
    CHECK_EQ(carrier.combat.ce.inventory_bulk, bulk);
  }
}
