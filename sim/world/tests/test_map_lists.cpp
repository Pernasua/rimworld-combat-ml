// The map's lists of things (Verse.ListerThings, Verse.ListerBuildings,
// Verse.MapPawns, Verse.AI.AttackTargetsCache) on vanilla defs.

#include <stdexcept>
#include <string>

#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/thing_request.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::ids;
using rwsim::world_test::Scene;

TEST_CASE("ListerThings lists things by def and by each combat request group in spawn order") {
  Scene scene;
  Building& wall = scene.spawn_building("Wall", {1, 1}, scene.colony, "Steel");
  Building& granite = scene.spawn_building("Granite", {2, 1});
  Building& door = scene.spawn_building("Door", {3, 1}, scene.colony, "Steel");
  Building& turret = scene.spawn_building("Turret_MiniTurret", {4, 1}, scene.colony, "Steel");
  Building& hive = scene.spawn_building("Hive", {5, 1});
  Thing& revolver = scene.spawn_new("Gun_Revolver", {1, 3});
  Thing& knife = scene.spawn_new("MeleeWeapon_Knife", {2, 3}, nullptr, "Steel");
  Thing& logs = scene.spawn_new("WoodLog", {3, 3});
  Thing& duster = scene.spawn_new("Apparel_Duster", {4, 3}, nullptr, "Cloth");
  Thing& chunk = scene.spawn_new("ChunkGranite", {5, 3});
  Thing& fire = scene.spawn_new("Fire", {6, 3});
  Thing& steel = scene.spawn_new("Steel", {7, 3});
  Pawn& pirate = scene.spawn_pawn("Pirate", scene.pirates, {1, 5});
  const ListerThings& lister = scene.map->lister_things();

  CHECK_EQ(ids(lister.all_things()), ids({&wall, &granite, &door, &turret, &hive, &revolver, &knife, &logs, &duster,
                                          &chunk, &fire, &steel, &pirate}));
  // ThingDef.IsBuildingArtificial: every building but natural and resource rock.
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::BuildingArtificial)), ids({&wall, &door, &turret, &hive}));
  // IAttackTarget: Building_Turret, Hive and Pawn.
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::AttackTarget)), ids({&turret, &hive, &pirate}));
  // ThingDef.IsWeapon: an item with verbs or tools that is not apparel. Wood
  // logs carry a blunt melee tool.
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::Weapon)), ids({&revolver, &knife, &logs}));
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::Apparel)), ids({&duster}));
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::Pawn)), ids({&pirate}));
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::Door)), ids({&door}));
  // ChunkGranite is in the StoneChunks thing category.
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::Chunk)), ids({&chunk}));
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::Fire)), ids({&fire}));
  CHECK(lister.things_in_group(ThingRequestGroup::Nothing).empty());
  CHECK(lister.things_in_group(ThingRequestGroup::Shell).empty());
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::Everything)), ids(lister.all_things()));

  CHECK_EQ(ids(lister.things_of_def(steel.def)), ids({&steel}));
  CHECK_EQ(ids(lister.things_matching(ThingRequest::for_def(wall.def))), ids({&wall}));
  CHECK(lister.any_thing_with_def(steel.def));
  const ThingDef* grass = &scene.pack->get<ThingDef>("Plant_Grass");
  CHECK(!lister.any_thing_with_def(grass));
  CHECK(lister.things_of_def(grass).empty());

  despawn(scene.world, door);
  CHECK(lister.things_in_group(ThingRequestGroup::Door).empty());
  CHECK(lister.things_of_def(door.def).empty());
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::BuildingArtificial)), ids({&wall, &turret, &hive}));
  spawn(scene.world, door, {3, 1});
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::BuildingArtificial)), ids({&wall, &turret, &hive, &door}));
}

