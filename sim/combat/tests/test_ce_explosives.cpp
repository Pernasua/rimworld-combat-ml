// Combat Extended's explosions, fragments and explosive weapons on the CE
// pack set (combat/ce_explosion.hpp, combat/ce_projectile.hpp,
// combat/ce_fire.hpp): a frag grenade's blast at its centre and edge, its
// fragments in the open and behind cover, a rocket's flight and impact, the
// merge of two blasts, CompExplosive's CE explosion, an incendiary round's
// fire, EMP on a projectile shield, a turret pack's grenade stopped by one,
// and the grenadier armor's launcher. The numbers come from CE 1.6.7.4.0's C#
// and the CE pack, derived beside them.

#include <algorithm>
#include <cstdint>
#include <map>
#include <string_view>
#include <vector>

#include "ce_fixture.hpp"
#include "combat_fixture.hpp"
#include "rwsim/combat/ce_ammo_thing.hpp"
#include "rwsim/combat/ce_explosion.hpp"
#include "rwsim/combat/ce_fire.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/ce_smoke.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/ce_weather.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/roof_grid.hpp"

using namespace rwsim;
using combat_test::CombatListener;
using combat_test::Scene;

namespace {

// The combat listener, counting each victim's hits by damage def.
struct CountingListener : CombatListener {
  std::map<std::pair<ThingId, std::string>, int> hits;
  void damage_applied(World&, Thing& victim, const DamageInfo& dinfo, float) override {
    ++hits[{victim.id, dinfo.def->def_name}];
  }
  int count(const Thing& victim, std::string_view def) const {
    const auto it = hits.find({victim.id, std::string(def)});
    return it == hits.end() ? 0 : it->second;
  }
};

// A scene on the CE pack set with the counting listener.
struct CeExplosivesScene : Scene {
  CountingListener counting;
  explicit CeExplosivesScene(IntVec2 size = {40, 20}, std::uint64_t seed = 7)
      : Scene(combat_test::ce_pack(), size, seed) {
    world.listener = &counting;
  }
  // One tick of the world's tick lists, then the frame's end, where CE's
  // FragRoutine coroutines throw their next fragments (game's Simulation::tick).
  void tick_frame() {
    tick_world();
    combat::ce::fragment_routines_frame_end(world);
  }
  void tick_frames(int ticks) {
    for (int i = 0; i < ticks; ++i) tick_frame();
  }
  // A projectile of the def spawned at the origin cell's centre and launched
  // level eastward from the height at its def's speed.
  Thing& drop(std::string_view projectile, Cell origin, float height, Thing* launcher) {
    Thing& thing = make(projectile);
    spawn(world, thing, origin);
    combat::ce::CeLaunchParams params;
    params.launcher = launcher;
    params.origin = Vector2(static_cast<float>(origin.x) + 0.5f, static_cast<float>(origin.z) + 0.5f);
    params.shot_angle = 0.0f;
    params.shot_rotation = -90.0f;
    params.shot_height = height;
    Rand rand(1, RngStreamKey{});
    combat::ce::launch(world, thing, params, rand);
    return thing;
  }
  std::vector<Explosion*> ce_explosions() {
    std::vector<Explosion*> result;
    for (const auto& thing : world.things()) {
      if (Explosion* explosion = as_explosion(*thing); explosion != nullptr && explosion->explosion.ce) {
        result.push_back(explosion);
      }
    }
    return result;
  }
  std::vector<Thing*> made_of(std::string_view def_name) {
    std::vector<Thing*> result;
    for (const auto& thing : world.things()) {
      if (thing->def->def_name == def_name) result.push_back(thing.get());
    }
    return result;
  }
};

// The first tick from the world's next on which the thing's hash interval of
// the length comes (Thing.IsHashIntervalTick).
int next_hash_tick(const World& world, const Thing& thing, int interval) {
  int tick = world.tick() + 1;
  while (!gen::is_hash_interval_tick(tick, thing.id, interval)) ++tick;
  return tick;
}

// The frag grenade's blast as Proj_GrenadeFrag's impact makes it: Bomb,
// damageAmountBase 56 (FloorToInt(DamageAmount) with no weapon), radius 1.5,
// falloff, the neighbours of the blast cells, 0.4 MPa a point of
// damageAmountBase.
combat::ce::CeExplosionParams frag_blast(const Scene& scene, Cell center, Thing* instigator) {
  combat::ce::CeExplosionParams params;
  params.center = center;
  params.radius = 1.5f;
  params.dam_type = &scene.pack->get<DamageDef>("Bomb");
  params.instigator = instigator;
  params.dam_amount = 56;
  params.armor_penetration = 56.0f * 0.4f;
  params.projectile = &scene.def("Proj_GrenadeFrag");
  params.apply_damage_to_explosion_cells_neighbors = true;
  params.damage_falloff = true;
  return params;
}

}  // namespace

TEST_CASE("ce explosion: a frag grenade's blast at its centre, at its edge and on the neighbours it adds") {
  CeExplosivesScene scene;
  Pawn& thrower = scene.spawn_human(scene.colony, {5, 10});
  Explosion& blast = combat::ce::do_explosion(scene.world, frag_blast(scene, {20, 10}, &thrower));
  REQUIRE(blast.explosion.ce.has_value());
  // The radial cells within 1.5 of the centre (9) and the ring of neighbours
  // AddCellsNeighbors adds around them (16): a 5 by 5 square.
  CHECK_EQ(blast.explosion.cells_to_affect.size(), 25u);
  CHECK_EQ(blast.explosion.added_cells_affected_only_by_damage.size(), 16u);
  Rand rand(3, RngStreamKey{});
  // GetDamageAmountAtCE: RoundRandom(56 * FalloffCurve(distance)), the
  // default curve (1.5, 1) (2.5, 0.5) (5, 0.25) (8, 0.1) (12, 0.05) of the
  // CE_ExplosionFalloffCurve setup step. At the centre and up to 1.5 cells
  // the curve is 1: 56. GetArmorPenetrationAtCE: max(56 * 0.3, 22.4) = 22.4
  // times the curve.
  CHECK_EQ(combat::ce::damage_amount_at(blast, {20, 10}, rand), 56);
  CHECK_NEAR(combat::ce::armor_penetration_at(blast, {20, 10}), 22.4f, 1e-5f);
  CHECK_EQ(combat::ce::damage_amount_at(blast, {21, 11}, rand), 56);
  // Two cells out, on the neighbours' ring: the curve is 0.75 halfway from
  // 1.5 to 2.5, so 42 and 16.8.
  CHECK_EQ(combat::ce::damage_amount_at(blast, {22, 10}, rand), 42);
  CHECK_NEAR(combat::ce::armor_penetration_at(blast, {22, 10}), 16.8f, 1e-5f);
  // At the ring's corner, sqrt(8) = 2.828 out: 0.5 - 0.25 * 0.3284 / 2.5 =
  // 0.46716, so 22.4 * 0.46716 = 10.464 MPa and 26.16 damage, 26 or 27.
  CHECK_NEAR(combat::ce::armor_penetration_at(blast, {22, 12}), 10.464f, 1e-3f);
  const int corner = combat::ce::damage_amount_at(blast, {22, 12}, rand);
  CHECK(corner == 26 || corner == 27);
}

