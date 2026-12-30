#include <cmath>

#include "../../game/tests/game_fixture.hpp"
#include "ce_env_fixture.hpp"
#include "env_fixture.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/devourer.hpp"
#include "rwsim/combat/mech_support.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/core/io.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/env/outcome.hpp"
#include "rwsim/env/usable.hpp"
#include "rwsim/health/health.hpp"

namespace rwsim::env_test {
namespace {

Pawn& spawn_kind(Scene& scene, std::string_view name, Cell cell) {
  const auto& kind = scene.pack->get<PawnKindDef>(name);
  Pawn& pawn = *as_pawn(make_thing(scene.world, kind.race));
  pawn.kind_def = &kind;
  pawn.faction = scene.pirates->id;
  pawn.age_biological_ticks = 2LL * ticks::kPerYear;
  for (const AbilityDef* ability : kind.abilities) combat::gain_ability(pawn, *ability);
  spawn(scene.world, pawn, cell);
  return pawn;
}

float enemy_field(Scene& scene, Pawn& observer, Pawn& enemy, std::string_view field) {
  const auto& schema = scene.world.ruleset() == Ruleset::CombatExtended ? env::ObservationSchema::v4_ce_dlc()
                                                                       : env::ObservationSchema::v4_dlc();
  const auto& enemies = schema.family("enemy");
  Buffers out(schema);
  const auto fight = skirmish({&observer}, {&enemy});
  scene.builder.build(scene.world, fight, observer, out.view(), nullptr, &schema);
  return out.features.at(static_cast<std::size_t>(enemies.feature_offset + enemies.field(field).offset));
}

}  // namespace

TEST_CASE("native attacks: beams and flame are ranged both in combat and in equipment comparisons") {
  // VerbProperties.Ranged includes ShootBeam and SpewFire even though neither
  // launches a projectile. Beam and Flame have a default damage of 10.
  for (const bool ce : {false, true}) {
    Scene scene({32, 20}, 7, ce ? ce_pack() : world_test::vanilla_pack());
    Pawn& observer = scene.spawn_human(scene.colony, {5, 10});
    const auto check = [&](Pawn& enemy, std::string_view gun, float range, float penetration, float dps) {
      const auto& weapon = scene.equip(enemy, gun);
      const auto& layout = ce ? env::ObservationSchema::v4_ce_dlc() : env::ObservationSchema::v4_dlc();
      Buffers observation(layout);
      scene.builder.build(scene.world, skirmish({&observer}, {&enemy}), observer, observation.view(), nullptr, &layout);
      const auto& enemies = layout.family("enemy");
      const auto field = [&](std::string_view name) {
        return observation.features.at(static_cast<std::size_t>(enemies.feature_offset + enemies.field(name).offset));
      };
      CHECK_EQ(field("weapon_ranged"), 1.0f);
      CHECK_NEAR(field("weapon_range"), range / 40.0f, 1e-6f);
      CHECK_NEAR(field("weapon_damage"), std::log1p(1.0f), 1e-6f);
      CHECK_NEAR(field("weapon_armor_penetration"), penetration, 1e-6f);
      CHECK_NEAR(field("weapon_ranged_dps"), std::log1p(0.1f * dps), 1e-5f);
      const auto description = env::describe_weapon(scene.world, weapon);
      CHECK_NEAR(description.range, range, 1e-5f);
      CHECK_NEAR(description.dps, dps, 1e-5f);
      CHECK_NEAR(description.armor_penetration, penetration, 1e-6f);
      despawn(scene.world, enemy);
    };
    // Five shots, 60 warmup + 102 cooldown + 4 * 22 ticks. CE changes the cycle to 101 ticks.
    check(spawn_kind(scene, "Mech_Tesseron", {8, 10}), "Gun_BeamGraser", ce ? 40.0f : 24.9f, 0.5f,
          3000.0f / (ce ? 101.0f : 250.0f));
    if (!ce) {
      // The Scorcher fires ten shots with 240 cooldown + 9 * 4 ticks. CE gives it a projectile instead.
      check(spawn_kind(scene, "Mech_Scorcher", {8, 10}), "Gun_MiniFlameblaster", 4.9f, 0.0f, 6000.0f / 276.0f);
    }
  }
}

TEST_CASE("native attacks: a Tesseron can fire its beam in the CE snapshot slot") {
  Scene scene({32, 20}, 7, ce_pack());
  Pawn& target = scene.spawn_human(scene.colony, {6, 10});
  Pawn& mech = spawn_kind(scene, "Mech_Tesseron", {13, 10});
  auto& gun = scene.equip(mech, "Gun_BeamGraser");
  const auto& layout = env::ObservationSchema::v4_ce_dlc();
  Buffers output(layout);
  const auto fight = skirmish({&mech}, {&target});
  scene.builder.build(scene.world, fight, mech, output.view(), nullptr, &layout);
  // The first target is in range. There is no CE aim selector on a Verse beam.
  const auto& mask = scene.builder.mask();
  CHECK_EQ(mask.attack[env::kCeVerbSlotAimedShot], 0);
  CHECK_EQ(mask.attack[env::kCeVerbSlotSuppressFire], 0);
  REQUIRE(mask.attack[env::kCeVerbSlotSnapshot] == 1);
  const auto action = scene.builder.resolve({env::ActionKind::Attack, env::kCeVerbSlotSnapshot});
  CHECK_EQ(action.verb.owner, gun.id);
  CHECK(!action.aim_mode);
  REQUIRE(action.target.thing == &target);
  CHECK(combat::start_attack(scene.world, mech, action.verb, action.target));
}

TEST_CASE("native attacks: CE spine damage per second includes the ability cooldown") {
  Scene scene({32, 20}, 7, ce_pack());
  Pawn& target = scene.spawn_human(scene.colony, {6, 10});
  Pawn& foe = spawn_kind(scene, "Gorehulk", {13, 10});
  // The attack cannot repeat faster than its own 130-tick cooldown, even
  // with zero warmup. The row uses log1p(dps / 10).
  const auto read = [&](std::string_view field) { return enemy_field(scene, target, foe, field); };
  const float dps = 10.0f * std::expm1(read("weapon_ranged_dps"));
  const float damage = 10.0f * std::expm1(read("weapon_damage"));
  const float shots = 10.0f * read("weapon_burst_shots");
  CHECK_NEAR(read("weapon_cooldown"), std::log1p(130.0f / 60.0f), 1e-5f);
  CHECK(dps > 0.0f);
  CHECK(dps <= damage * shots * 60.0f / 130.0f);
}

TEST_CASE("native attacks: firefoam extinguishing strength is not hit damage") {
  Scene scene;
  Thing& foam = make_thing(scene.world, &scene.def("Gun_TurretFoam"));
  const auto description = env::describe_weapon(scene.world, foam);
  CHECK(description.ranged);
  CHECK_NEAR(description.range, 19.9f, 1e-5f);
  CHECK_EQ(description.dps, 0.0f);
  CHECK_EQ(description.armor_penetration, 0.0f);
}

TEST_CASE("native attacks: the threat row distinguishes a full carrier from a ready resurrection") {
  Scene scene;
  Pawn& observer = scene.spawn_human(scene.colony, {6, 10});
  Pawn& queen = spawn_kind(scene, "Mech_Warqueen", {12, 10});
  CHECK_NEAR(enemy_field(scene, observer, queen, "carrier_reserve"), 1.0f, 1e-6f);
  CHECK_NEAR(enemy_field(scene, observer, queen, "carrier_ready"), 1.0f, 1e-6f);
  CHECK_EQ(enemy_field(scene, observer, queen, "resurrect_charges"), 0.0f);
  despawn(scene.world, queen);
  Pawn& boss = spawn_kind(scene, "Mech_Apocriton", {10, 10});
  CHECK_NEAR(enemy_field(scene, observer, boss, "resurrect_charges"), 1.0f, 1e-6f);
  CHECK_NEAR(enemy_field(scene, observer, boss, "resurrect_range"), 9.9f / 40.0f, 1e-6f);
  CHECK_NEAR(enemy_field(scene, observer, boss, "resurrect_radius"), 5.0f / 40.0f, 1e-6f);
  CHECK_EQ(enemy_field(scene, observer, boss, "resurrect_cooldown"), 0.0f);
}

TEST_CASE("native attacks: an EMP pulse uses its explosion radius, including under Combat Extended") {
  for (bool ce : {false, true}) {
    Scene scene({30, 20}, 7, ce ? ce_pack() : world_test::vanilla_pack());
    Pawn& observer = scene.spawn_human(scene.colony, {6, 10});
    Pawn& gunner = scene.spawn_human(scene.pirates, {12, 10});
    const auto& pulse = scene.pack->get<AbilityDef>("EMPPulse");
    combat::gain_ability(gunner, pulse);
    const float radius = ce ? 7.9f : 4.9f;
    CHECK_NEAR(enemy_field(scene, observer, gunner, "pulse_range"), radius / 40.0f, 1e-6f);
    std::vector<env::Usable> actions;
    env::usable_things(scene.world, gunner, actions);
    REQUIRE(actions.size() == 1);
    const auto& action = actions.front();
    const auto row = env::usable_mechanics(scene.world, gunner, action);
    CHECK_EQ(row.target_mode, env::TargetMode::Self);
    CHECK_EQ(row.effects, env::effect_bit(env::EffectFamily::Stun));
    CHECK_NEAR(row.effect_radius, radius, 1e-6f);
    CHECK(env::usable_legal(scene.world, gunner, action, LocalTarget(&gunner)));
  }
}

TEST_CASE("native attacks: a nociosphere skips up to 19.9 cells and can use Agony Pulse") {
  Scene scene;
  Pawn& observer = scene.spawn_human(scene.colony, {6, 10});
  Pawn& sphere = spawn_kind(scene, "Nociosphere", {12, 10});
  CHECK_NEAR(enemy_field(scene, observer, sphere, "entity_skip_range"), 19.9f / 40.0f, 1e-6f);
  CHECK_NEAR(enemy_field(scene, observer, sphere, "pulse_range"), 24.9f / 40.0f, 1e-6f);
  // Heatspikes, Fleshmelter Bolt, Agony Pulse and Entity Skip.
  CHECK_NEAR(enemy_field(scene, observer, sphere, "ready_abilities_count"), 4.0f / 4.0f, 1e-6f);
}

TEST_CASE("native attacks: an alpha thrumbo's roar is unavailable during cooldown") {
  Scene scene;
  Pawn& observer = scene.spawn_human(scene.colony, {6, 10});
  Pawn& thrumbo = spawn_kind(scene, "AlphaThrumbo", {12, 10});
  auto* roar = combat::get_ability(thrumbo, scene.pack->get<AbilityDef>("TerrorRoar"));
  REQUIRE(roar != nullptr);
  CHECK_NEAR(enemy_field(scene, observer, thrumbo, "roar_range"), 23.9f / 40.0f, 1e-6f);
  CHECK_NEAR(enemy_field(scene, observer, thrumbo, "ready_abilities_count"), 0.25f, 1e-6f);
  combat::start_cooldown(scene.world, *roar, 120);
  CHECK_EQ(enemy_field(scene, observer, thrumbo, "ready_abilities_count"), 0.0f);
}

TEST_CASE("native attacks: a drone taking off changes the airborne observation") {
  Scene scene;
  Pawn& observer = scene.spawn_human(scene.colony, {6, 10});
  Pawn& drone = spawn_kind(scene, "Drone_Wasp", {12, 10});
  CHECK_EQ(enemy_field(scene, observer, drone, "airborne"), 0.0f);
  drone.flight.start();
  CHECK_EQ(enemy_field(scene, observer, drone, "airborne"), 1.0f);
  drone.flight.force_land();
  for (int tick = 0; tick < 25; ++tick) drone.flight.tick(scene.world, drone);
  CHECK_EQ(enemy_field(scene, observer, drone, "airborne"), 0.0f);
}

TEST_CASE("native attacks: the centurion's mounted gun is visible but never an ordered weapon") {
  Scene scene;
  Pawn& observer = scene.spawn_human(scene.colony, {5, 10});
  Pawn& centurion = spawn_kind(scene, "Mech_Centurion", {12, 10});
  const auto fight = skirmish({&observer}, {&centurion});
  scene.observe(fight, observer);
  REQUIRE(scene.row_valid("enemy", 0));
  // CompTurretGun.AttackVerb is Gun_ChargeBlasterTurret. The normal primary slot stays empty.
  CHECK_EQ(scene.feature("enemy", 0, "weapon_ranged"), 1.0f);
  CHECK_NEAR(scene.feature("enemy", 0, "weapon_range"), 44.9f / 40.0f, 1e-6f);
  CHECK(scene.feature("enemy", 0, "their_hit_chance") > 0.0f);
  CHECK(scene.feature("enemy", 0, "their_dps") > 0.0f);
  CHECK(primary(centurion) == nullptr);
}

TEST_CASE("native attacks: the last fallen cultist keeps the fight open only while revival is possible") {
  for (bool destroy_corpse : {false, true}) {
    game_test::Fight fight;
    auto& world = fight.world;
    Pawn& observer = fight.spawn_human(fight.colony, {4, 10});
    Pawn& enemy = fight.spawn_human(fight.pirates, {18, 10});
    observer.drafted = true;
    health::add_hediff(world, enemy, fight.pack->get<HediffDef>("DeathRefusal"));
    fight.sim.start();
    const auto episode = skirmish({&observer}, {&enemy});
    const auto judge = [&] { return env::judge_outcome(world, fight.sim.ai(), episode, {}); };
    health::kill(world, enemy, nullptr);
    CHECK(!env::participant_active(enemy));
    CHECK_EQ(judge().state, env::EpisodeState::Running);
    REQUIRE(enemy.holder != nullptr);
    if (destroy_corpse) {
      destroy(world, *enemy.holder);
    } else {
      for (int i = 0; i < 620 && enemy.dead(); ++i) {
        fight.sim.tick();
        CHECK_EQ(judge().state, env::EpisodeState::Running);
      }
      REQUIRE(env::participant_active(enemy));
      health::kill(world, enemy, nullptr);
    }
    const auto result = judge();
    CHECK_EQ(result.reason, env::EndReason::Elimination);
    CHECK_EQ(result.teams.front(), env::TeamResult::Win);
  }
}

TEST_CASE("native attacks: death refusal shows the actual charges for cultists and creepjoiners") {
  for (const bool joiner : {false, true}) {
    Scene scene;
    Pawn& observer = scene.spawn_human(scene.colony, {5, 10});
    Pawn& enemy = scene.spawn_human(scene.pirates, {8, 10});
    CHECK_EQ(enemy_field(scene, observer, enemy, "death_refusal_uses"), 0.0f);
    const auto& def = scene.pack->get<HediffDef>(joiner ? "DeathRefusalCreepJoiner" : "DeathRefusal");
    health::add_hediff(scene.world, enemy, def);
    CHECK_EQ(enemy_field(scene, observer, enemy, "death_refusal_uses"), joiner ? 1.0f : 0.25f);
  }
}

TEST_CASE("native attacks: a hive queen sprays damaging sludge before launching its egg sac") {
  for (bool ce : {false, true}) {
    Scene scene({30, 20}, 7, ce ? ce_pack() : world_test::vanilla_pack());
    Pawn& observer = scene.spawn_human(scene.colony, {6, 10});
    Pawn& queen = spawn_kind(scene, "HiveQueen", {12, 10});
    // EggSpew's second effect creates a sac with a zero-damage projectile.
    CHECK_NEAR(enemy_field(scene, observer, queen, "spray_range"), (ce ? 24.9f : 14.9f) / 40.0f, 1e-6f);
    CHECK_EQ(enemy_field(scene, observer, queen, "innate_shot"), 0.0f);
    CHECK_EQ(enemy_field(scene, observer, queen, "innate_range"), 0.0f);
  }
}

TEST_CASE("native attacks: a projectile effect stays separate from the pawn's weapon") {
  Scene scene;
  Pawn& observer = scene.spawn_human(scene.colony, {5, 10});
  Pawn& enemy = scene.spawn_human(scene.pirates, {8, 10});
  combat::gain_ability(enemy, scene.pack->get<AbilityDef>("PiercingSpine"));
  const auto ranged = [&](std::string_view field) { return enemy_field(scene, observer, enemy, field); };
  CHECK_EQ(ranged("weapon_ranged"), 0.0f);
  CHECK_EQ(ranged("innate_shot"), 1.0f);
  CHECK_NEAR(ranged("innate_range"), 3.9f / 40.0f, 1e-6f);
  CHECK(ranged("innate_damage") > 0);
  CHECK(ranged("innate_armor_penetration") > 0);
  CHECK_EQ(ranged("innate_radius"), 0.0f);
  CHECK_EQ(ranged("innate_overhead"), 0.0f);
  // The spine costs hemogen the gunner lacks. Fire spew is both a usable
  // and an observed attack, but it must contribute to readiness only once.
  CHECK_EQ(ranged("ready_abilities_count"), 0.0f);
  combat::gain_ability(enemy, scene.pack->get<AbilityDef>("FireSpew"));
  CHECK_NEAR(ranged("spray_range"), 7.9f / 40.0f, 1e-6f);
  CHECK_EQ(ranged("ready_abilities_count"), 0.25f);
}

TEST_CASE("native attacks: entity projectiles use their ability's range and cooldown") {
  for (std::string_view name : {"Gorehulk", "Trispike", "Toughspike", "Fingerspike"}) {
    Scene scene;
    Pawn& observer = scene.spawn_human(scene.colony, {5, 10});
    Pawn& enemy = spawn_kind(scene, name, {8, 10});
    const auto fight = skirmish({&observer}, {&enemy});
    scene.observe(fight, observer);
    REQUIRE(scene.row_valid("enemy", 0));
    // Verb_AbilityShoot uses its own projectile, then starts the ability cooldown.
    const float range = name == "Gorehulk" ? 17.9f : name == "Fingerspike" ? 3.9f : 5.9f;
    CHECK_EQ(scene.feature("enemy", 0, "weapon_ranged"), 1.0f);
    CHECK_NEAR(scene.feature("enemy", 0, "weapon_range"), range / 40.0f, 1e-6f);
    CHECK_NEAR(enemy_field(scene, observer, enemy, "innate_range"), range / 40.0f, 1e-6f);
    CHECK_NEAR(enemy_field(scene, observer, enemy, "innate_damage"),
               scene.feature("enemy", 0, "weapon_damage"), 1e-6f);
    CHECK(scene.feature("enemy", 0, "their_hit_chance") > 0.0f);
    CHECK_EQ(scene.feature("enemy", 0, "ready_abilities_count"), 0.25f);
    auto* ability = combat::get_ability(enemy, *enemy.kind_def->abilities.front());
    REQUIRE(ability != nullptr);
    combat::start_cooldown(scene.world, *ability, 120);
    scene.observe(fight, observer);
    CHECK_EQ(scene.feature("enemy", 0, "ready_abilities_count"), 0.0f);
    CHECK_EQ(scene.feature("enemy", 0, "weapon_ranged"), 1.0f);
  }
}

TEST_CASE("native attacks: a devourer's leap is a ready ability alongside its melee attack") {
  Scene scene;
  Pawn& observer = scene.spawn_human(scene.colony, {5, 10});
  Pawn& enemy = spawn_kind(scene, "Devourer", {12, 10});
  scene.observe(skirmish({&observer}, {&enemy}), observer);
  REQUIRE(scene.row_valid("enemy", 0));
  CHECK_EQ(scene.feature("enemy", 0, "weapon_ranged"), 0.0f);
  CHECK(scene.feature("enemy", 0, "melee_dps") > 0.0f);
  CHECK_EQ(scene.feature("enemy", 0, "ready_abilities_count"), 0.25f);
}

TEST_CASE("native attacks: Gorehulk releases the actual spine projectile after warmup") {
  Scene scene;
  Pawn& target = scene.spawn_human(scene.colony, {10, 10});
  Pawn& caster = spawn_kind(scene, "Gorehulk", {5, 10});
  auto* shot = combat::get_ability(caster, *caster.kind_def->abilities.front());
  REQUIRE(shot != nullptr);
  const auto verb = combat::ability_verb_ref(caster, *shot);
  REQUIRE(combat::start_attack(scene.world, caster, verb, LocalTarget(&target)));
  // SpineLaunch_Gorehulk warms up for half a second. Verb_AbilityShoot.TryCastShot
  // spends its 130 tick cooldown only on successful launch.
  for (int i = 0; i < 29; ++i) scene.tick_world();
  CHECK(!combat::on_cooldown(*shot));
  scene.tick_world();
  CHECK_EQ(shot->verb.last_shot_tick, scene.world.tick());
  CHECK_EQ(combat::cooldown_ticks_remaining(scene.world, *shot), 130);
  CHECK(!combat::can_cast(scene.world, caster, *shot));
  for (int i = 0; i < 130; ++i) {
    scene.tick_world();
    combat::abilities_tick(scene.world, caster);
  }
  CHECK(combat::can_cast(scene.world, caster, *shot));
}

TEST_CASE("native attacks: each spike creature completes its CE shot against a passive target") {
  for (const auto* name : {"Gorehulk", "Trispike", "Fingerspike", "Toughspike"}) {
    Scene scene({30, 20}, 7, ce_pack());
    Pawn& target = scene.spawn_human(scene.colony, {8, 10});
    Pawn& caster = spawn_kind(scene, name, {5, 10});
    auto* shot = combat::get_ability(caster, *caster.kind_def->abilities.front());
    REQUIRE(shot != nullptr);
    const auto verb = combat::ability_verb_ref(caster, *shot);
    REQUIRE(combat::start_attack(scene.world, caster, verb, LocalTarget(&target)));
    for (int tick = 0; tick < 120 && !combat::on_cooldown(*shot); ++tick) scene.tick_world();
    CHECK(shot->verb.last_shot_tick >= 0);
    CHECK(combat::on_cooldown(*shot));
    CHECK(!combat::can_cast(scene.world, caster, *shot));
  }
}

TEST_CASE("native attacks: consume leap swallows on landing and releases a rescued pawn") {
  Scene scene;
  Pawn& victim = scene.spawn_human(scene.colony, {11, 10});
  victim.drafted = true;
  Pawn& devourer = spawn_kind(scene, "Devourer", {5, 10});
  auto* leap = combat::get_ability(devourer, *devourer.kind_def->abilities.front());
  REQUIRE(leap != nullptr);
  REQUIRE(combat::start_attack(scene.world, devourer, combat::ability_verb_ref(devourer, *leap), LocalTarget(&victim)));
  for (int i = 0; i < 15; ++i) scene.tick_world();
  REQUIRE(combat::flyer_of(devourer) != nullptr);
  CHECK_EQ(combat::flyer_of(devourer)->def->def_name, "PawnFlyer_ConsumeLeap");
  CHECK(victim.spawned);
  for (int i = 0; i < 120 && !devourer.spawned; ++i) scene.tick_world();
  REQUIRE(devourer.combat.digestion.has_value());
  CHECK(!victim.spawned);
  CHECK(victim.holder == &devourer);
  CHECK(env::participant_active(victim));
  CHECK_EQ(devourer.combat.digestion->duration, 1800);
  REQUIRE(combat::on_cooldown(*leap));
  for (int i = 0; i < 60; ++i) scene.tick_world();
  CHECK_EQ(devourer.combat.digestion->ticks, 60);
  combat::finish_digestion(scene.world, devourer);
  CHECK(!devourer.combat.digestion.has_value());
  CHECK(victim.spawned);
  CHECK(victim.holder == nullptr);
  CHECK(victim.drafted);
  CHECK_EQ(victim.combat.stunner.stun_ticks_left, 60);
  CHECK(!victim.health.hediffs.empty());
}

TEST_CASE("native attacks: DLC fields append to existing enemy rows and do not add orders") {
  for (const auto* schema : {&env::ObservationSchema::v4_dlc(), &env::ObservationSchema::v4_ce_dlc()}) {
    const std::string path = "sim/env/tests/data/schema_" + schema->name + ".json";
    CHECK_EQ(schema_json(*schema).dump() + "\n", io::read_file(test::source_path(path)));
    const auto& base = *schema->base;
    const auto& enemy = schema->family("enemy");
    CHECK_EQ(env::ObservationSchema::named(schema->name), schema);
    CHECK_EQ(enemy.width, base.family("enemy").width + 42);
    CHECK_EQ(schema->feature_size, base.feature_size + enemy.max_rows * 42);
    CHECK_EQ(schema->token_mask_size, base.token_mask_size);
    CHECK_EQ(schema->action_mask_size, base.action_mask_size);
    for (const auto& family : base.families) {
      const auto& extended = schema->family(family.name);
      for (const auto& field : family.fields) {
        CHECK_EQ(extended.field(field.name).offset, field.offset);
        CHECK_EQ(extended.field(field.name).width, field.width);
      }
    }
  }
}

TEST_CASE("native attacks: the observer can tell whether a devourer can eat them or holds a teammate") {
  Scene scene;
  Pawn& observer = scene.spawn_human(scene.colony, {6, 12});
  Pawn& ally = scene.spawn_human(scene.colony, {7, 10});
  Pawn& devourer = spawn_kind(scene, "Devourer", {11, 10});
  const auto fight = skirmish({&observer, &ally}, {&devourer});
  const auto& schema = env::ObservationSchema::v4_dlc();
  const auto& enemies = schema.family("enemy");
  Buffers out(schema);
  const auto read = [&](std::string_view name) {
    return out.features.at(static_cast<std::size_t>(enemies.feature_offset + enemies.field(name).offset));
  };
  scene.builder.build(scene.world, fight, observer, out.view(), nullptr, &schema);
  CHECK_NEAR(read("consume_range"), 9.9f / 40.0f, 1e-6f);
  CHECK_EQ(read("consume_body_eligible"), 1.0f);
  CHECK_EQ(read("consume_cooldown"), 0.0f);
  CHECK_EQ(read("digesting"), 0.0f);
  combat::consume_on_landing(scene.world, devourer, &ally);
  auto* leap = combat::get_ability(devourer, *devourer.kind_def->abilities.front());
  REQUIRE(leap != nullptr);
  combat::start_cooldown(scene.world, *leap, 3600);
  scene.builder.build(scene.world, fight, observer, out.view(), nullptr, &schema);
  CHECK(read("consume_cooldown") > 0.0f);
  CHECK_EQ(read("digesting"), 1.0f);
  CHECK_EQ(read("digesting_ally"), 1.0f);
  CHECK_EQ(read("mounted_gun"), 0.0f);
  CHECK_EQ(read("innate_shot"), 0.0f);
}

TEST_CASE("native attacks: v4_ce_dlc innate_armor_penetration reports CE mm RHA matching ranged_hit") {
  Scene scene({30, 20}, 7, ce_pack());
  Pawn& observer = scene.spawn_human(scene.colony, {5, 10});
  Pawn& gorehulk = spawn_kind(scene, "Gorehulk", {10, 10});
  const AbilityState* ability = combat::get_ability(gorehulk, *gorehulk.kind_def->abilities.front());
  REQUIRE(ability != nullptr);
  const combat::RangedHit hit =
      combat::ranged_hit(scene.world, ability->def->verb(), nullptr, ability->def->verb().default_projectile);
  REQUIRE(hit.armor_penetration > 1.0f);
  CHECK_NEAR(enemy_field(scene, observer, gorehulk, "innate_damage"),
             enemy_field(scene, observer, gorehulk, "weapon_damage"), 1e-6f);
  CHECK_NEAR(enemy_field(scene, observer, gorehulk, "innate_armor_penetration"),
             enemy_field(scene, observer, gorehulk, "weapon_armor_penetration"), 1e-6f);
  CHECK(enemy_field(scene, observer, gorehulk, "innate_armor_penetration") > 1.0f);
}

}  // namespace rwsim::env_test