TEST_CASE("ListerThings rejects undefined requests, the MinifiedThing def and the groups combat never reads") {
  Scene scene;
  const ListerThings& lister = scene.map->lister_things();
  CHECK_THROWS_AS(lister.things_matching(ThingRequest{}), std::logic_error);
  CHECK_THROWS_AS(lister.things_in_group(ThingRequestGroup::Undefined), std::logic_error);
  CHECK_THROWS_AS(lister.things_of_def(&scene.pack->get<ThingDef>("MinifiedThing")), std::logic_error);
  CHECK_THROWS_AS(lister.things_in_group(ThingRequestGroup::HaulableEver), std::logic_error);
  CHECK_THROWS_AS(lister.things_in_group(ThingRequestGroup::ThingHolder), std::logic_error);
  CHECK_THROWS_AS(require_supported(ThingRequestGroup::Projectile), std::logic_error);
  require_supported(ThingRequestGroup::CostProvider);
}

TEST_CASE("the Medicine group takes the defs whose statBases list MedicalPotency, in spawn order") {
  Scene scene;
  Thing& industrial = scene.spawn_new("MedicineIndustrial", {1, 1});
  scene.spawn_new("Steel", {2, 1});
  Thing& herbal = scene.spawn_new("MedicineHerbal", {3, 1});
  const ListerThings& lister = scene.map->lister_things();
  // ThingDef.IsMedicine: herbal (0.6), industrial (1.0) and glitterworld
  // (1.6) medicine carry MedicalPotency; steel does not.
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::Medicine)), ids({&industrial, &herbal}));
  CHECK(includes(ThingRequestGroup::Medicine, scene.pack->get<ThingDef>("MedicineUltratech")));
  CHECK(!includes(ThingRequestGroup::Medicine, scene.pack->get<ThingDef>("Steel")));
  despawn(scene.world, industrial);
  CHECK_EQ(ids(lister.things_in_group(ThingRequestGroup::Medicine)), ids({&herbal}));
}

TEST_CASE("the Corpse group takes things whose thingClass derives from Corpse") {
  // ThingDefGenerator_Corpses makes the corpse defs at load time, so the pack
  // has none: a hand-made def stands in.
  ThingDef corpse_def;
  Scene scene;
  corpse_def.def_name = "TestCorpse";
  corpse_def.thing_class = "Corpse";
  corpse_def.category = ThingCategory::Item;
  corpse_def.use_hit_points = false;
  Thing& corpse = make_thing(scene.world, &corpse_def);
  CHECK(corpse.kind == ThingKind::Corpse);
  spawn(scene.world, corpse, {3, 3});
  CHECK_EQ(ids(scene.map->lister_things().things_in_group(ThingRequestGroup::Corpse)), ids({&corpse}));
  CHECK(includes(ThingRequestGroup::Corpse, corpse_def));
  corpse_def.thing_class = "UnnaturalCorpse";
  CHECK(includes(ThingRequestGroup::Corpse, corpse_def));
  CHECK(!includes(ThingRequestGroup::Corpse, scene.pack->get<ThingDef>("Human")));
}

TEST_CASE("ListerBuildings splits the colony's buildings from the rest and keeps its combat targets in slot order") {
  Scene scene;
  Building& wall = scene.spawn_building("Wall", {1, 1}, scene.colony, "Steel");
  Building& t1 = scene.spawn_building("Turret_MiniTurret", {2, 1}, scene.colony, "Steel");
  Building& t2 = scene.spawn_building("Turret_MiniTurret", {3, 1}, scene.colony, "Steel");
  Building& t3 = scene.spawn_building("Turret_MiniTurret", {4, 1}, scene.colony, "Steel");
  Building& pirate_turret = scene.spawn_building("Turret_MiniTurret", {5, 1}, scene.pirates, "Steel");
  Building& sandbags = scene.spawn_building("Sandbags", {6, 1}, nullptr, "Cloth");
  // ListerBuildings.Add skips natural rock.
  scene.spawn_building("Granite", {7, 1});
  const ListerBuildings& lister = scene.map->lister_buildings();
  CHECK_EQ(ids(lister.all_buildings_colonist()), ids({&wall, &t1, &t2, &t3}));
  CHECK_EQ(ids(lister.all_buildings_non_colonist()), ids({&pirate_turret, &sandbags}));
  CHECK_EQ(ids(lister.all_buildings_colonist_combat_targets()), ids({&t1, &t2, &t3}));

  // HashSet<Building>.Remove frees t1's slot and the next Add takes it, so
  // the set enumerates t4 first while the list appends it.
  despawn(scene.world, t1);
  Building& t4 = scene.spawn_building("Turret_MiniTurret", {2, 1}, scene.colony, "Steel");
  CHECK_EQ(ids(lister.all_buildings_colonist_combat_targets()), ids({&t4, &t2, &t3}));
  CHECK_EQ(ids(lister.all_buildings_colonist()), ids({&wall, &t2, &t3, &t4}));
  despawn(scene.world, pirate_turret);
  CHECK_EQ(ids(lister.all_buildings_non_colonist()), ids({&sandbags}));
}

