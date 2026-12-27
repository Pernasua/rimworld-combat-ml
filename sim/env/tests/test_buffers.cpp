// The observation buffers: every value finite, rows past a family's count
// zero and masked, the same bytes for the same world, hazards as their
// families arrive (a thrown frag grenade in flight and landed, a lit wick, a
// fire), on a crowded killbox raid and an open skirmish.

#include <algorithm>
#include <optional>

#include "env_fixture.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/explosive.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// Masked rows hold zeros; valid rows were written.
void check_padding(const Scene& scene) {
  const ObservationSchema& schema = ObservationSchema::v2();
  CHECK(all_finite(scene.buffers.features));
  for (const TokenFamily& family : schema.families) {
    for (int row = 0; row < family.max_rows; ++row) {
      if (scene.row_valid(family.name, row)) continue;
      for (int column = 0; column < family.width; ++column) {
        CHECK_EQ(scene.buffers.features[static_cast<std::size_t>(family.feature_offset + row * family.width + column)], 0.0f);
      }
    }
  }
  for (const std::uint8_t flag : scene.buffers.token_mask) CHECK(flag <= 1);
  for (const std::uint8_t flag : scene.buffers.action_mask) CHECK(flag <= 1);
  CHECK_EQ(scene.valid_rows("self"), 1);
  CHECK_EQ(scene.valid_rows("context"), 1);
  CHECK_EQ(scene.valid_rows("ability"), 0);
}

struct Raid {
  std::unique_ptr<Scene> scene;
  std::vector<Pawn*> raiders;
  std::vector<Pawn*> colonists;
  EpisodeView episode;
};

Raid killbox_raid(std::uint64_t seed) {
  Raid raid;
  raid.scene = std::make_unique<Scene>(arena_plan(scenario::ArenaGenerator::Killbox, 60, seed), seed);
  Scene& scene = *raid.scene;
  const char* raider_guns[] = {"Gun_AssaultRifle", "Gun_Autopistol", "Weapon_GrenadeFrag", "MeleeWeapon_Knife"};
  for (int i = 0; i < 8; ++i) {
    Pawn& raider = scene.spawn_human(scene.pirates, {2 + (i % 4), 20 + 2 * (i / 4) + i % 2});
    scene.equip(raider, raider_guns[i % 4], i % 4 == 3 ? "Steel" : "");
    raid.raiders.push_back(&raider);
  }
  const std::vector<Cell>& defenders = scene.layout.defender_zone;
  for (int i = 0; i < 5; ++i) {
    Pawn& colonist = scene.spawn_human(scene.colony, defenders[static_cast<std::size_t>(i * 7)]);
    scene.equip(colonist, i % 2 == 0 ? "Gun_BoltActionRifle" : "Gun_AssaultRifle");
    raid.colonists.push_back(&colonist);
  }
  scene.finish();
  raid.episode.teams.push_back(team_of("raiders", TeamRole::Attacker, Seat::Raider, raid.raiders));
  raid.episode.teams.push_back(team_of("colony", TeamRole::Defender, Seat::Colonist, raid.colonists));
  raid.episode.teams[0].objectives = {scene.layout.colony_center};
  raid.episode.teams[1].objectives = {scene.layout.colony_center};
  raid.episode.timeout_ticks = 18000;
  for (const scenario::TaggedThing& tagged : scene.layout.tagged_things) {
    if (tagged.tag == "high_value") raid.episode.high_value_things.push_back(tagged.thing);
  }
  return raid;
}

}  // namespace

TEST_CASE("buffers: every pawn of a killbox raid observes finite, padded rows") {
  Raid raid = killbox_raid(4);
  Scene& scene = *raid.scene;
  std::vector<Pawn*> everyone = raid.raiders;
  everyone.insert(everyone.end(), raid.colonists.begin(), raid.colonists.end());
  for (Pawn* pawn : everyone) {
    scene.observe(raid.episode, *pawn);
    check_padding(scene);
    const bool raider = std::ranges::find(raid.raiders, pawn) != raid.raiders.end();
    CHECK_EQ(scene.valid_rows("enemy"), raider ? 5 : 8);
    CHECK_EQ(scene.valid_rows("teammate"), raider ? 7 : 4);
    CHECK(scene.valid_rows("structure") > 0);
    CHECK(scene.valid_rows("candidate") > 1);
    // context: the attacker and defender roles, the raid's 18000 tick timeout.
    CHECK_EQ(scene.feature("context", 0, "role", raider ? 0 : 1), 1.0f);
    CHECK_EQ(scene.feature("context", 0, "has_timeout"), 1.0f);
    CHECK_EQ(scene.feature("context", 0, "has_objective"), 1.0f);
  }
}

