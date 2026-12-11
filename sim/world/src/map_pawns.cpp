#include "rwsim/world/map_pawns.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

void remove_first(std::vector<Pawn*>& list, const Pawn* pawn) {
  const auto it = std::ranges::find(list, pawn);
  if (it != list.end()) list.erase(it);
}

void add_if_absent(std::vector<Pawn*>& list, Pawn* pawn) {
  if (std::ranges::find(list, pawn) == list.end()) list.push_back(pawn);
}

// Pawn.IsSubhuman needs a mutant tracker, which the sim does not have, so the
// Anomaly subhuman exclusion of the free humanlike queries never applies.
bool free_humanlike_of(const Pawn& pawn, FactionId faction) {
  return pawn.faction == faction && (pawn.host_faction == kNoFaction || pawn.is_slave()) && humanlike(pawn);
}

}  // namespace

FactionId MapPawns::player_faction_id() const {
  const Faction* player = map_->world().player_faction();
  return player != nullptr ? player->id : kNoFaction;
}

void MapPawns::register_pawn(Pawn& pawn) {
  if (pawn.dead()) throw std::logic_error("Tried to register dead " + describe(pawn) + " in MapPawns");
  if (!pawn.spawned) throw std::logic_error("Tried to register despawned " + describe(pawn) + " in MapPawns");
  if (pawn.map != map_) throw std::logic_error("Tried to register " + describe(pawn) + " whose map is not this one");
  if (!pawn.ai.mind.active) return;
  add_if_absent(pawns_spawned_, &pawn);
  if (pawn.faction != kNoFaction) {
    std::vector<Pawn*>& list = pawns_in_faction_spawned_[pawn.faction];
    if (std::ranges::find(list, &pawn) == list.end()) {
      list.push_back(&pawn);
      // GenList.InsertionSort by Pawn_PlayerSettings.joinTick: stable.
      if (pawn.faction == player_faction_id()) {
        std::ranges::stable_sort(list, {}, [](const Pawn* p) { return p->join_tick; });
      }
    }
  }
}

void MapPawns::deregister_pawn(Pawn& pawn) {
  remove_first(pawns_spawned_, &pawn);
  for (auto& [faction, list] : pawns_in_faction_spawned_) remove_first(list, &pawn);
}

void MapPawns::update_registry_for_pawn(Pawn& pawn) {
  deregister_pawn(pawn);
  if (pawn.spawned && pawn.map == map_) register_pawn(pawn);
}

std::vector<Pawn*> MapPawns::all_pawns_unspawned() const {
  std::vector<Pawn*> result;
  for (Thing* thing : map_->lister_things().all_things()) {
    const Pawn* holder = as_pawn(*thing);
    if (holder == nullptr || holder->carried == nullptr) continue;
    if (Pawn* carried = as_pawn(*holder->carried); carried != nullptr && !carried->dead()) result.push_back(carried);
  }
  return result;
}

std::vector<Pawn*> MapPawns::all_pawns() const {
  std::vector<Pawn*> result = pawns_spawned_;
  const std::vector<Pawn*> unspawned = all_pawns_unspawned();
  result.insert(result.end(), unspawned.begin(), unspawned.end());
  return result;
}

const std::vector<Pawn*>& MapPawns::spawned_pawns_in_faction(FactionId faction) const {
  const auto it = pawns_in_faction_spawned_.find(faction);
  return it != pawns_in_faction_spawned_.end() ? it->second : empty_;
}

std::vector<Pawn*> MapPawns::pawns_in_faction(FactionId faction) const {
  std::vector<Pawn*> result;
  for (Pawn* pawn : all_pawns()) {
    if (pawn->faction == faction) result.push_back(pawn);
  }
  return result;
}

std::vector<Pawn*> MapPawns::free_humanlikes_of_faction(FactionId faction) const {
  std::vector<Pawn*> result;
  for (Pawn* pawn : all_pawns()) {
    if (free_humanlike_of(*pawn, faction)) result.push_back(pawn);
  }
  return result;
}

std::vector<Pawn*> MapPawns::free_humanlikes_spawned_of_faction(FactionId faction) const {
  std::vector<Pawn*> result;
  for (Pawn* pawn : spawned_pawns_in_faction(faction)) {
    if (pawn->host_faction == kNoFaction && humanlike(*pawn)) result.push_back(pawn);
  }
  return result;
}

std::vector<Pawn*> MapPawns::free_colonists() const { return free_humanlikes_of_faction(player_faction_id()); }

std::vector<Pawn*> MapPawns::free_colonists_spawned() const {
  return free_humanlikes_spawned_of_faction(player_faction_id());
}

std::vector<Pawn*> MapPawns::all_humanlike_spawned() const {
  std::vector<Pawn*> result;
  for (Pawn* pawn : pawns_spawned_) {
    if (humanlike(*pawn)) result.push_back(pawn);
  }
  return result;
}

std::vector<Pawn*> MapPawns::spawned_downed_pawns() const {
  std::vector<Pawn*> result;
  for (Pawn* pawn : pawns_spawned_) {
    if (pawn->downed()) result.push_back(pawn);
  }
  return result;
}

}  // namespace rwsim
