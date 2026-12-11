#pragma once

// RimWorld.ApparelUtility's compatibility of two apparel defs on a body,
// shared by the pawn generator's gear and a fight's Pawn_ApparelTracker.Wear
// (Combat Extended's gas mask).

#include <vector>

namespace rwsim {

class DataPack;
struct BodyDef;
struct BodyPartGroupDef;
struct ThingDef;

// The body part groups some apparel def of the pack covers, in def order
// (ApparelUtility's relevant groups for the interference test).
std::vector<const BodyPartGroupDef*> relevant_apparel_groups(const DataPack& pack);
// ApparelUtility.CanWearTogether on the body: no shared layer, or neither
// covers a group the other's parts interfere with (the relevant groups of
// the body's parts in one of its groups).
bool can_wear_together(const ThingDef& a, const ThingDef& b, const BodyDef& body,
                       const std::vector<const BodyPartGroupDef*>& relevant_groups);
bool can_wear_together(const DataPack& pack, const ThingDef& a, const ThingDef& b, const BodyDef& body);

}  // namespace rwsim
