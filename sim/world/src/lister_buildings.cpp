#include "rwsim/world/lister_buildings.hpp"

#include <algorithm>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

void remove_first(std::vector<Building*>& list, const Building* building) {
  const auto it = std::ranges::find(list, building);
  if (it != list.end()) list.erase(it);
}

}  // namespace

void ListerBuildings::add(Building& building) {
  if (building.def->building && building.def->building->is_natural_rock) return;
  // Reference equality with Faction.OfPlayer, so without a player faction the
  // factionless buildings count as the colony's, as in the game.
  if (world_->find_faction(building.faction) == world_->player_faction()) {
    colonist_.push_back(&building);
    if (is_attack_target(building)) colonist_combat_targets_.add(&building);
  } else {
    non_colonist_.push_back(&building);
  }
}

void ListerBuildings::remove(Building& building) {
  remove_first(colonist_, &building);
  remove_first(non_colonist_, &building);
  if (is_attack_target(building)) colonist_combat_targets_.remove(&building);
}

}  // namespace rwsim
