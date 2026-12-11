#pragma once

// Verse.ThingRequestGroup and Verse.ThingRequest. Includes
// (ThingListGroupHelper.Includes) is ported for the groups the combat systems
// read; the others throw (thing_request.cpp says which are deferred and which
// are out of scope), so ListerThings keeps no list for them.

#include <span>

#include "rwsim/data/def_fwd.hpp"
#include "rwsim/data/enum_util.hpp"

namespace rwsim {

// The C# declaration order: the values index ListerThings' group lists.
RWSIM_ENUM(ThingRequestGroup, Undefined, Nothing, Everything, HaulableEver, HaulableAlways, FoodSource, MechCharger,
           FoodSourceNotPlantOrTree, Corpse, Blueprint, BuildingArtificial, BuildingFrame, Pawn, PotentialBillGiver,
           Medicine, Filth, AttackTarget, Weapon, Apparel, Refuelable, Styleable, HaulableEverOrMinifiable, Drug, Shell,
           HarvestablePlant, Fire, Bed, Plant, NonStumpPlant, WasteProducer, Book, HoldingPlatformTarget,
           PsychicRitualSpot, EntityHolder, SubstructureFootprint, PassengerShuttle, Fish, Construction, HasGUIOverlay,
           MinifiedThing, Grave, Art, ThingHolder, ActiveTransporter, Transporter, LongRangeMineralScanner, AffectsSky,
           WindSource, AlwaysFlee, ResearchBench, Facility, AffectedByFacilities, CreatesInfestations,
           WithCustomRectForSelector, ProjectileInterceptor, ConditionCauser, MusicalInstrument, MusicSource, Throne,
           FoodDispenser, Projectile, Chunk, MeditationFocus, Seed, DryadSpawner, Studiable, Suppressable, ActionDelay,
           MechGestator, GenepackHolder, Dissolving, SubcoreScanner, BossgroupCaller, WakeUpDormant, Atomizer,
           PowerTrader, MapPortal, BuildingGroundSpawner, Hackable, Door, CostProvider, ApparelSource)

inline constexpr int kThingRequestGroupCount = static_cast<int>(ThingRequestGroup::ApparelSource) + 1;

// Verse.ThingRequest: one def, or a group when singleDef is null.
struct ThingRequest {
  const ThingDef* single_def = nullptr;
  ThingRequestGroup group = ThingRequestGroup::Undefined;

  // ThingRequest.ForDef and ForGroup.
  static ThingRequest for_def(const ThingDef* def) { return {def, ThingRequestGroup::Undefined}; }
  static ThingRequest for_group(ThingRequestGroup group) { return {nullptr, group}; }
  // ThingRequest.IsUndefined.
  bool is_undefined() const { return single_def == nullptr && group == ThingRequestGroup::Undefined; }
};

// The groups whose Includes is ported, in declaration order.
std::span<const ThingRequestGroup> supported_thing_request_groups();
// Throws std::logic_error naming the group when it is not supported.
void require_supported(ThingRequestGroup group);

// ThingListGroupHelper.Includes. Throws std::logic_error for a group outside
// supported_thing_request_groups().
bool includes(ThingRequestGroup group, const ThingDef& def);

// ThingRequestGroupUtility.StoreInRegion: whether a region's lister keeps the
// group (for every group, ported or not).
bool store_in_region(ThingRequestGroup group);

}  // namespace rwsim
