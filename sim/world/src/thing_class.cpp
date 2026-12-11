#include "rwsim/world/thing_class.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/data/thing_defs.hpp"

namespace rwsim {

namespace {

constexpr std::uint8_t kHolder = static_cast<std::uint8_t>(ThingInterface::kThingHolder);
constexpr std::uint8_t kTarget = static_cast<std::uint8_t>(ThingInterface::kAttackTarget);
constexpr std::uint8_t kCostProvider = static_cast<std::uint8_t>(ThingInterface::kPathFindCostProvider);
constexpr std::uint8_t kGlower = static_cast<std::uint8_t>(ThingInterface::kThingGlower);

// Each row is a class declaration of Assembly-CSharp 1.6.9676 (or, marked, of
// Combat Extended 1.6.7.4.0 for a CE class its ported rules reach): the class,
// its base, and which of the four interfaces it lists. Classes outside the seven
// families, Verse.Explosion, RimWorld.IncineratorSpray (the ethereal thing
// an incinerator's burst spawns) and RimWorld.PawnFlyer (the ethereal thing a
// jump flies its pawn in) are not here (motes, filth, gas, skyfallers,
// blueprints, frames and the like), so make_thing rejects their defs. The
// rows of Combat Extended's classes (CombatExtended.dll 1.6.7.4.0, namespaces
// dropped as ThingDef.thingClass binds them) are the fight's things its pack
// names: CombatExtended.ProjectileCE, a ThingWithComps and no
// Verse.Projectile, with its subclasses; Building_TurretGunCE, a
// Building_Turret and no Building_TurretGun; AmmoThing; Apparel_Shield;
// ExplosionCE, a Verse.Explosion; IncendiaryFuel (a RimWorld.Filth, the only
// filth the sim makes); Smoke, a RimWorld.Gas (the only gas thing); Flare,
// the flare gun's light.
constexpr ThingClass kClasses[] = {
    {"AmmoThing", "ThingWithComps", 0},
    {"AncientHatch", "MapPortal", 0},
    {"Apparel", "ThingWithComps", 0},
    // CombatExtended.Apparel_Shield, a held shield (CE's armor and melee).
    {"Apparel_Shield", "Apparel", 0},
    {"AttachableThing", "ThingWithComps", kGlower},
    {"Beam", "Bullet", 0},
    {"Book", "ThingWithComps", 0},
    {"BroadshieldPack", "Apparel", 0},
    {"Building", "ThingWithComps", 0},
    {"Building_AncientCommsConsole", "Building", 0},
    {"Building_AncientCryptosleepCasket", "Building_CryptosleepCasket", 0},
    {"Building_AncientCryptosleepPod", "Building_AncientCryptosleepCasket", 0},
    {"Building_AncientMechRemains", "Building", 0},
    {"Building_AncientVent", "Building", 0},
    {"Building_ArchonexusCore", "Building", 0},
    {"Building_Art", "Building", 0},
    {"Building_Battery", "Building", 0},
    {"Building_Bed", "Building", 0},
    {"Building_BioferriteGenerator", "Building", 0},
    {"Building_BioferriteHarvester", "Building", 0},
    {"Building_Bookcase", "Building", kHolder},
    {"Building_BurningPowerCell", "Building", 0},
    {"Building_CIWS_CE", "Building_TurretGunCE", 0},
    {"Building_Casket", "Building", kHolder},
    {"Building_CommsConsole", "Building", 0},
    {"Building_Cooler", "Building_TempControl", 0},
    {"Building_CorpseCasket", "Building_Casket", 0},
    {"Building_Crate", "Building_Casket", kGlower},
    {"Building_CryptosleepCasket", "Building_Casket", 0},
    {"Building_Door", "Building", 0},
    {"Building_Electroharvester", "Building", 0},
    {"Building_Enterable", "Building", kHolder},
    {"Building_FermentingBarrel", "Building", 0},
    {"Building_FirefoamPopper", "Building", 0},
    {"Building_FleshSack", "Building_Casket", 0},
    {"Building_FleshmassHeart", "Building", 0},
    {"Building_FrenzyInducer", "Building", 0},
    {"Building_GeneAssembler", "Building", kHolder},
    {"Building_GeneExtractor", "Building_Enterable", 0},
    {"Building_GeothermalVent", "Building", 0},
    {"Building_GibbetCage", "Building_CorpseCasket", 0},
    {"Building_GravEngine", "Building", 0},
    {"Building_Grave", "Building_CorpseCasket", 0},
    {"Building_GrowthVat", "Building_Enterable", 0},
    {"Building_HackableDoor", "Building_SupportedDoor", 0},
    {"Building_Heater", "Building_TempControl", 0},
    {"Building_HoldingPlatform", "Building", kHolder},
    {"Building_JammedDoor", "Building_Door", 0},
    {"Building_KidOutfitStand", "Building_OutfitStand", 0},
    {"Building_LifeSupportUnit", "Building", 0},
    {"Building_MarriageSpot", "Building", 0},
    {"Building_MechCharger", "Building", 0},
    {"Building_MechGestator", "Building_WorkTableAutonomous", 0},
    {"Building_MechRelay", "Building", 0},
    {"Building_MultiTileDoor", "Building_SupportedDoor", 0},
    {"Building_MusicalInstrument", "Building", 0},
    {"Building_NutrientPasteDispenser", "Building", 0},
    {"Building_OrbitalTradeBeacon", "Building", 0},
    {"Building_OutfitStand", "Building", kHolder},
    {"Building_PassengerShuttle", "Building", 0},
    {"Building_PlantGrower", "Building", 0},
    {"Building_PodLauncher", "Building", 0},
    {"Building_PowerSwitch", "Building", 0},
    {"Building_ProximityDetector", "Building", kGlower},
    {"Building_ResearchBench", "Building", 0},
    {"Building_Sarcophagus", "Building_Grave", 0},
    {"Building_ShipComputerCore", "Building", 0},
    {"Building_ShipReactor", "Building", 0},
    {"Building_Skullspike", "Building", 0},
    {"Building_SleepSuppressor", "Building", 0},
    {"Building_SteamGeyser", "Building", 0},
    {"Building_Storage", "Building", 0},
    {"Building_StylingStation", "Building", 0},
    {"Building_SubcoreScanner", "Building_Enterable", 0},
    {"Building_SunLamp", "Building", 0},
    {"Building_SupportedDoor", "Building_Door", 0},
    {"Building_TempControl", "Building", 0},
    {"Building_Throne", "Building", 0},
    {"Building_Trap", "Building", kCostProvider},
    {"Building_TrapDamager", "Building_Trap", 0},
    {"Building_TrapExplosive", "Building_Trap", 0},
    {"Building_TrapReleaseEntity", "Building_Trap", 0},
    {"Building_TrapReleaseHunter", "Building_TrapReleaseEntity", 0},
    {"Building_TrapReleaseWasp", "Building_TrapReleaseEntity", 0},
    {"Building_Turret", "Building", kTarget},
    {"Building_TurretFoam", "Building_TurretGun", 0},
    {"Building_TurretGun", "Building_Turret", 0},
    {"Building_TurretGunCE", "Building_Turret", 0},
    {"Building_TurretRocket", "Building_TurretGun", 0},
    {"Building_VacBarrier", "Building_SupportedDoor", 0},
    {"Building_Vent", "Building_TempControl", 0},
    {"Building_VoidMonolith", "Building", kGlower},
    {"Building_WastepackAtomizer", "Building", 0},
    {"Building_WorkTable", "Building", 0},
    {"Building_WorkTableAutonomous", "Building_WorkTable", kHolder},
    {"Building_WorkTable_HeatPush", "Building_WorkTable", 0},
    {"Bullet", "Projectile", 0},
    {"BulletCE", "ProjectileCE", 0},
    {"CaveExit", "PocketMapExit", 0},
    {"Corpse", "ThingWithComps", kHolder},
    {"Crater", "Building", 0},
    {"DeadPlant", "Plant", 0},
    {"Explosion", "Thing", 0},
    // CombatExtended.ExplosionCE, the explosion GenExplosionCE.DoExplosion spawns.
    {"ExplosionCE", "Explosion", 0},
    {"Fire", "AttachableThing", 0},
    {"FireArrow", "Projectile", 0},
    // CombatExtended.Flare, the burning flare a ProjectileCE_Flare leaves.
    {"Flare", "ThingWithComps", 0},
    {"FloorEtchingRambling", "Building", 0},
    // RimWorld.Gas, the thing a cell's gas was before the gas grid; the sim
    // makes only Combat Extended's Smoke of it.
    {"Gas", "Thing", 0},
    {"GeneSetHolderBase", "ThingWithComps", 0},
    {"Genepack", "GeneSetHolderBase", 0},
    {"HarbingerTree", "Plant", 0},
    {"Hive", "Building", kTarget},
    {"HumanEmbryo", "GeneSetHolderBase", 0},
    {"HumanOvum", "ThingWithComps", 0},
    // CombatExtended.IncendiaryFuel, the burning puddles of CE's incendiaries
    // and chemfuel: a RimWorld.Filth, the only filth the sim makes, so Filth
    // stays outside the table and the row names Thing, Filth's base.
    {"IncendiaryFuel", "Thing", 0},
    {"IncineratorSpray", "Thing", 0},
    {"InsectLairEntrance", "MapPortal", 0},
    {"LaserBeamCE", "BulletCE", 0},
    {"MapPortal", "Building", kHolder},
    {"Mechlink", "ThingWithComps", 0},
    {"Medicine", "ThingWithComps", 0},
    {"Mineable", "Building", 0},
    {"MinifiedThing", "ThingWithComps", kHolder},
    {"MinifiedTree", "MinifiedThing", 0},
    {"Pawn", "ThingWithComps", kTarget | kHolder},
    {"PawnFlyer", "Thing", kHolder},
    {"PitBurrow", "Crater", 0},
    {"PitGate", "MapPortal", 0},
    {"Plant", "ThingWithComps", 0},
    {"Plant_Boomshroom", "Plant", 0},
    {"Plant_Psilocap", "Plant", 0},
    {"PocketMapExit", "MapPortal", 0},
    {"Projectile", "ThingWithComps", 0},
    {"ProjectileCE", "ThingWithComps", 0},
    {"ProjectileCE_BunkerBuster", "ProjectileCE_Explosive", 0},
    {"ProjectileCE_Bursting", "ProjectileCE", 0},
    {"ProjectileCE_CIWS", "ProjectileCE", 0},
    {"ProjectileCE_Explosive", "ProjectileCE", 0},
    {"ProjectileCE_Explosive_RL", "ProjectileCE_Explosive", 0},
    {"ProjectileCE_Flare", "ProjectileCE_Explosive", 0},
    {"ProjectileCE_HeightFuse", "ProjectileCE", 0},
    {"ProjectileCE_SpawnPawnkind", "ProjectileCE", 0},
    {"ProjectileCE_SpawnsThing", "ProjectileCE", 0},
    {"Projectile_DoomsdayRocket", "Projectile", 0},
    {"Projectile_Explosive", "Projectile", 0},
    {"Projectile_FireTrail", "ProjectileCE_Explosive", 0},
    {"Projectile_HellsphereCannon", "Projectile", 0},
    {"Projectile_Liquid", "Projectile", 0},
    {"Projectile_SpawnsPawnZeroAge", "Projectile", 0},
    {"Projectile_SpawnsThing", "Projectile", 0},
    // CombatExtended.Smoke, the black smoke CE's fires make.
    {"Smoke", "Gas", 0},
    {"SmokepopBelt", "Apparel", 0},
    {"Spark", "Projectile", 0},
    {"Thing", "", 0},
    {"ThingWithComps", "Thing", 0},
    {"UnfinishedThing", "ThingWithComps", 0},
    {"UnnaturalCorpse", "Corpse", 0},
    {"Xenogerm", "GeneSetHolderBase", 0},
};

static_assert(std::ranges::is_sorted(kClasses, {}, &ThingClass::name));

constexpr std::size_t kClassCount = std::size(kClasses);
constexpr std::size_t kNoClass = kClassCount;

constexpr std::size_t class_index(std::string_view name) {
  const auto it = std::ranges::lower_bound(kClasses, name, {}, &ThingClass::name);
  return it != std::end(kClasses) && it->name == name ? static_cast<std::size_t>(it - std::begin(kClasses)) : kNoClass;
}

// Each class's base as an index into the table, kNoClass for Verse.Thing, and
// the interface bits a class and its bases declare, worked out once when the
// table compiles so an ancestor walk compares no names but the one asked for.
struct Bases {
  std::array<std::size_t, kClassCount> base{};
  std::array<std::uint8_t, kClassCount> interfaces{};
  bool complete = true;
};

constexpr Bases make_bases() {
  Bases bases;
  for (std::size_t i = 0; i < kClassCount; ++i) {
    bases.base[i] = kClasses[i].base.empty() ? kNoClass : class_index(kClasses[i].base);
    if (!kClasses[i].base.empty() && bases.base[i] == kNoClass) bases.complete = false;
  }
  for (std::size_t i = 0; i < kClassCount; ++i) {
    std::uint8_t mask = 0;
    for (std::size_t c = i; c != kNoClass && bases.complete; c = bases.base[c]) mask |= kClasses[c].declared_interfaces;
    bases.interfaces[i] = mask;
  }
  return bases;
}

constexpr Bases kBases = make_bases();
static_assert(kBases.complete, "every base class is in the table");

// The index of a class in the table; throws std::logic_error for one outside it.
std::size_t require_class_index(std::string_view name) {
  const std::size_t index = class_index(name);
  if (index == kNoClass) throw std::logic_error("thingClass " + std::string(name) + " is not in the class table");
  return index;
}

// The nearest class at or above the class at index for which visit returns true.
template <class F>
const ThingClass* find_ancestor(std::size_t index, F&& visit) {
  for (std::size_t c = index; c != kNoClass; c = kBases.base[c]) {
    if (visit(kClasses[c])) return &kClasses[c];
  }
  return nullptr;
}

// The thing's class: the one make_thing resolved, else its def's by name.
std::size_t class_index_of(const Thing& thing) {
  if (thing.thing_class != nullptr) return static_cast<std::size_t>(thing.thing_class - std::begin(kClasses));
  return require_class_index(thing.def->thing_class);
}

}  // namespace

std::span<const ThingClass> thing_classes() { return kClasses; }

const ThingClass* find_thing_class(std::string_view name) {
  const std::size_t index = class_index(name);
  return index != kNoClass ? &kClasses[index] : nullptr;
}

const ThingClass& thing_class(std::string_view name) { return kClasses[require_class_index(name)]; }

bool is_a(std::string_view class_name, std::string_view ancestor) {
  return find_ancestor(require_class_index(class_name), [&](const ThingClass& c) { return c.name == ancestor; }) !=
         nullptr;
}

bool is_a(const Thing& thing, std::string_view ancestor) {
  return find_ancestor(class_index_of(thing), [&](const ThingClass& c) { return c.name == ancestor; }) != nullptr;
}

bool implements(std::string_view class_name, ThingInterface interface_bit) {
  return (kBases.interfaces[require_class_index(class_name)] & static_cast<std::uint8_t>(interface_bit)) != 0;
}

bool implements(const Thing& thing, ThingInterface interface_bit) {
  return (kBases.interfaces[class_index_of(thing)] & static_cast<std::uint8_t>(interface_bit)) != 0;
}

ThingKind thing_kind_of(std::string_view class_name) {
  constexpr std::pair<std::string_view, ThingKind> kRoots[] = {
      {"Pawn", ThingKind::Pawn}, {"Building", ThingKind::Building}, {"Projectile", ThingKind::Projectile},
      {"Fire", ThingKind::Fire}, {"Corpse", ThingKind::Corpse},     {"Plant", ThingKind::Plant},
      {"Explosion", ThingKind::Explosion},
  };
  ThingKind kind = ThingKind::Item;
  find_ancestor(require_class_index(class_name), [&](const ThingClass& c) {
    for (const auto& [root, root_kind] : kRoots) {
      if (c.name == root) {
        kind = root_kind;
        return true;
      }
    }
    return false;
  });
  return kind;
}

bool has_comp_class(const ThingDef& def, std::string_view comp_class) {
  return std::ranges::any_of(def.comps, [&](const Poly<CompProperties>& comp) {
    return comp != nullptr && comp->comp_class == comp_class;
  });
}

}  // namespace rwsim