TEST_CASE("MapPawns lists spawned pawns in spawn order and the colony's by join tick") {
  Scene scene;
  Pawn& a = scene.spawn_pawn("Colonist", scene.colony, {1, 1}, 5);
  Pawn& p1 = scene.spawn_pawn("Pirate", scene.pirates, {2, 1}, 9);
  Pawn& b = scene.spawn_pawn("Colonist", scene.colony, {3, 1}, 2);
  Pawn& c = scene.spawn_pawn("Colonist", scene.colony, {4, 1}, 5);
  Pawn& p2 = scene.spawn_pawn("Pirate", scene.pirates, {5, 1}, 1);
  Pawn& d = scene.spawn_pawn("Colonist", scene.colony, {6, 1}, 2);
  const MapPawns& pawns = scene.map->map_pawns();
  CHECK_EQ(ids(pawns.all_pawns_spawned()), ids({&a, &p1, &b, &c, &p2, &d}));
  // MapPawns.RegisterPawn appends, then GenList.InsertionSort (stable) by
  // joinTick for the player's faction only:
  //   A(5): [A]; B(2): [B A]; C(5): [B A C]; D(2): [B D A C].
  CHECK_EQ(ids(pawns.spawned_pawns_in_faction(scene.colony->id)), ids({&b, &d, &a, &c}));
  CHECK_EQ(ids(pawns.spawned_pawns_in_faction(scene.pirates->id)), ids({&p1, &p2}));
  // FreeColonistsSpawned walks the sorted faction list, FreeColonists walks
  // AllPawns.
  CHECK_EQ(ids(pawns.free_colonists_spawned()), ids({&b, &d, &a, &c}));
  CHECK_EQ(ids(pawns.free_colonists()), ids({&a, &b, &c, &d}));
  CHECK_EQ(ids(pawns.pawns_in_faction(scene.pirates->id)), ids({&p1, &p2}));
  CHECK_EQ(ids(pawns.all_humanlike_spawned()), ids({&a, &p1, &b, &c, &p2, &d}));

  despawn(scene.world, a);
  CHECK_EQ(ids(pawns.all_pawns_spawned()), ids({&p1, &b, &c, &p2, &d}));
  CHECK_EQ(ids(pawns.spawned_pawns_in_faction(scene.colony->id)), ids({&b, &d, &c}));
}