TEST_CASE("ce explosion: a landed frag grenade explodes 59 ticks after landing and hurts the pawn beside it") {
  CeExplosivesScene scene;
  Pawn& thrower = scene.spawn_human(scene.colony, {5, 10});
  Pawn& victim = scene.spawn_human(scene.pirates, {21, 10});
  // Level from 0.1 cells high at 12 cells/s: GravityPerWidth 1.96, so it
  // comes down after sqrt(0.2 / 1.96) = 0.3194 s (20 ticks) 3.83 cells east,
  // in (20, 10).
  Thing& grenade = scene.drop("Proj_GrenadeFrag", {16, 10}, 0.1f, &thrower);
  const ProjectileCeState& state = *grenade.projectile_ce;
  CHECK_EQ(state.ticks_to_impact, 20);
  scene.tick_frames(20);
  // ProjectileCE_Explosive.Impact: explosionDelay 60, so it lands with its
  // fuse lit, and ProjectileCE_Explosive.Tick burns a tick of it on the
  // landing tick too.
  REQUIRE(state.landed);
  CHECK_EQ(grenade.position, Cell(20, 10));
  CHECK_EQ(state.ticks_to_detonation, 59);
  CHECK(!grenade.destroyed);
  // Landing warns the humanlikes of the thrower's faction nearby: none here.
  CHECK(scene.counting.exploder_warnings.empty());
  scene.tick_frames(58);
  CHECK(!grenade.destroyed);
  CHECK(scene.ce_explosions().empty());
  scene.tick_frame();
  CHECK(grenade.destroyed);
  REQUIRE(scene.ce_explosions().size() == 1u);
  const Explosion& blast = *scene.ce_explosions().front();
  CHECK_EQ(blast.position, Cell(20, 10));
  CHECK_EQ(blast.explosion.dam_amount, 56);
  CHECK_NEAR(blast.explosion.armor_penetration, 22.4f, 1e-5f);
  CHECK(blast.explosion.instigator == &thrower);
  // The blast joins the tick list on the next tick and reaches the victim one
  // cell east one tick later (1.5 ticks a cell, truncated).
  scene.tick_frames(2);
  CHECK_EQ(scene.counting.count(victim, "Bomb"), 1);
}

TEST_CASE("ce fragments: a frag grenade throws 40 in batches of 4, one batch a frame, launched as CE throws them") {
  CeExplosivesScene scene;
  Pawn& thrower = scene.spawn_human(scene.colony, {5, 10});
  scene.drop("Proj_GrenadeFrag", {16, 10}, 0.1f, &thrower);
  // Down at tick 20, fused 59 more ticks: it explodes on tick 79.
  scene.tick_frames(78);
  CHECK(scene.made_of("Fragment_Small").empty());
  scene.tick_world();
  // CompFragments.Throw on impact (no CompExplosiveCE): Fragment_Small 40,
  // CeilToInt(40 / 10) = 4 a batch, the first batch at once.
  CHECK_EQ(scene.made_of("Fragment_Small").size(), 4u);
  combat::ce::fragment_routines_frame_end(scene.world);
  CHECK_EQ(scene.made_of("Fragment_Small").size(), 8u);
  for (int frame = 0; frame < 12; ++frame) scene.tick_frame();
  const std::vector<Thing*> fragments = scene.made_of("Fragment_Small");
  CHECK_EQ(fragments.size(), 40u);
  CHECK(scene.world.ce_combat.fragment_routines.empty());
  const ProjectilePropertiesCE& props = *scene.def("Fragment_Small").projectile->ce;
  for (const Thing* fragment : fragments) {
    const ProjectileCeState& state = *fragment->projectile_ce;
    // Launched by the thrower from the grenade's cell at height 0.001 (the
    // grenade lay on the ground), the fragment its own equipment, able to
    // hit the thrower, no minimum collision distance.
    CHECK(state.launcher == &thrower);
    CHECK(state.equipment == fragment);
    CHECK(state.equipment_def == &scene.def("Fragment_Small"));
    CHECK(state.can_target_self);
    CHECK_EQ(state.min_collision_distance, 0.0f);
    CHECK_EQ(state.shot_height, 0.001f);
    // fragAngleRange 0.5 to 5 degrees through its sines: the elevation is
    // asin of a value between sin(0.5) and sin(5 degrees).
    CHECK(state.shot_angle >= mathf::asin(mathf::sin(0.5f * mathf::kDeg2Rad)) - 1e-6f);
    CHECK(state.shot_angle <= mathf::asin(mathf::sin(5.0f * mathf::kDeg2Rad)) + 1e-6f);
    // fragXZAngleRange 0 to 360 around the grenade's shot rotation (-90).
    CHECK(state.shot_rotation >= 0.0f);
    CHECK(state.shot_rotation < 360.0f);
    // ProjectileCE.Launch's RandomInRange of the ballistic coefficient, mass
    // and diameter.
    CHECK(state.ballistic_coefficient >= props.ballistic_coefficient.min);
    CHECK(state.ballistic_coefficient <= props.ballistic_coefficient.max);
    CHECK(state.mass >= props.mass.min);
    CHECK(state.mass <= props.mass.max);
  }
  // Fragment_Small: damageDef Fragment, 12 damage, 2 mm RHA sharp.
  CHECK_EQ(combat::ce::damage_amount(scene.world, *fragments.front()), 12.0f);
  CHECK_EQ(combat::ce::penetration_amount(scene.world, *fragments.front()), 2.0f);
}

