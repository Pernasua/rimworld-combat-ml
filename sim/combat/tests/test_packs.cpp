// The utility packs in combat: CompApparelVerbOwner's charges, the casts of
// Verb_SmokePop, Verb_DeployBroadshield, Verb_FirefoamPop and the turret
// pack's Verb_LaunchProjectileStaticOneUse, the vanilla AI's reactions
// (SmokepopBelt and BroadshieldPack from Bullet.NotifyImpact, CompFirefoamPack),
// Pawn.TryGetAttackVerb's FirstApparelVerb, JumpUtility's target rules and the
// explicit-use legality query. The jump's flight runs through the game
// (game/tests/test_packs.cpp), whose listener gives the jump its jobs.

#include <optional>
#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/attack_target_finder.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/mech_power_cell.hpp"

using namespace rwsim;
using combat::PackRefusal;
using combat_test::Scene;

namespace {

int density(const Scene& scene, Cell c) { return scene.map->gas_grid().density_at(c, GasType::BlindSmoke); }

VerbRef only_pack_verb(Scene& scene, const Pawn& pawn) {
  const std::vector<VerbRef> verbs = combat::pack_verbs(scene.world, pawn);
  REQUIRE(verbs.size() == 1u);
  return verbs.front();
}

// Ticks the world until no explosion is left (the ones a pop spawned have
// affected all their cells).
void tick_until_explosions_done(Scene& scene) {
  for (int i = 0; i < 60; ++i) {
    scene.tick_world();
    if (scene.spawned<Explosion>(ThingKind::Explosion).empty()) return;
  }
  REQUIRE(scene.spawned<Explosion>(ThingKind::Explosion).empty());
}

Building& spawn_turret(Scene& scene, Cell cell, const Faction* faction) {
  Thing& thing = scene.make("Turret_MiniTurret", "Steel");
  thing.faction = faction->id;
  spawn(scene.world, thing, cell);
  return *as_building(thing);
}

// A bullet of the def, unspawned, launched by the thing (Bullet.NotifyImpact
// reads only its launcher and def).
Projectile& bullet_from(Scene& scene, const char* def, Thing& launcher) {
  Projectile& bullet = *as_projectile(scene.make(def));
  bullet.projectile.launcher = &launcher;
  return bullet;
}

}  // namespace

TEST_CASE("a smokepop pack pops 255 blind smoke over its 4.9 PackRadius at once, spending a charge") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 10});
  Thing& pack = scene.wear(pirate, "Apparel_SmokepopBelt");
  const VerbRef verb = only_pack_verb(scene, pirate);
  // Verb_SmokePop is not targetable and nonInterruptingSelfCast: the gizmo
  // casts it at its caster at once (Targeter.BeginTargeting).
  CHECK(combat::pack_use_refusal(scene.world, pirate, verb, LocalTarget(&pirate)) == PackRefusal::None);
  CHECK(combat::pack_use_refusal(scene.world, pirate, verb, LocalTarget(Cell{22, 10})) == PackRefusal::InvalidTarget);
  REQUIRE(combat::start_attack(scene.world, pirate, verb, LocalTarget(&pirate)));
  // CompApparelReloadable: 3 charges, one spent; no cooldown stance follows a
  // non-interrupting self cast.
  CHECK_EQ(combat::remaining_charges(pack), 2);
  CHECK(pirate.combat.stance.kind == StanceKind::Mobile);
  tick_until_explosions_done(scene);
  // PackRadius 4.9 (normal quality, StatPart_Quality factor 1): GenExplosion's
  // cells within 4.9 of (20, 10) each get GasUtility.AddGas(255).
  CHECK_EQ(density(scene, {20, 10}), 255);
  CHECK_EQ(density(scene, {24, 10}), 255);
  CHECK_EQ(density(scene, {23, 13}), 255);
  CHECK_EQ(density(scene, {25, 10}), 0);
  CHECK_EQ(density(scene, {24, 13}), 0);
  CHECK(pirate.health.hediffs.empty());
}

