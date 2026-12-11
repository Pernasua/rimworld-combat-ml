#pragma once

// RimWorld.Building_OutfitStand (Odyssey's outfit stand and its
// Building_KidOutfitStand subclass): a building whose innerContainer holds
// one outfit, apparel that can all be worn together on a human body plus at
// most one weapon, which a pawn swaps for what it wears in one
// UseOutfitStand job (ai/gear.hpp). Building::outfit_stand (thing.hpp) holds
// the container and the storage settings a fight can have. The stand's
// storage group, hauling, beauty and graphics are outside a fight.

#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/types.hpp"

namespace rwsim {

class DataPack;
class Map;
class World;
struct Building;
struct Thing;
struct ThingDef;
struct ThingFilter;

// Whether the thing is a Building_OutfitStand (the class or a subclass).
bool is_outfit_stand(const Thing& thing);
// The outfit stand that is the cell's edifice, null for none.
Building* outfit_stand_at(const Map& map, Cell cell);

// ThingDef.IsWithinCategory: one of the def's thingCategories is the named
// ThingCategoryDef or has it among its parents.
bool def_within_category(const DataPack& pack, const ThingDef& def, std::string_view category);

// ThingFilter.Allows(Thing) for gear and items a fight places or stores, all
// of whose terms read the def: the def, then the special filters to disallow. The hit point and quality ranges
// stay at every value (no def sets them). AllowChildOnlyApparel and
// AllowAdultOnlyApparel match apparel whose developmentalStageFilter is
// exactly Child or Adult, within their Apparel parent category; the corpse
// filters match no item. Any other special filter throws std::logic_error:
// SpecialThingFilterDef is not bound.
bool filter_allows(const DataPack& pack, const ThingFilter& filter, const ThingDef& def);

// Building_OutfitStand.HeldWeapon: the first held thing that is a weapon and
// not apparel (holdingWeaponCached), null for none.
Thing* stand_held_weapon(const Building& stand);
// Building_OutfitStand.HasRoomForApparelOfDef: the apparel def can be worn on
// a human body (BodyDefOf.Human) together with every held apparel.
bool stand_has_room_for_apparel(const DataPack& pack, const Building& stand, const ThingDef& apparel);
// Building_OutfitStand.CanEverStoreThing: the stand def's fixedStorageSettings
// accept the def.
bool stand_can_ever_store(const DataPack& pack, const ThingDef& stand, const ThingDef& def);
// StorageSettings.AllowedToAccept of a stand's settings (GetStoreSettings):
// the stand def's defaultStorageSettings filter (copied at PostMake) with the
// allowed categories (OutfitStandState::allowed_categories) set allowed, then
// the parent's fixedStorageSettings.
bool stand_settings_allow(const DataPack& pack, const ThingDef& stand, const std::vector<std::string>& allowed_categories,
                          const ThingDef& def);
// IHaulDestination.Accepts: apparel the settings allow that the stand holds
// already or has room for; a weapon the settings allow while the stand holds
// no weapon (or holds this one); nothing else.
bool stand_accepts(const DataPack& pack, const Building& stand, const Thing& thing);

// ThingOwner.TryAdd into the stand's innerContainer (AddApparel,
// TryAddHeldWeapon): an unspawned thing no one holds. A weapon while the
// stand holds one throws std::logic_error (TryAddHeldWeapon's refusal, which
// no caller reaches).
void stand_add(Building& stand, Thing& thing);
// ThingOwner.Remove from the stand's innerContainer (RemoveApparel,
// RemoveHeldWeapon); throws std::logic_error for a thing it does not hold.
void stand_remove(Building& stand, Thing& thing);
// ThingOwner.TryDropAll(pos, map, Near) of Building_OutfitStand.DeSpawn and
// Notify_MinifiedThingAboutToBeDestroyed: each held thing, first to last, is
// dropped near the cell; a thing no cell takes stays held.
void stand_drop_all(World& world, Building& stand, Cell pos);

}  // namespace rwsim
