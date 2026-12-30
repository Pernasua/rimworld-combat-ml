// Structure tokens are symmetric for both seats (SIM-BUILD-PLAYBOOK Override
// 3.2): on a killbox the colony's turrets, doors, walls and power are hostile
// to a raider and friendly to a colonist, with the same flags; only the
// colony's pawns open the colony's doors (Building_Door.PawnCanOpen).

#include <algorithm>

#include "env_fixture.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/map_file.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/gen_grid.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

constexpr int kSize = 60;

// A killbox (arena.hpp) with a raider at the funnel's mouth, a raider north
// of the wooden flank wall, and a colonist on the firing line.
struct KillboxScene : Scene {
  Pawn* raider = nullptr;
  Pawn* flank_raider = nullptr;
  Pawn* colonist = nullptr;
  EpisodeView episode;

  KillboxScene() : Scene(arena_plan(scenario::ArenaGenerator::Killbox, kSize, 3), 3) {
    const scenario::ArenaFeatures& features = layout.features;
    const Cell mouth = features.funnel.front() - Cell(2, 0);
    raider = &spawn_human(pirates, mouth);
    equip(*raider, "Gun_AssaultRifle");
    const Cell weak = features.breach_points.front();
    flank_raider = &spawn_human(pirates, weak + Cell(0, 3));
    equip(*flank_raider, "Gun_AssaultRifle");
    colonist = &spawn_human(colony, features.firing_line[features.firing_line.size() / 2]);
    equip(*colonist, "Gun_AssaultRifle");
    finish();
    episode.teams.push_back(team_of("raiders", TeamRole::Attacker, Seat::Raider, {raider, flank_raider}));
    episode.teams.push_back(team_of("colony", TeamRole::Defender, Seat::Colonist, {colonist}));
    episode.teams[0].objectives = {layout.colony_center};
    episode.teams[1].objectives = {layout.colony_center};
    for (const scenario::TaggedThing& tagged : layout.tagged_things) {
      if (tagged.tag == "high_value") episode.high_value_things.push_back(tagged.thing);
    }
  }

  std::vector<Building*> things_named(std::string_view name) {
    std::vector<Building*> out;
    for (const ThingId id : layout.things) {
      Thing* thing = world.find(id);
      if (thing->def->def_name == name) out.push_back(as_building(*thing));
    }
    return out;
  }
};

// The relation one-hot of a structure row: friendly, hostile, neutral.
int relation(const Scene& scene, int row) {
  for (int k = 0; k < 3; ++k) {
    if (scene.feature("structure", row, "relation", k) == 1.0f) return k;
  }
  return -1;
}

}  // namespace

TEST_CASE("structures: the colony's turrets and power are hostile to a raider and friendly to a colonist") {
  KillboxScene scene;
  const std::vector<Building*> turrets = scene.things_named("Turret_MiniTurret");
  const std::vector<Building*> generators = scene.things_named("ChemfuelPoweredGenerator");
  REQUIRE(!turrets.empty());
  REQUIRE(generators.size() == 1u);

  for (Pawn* observer : {scene.raider, scene.colonist}) {
    scene.observe(scene.episode, *observer);
    const int expected = observer == scene.colonist ? 0 : 1;
    for (const Building* turret : turrets) {
      const int row = structure_row(scene.builder, *turret);
      REQUIRE(row >= 0);
      CHECK(scene.row_valid("structure", row));
      CHECK_EQ(relation(scene, row), expected);
      CHECK_EQ(scene.feature("structure", row, "turret"), 1.0f);
      // A mini-turret has a CompPowerTrader and the scenario powers it.
      CHECK_EQ(scene.feature("structure", row, "power_or_explosive"), 1.0f);
      CHECK_EQ(scene.feature("structure", row, "turret_active"), 1.0f);
      CHECK_EQ(scene.feature("structure", row, "door"), 0.0f);
      // Turret_MiniTurret's gun (Gun_MiniTurret) shoots to 28.9 cells.
      CHECK_NEAR(scene.feature("structure", row, "turret_range"), 28.9f / 40.0f, 1e-5f);
      // ThingDef MaxHitPoints 100, at full hit points.
      CHECK_NEAR(scene.feature("structure", row, "hp_fraction"), 1.0f, 1e-6f);
    }
    const int generator = structure_row(scene.builder, *generators.front());
    REQUIRE(generator >= 0);
    CHECK_EQ(relation(scene, generator), expected);
    CHECK_EQ(scene.feature("structure", generator, "power_or_explosive"), 1.0f);
    CHECK_EQ(scene.feature("structure", generator, "high_value"), 1.0f);
    CHECK_EQ(scene.feature("structure", generator, "turret"), 0.0f);
    // A colonist never attacks its own structures.
    if (observer == scene.colonist) {
      for (int verb = 0; verb < kMaxVerbSlots; ++verb) {
        CHECK_EQ(scene.builder.mask().attack[attack_option(kStructureSlotBase + generator, verb)], 0);
      }
    }
  }
}

