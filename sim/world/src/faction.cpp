#include "rwsim/world/faction.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>

#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// PredatorThreat.ExpireAfterTicks.
constexpr int kPredatorThreatExpireAfterTicks = 600;

FactionRelation* find_relation(Faction& faction, FactionId other) {
  for (FactionRelation& relation : faction.relations) {
    if (relation.other == other) return &relation;
  }
  return nullptr;
}

// Faction.TookDamageFromPredator: renews the predator's entry or appends one.
void took_damage_from_predator(const World& world, Faction& faction, const Pawn& predator) {
  for (PredatorThreat& threat : faction.predator_threats) {
    if (threat.predator == predator.id) {
      threat.last_attack_ticks = world.tick();
      return;
    }
  }
  faction.predator_threats.push_back({predator.id, world.tick()});
}

}  // namespace

bool is_player(const Faction& faction) { return faction.def != nullptr && faction.def->is_player; }

const FactionRelation& relation_with(const Faction& faction, const Faction& other) {
  if (&faction == &other) {
    throw std::logic_error("faction " + faction.name + " asked for its relation with itself");
  }
  for (const FactionRelation& relation : faction.relations) {
    if (relation.other == other.id) return relation;
  }
  throw std::logic_error("faction " + faction.name + " has no relation with " + other.name);
}

FactionRelationKind relation_kind_with(const Faction& faction, const Faction& other) {
  return relation_with(faction, other).kind;
}

int base_goodwill_with(const Faction& faction, const Faction& other) {
  return relation_with(faction, other).base_goodwill;
}

int goodwill_with(const Faction& faction, const Faction& other) { return base_goodwill_with(faction, other); }

void set_relation(Faction& faction, Faction& other, int base_goodwill, FactionRelationKind kind) {
  if (&faction == &other) throw std::logic_error("faction " + faction.name + " cannot relate to itself");
  for (Faction* side : {&faction, &other}) {
    Faction& counterpart = side == &faction ? other : faction;
    FactionRelation* relation = find_relation(*side, counterpart.id);
    if (relation == nullptr) relation = &side->relations.emplace_back();
    relation->other = counterpart.id;
    relation->base_goodwill = base_goodwill;
    relation->kind = kind;
  }
}

bool hostile_to(const Faction* faction, const Faction* other) {
  if (faction == nullptr || other == nullptr || faction == other) return false;
  return relation_kind_with(*faction, *other) == FactionRelationKind::Hostile;
}

bool has_predator_recently_attacked_anyone(const Faction& faction, const Pawn& predator) {
  for (const PredatorThreat& threat : faction.predator_threats) {
    if (threat.predator == predator.id) return true;
  }
  return false;
}

void faction_notify_member_took_damage(World& world, const Pawn& member, const Thing* instigator) {
  Faction* home = world.find_faction(member.faction);
  if (home == nullptr || instigator == nullptr) return;
  const Pawn* hunter = as_pawn(*instigator);
  const JobDef* hunter_job = hunter != nullptr ? cur_job_def(*hunter) : nullptr;
  const bool hunting = hunter_job != nullptr && hunter_job->def_name == "PredatorHunt";
  if (is_player(*home)) {
    if (hunting && member.is_slave()) {
      throw std::logic_error("colony slave " + std::to_string(member.id) +
                             " was hurt by a hunting predator; its home faction (SlaveFaction) is not modelled");
    }
    return;
  }
  if (hunting) took_damage_from_predator(world, *home, *hunter);
}

void faction_manager_tick(World& world) {
  for (Faction& faction : world.factions()) {
    std::vector<PredatorThreat>& threats = faction.predator_threats;
    for (std::size_t i = threats.size(); i-- > 0;) {
      Thing& predator = *world.find(threats[i].predator);
      // PredatorThreat.Expired.
      if (predator.spawned && world.tick() < threats[i].last_attack_ticks + kPredatorThreatExpireAfterTicks) continue;
      threats.erase(threats.begin() + static_cast<std::ptrdiff_t>(i));
      if (predator.spawned) predator.map->attack_targets_cache().update_target(predator);
    }
  }
}

}  // namespace rwsim