TEST_CASE("ce fragments: a pawn in the open takes fragments a pawn behind sandbags is spared") {
  // Over 30 grenades, each landing at (20, 10): one pirate stands in the open
  // four cells east, the other four cells north behind a sandbag line (fill
  // 0.65, CE collision height 1.3 cells... above the 0.001 to 0.35 cells the
  // fragments fly at over four cells at 0.5 to 5 degrees).
  int open_hits = 0;
  int covered_hits = 0;
  for (std::uint64_t seed = 1; seed <= 30; ++seed) {
    CeExplosivesScene scene({40, 20}, seed);
    Pawn& thrower = scene.spawn_human(scene.colony, {3, 3});
    Pawn& open = scene.spawn_human(scene.pirates, {24, 10});
    for (int x = 18; x <= 22; ++x) scene.spawn_building("Sandbags", {x, 13}, "Steel");
    Pawn& covered = scene.spawn_human(scene.pirates, {20, 14});
    scene.drop("Proj_GrenadeFrag", {16, 10}, 0.1f, &thrower);
    scene.tick_frames(120);
    open_hits += scene.counting.count(open, "Fragment");
    covered_hits += scene.counting.count(covered, "Fragment");
  }
  CHECK(open_hits > 0);
  CHECK(covered_hits < open_hits);
}

TEST_CASE("ce rocket: a triple rocket flies the lerped arc, hits its target and blasts with 150 large fragments") {
  CeExplosivesScene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {25, 10});
  Pawn& bystander = scene.spawn_human(scene.pirates, {27, 13});
  // Bullet_Rocket: ProjectileCE_Explosive, speed 100, Bomb 180 radius 3,
  // Fragment_Large 150. Level from 0.85 (a standing human's shot height):
  // it falls after sqrt(1.7 / 1.96) = 0.9313 s, 93.1 cells on, and reaches
  // the target 19.5 cells east in about 12 ticks (1.667 cells a tick).
  Thing& rocket = scene.drop("Bullet_Rocket", {5, 10}, 0.85f, &shooter);
  const ProjectileCeState& state = *rocket.projectile_ce;
  CHECK_EQ(state.ticks_to_impact, 56);
  CHECK_NEAR(state.destination.x, 5.5f + 93.13f, 0.05f);
  int hit_tick = -1;
  for (int i = 0; i < 30 && hit_tick < 0; ++i) {
    scene.tick_world();
    if (rocket.destroyed) hit_tick = scene.world.tick();
  }
  REQUIRE(hit_tick > 0);
  CHECK(hit_tick >= 11);
  CHECK(hit_tick <= 13);
  // ProjectileCE_Explosive.Impact on a pawn: pulled onto its draw position,
  // no explosionDelay, so the base impact explodes it at once there:
  // FloorToInt(180) damage, 180 * 0.4 = 72 MPa, radius 3, the shot's bearing
  // from the origin.
  REQUIRE(scene.ce_explosions().size() == 1u);
  const Explosion& blast = *scene.ce_explosions().front();
  CHECK_EQ(blast.position, Cell(25, 10));
  CHECK_EQ(blast.explosion.dam_amount, 180);
  CHECK_NEAR(blast.explosion.armor_penetration, 72.0f, 1e-4f);
  CHECK_EQ(blast.explosion.radius, 3.0f);
  CHECK(blast.explosion.weapon == nullptr);
  CHECK(blast.explosion.projectile == &scene.def("Bullet_Rocket"));
  // Below SuppressionRadius high the blast suppresses the pawns within 3 + 3
  // cells (ApplySuppression: the bystander 3.6 cells off), and
  // Notify_DangerRadiusAt marks the 3 cells around the rocket's cell with
  // 180 * dangerFactor 2, which the tracker caps at 300 ticks.
  CHECK(combat::ce::suppressable_state(bystander).current_suppression > 0.0f);
  CHECK(combat::ce::danger_at(scene.world, {25, 10}) > 0.99f);
  // CeilToInt(150 / 10) = 15 large fragments a batch, the first batch at once.
  CHECK_EQ(scene.made_of("Fragment_Large").size(), 15u);
  scene.tick_frames(12);
  CHECK_EQ(scene.made_of("Fragment_Large").size(), 150u);
  CHECK(scene.counting.count(target, "Bomb") == 1);
}

TEST_CASE("ce explosion: blasts within 3 cells and ticks merge into the last, as their instigators allow") {
  CeExplosivesScene scene;
  // Tick 0 is a start tick CE reads as not started: begin later.
  scene.world.set_tick(100);
  Pawn& thrower = scene.spawn_human(scene.colony, {5, 10});
  Pawn& other = scene.spawn_human(scene.colony, {5, 12});
  Explosion& first = combat::ce::do_explosion(scene.world, frag_blast(scene, {20, 10}, &thrower));
  // The second, one cell east, finds the first among its MaxMergeRange (3)
  // cells, but two different pawns started them: no merge.
  Explosion& by_other = combat::ce::do_explosion(scene.world, frag_blast(scene, {21, 10}, &other));
  CHECK(!first.explosion.ce->to_be_merged);
  CHECK(!by_other.explosion.ce->to_be_merged);
  CHECK_EQ(by_other.explosion.dam_amount, 56);
  // A third by the thrower two cells north of the first meets the first on
  // its radial walk (2 cells, before the second's 2.24): same tick, falloff,
  // damage def, side of wall height, projectile and LOS cells, one instigator.
  // The third started last, so it goes on with 56 + 56 damage and
  // max(16.8, 22.4) twice as penetration, and the first is merged away. One
  // instigator for both leaves the merged one none (MergeWith's
  // newInstigator), so when the merged third restarts and meets the second,
  // the instigator rule no longer stops it: it takes the second in too.
  Explosion& third = combat::ce::do_explosion(scene.world, frag_blast(scene, {20, 12}, &thrower));
  CHECK(first.explosion.ce->to_be_merged);
  CHECK(by_other.explosion.ce->to_be_merged);
  CHECK(!third.explosion.ce->to_be_merged);
  CHECK_EQ(third.explosion.dam_amount, 168);
  // max(112 * 0.3, 44.8) + max(56 * 0.3, 22.4) = 44.8 + 22.4.
  CHECK_NEAR(third.explosion.armor_penetration, 67.2f, 1e-4f);
  CHECK(third.explosion.instigator == nullptr);
  CHECK_EQ(third.explosion.start_tick, 100);
  // The merged-away explosions end at their next tick, unaffected cells and all.
  scene.tick_world();
  CHECK(first.destroyed);
  CHECK(by_other.destroyed);
  CHECK(!third.destroyed);
}