TEST_CASE("buffers: the same world gives the same bytes") {
  Raid first = killbox_raid(9);
  Raid second = killbox_raid(9);
  for (std::size_t i = 0; i < first.raiders.size(); ++i) {
    first.scene->observe(first.episode, *first.raiders[i]);
    second.scene->observe(second.episode, *second.raiders[i]);
    CHECK(first.scene->buffers.features == second.scene->buffers.features);
    CHECK(first.scene->buffers.token_mask == second.scene->buffers.token_mask);
    CHECK(first.scene->buffers.action_mask == second.scene->buffers.action_mask);
  }
  // Observing changes nothing in the world: a second build is identical.
  const std::vector<float> before = first.scene->buffers.features;
  first.scene->observe(first.episode, *first.raiders.back());
  CHECK(first.scene->buffers.features == before);
}

TEST_CASE("buffers: a thrown frag grenade, a lit wick and a fire are hazards") {
  Scene scene({40, 20}, 3);
  scene.world.set_tick(100);
  Pawn& thrower = scene.spawn_human(scene.colony, {5, 10});
  scene.equip(thrower, "Weapon_GrenadeFrag");
  Pawn& pirate = scene.spawn_human(scene.pirates, {15, 10});
  const EpisodeView episode = skirmish({&thrower}, {&pirate});

  scene.observe(episode, pirate);
  CHECK_EQ(scene.valid_rows("hazard"), 0);

  const std::optional<VerbRef> verb = combat::try_get_attack_verb(scene.world, thrower, nullptr);
  REQUIRE(verb.has_value());
  REQUIRE(combat::start_attack(scene.world, thrower, *verb, LocalTarget(pirate.position)));
  // Weapon_GrenadeFrag warms up for 90 ticks (combat's test_grenade.cpp).
  Projectile* grenade = nullptr;
  while (grenade == nullptr && scene.world.tick() < 300) {
    scene.tick_world();
    for (const auto& thing : scene.world.things()) {
      if (thing->kind == ThingKind::Projectile && thing->spawned) grenade = as_projectile(*thing);
    }
  }
  REQUIRE(grenade != nullptr);
  scene.observe(episode, pirate);
  REQUIRE(scene.valid_rows("hazard") == 1);
  CHECK_EQ(scene.feature("hazard", 0, "kind", 0), 1.0f);
  CHECK_NEAR(scene.feature("hazard", 0, "blast_radius"), 0.19f, 1e-6f);
  // In flight: the ticks to impact, then Proj_GrenadeFrag's explosionDelay 100.
  const int in_flight = grenade->projectile.ticks_to_impact + 100;
  CHECK_NEAR(scene.feature("hazard", 0, "ticks_to_blast", 0), std::log1p(static_cast<float>(in_flight) / 60.0f), 1e-5f);
  CHECK_EQ(scene.feature("hazard", 0, "damage", 0), 1.0f);

  while (!grenade->projectile.landed && scene.world.tick() < 400) scene.tick_world();
  REQUIRE(grenade->projectile.landed);
  scene.observe(episode, pirate);
  REQUIRE(scene.valid_rows("hazard") == 1);
  CHECK_NEAR(scene.feature("hazard", 0, "ticks_to_blast", 0),
             std::log1p(static_cast<float>(grenade->projectile.ticks_to_detonation) / 60.0f), 1e-5f);
  CHECK_EQ(scene.feature("hazard", 0, "inside_blast"),
           pirate.position.in_hor_dist_of(grenade->position, 1.9f) ? 1.0f : 0.0f);
  check_padding(scene);

  // A chemfuel stack whose wick burns, and a fire on the ground.
  Thing& chemfuel = make_thing(scene.world, &scene.def("Chemfuel"));
  chemfuel.stack_count = 20;
  spawn(scene.world, chemfuel, {30, 15});
  combat::start_wick(scene.world, chemfuel);
  REQUIRE(chemfuel.explosive->wick_started);
  // FireUtility.ChanceToStartFireIn: soil cannot burn, straw matting can.
  scene.map->terrain_grid().set_terrain({32, 4}, &scene.pack->get<TerrainDef>("StrawMatting"));
  REQUIRE(combat::try_start_fire_in(scene.world, {32, 4}, 0.5f, nullptr));
  scene.observe(episode, pirate);
  CHECK_EQ(scene.valid_rows("hazard"), 3);
  bool wick = false;
  bool fire = false;
  for (int row = 0; row < 3; ++row) {
    if (scene.feature("hazard", row, "kind", 1) == 1.0f) {
      wick = true;
      CHECK_NEAR(scene.feature("hazard", row, "ticks_to_blast", 0),
                 std::log1p(static_cast<float>(chemfuel.explosive->wick_ticks_left) / 60.0f), 1e-5f);
      CHECK_NEAR(scene.feature("hazard", row, "blast_radius"), combat::explosive_radius(chemfuel) * 0.1f, 1e-6f);
    }
    if (scene.feature("hazard", row, "kind", 2) == 1.0f) {
      fire = true;
      CHECK_NEAR(scene.feature("hazard", row, "fire_size"), 0.5f, 1e-6f);
      CHECK_EQ(scene.feature("hazard", row, "damage", 1), 1.0f);
    }
  }
  CHECK(wick);
  CHECK(fire);
  check_padding(scene);
}

