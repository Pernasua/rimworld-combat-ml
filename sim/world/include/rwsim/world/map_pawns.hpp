#pragma once

// Verse.MapPawns: the active pawns spawned on a map, overall and by faction, in
// the order they registered (the player's list ordered by join tick), and the
// queries derived from them.

#include <map>
#include <vector>

#include "rwsim/world/ids.hpp"

namespace rwsim {

class Map;
struct Pawn;

class MapPawns {
 public:
  explicit MapPawns(const Map& map) : map_(&map) {}

  // MapPawns.RegisterPawn. A dead pawn, an unspawned one or one on another map
  // throws std::logic_error, where the game logs a warning; a pawn whose mind
  // is inactive (Pawn_MindState.Active) is not listed.
  void register_pawn(Pawn& pawn);
  // MapPawns.DeRegisterPawn and UpdateRegistryForPawn.
  void deregister_pawn(Pawn& pawn);
  void update_registry_for_pawn(Pawn& pawn);

  // MapPawns.AllPawnsSpawned.
  const std::vector<Pawn*>& all_pawns_spawned() const { return pawns_spawned_; }
  // MapPawns.AllPawnsUnspawned: the living pawns held by the map's things. The
  // only holder of a pawn the sim has is a pawn's carry tracker, so these are
  // the living carried pawns in the order their carriers spawned.
  std::vector<Pawn*> all_pawns_unspawned() const;
  // MapPawns.AllPawns: the spawned pawns, then the unspawned ones.
  std::vector<Pawn*> all_pawns() const;
  // MapPawns.SpawnedPawnsInFaction; kNoFaction has an empty list.
  const std::vector<Pawn*>& spawned_pawns_in_faction(FactionId faction) const;
  // MapPawns.PawnsInFaction, FreeHumanlikesOfFaction and
  // FreeHumanlikesSpawnedOfFaction; kNoFaction stands for the game's null.
  std::vector<Pawn*> pawns_in_faction(FactionId faction) const;
  std::vector<Pawn*> free_humanlikes_of_faction(FactionId faction) const;
  std::vector<Pawn*> free_humanlikes_spawned_of_faction(FactionId faction) const;
  // MapPawns.FreeColonists and FreeColonistsSpawned: the above for
  // Faction.OfPlayer.
  std::vector<Pawn*> free_colonists() const;
  std::vector<Pawn*> free_colonists_spawned() const;
  // MapPawns.AllHumanlikeSpawned and SpawnedDownedPawns.
  std::vector<Pawn*> all_humanlike_spawned() const;
  std::vector<Pawn*> spawned_downed_pawns() const;

 private:
  FactionId player_faction_id() const;

  const Map* map_;
  std::vector<Pawn*> pawns_spawned_;
  // MapPawns.pawnsInFactionSpawned, looked up by faction and never iterated in
  // a way that reaches a result.
  std::map<FactionId, std::vector<Pawn*>> pawns_in_faction_spawned_;
  std::vector<Pawn*> empty_;
};

}  // namespace rwsim