TEST_CASE("after a smokepop the colony's turret finds no target behind the smoke, and without it shoots") {
  for (const bool pop : {false, true}) {
    Scene scene({40, 20});
    scene.world.set_tick(100);
    Building& turret = spawn_turret(scene, {5, 10}, scene.colony);
    Pawn& pirate = scene.spawn_human(scene.pirates, {20, 10});
    scene.wear(pirate, "Apparel_SmokepopBelt");
    if (pop) {
      REQUIRE(combat::start_attack(scene.world, pirate, only_pack_verb(scene, pirate), LocalTarget(&pirate)));
      tick_until_explosions_done(scene);
    }
    // Building_TurretGun.TryFindNewTarget with LOSBlockableByGas: every line
    // to the pirate ends in its smoked cell.
    bool targeted = false;
    for (int i = 0; i < 60 && !targeted; ++i) {
      scene.tick_world();
      targeted = turret.turret->target.is_valid();
    }
    CHECK_EQ(targeted, !pop);
  }
}

TEST_CASE("a smokepop pack keeps its three charges' worth of pops, stays worn and then refuses") {
  Scene scene({40, 20});
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 10});
  Thing& pack = scene.wear(pirate, "Apparel_SmokepopBelt");
  const VerbRef verb = only_pack_verb(scene, pirate);
  for (int i = 0; i < 3; ++i) REQUIRE(combat::start_attack(scene.world, pirate, verb, LocalTarget(&pirate)));
  CHECK_EQ(combat::remaining_charges(pack), 0);
  // destroyOnEmpty is false: the pack stays worn, its gizmo disabled
  // (CompApparelReloadable.CanBeUsed) and its verb unavailable.
  CHECK(!pack.destroyed);
  CHECK_EQ(pirate.apparel.size(), 1u);
  CHECK(combat::pack_use_refusal(scene.world, pirate, verb, LocalTarget(&pirate)) == PackRefusal::NoCharges);
  CHECK(!combat::verb_available(scene.world, pirate, verb));
  // A fourth cast still goes through TryStartCastOn, but Verb.Available fails
  // in TryCastNextBurstShot: no smoke, no charge below 0.
  const std::size_t explosions = scene.spawned<Explosion>(ThingKind::Explosion).size();
  REQUIRE(combat::start_attack(scene.world, pirate, verb, LocalTarget(&pirate)));
  CHECK_EQ(scene.spawned<Explosion>(ThingKind::Explosion).size(), explosions);
  CHECK_EQ(combat::remaining_charges(pack), 0);
}

TEST_CASE("a low-shield pack deploys a factionless projector on its wearer's cell, is used up, and stops a burst") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Pawn& colonist = scene.spawn_human(scene.colony, {25, 10});
  Thing& pack = scene.wear(colonist, "Apparel_PackBroadshield");
  const VerbRef verb = only_pack_verb(scene, colonist);
  const std::optional<combat::PackInfo> info = combat::pack_info(scene.world, colonist, verb);
  REQUIRE(info.has_value());
  CHECK(info->effect == combat::PackEffect::ShieldBubble);
  CHECK(info->target_mode == combat::PackTargetMode::Self);
  CHECK_EQ(info->charges_left, 1);
  CHECK_EQ(info->effect_radius, 4.9f);
  REQUIRE(combat::start_attack(scene.world, colonist, verb, LocalTarget(&colonist)));
  // Verb_DeployBroadshield.Deploy: the first in-bounds radial cell is the
  // wearer's own; destroyOnEmpty destroys the pack with its one charge.
  const std::vector<Thing*>& things = scene.map->thing_grid().things_at({25, 10});
  Thing* projector = nullptr;
  for (Thing* thing : things) {
    if (thing->def == &scene.def("BroadshieldProjector")) projector = thing;
  }
  REQUIRE(projector != nullptr);
  CHECK_EQ(projector->faction, kNoFaction);
  CHECK(pack.destroyed);
  CHECK(colonist.apparel.empty());
  CHECK(combat::pack_verbs(scene.world, colonist).empty());

  // A pirate 15 cells west fires an assault rifle burst (3 shots) at the
  // colonist: each bullet crosses the factionless projector's 4.9 outline from
  // outside and is stopped (CompProjectileInterceptor.CheckIntercept).
  Pawn& pirate = scene.spawn_human(scene.pirates, {10, 10}, 20);
  const Thing& rifle = scene.equip(pirate, "Gun_AssaultRifle");
  const VerbRef rifle_verb{rifle.id, VerbSource::Equipment, 0, -1};
  REQUIRE(combat::start_attack(scene.world, pirate, rifle_verb, LocalTarget(&colonist)));
  for (int i = 0; i < 200; ++i) scene.tick_world();
  CHECK_EQ(scene.listener.spawned_projectiles.size(), 3u);
  CHECK(colonist.health.hediffs.empty());
  CHECK(projector->interceptor->last_intercept_ticks > 100);
}

