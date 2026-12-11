#include "rwsim/world/thing_request.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim {

namespace {

using G = ThingRequestGroup;

static_assert(kThingRequestGroupCount == 82, "Verse.ThingRequestGroup has 82 members");

// The groups that pawns, buildings, weapons, apparel, medicine, corpses, fire,
// doors, turrets, projectile shields and pathing read (medicine: the tend
// order's HealthAIUtility.FindBestMedicine and Combat Extended's
// Stabilization_Utility). ThingHolder
// (MapPawns.AllPawnsUnspawned walks it) is deferred. The other groups serve
// systems outside a fight (hauling, work, plants, food, rooms, power, the UI;
// the Projectile group only feeds CompressibilityDecider's save compression)
// and are out of scope.
constexpr ThingRequestGroup kSupported[] = {
    G::Undefined, G::Nothing, G::Everything, G::Corpse, G::BuildingArtificial, G::BuildingFrame,
    G::Pawn, G::Medicine, G::AttackTarget, G::Weapon, G::Apparel, G::Shell, G::Fire,
    G::AlwaysFlee, G::ProjectileInterceptor, G::Chunk, G::MapPortal, G::Door, G::CostProvider,
};

static_assert(std::ranges::is_sorted(kSupported));

bool contains_category(const ThingDef& def, std::string_view category) {
  return std::ranges::any_of(def.thing_categories, [&](const std::string& name) { return name == category; });
}

[[noreturn]] void throw_unsupported(ThingRequestGroup group) {
  const bool deferred = group == G::ThingHolder;
  throw std::logic_error("ThingRequestGroup " + enum_name(group) + (deferred ? " is deferred" : " is out of scope"));
}

}  // namespace

std::span<const ThingRequestGroup> supported_thing_request_groups() { return kSupported; }

void require_supported(ThingRequestGroup group) {
  if (!std::ranges::binary_search(kSupported, group)) throw_unsupported(group);
}

bool includes(ThingRequestGroup group, const ThingDef& def) {
  switch (group) {
    case G::Undefined:
    case G::Nothing:
      return false;
    case G::Everything:
      return true;
    case G::Corpse:
      return is_a(def.thing_class, "Corpse");
    case G::BuildingArtificial:
      // ThingDef.IsBuildingArtificial.
      return (def.category == ThingCategory::Building || def.is_frame()) &&
             (!def.building || (!def.building->is_natural_rock && !def.building->is_resource_rock));
    case G::BuildingFrame:
      return def.is_frame();
    case G::Pawn:
      return def.category == ThingCategory::Pawn;
    case G::Medicine:
      return def.is_medicine();
    case G::AttackTarget:
      return implements(def.thing_class, ThingInterface::kAttackTarget);
    case G::Weapon:
      return def.is_weapon();
    case G::Apparel:
      return def.is_apparel();
    case G::Shell:
      // ThingDef.IsShell.
      return def.projectile_when_loaded != nullptr;
    case G::Fire:
      return is_a(def.thing_class, "Fire");
    case G::AlwaysFlee:
      return def.always_flee;
    case G::ProjectileInterceptor:
      // ThingDef.HasAssignableCompFrom(CompProjectileInterceptor): every
      // vanilla comp of that class or a subclass has its properties class.
      return def.comp_properties<CompProperties_ProjectileInterceptor>() != nullptr;
    case G::Chunk:
      // ThingCategoryDefOf.Chunks and StoneChunks.
      return contains_category(def, "Chunks") || contains_category(def, "StoneChunks");
    case G::MapPortal:
      return is_a(def.thing_class, "MapPortal");
    case G::Door:
      return def.is_door();
    case G::CostProvider:
      return implements(def.thing_class, ThingInterface::kPathFindCostProvider);
    default:
      throw_unsupported(group);
  }
}

bool store_in_region(ThingRequestGroup group) {
  switch (group) {
    case G::Everything:
    case G::HaulableEver:
    case G::HaulableAlways:
    case G::FoodSource:
    case G::MechCharger:
    case G::FoodSourceNotPlantOrTree:
    case G::Corpse:
    case G::Blueprint:
    case G::BuildingArtificial:
    case G::BuildingFrame:
    case G::Pawn:
    case G::PotentialBillGiver:
    case G::Medicine:
    case G::Filth:
    case G::AttackTarget:
    case G::Weapon:
    case G::Apparel:
    case G::Refuelable:
    case G::HaulableEverOrMinifiable:
    case G::Drug:
    case G::Shell:
    case G::HarvestablePlant:
    case G::Fire:
    case G::Plant:
    case G::NonStumpPlant:
    case G::Bed:
    case G::Chunk:
    case G::Seed:
    case G::WasteProducer:
    case G::Book:
    case G::PsychicRitualSpot:
    case G::EntityHolder:
    case G::PassengerShuttle:
    case G::Fish:
      return true;
    default:
      return false;
  }
}

}  // namespace rwsim