TEST_CASE("ce explosive: an IED's CompExplosive goes off as a CE explosion and throws its fragments from its corner") {
  CeExplosivesScene scene;
  Pawn& pirate = scene.spawn_human(scene.pirates, {5, 10});
  Building& ied = scene.spawn_building("TrapIED_HighExplosive", {20, 10});
  // Harmony_CompExplosive_Detonate_Transpiler: GenExplosionCE.DoExplosion with
  // the comp's arguments (Bomb 270, radius 4.5), scale stackCount^0.333 = 1,
  // then the IED's first CompFragments (Fragment_Large 16, then
  // Fragment_Small 100) throws from (20, 0, 10), its cell's corner.
  ied.explosive->instigator = &pirate;
  combat::detonate(scene.world, ied);
  const std::vector<Explosion*> blasts = scene.ce_explosions();
  REQUIRE(blasts.size() == 1u);
  const Explosion& blast = *blasts.front();
  CHECK_EQ(blast.explosion.radius, 4.5f);
  CHECK_EQ(blast.explosion.dam_amount, 270);
  CHECK(blast.explosion.instigator == &pirate);
  // Thrown at once: CeilToInt(16 / 10) = 2 large and 10 small; the rest wait.
  CHECK_EQ(scene.made_of("Fragment_Large").size(), 2u);
  CHECK_EQ(scene.made_of("Fragment_Small").size(), 10u);
  REQUIRE(scene.world.ce_combat.fragment_routines.size() == 2u);
  const FragmentRoutine& routine = scene.world.ce_combat.fragment_routines.front();
  CHECK_EQ(routine.exact_origin.x, 20.0f);
  CHECK_EQ(routine.exact_origin.y, 10.0f);
  CHECK_EQ(routine.height, 0.001f);
  CHECK(routine.source == ied.id);
}

TEST_CASE("ce incendiary: prometheum sets the pawn on its cell alight and keeps a fire going on its own cell") {
  CeExplosivesScene scene;
  Pawn& pawn = scene.spawn_human(scene.pirates, {20, 10});
  Rand rand(5, RngStreamKey{});
  const ThingDef& prometheum = scene.def("FilthPrometheum");
  // FilthMaker.TryMakeFilth on the pawn's soil cell (placementMask
  // Unnatural, which Soil takes; its FilthMultiplier 1 passes any roll):
  // IncendiaryFuel.SpawnSetup attaches a fire of 1.75 to the pawn.
  REQUIRE(combat::ce::try_make_filth(scene.world, prometheum, {20, 10}, 1, rand));
  Fire* burning = combat::attached_fire(pawn);
  REQUIRE(burning != nullptr);
  CHECK_EQ(burning->fire.fire_size, 1.75f);
  // A second puddle on the cell thickens the first (maxThickness 1 keeps it at 1).
  REQUIRE(combat::ce::try_make_filth(scene.world, prometheum, {20, 10}, 1, rand));
  CHECK_EQ(scene.made_of("FilthPrometheum").size(), 1u);
  // On an empty cell, IncendiaryFuel.TickInterval starts a fire of 1.75 there
  // (its Flammability 5 makes the cell's fire chance positive), and a puddle
  // on water goes out.
  REQUIRE(combat::ce::try_make_filth(scene.world, prometheum, {24, 10}, 1, rand));
  Thing& fuel = *scene.made_of("FilthPrometheum").back();
  combat::ce::incendiary_fuel_tick_interval(scene.world, fuel);
  CHECK(combat::contains_static_fire(scene.world.map(), {24, 10}));
  scene.set_terrain(CellRect::single_cell({26, 10}), "WaterShallow");
  // Water takes no unnatural filth (filthAcceptanceMask None): no puddle.
  CHECK(!combat::ce::try_make_filth(scene.world, prometheum, {26, 10}, 1, rand));
  // Stacking past max thickness (5) or hitting an unwalkable cell spreads to a
  // walkable neighbour instead of throwing (FilthMaker.TryMakeFilth).
  Thing& thick = *scene.made_of("FilthPrometheum").front();
  thick.filth->thickness = 5;
  CHECK(combat::ce::try_make_filth(scene.world, prometheum, {20, 10}, 1, rand));
  CHECK(scene.made_of("FilthPrometheum").size() >= 3u);
  scene.spawn_building("Wall", {15, 10}, "Steel");
  CHECK(combat::ce::try_make_filth(scene.world, prometheum, {15, 10}, 1, rand));
}

TEST_CASE("ce incendiary: an incendiary round's blast leaves burning prometheum on a fifth of its cells") {
  CeExplosivesScene scene;
  Pawn& shooter = scene.spawn_human(scene.colony, {5, 10});
  // Bullet_30x64mmFuel_Incendiary dropped onto (20, 10): PrometheumFlame,
  // radius 6, preExplosionSpawnThingDef FilthPrometheum at 0.2 a cell (and
  // 0.2 on the impact cell first).
  scene.drop("Bullet_30x64mmFuel_Incendiary", {16, 10}, 0.1f, &shooter);
  scene.tick_frames(20);
  REQUIRE(scene.ce_explosions().size() == 1u);
  scene.tick_frames(12);
  const std::size_t puddles = scene.made_of("FilthPrometheum").size();
  // About 113 cells within radius 6: a fifth of them is about 23.
  CHECK(puddles >= 8u);
  CHECK(puddles <= 45u);
  // Each puddle's TickInterval starts a fire on its cell.
  scene.tick_frames(2);
  int fires = 0;
  for (Thing* thing : scene.made_of("FilthPrometheum")) {
    if (!thing->destroyed && combat::contains_static_fire(scene.world.map(), thing->position)) ++fires;
  }
  CHECK(fires > 0);
}