TEST_CASE("a raider's smokepop pack pops when a hostile turret's bullet lands near it; a colonist's does not") {
  Scene scene({40, 20});
  Building& colony_turret = spawn_turret(scene, {2, 2}, scene.colony);
  Building& pirate_turret = spawn_turret(scene, {37, 2}, scene.pirates);
  Pawn& pirate = scene.spawn_human(scene.pirates, {10, 10});
  Thing& pirate_pack = scene.wear(pirate, "Apparel_SmokepopBelt");
  Pawn& colonist = scene.spawn_human(scene.colony, {30, 10});
  Thing& colonist_pack = scene.wear(colonist, "Apparel_SmokepopBelt");
  Pawn& shooter = scene.spawn_human(scene.colony, {2, 18});

  // SmokepopBelt.Notify_BulletImpactNearby: a non-explosive bullet from a
  // hostile Building_Turret landing in the 9 cells around the wearer.
  combat::bullet_notify_impact(scene.world, bullet_from(scene, "Bullet_MiniTurret", shooter), nullptr, {11, 11});
  CHECK_EQ(combat::remaining_charges(pirate_pack), 3);  // a pawn launched it
  combat::bullet_notify_impact(scene.world, bullet_from(scene, "Bullet_MiniTurret", colony_turret), nullptr, {12, 12});
  CHECK_EQ(combat::remaining_charges(pirate_pack), 3);  // two cells away: not among the 9
  combat::bullet_notify_impact(scene.world, bullet_from(scene, "Bullet_MiniTurret", colony_turret), nullptr, {11, 11});
  CHECK_EQ(combat::remaining_charges(pirate_pack), 2);
  CHECK_EQ(scene.spawned<Explosion>(ThingKind::Explosion).size(), 1u);
  // The hit pawn itself hears it first; a colonist never pops on its own.
  combat::bullet_notify_impact(scene.world, bullet_from(scene, "Bullet_MiniTurret", pirate_turret), &colonist,
                               colonist.position);
  CHECK_EQ(combat::remaining_charges(colonist_pack), 3);
  // Blind smoke already on the wearer's cell stops a second pop.
  tick_until_explosions_done(scene);
  REQUIRE(density(scene, pirate.position) > 0);
  combat::bullet_notify_impact(scene.world, bullet_from(scene, "Bullet_MiniTurret", colony_turret), &pirate,
                               pirate.position);
  CHECK_EQ(combat::remaining_charges(pirate_pack), 2);
}

