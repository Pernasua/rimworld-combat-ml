#include "rwsim/world/attack_targets_cache.hpp"

#include <stdexcept>
#include <string>

#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

void AttackTargetsCache::notify_thing_spawned(Thing& thing) {
  if (is_attack_target(thing)) register_target(thing);
}

void AttackTargetsCache::notify_thing_despawned(Thing& thing) {
  if (is_attack_target(thing)) deregister_target(thing);
}

void AttackTargetsCache::update_target(Thing& target) {
  if (!all_targets_.contains(&target)) return;
  deregister_target(target);
  if (target.spawned && target.map == map_) register_target(target);
}

void AttackTargetsCache::notify_faction_hostility_changed(FactionId a, FactionId b) {
  std::vector<Thing*> to_update;
  for (Thing* target : all_targets_) {
    const Pawn* pawn = as_pawn(*target);
    if (target->faction == a || target->faction == b ||
        (pawn != nullptr && (pawn->host_faction == a || pawn->host_faction == b))) {
      to_update.push_back(target);
    }
  }
  for (Thing* target : to_update) update_target(*target);
}

const dotnet::HashSet<Thing*>& AttackTargetsCache::targets_hostile_to_faction(FactionId faction) const {
  if (faction == kNoFaction) throw std::logic_error("Called TargetsHostileToFaction with null faction");
  const auto it = targets_hostile_to_faction_.find(faction);
  return it != targets_hostile_to_faction_.end() ? it->second : empty_set_;
}

const dotnet::HashSet<Thing*>& AttackTargetsCache::targets_hostile_to_colony() const {
  const Faction* player = map_->world().player_faction();
  return targets_hostile_to_faction(player != nullptr ? player->id : kNoFaction);
}

std::vector<Thing*> AttackTargetsCache::get_potential_targets_for(const Thing& searcher) const {
  const World& world = map_->world();
  std::vector<Thing*> targets;
  if (searcher.faction != kNoFaction) {
    for (Thing* target : targets_hostile_to_faction(searcher.faction)) {
      if (hostile_to(world, searcher, *target)) targets.push_back(target);
    }
  }
  for (Pawn* pawn : pawns_in_aggro_mental_state_) {
    if (hostile_to(world, searcher, *pawn)) targets.push_back(pawn);
  }
  for (Pawn* pawn : factionless_humanlikes_) {
    if (hostile_to(world, searcher, *pawn)) targets.push_back(pawn);
  }
  return targets;
}

void AttackTargetsCache::register_target(Thing& target) {
  if (all_targets_.contains(&target)) {
    throw std::logic_error("Tried to register the same target twice: " + describe(target));
  }
  if (!target.spawned) {
    throw std::logic_error("Tried to register unspawned " + describe(target) + " as an attack target");
  }
  if (target.map != map_) {
    throw std::logic_error("Tried to register attack target " + describe(target) + " on another map");
  }
  all_targets_.add(&target);
  const World& world = map_->world();
  for (const Faction& faction : world.factions()) {
    if (hostile_to(world, target, &faction)) targets_hostile_to_faction_[faction.id].add(&target);
  }
  if (Pawn* pawn = as_pawn(target)) {
    if (in_aggro_mental_state(*pawn)) pawns_in_aggro_mental_state_.add(pawn);
    if (pawn->faction == kNoFaction && humanlike(*pawn)) factionless_humanlikes_.add(pawn);
  }
}

void AttackTargetsCache::deregister_target(Thing& target) {
  if (!all_targets_.remove(&target)) {
    throw std::logic_error("Tried to deregister " + describe(target) + " but it is not an attack target");
  }
  for (auto& [faction, targets] : targets_hostile_to_faction_) targets.remove(&target);
  if (Pawn* pawn = as_pawn(target)) {
    pawns_in_aggro_mental_state_.remove(pawn);
    factionless_humanlikes_.remove(pawn);
  }
}

}  // namespace rwsim