TEST_CASE("MapPawns' free humanlike queries skip prisoners, and only FreeColonists keeps slaves") {
  Scene scene;
  Pawn& colonist = scene.spawn_pawn("Colonist", scene.colony, {1, 1});
  Pawn& slave = scene.make_pawn("Colonist", scene.colony);
  slave.host_faction = scene.colony->id;
  slave.guest_status = GuestStatus::Slave;
  spawn(scene.world, slave, {2, 1});
  Pawn& prisoner = scene.make_pawn("Pirate", scene.pirates);
  prisoner.host_faction = scene.colony->id;
  prisoner.guest_status = GuestStatus::Prisoner;
  spawn(scene.world, prisoner, {3, 1});
  Pawn& muffalo = scene.spawn_pawn("Muffalo", nullptr, {4, 1});
  const MapPawns& pawns = scene.map->map_pawns();
  // FreeHumanlikesOfFaction: HostFaction null or a slave. FreeHumanlikesSpawnedOfFaction:
  // HostFaction null only.
  CHECK_EQ(ids(pawns.free_colonists()), ids({&colonist, &slave}));
  CHECK_EQ(ids(pawns.free_colonists_spawned()), ids({&colonist}));
  CHECK(pawns.free_humanlikes_spawned_of_faction(scene.pirates->id).empty());
  CHECK(pawns.free_humanlikes_of_faction(scene.pirates->id).empty());
  CHECK_EQ(ids(pawns.pawns_in_faction(scene.pirates->id)), ids({&prisoner}));
  // A factionless pawn is in no faction list; PawnsInFaction(null) finds it.
  CHECK_EQ(ids(pawns.pawns_in_faction(kNoFaction)), ids({&muffalo}));
  CHECK(pawns.spawned_pawns_in_faction(kNoFaction).empty());
  CHECK_EQ(ids(pawns.all_humanlike_spawned()), ids({&colonist, &slave, &prisoner}));
}

TEST_CASE("MapPawns skips inactive minds, adds carried pawns to AllPawns and reads downed pawns live") {
  Scene scene;
  Pawn& carrier = scene.spawn_pawn("Colonist", scene.colony, {1, 1});
  Pawn& dormant = scene.make_pawn("Colonist", scene.colony);
  dormant.ai.mind.active = false;
  spawn(scene.world, dormant, {2, 1});
  MapPawns& pawns = scene.map->map_pawns();
  // MapPawns.RegisterPawn returns early while MindState.Active is false.
  CHECK_EQ(ids(pawns.all_pawns_spawned()), ids({&carrier}));
  dormant.ai.mind.active = true;
  pawns.update_registry_for_pawn(dormant);
  CHECK_EQ(ids(pawns.all_pawns_spawned()), ids({&carrier, &dormant}));

  Pawn& carried = scene.make_pawn("Colonist", scene.colony);
  carrier.carried = &carried;
  carried.holder = &carrier;
  CHECK_EQ(ids(pawns.all_pawns_unspawned()), ids({&carried}));
  CHECK_EQ(ids(pawns.all_pawns()), ids({&carrier, &dormant, &carried}));
  CHECK_EQ(ids(pawns.free_colonists()), ids({&carrier, &dormant, &carried}));
  CHECK_EQ(ids(pawns.free_colonists_spawned()), ids({&carrier, &dormant}));
  // AllPawnsUnspawned drops the dead.
  carried.health.state = PawnHealthState::Dead;
  CHECK(pawns.all_pawns_unspawned().empty());

  CHECK(pawns.spawned_downed_pawns().empty());
  dormant.health.state = PawnHealthState::Down;
  CHECK_EQ(ids(pawns.spawned_downed_pawns()), ids({&dormant}));
}

TEST_CASE("AttackTargetsCache files each target under the factions it is hostile to, in HashSet slot order") {
  Scene scene;
  Pawn& a = scene.spawn_pawn("Colonist", scene.colony, {1, 1});
  Pawn& b = scene.spawn_pawn("Pirate", scene.pirates, {2, 1});
  Pawn& c = scene.spawn_pawn("Pirate", scene.pirates, {3, 1});
  Building& turret = scene.spawn_building("Turret_MiniTurret", {4, 1}, scene.colony, "Steel");
  scene.spawn_building("Wall", {5, 1}, scene.colony, "Steel");
  AttackTargetsCache& cache = scene.map->attack_targets_cache();
  // The wall is no IAttackTarget.
  CHECK_EQ(ids(cache.targets_hostile_to_faction(scene.pirates->id)), ids({&a, &turret}));
  CHECK_EQ(ids(cache.targets_hostile_to_colony()), ids({&b, &c}));

  // HashSet.Remove frees b's slot; d takes it.
  despawn(scene.world, b);
  Pawn& d = scene.spawn_pawn("Pirate", scene.pirates, {2, 1});
  CHECK_EQ(ids(cache.targets_hostile_to_colony()), ids({&d, &c}));
  CHECK_EQ(ids(cache.get_potential_targets_for(a)), ids({&d, &c}));
  CHECK_EQ(ids(cache.get_potential_targets_for(turret)), ids({&d, &c}));
  CHECK_EQ(ids(cache.get_potential_targets_for(d)), ids({&a, &turret}));
  CHECK_THROWS_AS(cache.targets_hostile_to_faction(kNoFaction), std::logic_error);

  // Faction.Notify_RelationKindChanged makes the cache refile the targets of
  // both factions.
  set_relation(*scene.colony, *scene.pirates, 0, FactionRelationKind::Neutral);
  cache.notify_faction_hostility_changed(scene.colony->id, scene.pirates->id);
  CHECK(cache.targets_hostile_to_colony().empty());
  CHECK(cache.targets_hostile_to_faction(scene.pirates->id).empty());
  CHECK(cache.get_potential_targets_for(a).empty());
}