TEST_CASE("a raider's low-shield pack deploys when a hostile bullet lands nearby, unless an active projector is near") {
  Scene scene({40, 20});
  Pawn& first = scene.spawn_human(scene.pirates, {10, 10});
  Thing& first_pack = scene.wear(first, "Apparel_PackBroadshield");
  Pawn& second = scene.spawn_human(scene.pirates, {13, 10});
  Thing& second_pack = scene.wear(second, "Apparel_PackBroadshield");
  Pawn& colonist = scene.spawn_human(scene.colony, {30, 10});
  Thing& colonist_pack = scene.wear(colonist, "Apparel_PackBroadshield");
  Pawn& shooter = scene.spawn_human(scene.colony, {2, 18});
  Pawn& pirate_shooter = scene.spawn_human(scene.pirates, {37, 18});

  // BroadshieldPack.Notify_BulletImpactNearby: a hostile non-explosive ground
  // bullet near a non-colonist wearer.
  combat::bullet_notify_impact(scene.world, bullet_from(scene, "Bullet_AssaultRifle", shooter), nullptr, {9, 10});
  CHECK(first_pack.destroyed);
  // The second wearer stands 3 cells from the first's active projector (radius 4.9).
  combat::bullet_notify_impact(scene.world, bullet_from(scene, "Bullet_AssaultRifle", shooter), nullptr, {13, 11});
  CHECK(!second_pack.destroyed);
  // A friendly bullet (a pirate's) does nothing, and a colonist never deploys on its own.
  combat::bullet_notify_impact(scene.world, bullet_from(scene, "Bullet_AssaultRifle", pirate_shooter), nullptr,
                               {13, 11});
  combat::bullet_notify_impact(scene.world, bullet_from(scene, "Bullet_AssaultRifle", pirate_shooter), nullptr,
                               {30, 11});
  CHECK(!second_pack.destroyed);
  CHECK(!colonist_pack.destroyed);
}

TEST_CASE("a burning raider's firefoam pack pops on its 60-tick check and puts its fire and the fires around out") {
  Scene scene({40, 20});
  scene.world.set_tick(1000);
  Pawn& pirate = scene.spawn_human(scene.pirates, {15, 10});
  Thing& pack = scene.wear(pirate, "Apparel_FirefoampopPack");
  combat::try_attach_fire(scene.world, pirate, 0.5f, nullptr);
  REQUIRE(combat::attached_fire(pirate) != nullptr);
  // Straw matting burns where soil does not.
  scene.set_terrain(CellRect::single_cell({17, 10}), "StrawMatting");
  scene.set_terrain(CellRect::single_cell({12, 12}), "StrawMatting");
  REQUIRE(combat::try_start_fire_in(scene.world, {17, 10}, 0.5f, nullptr));
  REQUIRE(combat::try_start_fire_in(scene.world, {12, 12}, 0.5f, nullptr));
  // CompAIUsablePack.CompTick on the wearer's 60-tick hash interval: a burning
  // wearer's ChanceToUse is 1, so the Rand.Value draw always passes. Pop
  // lights the CompExplosive wick (wickTicks 0); the next CompTick detonates
  // the Extinguish explosion of radius 4.9 at the wearer, which puts every
  // fire in its cells out and covers the wearer in firefoam.
  int popped_at = -1;
  for (int i = 0; i < 80 && popped_at < 0; ++i) {
    scene.tick_world();
    if (combat::remaining_charges(pack) == 0) popped_at = scene.world.tick();
  }
  REQUIRE(popped_at >= 0);
  CHECK(gen::is_hash_interval_tick(popped_at, pirate.id, 60));
  tick_until_explosions_done(scene);
  CHECK(combat::attached_fire(pirate) == nullptr);
  CHECK(scene.spawned<Fire>(ThingKind::Fire).empty());
  const HediffDef& foam = scene.pack->get<HediffDef>("CoveredInFirefoam");
  CHECK(std::ranges::any_of(pirate.health.hediffs, [&](const HediffRecord& h) { return h.def == &foam; }));
  // destroyThingOnExplosionSize 9999: the empty pack stays worn.
  CHECK(!pack.destroyed);
  CHECK_EQ(pirate.apparel.size(), 1u);
}

