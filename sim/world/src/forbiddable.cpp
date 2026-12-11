#include "rwsim/world/forbiddable.hpp"

#include <algorithm>
#include <stdexcept>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

bool has_forbiddable(const ThingDef& def) {
  return std::ranges::any_of(def.comps, [](const Poly<CompProperties>& comp) {
    return comp != nullptr && comp->class_name == "CompProperties_Forbiddable";
  });
}

void set_forbidden(Thing& thing, bool value) {
  if (thing.def == nullptr || !has_forbiddable(*thing.def)) return;
  if (thing.forbidden == value) return;
  thing.forbidden = value;
  if (thing.spawned && thing.def->is_door()) thing.map->reachability().clear_cache();
}

bool cares_about_forbidden(const Pawn& pawn, bool bypass_drafted_check) {
  if (pawn.host_faction != kNoFaction) return false;
  if (!bypass_drafted_check && pawn.drafted) return false;
  if (pawn.in_mental_state()) return false;
  return true;
}

namespace {

// Thing.IsForbidden(Faction): only the player's faction minds the flag.
bool forbidden_to_faction(const World& world, const Thing& thing, FactionId faction) {
  if (faction == kNoFaction) return false;
  const Faction* player = world.player_faction();
  if (player == nullptr || faction != player->id) return false;
  return thing.forbidden;
}

// Thing.SpawnedParentOrMe: the outermost spawned holder, else the thing.
const Thing* spawned_parent_or_me(const Thing& thing) {
  for (const Thing* holder = thing.holder; holder != nullptr; holder = holder->holder) {
    if (holder->spawned) return holder;
  }
  return &thing;
}

}  // namespace

bool is_forbidden_to_pass(const World& world, const Building& door, const Pawn& pawn) {
  return cares_about_forbidden(pawn, true) && forbidden_to_faction(world, door, pawn.faction);
}

bool thing_is_forbidden(const World& world, const Thing& thing, const Pawn& pawn) {
  if (!cares_about_forbidden(pawn)) return false;
  if ((thing.spawned || spawned_parent_or_me(thing) != &pawn) && world.listener != nullptr &&
      world.listener->cell_is_forbidden(world, thing.position_held(), pawn)) {
    return true;
  }
  return forbidden_to_faction(world, thing, pawn.faction) || forbidden_to_faction(world, thing, pawn.host_faction);
}

void set_forbidden_if_outside_home_area(Thing& thing) {
  if (!thing.spawned) throw std::logic_error("SetForbiddenIfOutsideHomeArea unspawned thing " + describe(thing));
  set_forbidden(thing, true);
}

}  // namespace rwsim