TEST_CASE("a berserk pawn is a target of every faction and of the aggro set, so its allies can list it twice") {
  Scene scene;
  Pawn& a = scene.spawn_pawn("Colonist", scene.colony, {1, 1});
  Pawn& e = scene.spawn_pawn("Colonist", scene.colony, {2, 1});
  Pawn& pirate = scene.spawn_pawn("Pirate", scene.pirates, {3, 1});
  AttackTargetsCache& cache = scene.map->attack_targets_cache();
  CHECK_EQ(ids(cache.get_potential_targets_for(a)), ids({&pirate}));

  e.ai.mind.mental_state.emplace().def = &scene.pack->get<MentalStateDef>("Berserk");
  cache.update_target(e);
  // MentalState_Berserk.ForceHostileTo(Faction) is true for every faction.
  // The colony's set had [pirate] and appends e; the pirates' set had [a e],
  // freed e's slot and takes it back.
  CHECK_EQ(ids(cache.targets_hostile_to_colony()), ids({&pirate, &e}));
  CHECK_EQ(ids(cache.targets_hostile_to_faction(scene.pirates->id)), ids({&a, &e}));
  // GetPotentialTargetsFor(a): the colony's set filtered by HostileTo (the
  // berserk pawn is hostile to everyone), then pawnsInAggroMentalState.
  CHECK_EQ(ids(cache.get_potential_targets_for(a)), ids({&pirate, &e, &e}));
}

TEST_CASE("factionless humanlikes are targets only of factions hostile to factionless humanlikes") {
  Scene scene;
  Faction& salvagers = scene.world.make_faction(&scene.pack->get<FactionDef>("Salvagers"), "Salvagers");
  set_relation(*scene.colony, salvagers, -100, FactionRelationKind::Hostile);
  set_relation(*scene.pirates, salvagers, 0, FactionRelationKind::Neutral);
  Pawn& a = scene.spawn_pawn("Colonist", scene.colony, {1, 1});
  Pawn& wild = scene.spawn_pawn("WildMan", nullptr, {2, 1});
  Building& turret = scene.spawn_building("Turret_MiniTurret", {3, 1}, &salvagers, "Steel");
  AttackTargetsCache& cache = scene.map->attack_targets_cache();
  // GenHostility.HostileTo(Thing, Faction) files the wild man under the
  // Salvagers (FactionDef.hostileToFactionlessHumanlikes) only.
  CHECK_EQ(ids(cache.targets_hostile_to_faction(salvagers.id)), ids({&a, &wild}));
  CHECK_EQ(ids(cache.targets_hostile_to_faction(scene.pirates->id)), ids({&a}));
  CHECK_EQ(ids(cache.targets_hostile_to_colony()), ids({&turret}));
  // The turret finds the wild man in its faction's set and again among the
  // factionless humanlikes; the colonist's faction is not hostile to him.
  CHECK_EQ(ids(cache.get_potential_targets_for(turret)), ids({&a, &wild, &wild}));
  CHECK_EQ(ids(cache.get_potential_targets_for(a)), ids({&turret}));
}