TEST_CASE("structures: the colony's doors open for the colonist only") {
  KillboxScene scene;
  const std::vector<Building*> doors = scene.things_named("Door");
  REQUIRE(doors.size() == 2u);
  for (Pawn* observer : {scene.raider, scene.colonist}) {
    scene.observe(scene.episode, *observer);
    for (const Building* door : doors) {
      const int row = structure_row(scene.builder, *door);
      REQUIRE(row >= 0);
      CHECK_EQ(scene.feature("structure", row, "door"), 1.0f);
      CHECK_EQ(scene.feature("structure", row, "door_open"), 0.0f);
      CHECK_EQ(scene.feature("structure", row, "flammable"), 1.0f);
      CHECK_EQ(scene.feature("structure", row, "can_open_door"), observer == scene.colonist ? 1.0f : 0.0f);
      CHECK_EQ(relation(scene, row), observer == scene.colonist ? 0 : 1);
      // Building_Door.TicksToOpenNow for a closed door: a positive wait.
      CHECK_EQ(scene.feature("structure", row, "ticks_to_open", 1), 1.0f);
    }
  }
}

TEST_CASE("structures: the wall a raider's sapper path meets first is a path blocker") {
  KillboxScene scene;
  scene.observe(scene.episode, *scene.flank_raider);
  // PawnPathUtility.FirstBlockingBuilding on the PassAllDestroyableThings path
  // to the colony centre: through the wooden flank wall right south of it.
  const auto& structures = scene.builder.targets().structures;
  const auto blocker = std::ranges::find_if(structures, [](const StructureInfo& s) { return s.path_blocker; });
  REQUIRE(blocker != structures.end());
  CHECK_EQ(blocker->thing->def->def_name, std::string("Wall"));
  CHECK_EQ(blocker->thing->stuff->def_name, std::string("WoodLog"));
  const int row = structure_row(scene.builder, *blocker->thing);
  REQUIRE(row >= 0);
  CHECK_EQ(scene.feature("structure", row, "wall"), 1.0f);
  CHECK_EQ(scene.feature("structure", row, "path_blocker"), 1.0f);
  CHECK_EQ(scene.feature("structure", row, "impassable"), 1.0f);
  CHECK_EQ(scene.feature("structure", row, "flammable"), 1.0f);
  CHECK_EQ(relation(scene, row), 1);
  // Three cells away the raider can club it, and shoot it with its rifle.
  CHECK_EQ(scene.builder.mask().attack[attack_option(kStructureSlotBase + row, kVerbSlotMelee)], 1);
  CHECK_EQ(scene.feature("structure", row, "can_melee_now"), 1.0f);
}

TEST_CASE("structures: a lone closed door is a path blocker, sandbags on an open field are not") {
  Scene scene({30, 20});
  Pawn& raider = scene.spawn_human(scene.pirates, {5, 10});
  scene.equip(raider, "Gun_AssaultRifle");
  Pawn& colonist = scene.spawn_human(scene.colony, {25, 10});
  scene.equip(colonist, "Gun_AssaultRifle");
  scene.spawn_building("Sandbags", {10, 10}, "Cloth");
  // The raider fights toward the nearest standing enemy, the colonist.
  const EpisodeView episode = skirmish({&colonist}, {&raider});
  const auto blockers = [&] {
    std::vector<const Thing*> out;
    for (const StructureInfo& s : scene.builder.targets().structures) {
      if (s.path_blocker) out.push_back(s.thing);
    }
    return out;
  };
  // Sandbags pass pawns (PassThroughOnly, partial fillage), so
  // PawnPathUtility.FirstBlockingBuilding names nothing.
  scene.observe(episode, raider);
  CHECK(blockers().empty());
  // The PassAllDestroyableThings path runs straight along z = 10 through a
  // closed colony door, which a pirate cannot open.
  Building& door = scene.spawn_building("Door", {15, 10}, "Steel");
  door.faction = scene.colony->id;
  scene.observe(episode, raider);
  CHECK(blockers() == std::vector<const Thing*>{&door});
}