TEST_CASE("ce EMP: an EMP grenade's blast disarms an active low-shield, which an inactive one does not hear") {
  CeExplosivesScene scene;
  scene.world.set_tick(100);
  Thing& projector = scene.make("BroadshieldProjector");
  spawn(scene.world, projector, {20, 10});
  REQUIRE(combat::interceptor_active(scene.world, projector));
  // Proj_GrenadeEMP's blast: EMP 56, radius 3, falloff. EMP's damage reaches
  // CompProjectileInterceptor.PostPreApplyDamage, which CE runs only for an
  // active shield: BreakShieldEmp with disarmedByEmpForTicks / 30 = 20, so
  // 600 ticks (EMPResistance 0).
  combat::ce::CeExplosionParams emp;
  emp.center = {20, 12};
  emp.radius = 3.0f;
  emp.dam_type = &scene.pack->get<DamageDef>("EMP");
  emp.dam_amount = 56;
  emp.damage_falloff = true;
  emp.projectile = &scene.def("Proj_GrenadeEMP");
  combat::ce::do_explosion(scene.world, emp);
  scene.tick_world(3);
  CHECK_EQ(projector.interceptor->stunner.stun_ticks_left, 600);
  CHECK(!combat::interceptor_active(scene.world, projector));
  // A second blast on the disarmed shield changes nothing under CE (the
  // vanilla comp would restart the disarm).
  scene.tick_world(100);
  const int left = projector.interceptor->stunner.stun_ticks_left;
  emp.center = {20, 11};
  combat::ce::do_explosion(scene.world, emp);
  scene.tick_world(2);
  CHECK_EQ(projector.interceptor->stunner.stun_ticks_left, left - 2);
}

TEST_CASE("ce shield: a turret pack's grenade, which has no damage def, stops at a low-shield and sets its turret down") {
  // ProjectileCE.CheckIntercept for Grenade_TurretPack, a
  // ProjectileCE_SpawnsThing without a damageDef. The BroadshieldProjector
  // (radius 4.9, no hit points, interceptNonHostileProjectiles,
  // disarmedByEmpForTicks 600) takes the EMP branch, where DamageDef ==
  // DamageDefOf.EMP is false for the null def and no secondary damage is EMP;
  // the grenade lands where its path crosses the shield, 4.9 west of the
  // projector's cell centre (20.5), and its impact sets the turret down there.
  CeExplosivesScene scene;
  scene.world.set_tick(100);
  Thing& projector = scene.make("BroadshieldProjector");
  spawn(scene.world, projector, {20, 10});
  REQUIRE(combat::interceptor_active(scene.world, projector));
  Pawn& pirate = scene.spawn_human(scene.pirates, {5, 10});
  Thing& grenade = scene.drop("Grenade_TurretPack", {14, 10}, 1.0f, &pirate);
  for (int i = 0; i < 60 && !grenade.destroyed; ++i) scene.tick_frame();
  REQUIRE(grenade.destroyed);
  const std::vector<Thing*> turrets = scene.made_of("Turret_TacticalTurret");
  REQUIRE(turrets.size() == 1u);
  CHECK_EQ(turrets.front()->position, Cell(15, 10));
  CHECK_EQ(projector.interceptor->current_hit_points, -1);
  CHECK(combat::interceptor_active(scene.world, projector));
  // At a shield with hit points the game's def.projectile.damageDef
  // .GetModExtension raises a NullReferenceException (GameNullReference),
  // which TickList.Tick catches: the grenade stays landed where it stopped,
  // the shield unhurt.
  projector.interceptor->current_hit_points = 100;
  Thing& second = scene.drop("Grenade_TurretPack", {14, 10}, 1.0f, &pirate);
  bool raised = false;
  for (int i = 0; i < 60 && !raised; ++i) {
    try {
      scene.tick_frame();
    } catch (const GameNullReference&) {
      raised = true;
    }
  }
  CHECK(raised);
  CHECK(second.projectile_ce->landed);
  CHECK(!second.destroyed);
  CHECK_EQ(second.position, Cell(15, 10));
  CHECK_EQ(projector.interceptor->current_hit_points, 100);
  CHECK_EQ(scene.made_of("Turret_TacticalTurret").size(), 1u);
}

TEST_CASE("ce shield: a grenade a low-shield stops behind its launch, off the map, lies there unexploded") {
  // The low-shield's circle (radius 4.9 around (3.5, 18.5)) reaches past the
  // map's west edge. A smoke grenade launched level eastward at height 2.05
  // from the cell south of it flies 0.2 cells a tick. At tick 23 it is still
  // inside the circle in the plane but outside it in space (the shield
  // stands at height 0.5), so interceptOutgoingProjectiles (false) does not
  // spare it; at tick 24 it is outside in the plane and within the block
  // radius. CE_Utility.IntersectionPoint gives both crossings of the
  // flight's line, x = 3.5 -+ sqrt(4.9^2 - 1), and ProjectileCE.CheckIntercept
  // takes the one nearest OriginIV3: the one behind the launch, off the map.
  // The cell stays where the flight was.
  CeExplosivesScene scene;
  scene.world.set_tick(100);
  Thing& projector = scene.make("BroadshieldProjector");
  spawn(scene.world, projector, {3, 18});
  REQUIRE(combat::interceptor_active(scene.world, projector));
  Thing& grenade = scene.drop("CE_Proj_GrenadeSmoke", {3, 17}, 2.05f, nullptr);
  for (int i = 0; i < 120 && !grenade.projectile_ce->landed; ++i) scene.tick_frame();
  REQUIRE(grenade.projectile_ce->landed);
  CHECK_EQ(grenade.projectile_ce->flight_ticks, 24);
  CHECK(grenade.projectile_ce->exact_position.x < -1.29f);
  CHECK(grenade.projectile_ce->exact_position.x > -1.30f);
  CHECK_EQ(grenade.position, Cell(8, 17));
  // Its fuse burns down. GenExplosionCE.DoExplosion's GenSpawn.Spawn logs
  // the cell off the map and returns null, and the next field set raises the
  // NullReferenceException that TickList.Tick catches (Simulation::tick): no
  // blast, and the grenade lies landed with its fuse spent for good.
  bool raised = false;
  for (int i = 0; i < 60 && !raised; ++i) {
    try {
      scene.tick_frame();
    } catch (const GameNullReference&) {
      raised = true;
    }
  }
  CHECK(raised);
  CHECK(grenade.spawned);
  CHECK_EQ(grenade.projectile_ce->ticks_to_detonation, 0);
  for (const Explosion* explosion : scene.ce_explosions()) CHECK(!explosion->spawned);
  scene.tick_frames(120);
  CHECK(grenade.spawned);
}

