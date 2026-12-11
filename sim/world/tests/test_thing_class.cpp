// The thingClass table against the C# class declarations
// (Assembly-CSharp class headers) and the vanilla pack's thingClass values.

#include <set>
#include <stdexcept>
#include <string>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/thing_class.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::vanilla_pack;

TEST_CASE("every class in the table reaches Verse.Thing through bases in the table") {
  for (const ThingClass& c : thing_classes()) {
    const ThingClass* walk = &c;
    int depth = 0;
    while (!walk->base.empty() && depth < 16) {
      walk = find_thing_class(walk->base);
      REQUIRE(walk != nullptr);
      ++depth;
    }
    CHECK_EQ(std::string(walk->name), std::string("Thing"));
  }
}

TEST_CASE("is_a and implements follow the C# class hierarchy") {
  // Building_TurretFoam : Building_TurretGun : Building_Turret : Building, and
  // Building_Turret declares IAttackTarget.
  CHECK(is_a("Building_TurretFoam", "Building_Turret"));
  CHECK(is_a("Building_TurretFoam", "Building"));
  CHECK(is_a("Building_TurretFoam", "Thing"));
  CHECK(!is_a("Building_Turret", "Building_TurretGun"));
  CHECK(implements("Building_TurretFoam", ThingInterface::kAttackTarget));
  CHECK(!implements("Building_Door", ThingInterface::kAttackTarget));
  // Pawn declares IAttackTarget and IThingHolder; Hive declares IAttackTarget.
  CHECK(implements("Pawn", ThingInterface::kAttackTarget));
  CHECK(implements("Pawn", ThingInterface::kThingHolder));
  CHECK(implements("Hive", ThingInterface::kAttackTarget));
  CHECK(!implements("Hive", ThingInterface::kThingHolder));
  // Building_Trap declares IPathFindCostProvider; Building_TrapDamager inherits it.
  CHECK(implements("Building_TrapDamager", ThingInterface::kPathFindCostProvider));
  CHECK(!implements("Building_Turret", ThingInterface::kPathFindCostProvider));
  // Corpse and MinifiedThing hold a thing; UnnaturalCorpse derives from Corpse.
  CHECK(implements("Corpse", ThingInterface::kThingHolder));
  CHECK(implements("MinifiedThing", ThingInterface::kThingHolder));
  CHECK(is_a("UnnaturalCorpse", "Corpse"));
  CHECK(!implements("Thing", ThingInterface::kAttackTarget));
  // AttachableThing declares IThingGlower and Fire inherits it, as do
  // Building_Crate, Building_ProximityDetector and Building_VoidMonolith.
  CHECK(implements("Fire", ThingInterface::kThingGlower));
  CHECK(implements("Building_Crate", ThingInterface::kThingGlower));
  CHECK(implements("Building_ProximityDetector", ThingInterface::kThingGlower));
  CHECK(implements("Building_VoidMonolith", ThingInterface::kThingGlower));
  CHECK(!implements("Building", ThingInterface::kThingGlower));
  CHECK(!implements("Plant", ThingInterface::kThingGlower));
}

TEST_CASE("thing_kind_of names the nearest family root") {
  CHECK(thing_kind_of("Pawn") == ThingKind::Pawn);
  CHECK(thing_kind_of("Building_TurretGun") == ThingKind::Building);
  CHECK(thing_kind_of("Mineable") == ThingKind::Building);
  CHECK(thing_kind_of("Hive") == ThingKind::Building);
  CHECK(thing_kind_of("Bullet") == ThingKind::Projectile);
  CHECK(thing_kind_of("Fire") == ThingKind::Fire);
  CHECK(thing_kind_of("UnnaturalCorpse") == ThingKind::Corpse);
  CHECK(thing_kind_of("Plant") == ThingKind::Plant);
  CHECK(thing_kind_of("Apparel") == ThingKind::Item);
  CHECK(thing_kind_of("ThingWithComps") == ThingKind::Item);
  CHECK(thing_kind_of("Thing") == ThingKind::Item);
}

TEST_CASE("a class outside the table is a defect") {
  CHECK(find_thing_class("Filth") == nullptr);
  CHECK_THROWS_AS(thing_class("Filth"), std::logic_error);
  CHECK_THROWS_AS(is_a("Filth", "Thing"), std::logic_error);
  CHECK_THROWS_AS(thing_kind_of("Filth"), std::logic_error);
}

TEST_CASE("every vanilla def outside motes, filth and ethereal things names a class in the table") {
  // The five classes left out are listed in docs/ARCHITECTURE.md (Deferred
  // (world)): drop pods in flight, ground spawners, delayed effecters and
  // emergers, and the mech shield.
  std::set<std::string> missing;
  for (const ThingDef& def : vanilla_pack()->defs<ThingDef>()) {
    if (def.category == ThingCategory::Mote || def.category == ThingCategory::Filth ||
        def.category == ThingCategory::Ethereal) {
      continue;
    }
    if (find_thing_class(def.thing_class) == nullptr) missing.insert(def.thing_class);
  }
  const std::set<std::string> expected{"ActiveTransporter", "BuildingGroundSpawner", "DelayedEffecterSpawner",
                                       "DelayedMetalhorrorEmerger", "MechShield"};
  CHECK(missing == expected);
}

TEST_CASE("a made thing keeps its thingClass's entry, and a thing made otherwise is looked up by name") {
  world_test::Scene scene;
  // Core Weapons_Turrets.xml: the mini-turret is a Building_TurretGun, which
  // declares IAttackTarget through Building_Turret.
  Thing& turret = scene.make("Turret_MiniTurret", "Steel");
  REQUIRE(turret.thing_class != nullptr);
  CHECK(turret.thing_class == find_thing_class("Building_TurretGun"));
  CHECK(is_a(turret, "Building_Turret"));
  CHECK(!is_a(turret, "Pawn"));
  CHECK(implements(turret, ThingInterface::kAttackTarget));
  Pawn& pawn = scene.make_pawn("Colonist", scene.colony);
  CHECK(pawn.thing_class == find_thing_class("Pawn"));
  CHECK(implements(pawn, ThingInterface::kThingHolder));
  // The World lists its pawns in creation order beside the thing table.
  REQUIRE(scene.world.pawns().size() == 1u);
  CHECK(scene.world.pawns().front() == &pawn);
  // A Thing the test fills in by hand has no entry: its def's class answers.
  Thing loose;
  loose.def = turret.def;
  CHECK(loose.thing_class == nullptr);
  CHECK(is_a(loose, "Building_Turret"));
  CHECK(implements(loose, ThingInterface::kAttackTarget));
}
