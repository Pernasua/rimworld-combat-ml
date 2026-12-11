#pragma once

// The C# classes that ThingDef.thingClass names, with their bases and the
// interfaces the world area tests. The simulator has no C++ class per
// thingClass: where the game tests a thing with `is`, the simulator asks this
// table. It holds the classes of the item, pawn, building, projectile, fire,
// corpse and plant families that the vanilla pack names, with their ancestors,
// Verse.Explosion, RimWorld.IncineratorSpray and RimWorld.PawnFlyer, and the
// Combat Extended classes of a fight's things (projectiles, turrets,
// ammunition, shields) that its overlay pack names.
// Nor does it make ThingComp instances: where the game looks a comp up by its
// class, the simulator asks the def (has_comp_class).

#include <cstdint>
#include <span>
#include <string_view>

#include "rwsim/world/thing.hpp"

namespace rwsim {

enum class ThingInterface : std::uint8_t {
  // Verse.IThingHolder.
  kThingHolder = 1,
  // Verse.AI.IAttackTarget.
  kAttackTarget = 2,
  // Verse.IPathFindCostProvider.
  kPathFindCostProvider = 4,
  // Verse.IThingGlower.
  kThingGlower = 8,
};

struct ThingClass {
  std::string_view name;
  // The base class; empty for Verse.Thing.
  std::string_view base;
  // The ThingInterface bits this class adds to those of its bases.
  std::uint8_t declared_interfaces = 0;
};

// Every class in the table, sorted by name.
std::span<const ThingClass> thing_classes();
// Null for a class outside the table.
const ThingClass* find_thing_class(std::string_view name);
// Throws std::logic_error for a class outside the table.
const ThingClass& thing_class(std::string_view name);

// typeof(ancestor).IsAssignableFrom(class): the class is the ancestor or
// derives from it. Throws for a class outside the table.
bool is_a(std::string_view class_name, std::string_view ancestor);
bool is_a(const Thing& thing, std::string_view ancestor);
// Whether the class or one of its bases implements the interface.
bool implements(std::string_view class_name, ThingInterface interface_bit);
bool implements(const Thing& thing, ThingInterface interface_bit);
// The family of the nearest ancestor among Pawn, Building, Projectile, Fire,
// Corpse, Plant and Explosion; Item for the rest of the table.
ThingKind thing_kind_of(std::string_view class_name);

// ThingDef.HasComp(Type): one of the def's comps has exactly this compClass.
bool has_comp_class(const ThingDef& def, std::string_view comp_class);

}  // namespace rwsim