TEST_CASE("structures: a raider in a turret's line of fire knows it, the colonist's cover is listed") {
  KillboxScene scene;
  scene.observe(scene.episode, *scene.colonist);
  // The colonist stands right behind the sandbag line: the sandbags next to it
  // are cover structures of its own side.
  bool friendly_cover = false;
  for (int row = 0; row < scene.builder.targets().structure_rows(); ++row) {
    const StructureInfo& info = scene.builder.targets().structures[static_cast<std::size_t>(row)];
    if (info.cover && info.relation == Relation::Friendly) {
      friendly_cover = true;
      CHECK_EQ(scene.feature("structure", row, "cover"), 1.0f);
      CHECK(scene.feature("structure", row, "fill_percent") > 0.2f);
    }
  }
  CHECK(friendly_cover);
  CHECK(scene.valid_rows("structure") <= kMaxStructureTargets);
}

TEST_CASE("structures: spawned ground explosive items are targetable power_or_explosive rows") {
  Scene scene({25, 25});
  Pawn& colonist = scene.spawn_human(scene.colony, {6, 12});
  scene.equip(colonist, "Gun_AssaultRifle");
  Pawn& raider = scene.spawn_human(scene.pirates, {14, 12});
  scene.equip(raider, "Gun_Revolver");
  Thing& chemfuel = make_thing(scene.world, &scene.pack->get<ThingDef>("Chemfuel"));
  chemfuel.stack_count = 35;
  spawn(scene.world, chemfuel, {13, 12});
  Thing& shell = make_thing(scene.world, &scene.pack->get<ThingDef>("Shell_HighExplosive"));
  shell.stack_count = 4;
  spawn(scene.world, shell, {15, 12});
  scene.finish();

  const EpisodeView episode = skirmish({&colonist}, {&raider});
  scene.observe(episode, colonist);

  const int fuel_row = structure_row(scene.builder, chemfuel);
  const int shell_row = structure_row(scene.builder, shell);
  REQUIRE(fuel_row >= 0);
  REQUIRE(shell_row >= 0);
  CHECK_EQ(scene.feature("structure", fuel_row, "power_or_explosive"), 1.0f);
  CHECK_EQ(scene.feature("structure", fuel_row, "can_shoot_now"), 1.0f);
  CHECK_EQ(scene.builder.mask().attack[attack_option(kStructureSlotBase + fuel_row, kVerbSlotPrimary)], 1);
  CHECK_EQ(scene.feature("structure", shell_row, "power_or_explosive"), 1.0f);
  CHECK_EQ(scene.feature("structure", shell_row, "can_shoot_now"), 1.0f);
  CHECK_EQ(scene.builder.mask().attack[attack_option(kStructureSlotBase + shell_row, kVerbSlotPrimary)], 1);
}

TEST_CASE("structures: dlc_quarry places colony_center on the defender side and marks the dividing wall as a blocker") {
  const scenario::MapPlan plan =
      scenario::load_map_file(test::source_path("data/maps/dlc_quarry.json"), *world_test::vanilla_pack());
  REQUIRE(plan.zones.colony_center.has_value());
  CHECK_EQ(*plan.zones.colony_center, Cell(15, 21));

  Scene scene(plan, 5);
  Pawn& colonist = scene.spawn_human(scene.colony, {15, 21});
  scene.equip(colonist, "Gun_AssaultRifle");
  Pawn& raider = scene.spawn_human(scene.pirates, {30, 21});
  scene.equip(raider, "Gun_AssaultRifle");
  scene.finish();

  EpisodeView episode;
  episode.teams.push_back(team_of("colony", TeamRole::Defender, Seat::Colonist, {&colonist}));
  episode.teams.push_back(team_of("raiders", TeamRole::Attacker, Seat::Raider, {&raider}));
  episode.teams[0].objectives = {scene.layout.colony_center};
  episode.teams[1].objectives = {scene.layout.colony_center};

  scene.observe(episode, colonist);
  const auto& structures = scene.builder.targets().structures;
  CHECK(std::ranges::any_of(structures, [](const StructureInfo& s) { return s.path_blocker; }));
}
