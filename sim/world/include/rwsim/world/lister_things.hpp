#pragma once

// Verse.ListerThings: the spawned things by def and by request group, in the
// order they were added. The map's global lister holds every spawned thing;
// a region's (Region.ListerThings, ListerThingsUse.Region) holds the things
// RegionListersUpdater registers in it, and only the groups that
// ThingRequestGroupUtility.StoreInRegion keeps there. Only the groups whose
// Includes is ported (thing_request.hpp) keep a list.

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/thing_request.hpp"

namespace rwsim {

struct Thing;

// Verse.ListerThingsUse.
enum class ListerThingsUse : std::uint8_t { Global, Region };

class ListerThings {
 public:
  explicit ListerThings(ListerThingsUse use = ListerThingsUse::Global) : use_(use) {}

  ListerThingsUse use() const { return use_; }

  // ListerThings.Add and Remove; nothing for a thing ListerThings.EverListable
  // turns away (motes, which make_thing cannot create, and a region's
  // projectiles).
  void add(Thing& thing);
  void remove(Thing& thing);
  // ListerThings.Contains: the thing is in AllThings.
  bool contains(const Thing& thing) const;
  // ListerThings.Clear.
  void clear();

  // ListerThings.AllThings, the Everything group.
  const std::vector<Thing*>& all_things() const { return group_list(ThingRequestGroup::Everything); }
  // ListerThings.ThingsOfDef; the MinifiedThing def throws std::logic_error,
  // where the game logs an error.
  const std::vector<Thing*>& things_of_def(const ThingDef* def) const;
  // ListerThings.AnyThingWithDef.
  bool any_thing_with_def(const ThingDef* def) const;
  // ListerThings.ThingsInGroup and ThingsMatching: an undefined request throws
  // std::logic_error like the game's InvalidOperationException, and so does a
  // group whose Includes is not ported. A region's lister throws for a group
  // that is never stored in regions, where the game logs an error and gives
  // an empty list.
  const std::vector<Thing*>& things_in_group(ThingRequestGroup group) const {
    return things_matching(ThingRequest::for_group(group));
  }
  const std::vector<Thing*>& things_matching(const ThingRequest& request) const;

 private:
  const std::vector<Thing*>& group_list(ThingRequestGroup group) const {
    return lists_by_group_[static_cast<std::size_t>(group)];
  }

  // ListerThings.EverListable and GroupIncludes for this lister's use.
  bool stores(ThingRequestGroup group) const;

  ListerThingsUse use_;
  // Looked up by def, never iterated.
  std::unordered_map<const ThingDef*, std::vector<Thing*>> lists_by_def_;
  std::array<std::vector<Thing*>, kThingRequestGroupCount> lists_by_group_;
  std::vector<Thing*> empty_;
};

}  // namespace rwsim
