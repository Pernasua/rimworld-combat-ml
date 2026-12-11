#pragma once

// Verse.ListerBuildings: the spawned buildings of a map split by whether they
// belong to the player faction, in the order they spawned, and the player's
// buildings that are attack targets.

#include <vector>

#include "rwsim/core/dotnet_hash_set.hpp"

namespace rwsim {

class World;
struct Building;

class ListerBuildings {
 public:
  explicit ListerBuildings(const World& world) : world_(&world) {}

  // ListerBuildings.Add and Remove. Natural rock is never listed; a building
  // belongs to the colony when its faction is Faction.OfPlayer.
  void add(Building& building);
  void remove(Building& building);

  // ListerBuildings.allBuildingsColonist, allBuildingsNonColonist and
  // allBuildingsColonistCombatTargets (a HashSet, enumerated in slot order).
  const std::vector<Building*>& all_buildings_colonist() const { return colonist_; }
  const std::vector<Building*>& all_buildings_non_colonist() const { return non_colonist_; }
  const dotnet::HashSet<Building*>& all_buildings_colonist_combat_targets() const { return colonist_combat_targets_; }

 private:
  const World* world_;
  std::vector<Building*> colonist_;
  std::vector<Building*> non_colonist_;
  dotnet::HashSet<Building*> colonist_combat_targets_;
};

}  // namespace rwsim