TEST_CASE("a colonist's firefoam pack never pops on its own; its explicit pop does") {
  Scene scene({40, 20});
  Pawn& colonist = scene.spawn_human(scene.colony, {15, 10});
  Thing& pack = scene.wear(colonist, "Apparel_FirefoampopPack");
  combat::try_attach_fire(scene.world, colonist, 0.5f, nullptr);
  for (int i = 0; i < 70; ++i) scene.tick_world();
  CHECK_EQ(combat::remaining_charges(pack), 1);
  const VerbRef verb = only_pack_verb(scene, colonist);
  const std::optional<combat::PackInfo> info = combat::pack_info(scene.world, colonist, verb);
  REQUIRE(info.has_value());
  CHECK(info->effect == combat::PackEffect::Firefoam);
  CHECK_EQ(info->effect_radius, 4.9f);
  REQUIRE(combat::start_attack(scene.world, colonist, verb, LocalTarget(&colonist)));
  CHECK_EQ(combat::remaining_charges(pack), 0);
  tick_until_explosions_done(scene);
  CHECK(combat::attached_fire(colonist) == nullptr);
}

TEST_CASE("a turret pack deploys the launcher's tactical turret, which shoots an enemy until its battery runs out") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Pawn& colonist = scene.spawn_human(scene.colony, {5, 10});
  Thing& pack = scene.wear(colonist, "Apparel_PackTurret");
  Pawn& pirate = scene.spawn_human(scene.pirates, {28, 10});
  const VerbRef verb = only_pack_verb(scene, colonist);
  const std::optional<combat::PackInfo> info = combat::pack_info(scene.world, colonist, verb);
  REQUIRE(info.has_value());
  CHECK(info->effect == combat::PackEffect::SpawnTurret);
  CHECK(info->target_mode == combat::PackTargetMode::Cell);
  // Verb_LaunchProjectileStaticOneUse: range 22.9, warmup 1 s; the capsule's
  // explosionRadius 19.9 is the turret gun's range.
  CHECK_EQ(info->range, 22.9f);
  CHECK_EQ(info->warmup_ticks, 60);
  CHECK_EQ(info->effect_radius, 19.9f);
  CHECK(info->needs_line_of_sight);
  const Cell deploy{12, 10};
  CHECK(combat::pack_use_refusal(scene.world, colonist, verb, LocalTarget(deploy)) == PackRefusal::None);
  REQUIRE(combat::start_attack(scene.world, colonist, verb, LocalTarget(deploy)));
  CHECK(colonist.combat.stance.kind == StanceKind::Warmup);
  CHECK_EQ(colonist.combat.stance.ticks_left, 60);

  Building* turret = nullptr;
  for (int i = 0; i < 200 && turret == nullptr; ++i) {
    scene.tick_world();
    const std::vector<Building*> buildings = scene.spawned<Building>(ThingKind::Building);
    for (Building* b : buildings) {
      if (b->def == &scene.def("Turret_TacticalTurret")) turret = b;
    }
  }
  REQUIRE(turret != nullptr);
  // Projectile_SpawnsThing: the turret on the capsule's cell with the
  // launcher's faction; the one-use pack is gone with its shot.
  CHECK_EQ(turret->position, deploy);
  CHECK_EQ(turret->faction, scene.colony->id);
  CHECK(pack.destroyed);
  CHECK(scene.map->attack_targets_cache().targets_hostile_to_faction(scene.pirates->id).contains(turret));
  REQUIRE(turret->mech_power_cell.has_value());
  CHECK_EQ(turret->mech_power_cell->power_ticks_left, 12500);
  // The pirate 16 cells away is within its gun's 19.9: it shoots it.
  for (int i = 0; i < 600 && pirate.health.hediffs.empty(); ++i) scene.tick_world();
  CHECK(!pirate.health.hediffs.empty());
  // CompMechPowerCell: once depleted the turret is no longer Active and no
  // longer a threat.
  turret->mech_power_cell->power_ticks_left = 1;
  scene.tick_world();
  CHECK(mech_power_cell_depleted(*turret));
  CHECK(!combat::turret_active(scene.world, *turret));
  CHECK(threat_disabled(scene.world, *turret, nullptr));
  CHECK(!turret->turret->target.is_valid());
}