TEST_CASE("ce apparel: the grenadier armor's launcher fires a CE grenade and spends one of its two charges") {
  CeExplosivesScene scene;
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 10});
  Thing& armor = scene.wear(pawn, "Apparel_ArmorMarineGrenadier");
  Pawn& target = scene.spawn_human(scene.pirates, {25, 10});
  const std::vector<VerbRef> verbs = combat::apparel_verbs(scene.world, pawn);
  REQUIRE(verbs.size() == 1u);
  CHECK_EQ(combat::remaining_charges(armor), 2);
  // Verb_LaunchProjectileStaticCE: warmup 1.5 s, the CE launch, then
  // CompApparelReloadable.UsedOnce.
  REQUIRE(combat::start_attack(scene.world, pawn, verbs.front(), LocalTarget(&target)));
  bool launched = false;
  for (int i = 0; i < 200 && !launched; ++i) {
    scene.tick_frame();
    launched = !scene.made_of("Bullet_30x29mmGrenade_HE").empty();
  }
  REQUIRE(launched);
  CHECK_EQ(combat::remaining_charges(armor), 1);
  const Thing& grenade = *scene.made_of("Bullet_30x29mmGrenade_HE").front();
  CHECK(grenade.projectile_ce->launcher == &pawn);
  CHECK(grenade.projectile_ce->equipment == &armor);
}

TEST_CASE("ce fire: the weather tracker dries the map and turns the wind every 250 ticks") {
  CeExplosivesScene scene;
  const FireSpreadExtension& values = fire_spread_values(scene.world);
  CeWeatherTracker& tracker = *scene.world.map().weather_tracker();
  // Made at half of maxHumidity 180000; each dry tick takes humidityDecayPerTick 0.05.
  CHECK_EQ(tracker.humidity, 90000.0f);
  scene.world.set_tick(249);
  weather_tracker_tick(scene.world);
  CHECK_EQ(tracker.humidity, 90000.0f - values.humidity_decay_per_tick);
  CHECK_EQ(tracker.wind_direction, 0.0f);
  // Tick 250: the target (0, within a degree of the direction) is redrawn,
  // then the direction turns toward it by up to 5 degrees.
  scene.world.set_tick(250);
  weather_tracker_tick(scene.world);
  CHECK(mathf::abs(mathf::delta_angle(0.0f, tracker.wind_direction)) <= 5.0f);
  // Outdoors on an open map the wind is 3 times the wind speed 0.5: 1.5.
  CHECK_EQ(wind_strength_at(scene.world.map(), {20, 10}), 1.5f);
  // A prometheum puddle on bare soil starts a fire of 1.75 there. Its
  // spread interval: baseSpreadTicks 14 less 1.75 times fireSizeMultiplier
  // 2.5, over sqrt(1.5 * 0.5) = 0.866 floored at 1: 9.625, above
  // minSpreadTicks 8.
  Rand rand(9, RngStreamKey{});
  REQUIRE(combat::ce::try_make_filth(scene.world, scene.def("FilthPrometheum"), {20, 10}, 1, rand));
  combat::ce::incendiary_fuel_tick_interval(scene.world, *scene.made_of("FilthPrometheum").front());
  REQUIRE(scene.spawned<Fire>(ThingKind::Fire).size() == 1u);
  Fire& fire = *scene.spawned<Fire>(ThingKind::Fire).front();
  CHECK_EQ(fire.fire.fire_size, 1.75f);
  CHECK_EQ(combat::ce::spread_interval(scene.world, fire), 9.625f);
  // Harmony_Fire_DoFireDamage on a human (BodySize 1): RoundRandom(clamp(
  // 0.0125 + 0.0036 * 1.75, ...) * 300) = RoundRandom(5.64), 5 or 6,
  // unchanged by the pun of the int through a float multiplied by 1.
  Pawn& pawn = scene.spawn_human(scene.pirates, {22, 10});
  const int amount = combat::ce::fire_damage_amount(fire, pawn, rand);
  CHECK(amount == 5 || amount == 6);
}

TEST_CASE("ce prometheum: a soaked pawn catches half its severity in fire, then the fire grows by as much") {
  CeExplosivesScene scene;
  Pawn& pawn = scene.spawn_human(scene.pirates, {20, 10});
  combat::ce::prometheum_burn(scene.world, pawn, 0.6f);
  Fire* fire = combat::attached_fire(pawn);
  REQUIRE(fire != nullptr);
  CHECK_EQ(fire->fire.fire_size, 0.3f);
  combat::ce::prometheum_burn(scene.world, pawn, 0.6f);
  CHECK_EQ(fire->fire.fire_size, 0.6f);
  // Grown to 1.75 at most.
  for (int i = 0; i < 5; ++i) combat::ce::prometheum_burn(scene.world, pawn, 1.0f);
  CHECK_EQ(fire->fire.fire_size, 1.75f);
}

