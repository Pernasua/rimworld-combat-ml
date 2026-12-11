#pragma once

// Stable identities. Things, factions and lords are referenced across areas,
// replays and the env API by these numbers, never by pointer value.

#include <cstdint>

namespace rwsim {

// Verse.Thing.thingIDNumber: assigned by World::make in creation order from 0
// (ThingIDMaker.GiveIDTo, UniqueIDsManager.GetNextThingID), never reused.
using ThingId = std::int32_t;
inline constexpr ThingId kNoThing = -1;

// RimWorld.Faction.loadID.
using FactionId = std::int32_t;
inline constexpr FactionId kNoFaction = -1;

// Verse.AI.Group.Lord.loadID.
using LordId = std::int32_t;
inline constexpr LordId kNoLord = -1;

}  // namespace rwsim