TEST_CASE("buffers: a hunter drone is a blast hazard only while its fuse is lit") {
  Scene scene({24, 20});
  Pawn& defender = scene.spawn_human(scene.colony, {5, 10});
  Pawn& raider = scene.spawn_human(scene.pirates, {15, 10});
  const EpisodeView episode = skirmish({&defender}, {&raider});
  const PawnKindDef& kind = scene.pack->get<PawnKindDef>("Drone_Hunter");
  Pawn& drone = *as_pawn(make_thing(scene.world, kind.race));
  drone.kind_def = &kind;
  drone.faction = raider.faction;
  spawn(scene.world, drone, {6, 10});
  REQUIRE(drone.hunter_drone.has_value());

  scene.observe(episode, defender);
  CHECK_EQ(scene.valid_rows("hazard"), 0);

  // CompHunterDrone checks proximity every 30 ticks. The stockpile encounter
  // was saved 29 ticks into its 120 tick fuse.
  combat::comps_tick_interval(scene.world, drone, 30);
  REQUIRE(drone.hunter_drone->wick_started);
  for (int i = 0; i < 29; ++i) scene.tick_world();
  REQUIRE(drone.hunter_drone->wick_ticks == 91);
  scene.observe(episode, defender);
  REQUIRE(scene.valid_rows("hazard") == 1);
  CHECK_EQ(scene.feature("hazard", 0, "kind", 1), 1.0f);
  CHECK_NEAR(scene.feature("hazard", 0, "blast_radius"), 0.29f, 1e-6f);
  CHECK_NEAR(scene.feature("hazard", 0, "ticks_to_blast"), std::log1p(91.0f / 60.0f), 1e-5f);
  CHECK_EQ(scene.feature("hazard", 0, "inside_blast"), 1.0f);
  CHECK_EQ(scene.feature("hazard", 0, "damage", 0), 1.0f);
  scene.observe(episode, raider);
  CHECK_EQ(scene.feature("hazard", 0, "inside_blast"), 0.0f);

  for (int i = 0; i < 91; ++i) scene.tick_world();
  REQUIRE(drone.destroyed);
  scene.observe(episode, raider);
  CHECK_EQ(scene.valid_rows("hazard"), 0);
}

TEST_CASE("buffers: buffers smaller than the schema are refused") {
  Scene scene({20, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  Pawn& enemy = scene.spawn_human(scene.pirates, {15, 10});
  const EpisodeView episode = skirmish({&me}, {&enemy});
  std::vector<float> features(10);
  ObservationBuffers small{features, scene.buffers.token_mask, scene.buffers.action_mask};
  CHECK_THROWS_AS(scene.builder.build(scene.world, episode, me, small), std::invalid_argument);
  // A pawn outside the episode is refused too.
  Pawn& stranger = scene.spawn_human(scene.pirates, {10, 15});
  CHECK_THROWS_AS(scene.observe(episode, stranger), std::invalid_argument);
}