TEST_CASE("ce suppression: a landed frag grenade marks its reach as danger and suppresses the enemies near it") {
  CeExplosivesScene scene;
  Pawn& thrower = scene.spawn_human(scene.colony, {5, 10});
  Pawn& friendly = scene.spawn_human(scene.colony, {20, 13});
  Pawn& pirate = scene.spawn_human(scene.pirates, {23, 10});
  Pawn& far = scene.spawn_human(scene.pirates, {30, 10});
  Thing& grenade = scene.drop("Proj_GrenadeFrag", {16, 10}, 0.1f, &thrower);
  scene.tick_frames(20);
  REQUIRE(grenade.projectile_ce->landed);
  // On the two ticks before it landed it flew through (20, 10) (x 20.1 and
  // 20.3), more than 3 cells from its origin: Notify_BulletAt gave the cell
  // Ceil(56 * dangerFactor 2 * 0.5) = 56 ticks of danger each time. Landing
  // with a fuse, ProjectileCE_Explosive.Impact's Notify_DangerRadiusAt adds
  // 112 at the centre over its radius 1.5 and 1.5 for the neighbours: 222
  // ticks ahead of the landing tick, and (20, 13), 3 cells off, gets some,
  // (20, 14) none.
  const float centre = combat::ce::danger_at(scene.world, {20, 10});
  CHECK(centre > 0.73f);
  CHECK(centre < 0.75f);
  CHECK(combat::ce::danger_at(scene.world, {20, 13}) > 0.0f);
  CHECK_EQ(combat::ce::danger_at(scene.world, {20, 14}), 0.0f);
  // ProjectileCE_Explosive.Tick while the fuse burns: ApplySuppression at
  // full strength (1 - 59 / 60 in ints) of the pawns within SuppressionRadius
  // 3 + 1.5 + 1.5 cells: the pirate 3 cells east, not the far one, not the
  // thrower's side.
  const float before = combat::ce::suppressable_state(pirate).current_suppression;
  scene.tick_frames(3);
  CHECK(combat::ce::suppressable_state(pirate).current_suppression > before);
  CHECK_EQ(combat::ce::suppressable_state(far).current_suppression, 0.0f);
  CHECK_EQ(combat::ce::suppressable_state(friendly).current_suppression, 0.0f);
}

TEST_CASE("ce smoke: a fire under a roof feeds black smoke every 60 hash ticks, and none in the open") {
  CeExplosivesScene scene;
  scene.map->roof_grid().set_roof(Cell(20, 10), &scene.pack->get<RoofDef>("RoofConstructed"));
  // Fires of 1.75 that prometheum puddles start (bare soil does not burn).
  Rand rand(4, RngStreamKey{});
  for (const Cell cell : {Cell(20, 10), Cell(26, 10)}) {
    REQUIRE(combat::ce::try_make_filth(scene.world, scene.def("FilthPrometheum"), cell, 1, rand));
    combat::ce::incendiary_fuel_tick_interval(scene.world, *scene.made_of("FilthPrometheum").back());
  }
  REQUIRE(scene.spawned<Fire>(ThingKind::Fire).size() == 2u);
  Fire& roofed = *scene.spawned<Fire>(ThingKind::Fire).front();
  Fire& open = *scene.spawned<Fire>(ThingKind::Fire).back();
  REQUIRE(roofed.position == Cell(20, 10));
  REQUIRE(open.position == Cell(26, 10));
  // Harmony_Fire_Tick.Postfix on the fire's hash tick: Gas_BlackSmoke with
  // 1800, which RimWorld.Gas.SpawnSetup gives 15 to 30 seconds to live.
  scene.world.set_tick(next_hash_tick(scene.world, roofed, 60));
  combat::ce::fire_tick_postfix(scene.world, roofed);
  Thing* smoke = combat::ce::smoke_at(scene.world, {20, 10});
  REQUIRE(smoke != nullptr);
  const SmokeState& state = combat::ce::smoke_state(*smoke);
  CHECK_EQ(state.density, 1800.0f);
  CHECK(state.destroy_tick >= scene.world.tick() + 900);
  CHECK(state.destroy_tick <= scene.world.tick() + 1800);
  // The next hash tick adds to the same smoke; other ticks add nothing.
  scene.world.set_tick(scene.world.tick() + 1);
  combat::ce::fire_tick_postfix(scene.world, roofed);
  CHECK_EQ(state.density, 1800.0f);
  scene.world.set_tick(scene.world.tick() + 59);
  combat::ce::fire_tick_postfix(scene.world, roofed);
  CHECK_EQ(state.density, 3600.0f);
  scene.world.set_tick(next_hash_tick(scene.world, open, 60));
  combat::ce::fire_tick_postfix(scene.world, open);
  CHECK(combat::ce::smoke_at(scene.world, {26, 10}) == nullptr);
}

TEST_CASE("ce smoke: the tracker spreads a smoke by halves to its open neighbours and the smoke marks the danger") {
  CeExplosivesScene scene;
  Thing& smoke = combat::ce::spawn_smoke(scene.world, {24, 10});
  combat::ce::update_density_by(smoke, 1800.0f);
  // On its hash tick: under the open sky it loses 60 (1740), then each
  // cardinal neighbour in random order is planned half of what is left:
  // 870, 435, 217.5 and 108.75, which DoSpreadToAdjacentCells moves into
  // new smoke.
  scene.world.set_tick(next_hash_tick(scene.world, smoke, 60));
  combat::ce::black_smoke_tracker_tick(scene.world);
  CHECK_EQ(combat::ce::smoke_state(smoke).density, 108.75f);
  std::vector<float> spread;
  for (const Cell offset : {Cell(0, 1), Cell(1, 0), Cell(0, -1), Cell(-1, 0)}) {
    Thing* neighbour = combat::ce::smoke_at(scene.world, Cell(24, 10) + offset);
    REQUIRE(neighbour != nullptr);
    spread.push_back(combat::ce::smoke_state(*neighbour).density);
  }
  std::ranges::sort(spread);
  const std::vector<float> halves{108.75f, 217.5f, 435.0f, 870.0f};
  CHECK(spread == halves);
  // Smoke.TickInterval on its 120 hash tick, at the full 12800: 15 ticks of
  // dissipation (0.128 a tick) leave 12798.08, and Notify_SmokeAt sets the
  // cell to (int)(150 * 0.99985) = 149 ticks of danger, the cardinal
  // neighbours to 119 and the diagonals to 74.
  Thing& dense = combat::ce::spawn_smoke(scene.world, {10, 5});
  combat::ce::update_density_by(dense, combat::ce::kSmokeMaxDensity);
  scene.world.set_tick(next_hash_tick(scene.world, dense, 120));
  const int destroy_tick = combat::ce::smoke_state(dense).destroy_tick;
  combat::ce::smoke_tick_interval(scene.world, dense, 15);
  CHECK_NEAR(combat::ce::smoke_state(dense).density, 12798.08f, 1e-2f);
  CHECK_EQ(combat::ce::smoke_state(dense).destroy_tick, destroy_tick + 15);
  CHECK_NEAR(combat::ce::danger_at(scene.world, {10, 5}), 149.0f / 300.0f, 1e-6f);
  CHECK_NEAR(combat::ce::danger_at(scene.world, {11, 5}), 119.0f / 300.0f, 1e-6f);
  CHECK_NEAR(combat::ce::danger_at(scene.world, {11, 6}), 74.0f / 300.0f, 1e-6f);
}

