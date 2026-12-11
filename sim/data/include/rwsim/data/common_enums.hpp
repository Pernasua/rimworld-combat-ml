#pragma once

// Game enums that defs and runtime state share, in C# declaration order so the
// numeric values match the game's.

#include "rwsim/data/enum_util.hpp"

namespace rwsim {

// RimWorld.QualityCategory.
RWSIM_ENUM(QualityCategory, Awful, Poor, Normal, Good, Excellent, Masterwork, Legendary)
// Verse.Gender.
RWSIM_ENUM(Gender, None, Male, Female)
// RimWorld.Passion.
RWSIM_ENUM(Passion, None, Minor, Major)
// Verse.Intelligence.
RWSIM_ENUM(Intelligence, Animal, ToolUser, Humanlike)
// Verse.Danger.
RWSIM_ENUM(Danger, Unspecified, None, Some, Deadly)
// Verse.AI.LocomotionUrgency.
RWSIM_ENUM(LocomotionUrgency, None, Amble, Walk, Jog, Sprint)
// Verse.AI.PathEndMode.
RWSIM_ENUM(PathEndMode, None, OnCell, Touch, ClosestTouch, InteractionCell)
// RimWorld.FactionRelationKind.
RWSIM_ENUM(FactionRelationKind, Hostile, Neutral, Ally)
// Verse.PawnHealthState.
RWSIM_ENUM(PawnHealthState, Dead, Down, Mobile)
// Verse.ThingCategory.
RWSIM_ENUM(ThingCategory, None, Pawn, Item, Building, Plant, Projectile, Filth, Gas, Attachment, Mote, Ethereal,
           PsychicEmitter)
// Verse.TickerType.
RWSIM_ENUM(TickerType, Never, Normal, Rare, Long)
// Verse.AltitudeLayer; _Count is the game's own last entry.
RWSIM_ENUM(AltitudeLayer, BelowTerrain, TerrainEdges, Terrain, TerrainScatter, Floor, Conduits, FloorCoverings,
           FloorEmplacement, Filth, Zone, SmallWire, LowPlant, MoteLow, Shadows, DoorMoveable, Building,
           BuildingBelowTop, BuildingOnTop, Item, ItemImportant, LayingPawn, PawnRope, Projectile, Pawn, PawnUnused,
           PawnState, Blueprint, MoteOverheadLow, MoteOverhead, Gas, Skyfaller, Weather, LightingOverlay, VisEffects,
           FogOfWar, Darkness, WorldClipper, Silhouettes, MapDataOverlay, MetaOverlays, _Count)
// Verse.Traversability.
RWSIM_ENUM(Traversability, Standable, PassThroughOnly, Impassable)
// Verse.EquipmentType.
RWSIM_ENUM(EquipmentType, None, Primary)
// RimWorld.TechLevel.
RWSIM_ENUM(TechLevel, Undefined, Animal, Neolithic, Medieval, Industrial, Spacer, Ultra, Archotech)
// Verse.FillCategory.
RWSIM_ENUM(FillCategory, None, Partial, Full)
// Verse.SurfaceType.
RWSIM_ENUM(SurfaceType, None, Item, Eat)
// Verse.VerbCategory.
RWSIM_ENUM(VerbCategory, Undefined, BeatFire, Ignite, Misc)
// RimWorld.DrugCategory.
RWSIM_ENUM(DrugCategory, None, Medical, Social, Hard, Any)
// RimWorld.MentalBreakIntensity.
RWSIM_ENUM(MentalBreakIntensity, None, Minor, Major, Extreme)
// RimWorld.BackstorySlot.
RWSIM_ENUM(BackstorySlot, Childhood, Adulthood)
// RimWorld.Tradeability.
RWSIM_ENUM(Tradeability, None, Sellable, Buyable, All)
// Verse.CheckJobOverrideOnDamageMode.
RWSIM_ENUM(CheckJobOverrideOnDamageMode, Never, OnlyIfInstigatorNotJobTarget, Always)
// Verse.DestroyMode: world's destroy takes it, and CompProperties_DestroyAfterDelay binds it.
RWSIM_ENUM(DestroyMode, Vanish, WillReplace, KillFinalize, KillFinalizeLeavingsOnly, Deconstruct, FailConstruction,
           Cancel, Refund, QuestLogic)
// Verse.AI.ThinkTreeDutyHook.
RWSIM_ENUM(ThinkTreeDutyHook, None, HighPriority, MediumPriority)
// RimWorld.RandomSocialMode.
RWSIM_ENUM(RandomSocialMode, Off, Quiet, Normal, SuperActive)
// Verse.MentalStateCategory.
RWSIM_ENUM(MentalStateCategory, Undefined, Aggro, Malicious, Misc)
// Verse.Favorability.
RWSIM_ENUM(Favorability, VeryBad, Bad, Neutral, Good, VeryGood)
// Verse.TerrainDef.TerrainEdgeType.
RWSIM_ENUM(TerrainEdgeType, Hard, Fade, FadeRough, Water)
// Verse.TerrainDef.TerrainCategoryType.
RWSIM_ENUM(TerrainCategoryType, Misc, Soil, Stone, Sand)
// Verse.WaterBodyType.
RWSIM_ENUM(WaterBodyType, None, Freshwater, Saltwater, Other)

// RimWorld.FoodTypeFlags (flags). The composite names are the game's own
// constants, so XML such as <foodType>OmnivoreHuman</foodType> parses directly.
enum class FoodTypeFlags : std::uint32_t {
  None = 0,
  VegetableOrFruit = 1,
  Meat = 2,
  Fluid = 4,
  Corpse = 8,
  Seed = 0x10,
  AnimalProduct = 0x20,
  Plant = 0x40,
  Tree = 0x80,
  Meal = 0x100,
  Processed = 0x200,
  Liquor = 0x400,
  Kibble = 0x800,
  Fungus = 0x1001,
  VegetarianAnimal = 0x1F11,
  VegetarianRoughAnimal = 0x1F51,
  CarnivoreAnimal = 0xB0A,
  CarnivoreAnimalStrict = 0xA,
  OmnivoreAnimal = 0x1F1B,
  OmnivoreRoughAnimal = 0x1F5B,
  DendrovoreAnimal = 0x1A91,
  OvivoreAnimal = 0xB20,
  OmnivoreHuman = 0x1F3F,
};
inline std::span<const EnumEntry> enum_entries(FoodTypeFlags) {
  static const std::vector<EnumEntry> entries{
      {"None", 0},                       {"VegetableOrFruit", 1},      {"Meat", 2},
      {"Fluid", 4},                      {"Corpse", 8},                {"Seed", 0x10},
      {"AnimalProduct", 0x20},           {"Plant", 0x40},              {"Tree", 0x80},
      {"Meal", 0x100},                   {"Processed", 0x200},         {"Liquor", 0x400},
      {"Kibble", 0x800},                 {"Fungus", 0x1001},           {"VegetarianAnimal", 0x1F11},
      {"VegetarianRoughAnimal", 0x1F51}, {"CarnivoreAnimal", 0xB0A},   {"CarnivoreAnimalStrict", 0xA},
      {"OmnivoreAnimal", 0x1F1B},        {"OmnivoreRoughAnimal", 0x1F5B}, {"DendrovoreAnimal", 0x1A91},
      {"OvivoreAnimal", 0xB20},          {"OmnivoreHuman", 0x1F3F}};
  return entries;
}
RWSIM_FLAGS_OPERATORS(FoodTypeFlags)

// Verse.DevelopmentalStage (flags).
enum class DevelopmentalStage : std::uint8_t { None = 0, Newborn = 1, Baby = 2, Child = 4, Adult = 8 };
inline std::span<const EnumEntry> enum_entries(DevelopmentalStage) {
  static const std::vector<EnumEntry> entries{{"None", 0}, {"Newborn", 1}, {"Baby", 2}, {"Child", 4}, {"Adult", 8}};
  return entries;
}
RWSIM_FLAGS_OPERATORS(DevelopmentalStage)

// Verse.WorkTags (flags). The game skips the value 1.
enum class WorkTags : std::uint32_t {
  None = 0,
  ManualDumb = 1 << 1,
  ManualSkilled = 1 << 2,
  Violent = 1 << 3,
  Caring = 1 << 4,
  Social = 1 << 5,
  Commoner = 1 << 6,
  Intellectual = 1 << 7,
  Animals = 1 << 8,
  Artistic = 1 << 9,
  Crafting = 1 << 10,
  Cooking = 1 << 11,
  Firefighting = 1 << 12,
  Cleaning = 1 << 13,
  Hauling = 1 << 14,
  PlantWork = 1 << 15,
  Mining = 1 << 16,
  Hunting = 1 << 17,
  Constructing = 1 << 18,
  Shooting = 1 << 19,
  AllWork = 1 << 20,
};
inline std::span<const EnumEntry> enum_entries(WorkTags) {
  static const std::vector<EnumEntry> entries{
      {"None", 0},           {"ManualDumb", 1 << 1},   {"ManualSkilled", 1 << 2}, {"Violent", 1 << 3},
      {"Caring", 1 << 4},    {"Social", 1 << 5},       {"Commoner", 1 << 6},      {"Intellectual", 1 << 7},
      {"Animals", 1 << 8},   {"Artistic", 1 << 9},     {"Crafting", 1 << 10},     {"Cooking", 1 << 11},
      {"Firefighting", 1 << 12}, {"Cleaning", 1 << 13}, {"Hauling", 1 << 14},     {"PlantWork", 1 << 15},
      {"Mining", 1 << 16},   {"Hunting", 1 << 17},     {"Constructing", 1 << 18}, {"Shooting", 1 << 19},
      {"AllWork", 1 << 20}};
  return entries;
}
RWSIM_FLAGS_OPERATORS(WorkTags)

// RimWorld.FilthSourceFlags (flags).
enum class FilthSourceFlags : std::uint8_t { None = 0, Terrain = 1, Natural = 2, Unnatural = 4, Pawn = 8, Any = 0xF };
inline std::span<const EnumEntry> enum_entries(FilthSourceFlags) {
  static const std::vector<EnumEntry> entries{{"None", 0},      {"Terrain", 1}, {"Natural", 2},
                                              {"Unnatural", 4}, {"Pawn", 8},    {"Any", 0xF}};
  return entries;
}
RWSIM_FLAGS_OPERATORS(FilthSourceFlags)

// Verse.GasType: explicit values, each gas owning eight bits of the gas grid.
enum class GasType : std::uint8_t { BlindSmoke = 0, ToxGas = 8, RotStink = 16, DeadlifeDust = 24 };
inline std::span<const EnumEntry> enum_entries(GasType) {
  static const std::vector<EnumEntry> entries{{"BlindSmoke", 0}, {"ToxGas", 8}, {"RotStink", 16}, {"DeadlifeDust", 24}};
  return entries;
}

}  // namespace rwsim
