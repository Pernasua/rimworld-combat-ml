#pragma once

// Verse.AI.AttackTargetsCache: the spawned attack targets of a map (pawns,
// turrets and hives, the IAttackTarget classes) and, per faction, the ones
// hostile to it. Whether a target is a threat is judged by its readers; the
// cache only keeps membership. The sets are .NET HashSets, so enumeration
// follows their slot order.

#include <map>
#include <vector>

#include "rwsim/core/dotnet_hash_set.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {

class Map;
struct Thing;
struct Pawn;

class AttackTargetsCache {
 public:
  explicit AttackTargetsCache(const Map& map) : map_(&map) {}

  // AttackTargetsCache.Notify_ThingSpawned and Notify_ThingDespawned: things
  // that are not attack targets are ignored. Registering a target twice, an
  // unspawned one or one on another map, and deregistering one that is not
  // registered, throw std::logic_error where the game logs a warning.
  void notify_thing_spawned(Thing& thing);
  void notify_thing_despawned(Thing& thing);
  // AttackTargetsCache.UpdateTarget: a registered target is deregistered and,
  // while it is spawned on this map, registered again (after a faction, guest
  // status or mental state change).
  void update_target(Thing& target);
  // AttackTargetsCache.Notify_FactionHostilityChanged: updates the targets of
  // either faction, or hosted by either, in enumeration order.
  void notify_faction_hostility_changed(FactionId a, FactionId b);

  // AttackTargetsCache.TargetsHostileToFaction; kNoFaction throws
  // std::logic_error, where the game warns and answers with an empty set.
  const dotnet::HashSet<Thing*>& targets_hostile_to_faction(FactionId faction) const;
  // AttackTargetsCache.TargetsHostileToColony, for Faction.OfPlayer.
  const dotnet::HashSet<Thing*>& targets_hostile_to_colony() const;
  // AttackTargetsCache.GetPotentialTargetsFor: the targets hostile to the
  // searcher's faction, then the pawns in an aggressive mental state, then the
  // factionless humanlikes, each kept when the searcher is hostile to it. A
  // target can appear twice, as in the game.
  std::vector<Thing*> get_potential_targets_for(const Thing& searcher) const;

 private:
  void register_target(Thing& target);
  void deregister_target(Thing& target);

  const Map* map_;
  dotnet::HashSet<Thing*> all_targets_;
  // Looked up by faction and, on deregistration, visited in an order that
  // does not reach a result. The game also creates a set when a faction is
  // added (Notify_FactionAdded), which a set made on demand matches.
  std::map<FactionId, dotnet::HashSet<Thing*>> targets_hostile_to_faction_;
  dotnet::HashSet<Pawn*> pawns_in_aggro_mental_state_;
  dotnet::HashSet<Pawn*> factionless_humanlikes_;
  dotnet::HashSet<Thing*> empty_set_;
};

}  // namespace rwsim