TEST_CASE("ce smoke: a pawn standing in dense smoke breathes in SmokeInhalation") {
  CeExplosivesScene scene;
  Pawn& pawn = scene.spawn_human(scene.pirates, {24, 10});
  Thing& smoke = combat::ce::spawn_smoke(scene.world, {24, 10});
  combat::ce::update_density_by(smoke, combat::ce::kSmokeMaxDensity);
  // Smoke.ApplyHediffs at 12800: the target severity (12800 / 10000)^1.25 =
  // 1.3615 (SmokeSensitivity 1, Breathing 1), and the rate 0.045 * 1.3615^1.5
  // = 0.07149, which HealthUtility.AdjustSeverity adds as a new hediff.
  scene.world.set_tick(next_hash_tick(scene.world, pawn, 60));
  combat::ce::pawn_smoke_effects_tick_interval(scene.world, pawn, 1);
  const HediffRecord* inhalation =
      health::first_hediff_of_def(pawn, scene.pack->get<HediffDef>("SmokeInhalation"));
  REQUIRE(inhalation != nullptr);
  CHECK_NEAR(inhalation->severity, 0.07149f, 1e-4f);
}

namespace {

// A spawned stack of the round, of the size, at (20, 10).
Thing& ammo_stack(CeExplosivesScene& scene, std::string_view def, int count) {
  Thing& stack = scene.make(def);
  stack.stack_count = count;
  spawn(scene.world, stack, {20, 10});
  return stack;
}

DamageInfo damage(const Scene& scene, std::string_view def, float amount) {
  DamageInfo dinfo;
  dinfo.def = &scene.pack->get<DamageDef>(def);
  dinfo.amount = amount;
  return dinfo;
}

}  // namespace

TEST_CASE("ce cook-off: rifle rounds a blast hits cook off one by one without launching anything") {
  CeExplosivesScene scene;
  Thing& rounds = ammo_stack(scene, "Ammo_556x45mmNATO_FMJ", 200);
  REQUIRE(combat::ce::can_cook_off_or_detonate(rounds));
  CHECK(!combat::ce::is_cooking_off(rounds));
  // AmmoThing.PreApplyDamage: Bomb is external violence and 20 leaves the
  // stack standing (75 hit points), so RoundToInt(5000 * 20 / 75 * a draw)
  // rounds are to cook off.
  combat::take_damage(scene.world, rounds, damage(scene, "Bomb", 20.0f));
  const int to_cook_off = rounds.ammo_thing->num_to_cook_off;
  CHECK(to_cook_off > 0);
  CHECK(to_cook_off <= 2667);
  CHECK(combat::ce::is_cooking_off(rounds));
  // TickInterval: each tick a round goes on the chance of the rounds left over
  // 5000; Settings.realisticCookOff launches no projectile.
  scene.tick_frames(200);
  CHECK(rounds.stack_count < 200);
  CHECK(rounds.stack_count > 0);
  CHECK_EQ(rounds.ammo_thing->num_to_cook_off, to_cook_off - (200 - rounds.stack_count));
  CHECK(std::ranges::none_of(scene.world.things(), [](const auto& thing) { return thing->projectile_ce.has_value(); }));
}

TEST_CASE("ce cook-off: a grenade stack killed outright detonates on 0.75 once damaged, never at full hit points") {
  // Ammo_70mmMechanoidGrenade_HE: detonateProjectile Bomb 132, radius 2.5;
  // 100 hit points. A kill runs TryDetonate(stackCount), whose chance is
  // Clamp01(0.75 - (HitPoints / MaxHitPoints)^2) with CE's int division.
  {
    CeExplosivesScene scene;
    Thing& grenades = ammo_stack(scene, "Ammo_70mmMechanoidGrenade_HE", 10);
    combat::take_damage(scene.world, grenades, damage(scene, "Bomb", 150.0f));
    CHECK(scene.ce_explosions().empty());
  }
  int detonated = 0;
  for (std::uint64_t seed = 1; seed <= 12; ++seed) {
    CeExplosivesScene scene({40, 20}, seed);
    Thing& grenades = ammo_stack(scene, "Ammo_70mmMechanoidGrenade_HE", 10);
    grenades.hit_points = 50;
    combat::take_damage(scene.world, grenades, damage(scene, "Bomb", 60.0f));
    const std::vector<Explosion*> blasts = scene.ce_explosions();
    if (blasts.empty()) continue;
    ++detonated;
    // The detonateProjectile's blast by the stack, scaled by 10^0.333.
    const Explosion& blast = *blasts.front();
    CHECK(blast.explosion.instigator == &grenades);
    CHECK_NEAR(blast.explosion.radius, 2.5f * mathf::pow(10.0f, 0.333f), 1e-3f);
  }
  CHECK(detonated > 0);
  CHECK(detonated < 12);
}