TEST_CASE("JumpUtility: valid jump targets and the range from the pawn's own cell") {
  Scene scene({40, 20});
  Pawn& pawn = scene.spawn_human(scene.colony, {5, 10});
  scene.spawn_building("Wall", {10, 16}, "Steel");
  Building& door = scene.spawn_building("Door", {12, 16}, "Steel");
  scene.set_terrain(CellRect::single_cell({14, 16}), "WaterDeep");
  // ValidJumpTarget: in bounds, not impassable (a wall, deep water), walkable
  // by the pawn, no closed door.
  CHECK(combat::valid_jump_target(scene.world, &pawn, {12, 10}));
  CHECK(!combat::valid_jump_target(scene.world, &pawn, {10, 16}));
  CHECK(!combat::valid_jump_target(scene.world, &pawn, {14, 16}));
  CHECK(!combat::valid_jump_target(scene.world, &pawn, {12, 16}));
  door.door->open = true;
  CHECK(combat::valid_jump_target(scene.world, &pawn, {12, 16}));
  CHECK(!combat::valid_jump_target(scene.world, &pawn, {40, 10}));
  CHECK(!combat::valid_jump_target(scene.world, &pawn, Cell::invalid()));
  // CanHitTargetFrom measures the range from Pawn.Position (5, 10), whatever
  // the root, and asks sight from the root: 23 cells is in a 23.9 range, 24
  // is not, a root 10 cells closer does not help, and a wall beside a root
  // blocks it though the pawn's own cell sees the target.
  CHECK(combat::jump_can_hit_target_from(scene.world, pawn, {5, 10}, LocalTarget(Cell{28, 10}), 23.9f));
  CHECK(!combat::jump_can_hit_target_from(scene.world, pawn, {5, 10}, LocalTarget(Cell{29, 10}), 23.9f));
  CHECK(!combat::jump_can_hit_target_from(scene.world, pawn, {20, 10}, LocalTarget(Cell{29, 10}), 23.9f));
  CHECK(combat::jump_can_hit_target_from(scene.world, pawn, {5, 10}, LocalTarget(Cell{11, 16}), 23.9f));
  CHECK(!combat::jump_can_hit_target_from(scene.world, pawn, {8, 16}, LocalTarget(Cell{11, 16}), 23.9f));
  // PawnFlyer.SpawnSetup: SecondsToTicks(max(max(distance, 1) / 12, 0.5)).
  const ThingDef& flyer = scene.def("PawnFlyer");
  CHECK_EQ(combat::flight_ticks(flyer, 8.0f), 40);    // 0.667 s
  CHECK_EQ(combat::flight_ticks(flyer, 3.0f), 30);    // 0.25 s, at least 0.5
  CHECK_EQ(combat::flight_ticks(flyer, 23.0f), 115);  // 1.917 s
}

TEST_CASE("the jump pack's legality query refuses out of range, out of sight, a wall, a closed door and things") {
  Scene scene({40, 20});
  Pawn& colonist = scene.spawn_human(scene.colony, {5, 10});
  Thing& pack = scene.wear(colonist, "Apparel_PackJump");
  scene.spawn_building("Wall", {10, 5}, "Steel");
  scene.spawn_building("Wall", {12, 10}, "Steel");
  scene.spawn_building("Door", {8, 12}, "Steel");
  Pawn& pirate = scene.spawn_human(scene.pirates, {15, 15});
  const VerbRef verb = only_pack_verb(scene, colonist);
  const std::optional<combat::PackInfo> info = combat::pack_info(scene.world, colonist, verb);
  REQUIRE(info.has_value());
  CHECK(info->effect == combat::PackEffect::Jump);
  CHECK(info->target_mode == combat::PackTargetMode::Cell);
  // Verb_Jump.EffectiveRange: the pack's JumpRange stat, 23.9 at normal quality.
  CHECK_EQ(info->range, 23.9f);
  CHECK_EQ(info->warmup_ticks, 30);
  CHECK_EQ(info->charges_left, 5);
  CHECK_EQ(info->max_charges, 5);
  const auto refusal = [&](LocalTarget target) {
    return combat::pack_use_refusal(scene.world, colonist, verb, target);
  };
  CHECK(refusal(LocalTarget(Cell{20, 10})) == PackRefusal::NoLineOfSight);  // the wall at (12, 10)
  CHECK(refusal(LocalTarget(Cell{11, 10})) == PackRefusal::None);
  CHECK(refusal(LocalTarget(Cell{29, 11})) == PackRefusal::OutOfRange);
  CHECK(refusal(LocalTarget(Cell{12, 10})) == PackRefusal::InvalidJumpTarget);  // the wall cell, in sight
  CHECK(refusal(LocalTarget(Cell{8, 12})) == PackRefusal::InvalidJumpTarget);   // the closed door
  CHECK(refusal(LocalTarget(&pirate)) == PackRefusal::InvalidTarget);
  CHECK(refusal(LocalTarget(Cell{45, 10})) == PackRefusal::InvalidTarget);
  CHECK(refusal(LocalTarget::invalid()) == PackRefusal::InvalidTarget);
  pack.apparel_charges->remaining_charges = 0;
  CHECK(refusal(LocalTarget(Cell{11, 10})) == PackRefusal::NoCharges);
  pack.apparel_charges->remaining_charges = 5;
  despawn(scene.world, colonist);
  CHECK(refusal(LocalTarget(Cell{11, 10})) == PackRefusal::CasterUnable);
}

TEST_CASE("a non-colonist whose primary is unavailable attacks with its first apparel verb; a colonist does not") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Pawn& pirate = scene.spawn_human(scene.pirates, {10, 10});
  const Thing& rifle = scene.equip(pirate, "Gun_AssaultRifle");
  scene.wear(pirate, "Apparel_SmokepopBelt");
  Pawn& colonist = scene.spawn_human(scene.colony, {11, 10});
  // A melee threat beside a non-player pawn makes Verb_LaunchProjectile.Available false.
  pirate.ai.mind.melee_threat = &colonist;
  pirate.ai.mind.last_melee_threat_harm_tick = 100;
  const VerbRef rifle_verb{rifle.id, VerbSource::Equipment, 0, -1};
  CHECK(!combat::verb_available(scene.world, pirate, rifle_verb));
  // Pawn.TryGetAttackVerb(allowManualCastWeapons: !IsColonist): the first
  // apparel verb when it is available.
  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, pirate, &colonist, true);
  REQUIRE(verb.has_value());
  CHECK(verb->source == VerbSource::Apparel);
  // Without manual cast weapons (a colonist's attack) melee comes next.
  const std::optional<VerbRef> melee = combat::try_get_attack_verb(scene.world, pirate, &colonist, false);
  REQUIRE(melee.has_value());
  CHECK(combat::verb_is_melee(pirate, *melee));
}

TEST_CASE("a colony turret's bullet landing at a raider pops its smokepop pack, then the turret loses it") {
  Scene scene({40, 20});
  scene.world.set_tick(100);
  Building& turret = spawn_turret(scene, {5, 10}, scene.colony);
  Pawn& pirate = scene.spawn_human(scene.pirates, {20, 10});
  Thing& pack = scene.wear(pirate, "Apparel_SmokepopBelt");
  // Bullet.Impact's NotifyImpact reaches the pirate (hit, or within the 9
  // cells of the bullet's cell): SmokepopBelt pops on the first bullet.
  int popped = -1;
  for (int i = 0; i < 600 && popped < 0; ++i) {
    scene.tick_world();
    if (combat::remaining_charges(pack) == 2) popped = scene.world.tick();
  }
  REQUIRE(popped >= 0);
  tick_until_explosions_done(scene);
  CHECK_EQ(density(scene, pirate.position), 255);
  // The burst under way ends; the next search (LOSBlockableByGas) finds the
  // pirate behind its smoke no more, and the smoke on its cell keeps the pack
  // from popping again.
  for (int i = 0; i < 300; ++i) scene.tick_world();
  CHECK(!turret.turret->target.is_valid());
  CHECK_EQ(combat::remaining_charges(pack), 2);
}
